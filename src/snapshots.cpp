#include "snapshots.h"
#include "wlr-screencopy-client.h"
#include <QElapsedTimer>
#include <QLoggingCategory>
#include <QSocketNotifier>
#include <QTransform>
#include <QUrl>
#include <cerrno>
#include <cstring>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

Q_LOGGING_CATEGORY(lcSnapshots, "fieldsignal.snapshots", QtInfoMsg)

struct SnapshotCapture::Impl {
  SnapshotCapture *owner;
  wl_display *display = nullptr;
  wl_registry *registry = nullptr;
  wl_shm *shm = nullptr;
  wl_output *output = nullptr;
  zwlr_screencopy_manager_v1 *manager = nullptr;
  zwlr_screencopy_frame_v1 *frame = nullptr;
  wl_buffer *buffer = nullptr;
  QSocketNotifier *reader = nullptr;
  QTimer deadline;
  QElapsedTimer took;
  uint outputName = 0, outputs = 0, width = 0, height = 0, stride = 0,
       format = 0;
  bool inverted = false;
  int transform = 0;
  void *memory = MAP_FAILED;
  size_t bytes = 0;
  std::function<void(QImage)> callback;
  explicit Impl(SnapshotCapture *o) : owner(o) {
    deadline.setSingleShot(true);
    QObject::connect(&deadline, &QTimer::timeout, owner, [this] { finish(); });
  }
  void cleanupFrame() {
    deadline.stop();
    if (frame)
      zwlr_screencopy_frame_v1_destroy(frame);
    if (buffer)
      wl_buffer_destroy(buffer);
    if (memory != MAP_FAILED)
      munmap(memory, bytes);
    frame = nullptr;
    buffer = nullptr;
    memory = MAP_FAILED;
    width = height = stride = 0;
    bytes = 0;
    inverted = false;
  }
  void finish(QImage image = {}) {
    if (callback)
      qCInfo(lcSnapshots) << (image.isNull() ? "no snapshot after" : "snapshot after") << took.elapsed() << "ms"
                           << "format" << format << width << 'x' << height;
    auto done = std::move(callback);
    callback = {};
    cleanupFrame();
    if (display)
      wl_display_flush(display);
    if (done)
      done(std::move(image));
  }
  void shutdown() {
    callback = {};
    cleanupFrame();
    delete reader;
    reader = nullptr;
    if (manager)
      zwlr_screencopy_manager_v1_destroy(manager);
    if (output)
      wl_output_destroy(output);
    if (shm)
      wl_shm_destroy(shm);
    if (registry)
      wl_registry_destroy(registry);
    if (display)
      wl_display_disconnect(display);
    manager = nullptr;
    output = nullptr;
    shm = nullptr;
    registry = nullptr;
    display = nullptr;
    outputs = 0;
  }
  void allocate() {
    bytes = size_t(stride) * height;
    if (!width || width > 8192 || !height || height > 8192 ||
        stride < width * 4 || bytes > 64 * 1024 * 1024 ||
        (format != WL_SHM_FORMAT_ARGB8888 &&
         format != WL_SHM_FORMAT_XRGB8888)) {
      finish();
      return;
    }
    int fd = memfd_create("field-signal-preview", MFD_CLOEXEC);
    if (fd < 0) {
      finish();
      return;
    }
    if (ftruncate(fd, off_t(bytes))) {
      close(fd);
      finish();
      return;
    }
    memory = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (memory == MAP_FAILED) {
      close(fd);
      finish();
      return;
    }
    auto *pool = wl_shm_create_pool(shm, fd, int(bytes));
    buffer = wl_shm_pool_create_buffer(pool, 0, int(width), int(height),
                                       int(stride), format);
    wl_shm_pool_destroy(pool);
    close(fd);
    zwlr_screencopy_frame_v1_copy(frame, buffer);
    wl_display_flush(display);
  }
  static const wl_registry_listener registryListener;
  static const wl_output_listener outputListener;
  static const zwlr_screencopy_frame_v1_listener frameListener;
};
const wl_output_listener SnapshotCapture::Impl::outputListener = {
    [](void *data, wl_output *, int32_t, int32_t, int32_t, int32_t, int32_t,
       const char *, const char *,
       int32_t transform) { static_cast<Impl *>(data)->transform = transform; },
    [](void *, wl_output *, uint32_t, int32_t, int32_t, int32_t) {},
    [](void *, wl_output *) {},
    [](void *, wl_output *, int32_t) {},
    [](void *, wl_output *, const char *) {},
    [](void *, wl_output *, const char *) {}};
