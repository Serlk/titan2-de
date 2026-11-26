#pragma once
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QQuickImageProvider>
#include <QTimer>
#include <functional>
#include <memory>

// One-shot capture of the dedicated, single-output nested session. No
// clipboard, filesystem images, background polling or connection to the host
// compositor.
class SnapshotCapture : public QObject {
  Q_OBJECT
public:
  explicit SnapshotCapture(QObject *parent = nullptr);
  ~SnapshotCapture() override;
  void start(const QString &absoluteDisplay);
  void capture(std::function<void(QImage)> callback);
  void cancel();
  static QImage decode(const uchar *data, qsizetype bytes, uint width,
                       uint height, uint stride, uint format, bool inverted,
                       int transform = 0);

private:
  struct Impl;
  std::unique_ptr<Impl> d;
};

struct SnapshotCache {
  struct Entry {
    QImage image;
    quint64 revision;
  };
  mutable QMutex mutex;
  QHash<QString, Entry> images;
  QStringList order;
  quint64 revision = 0;
  void put(const QString &id, const QImage &image);
  void retain(const QStringList &ids);
  QString url(const QString &id) const;
  QImage get(const QString &request) const;
};
class SnapshotProvider : public QQuickImageProvider {
public:
  explicit SnapshotProvider(std::shared_ptr<SnapshotCache> cache)
      : QQuickImageProvider(Image), m_cache(std::move(cache)) {}
  QImage requestImage(const QString &id, QSize *size,
                      const QSize &requested) override;

private:
  std::shared_ptr<SnapshotCache> m_cache;
};