const wl_registry_listener SnapshotCapture::Impl::registryListener = {
    [](void *data, wl_registry *registry, uint32_t name, const char *interface,
       uint32_t version) {
      auto *d = static_cast<Impl *>(data);
      if (!strcmp(interface, "wl_shm"))
        d->shm = static_cast<wl_shm *>(
            wl_registry_bind(registry, name, &wl_shm_interface, 1));
      else if (!strcmp(interface, "wl_output")) {
        ++d->outputs;
        if (!d->output) {
          d->outputName = name;
          d->output = static_cast<wl_output *>(
              wl_registry_bind(registry, name, &wl_output_interface, 1));
          wl_output_add_listener(d->output, &outputListener, d);
        }
      } else if (!strcmp(interface, "zwlr_screencopy_manager_v1") &&
                 version >= 3)
        d->manager = static_cast<zwlr_screencopy_manager_v1 *>(wl_registry_bind(
            registry, name, &zwlr_screencopy_manager_v1_interface, 3));
    },
    [](void *data, wl_registry *, uint32_t name) {
      auto *d = static_cast<Impl *>(data);
      if (name == d->outputName) {
        d->outputs = 0;
        d->finish();
      }
    }};
const zwlr_screencopy_frame_v1_listener SnapshotCapture::Impl::frameListener = {
    [](void *data, auto *, uint32_t format, uint32_t w, uint32_t h,
       uint32_t stride) {
      auto *d = static_cast<Impl *>(data);
      d->format = format;
      d->width = w;
      d->height = h;
      d->stride = stride;
    },
    [](void *data, auto *, uint32_t flags) {
      static_cast<Impl *>(data)->inverted =
          flags & ZWLR_SCREENCOPY_FRAME_V1_FLAGS_Y_INVERT;
    },
    [](void *data, auto *, uint32_t, uint32_t, uint32_t) {
      auto *d = static_cast<Impl *>(data);
      auto image = SnapshotCapture::decode(
          static_cast<uchar *>(d->memory), qsizetype(d->bytes), d->width,
          d->height, d->stride, d->format, d->inverted, d->transform);
      d->finish(image);
    },
    [](void *data, auto *) { static_cast<Impl *>(data)->finish(); },
    [](void *, auto *, uint32_t, uint32_t, uint32_t, uint32_t) {},
    [](void *, auto *, uint32_t, uint32_t, uint32_t) {},
    [](void *data, auto *) { static_cast<Impl *>(data)->allocate(); }};
SnapshotCapture::SnapshotCapture(QObject *parent)
    : QObject(parent), d(std::make_unique<Impl>(this)) {}
SnapshotCapture::~SnapshotCapture() { d->shutdown(); }
void SnapshotCapture::start(const QString &absoluteDisplay) {
  if (d->display || !absoluteDisplay.startsWith('/'))
    return;
  d->display = wl_display_connect(absoluteDisplay.toUtf8().constData());
  if (!d->display)
    return;
  d->registry = wl_display_get_registry(d->display);
  wl_registry_add_listener(d->registry, &Impl::registryListener, d.get());
  d->reader = new QSocketNotifier(wl_display_get_fd(d->display),
                                  QSocketNotifier::Read, this);
  connect(d->reader, &QSocketNotifier::activated, this, [this] {
    if (wl_display_dispatch(d->display) < 0) {
      auto done = std::move(d->callback);
      d->shutdown();
      if (done)
        done({});
    } else
      wl_display_flush(d->display);
  });
  wl_display_flush(d->display);
}
void SnapshotCapture::capture(std::function<void(QImage)> callback) {
  cancel();
  d->callback = std::move(callback);
  if (!d->display || !d->manager || !d->shm || d->outputs != 1) {
    d->finish();
    return;
  }
  d->frame =
      zwlr_screencopy_manager_v1_capture_output(d->manager, 0, d->output);
  zwlr_screencopy_frame_v1_add_listener(d->frame, &Impl::frameListener,
                                        d.get());
  // the phone's GPU copies 1440×1440 in a few hundred ms; the shell waits for it (at most this)
  d->took.start();
  d->deadline.start(700);
  if (wl_display_flush(d->display) < 0 && errno != EAGAIN)
    d->finish();
}
void SnapshotCapture::cancel() {
  d->callback = {};
  d->cleanupFrame();
}
QImage SnapshotCapture::decode(const uchar *data, qsizetype bytes, uint w,
                               uint h, uint stride, uint format, bool inverted,
                               int transform) {
  if (!data || data == MAP_FAILED || !w || !h || w > 8192 || h > 8192 ||
      quint64(stride) < quint64(w) * 4 ||
      quint64(stride) * h > quint64(qMax(qsizetype(0), bytes)) ||
      transform < 0 || transform > 7 ||
      (format != WL_SHM_FORMAT_ARGB8888 && format != WL_SHM_FORMAT_XRGB8888))
    return {};
  QImage borrowed(data, int(w), int(h), int(stride),
                  format == WL_SHM_FORMAT_ARGB8888
                      ? QImage::Format_ARGB32_Premultiplied
                      : QImage::Format_RGB32);
  auto owned = (w > 720 || h > 720)
                   ? borrowed.scaled(QSize(720, 720), Qt::KeepAspectRatio,
                                     Qt::SmoothTransformation)
                   : borrowed;
  // Buffer Y inversion precedes the output's rotation and horizontal
  // reflection.
  if (inverted)
    owned = owned.transformed(QTransform::fromScale(1, -1));
  if (transform & 3)
    owned = owned.transformed(QTransform().rotate((transform & 3) * 90));
  if (transform & 4)
    owned = owned.transformed(QTransform::fromScale(-1, 1));
  return owned.copy(); // Never retain compositor-owned mapped memory.
}
void SnapshotCache::put(const QString &id, const QImage &image) {
  if (id.isEmpty() || image.isNull())
    return;
  // a card is at most half the screen: 720 px is plenty and a quarter of the memory of 1440²
  const QImage small = image.width() > 720 || image.height() > 720
                           ? image.scaled(720, 720, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                           : image;
  QMutexLocker lock(&mutex);
  images.insert(id, {small, ++revision});
  order.removeAll(id);
  order.append(id);
  while (order.size() > 8)
    images.remove(order.takeFirst());
}
void SnapshotCache::retain(const QStringList &ids) {
  QMutexLocker lock(&mutex);
  for (auto it = images.begin(); it != images.end();) {
    if (!ids.contains(it.key())) {
      order.removeAll(it.key());
      it = images.erase(it);
    } else
      ++it;
  }
}
QString SnapshotCache::url(const QString &id) const {
  QMutexLocker lock(&mutex);
  auto it = images.constFind(id);
  return it == images.cend() ? QString()
                             : QString("image://windowSnapshots/%1?%2")
                                   .arg(id)
                                   .arg(it->revision);
}
QImage SnapshotCache::get(const QString &request) const {
  QMutexLocker lock(&mutex);
  const auto id = request.section('?', 0, 0);
  auto it = images.constFind(id);
  if (it == images.cend() ||
      request.section('?', 1).toULongLong() != it->revision)
    return {};
  return it->image;
}
QImage SnapshotProvider::requestImage(const QString &id, QSize *size,
                                      const QSize &) {
  const auto image = m_cache->get(id);
  if (size)
    *size = image.size();
  return image;
}
