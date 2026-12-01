#include "privacy.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSocketNotifier>

namespace {
const QString GeoClue = "org.freedesktop.GeoClue2";
const QString Manager = "/org/freedesktop/GeoClue2/Manager";
QString readTrimmed(const QString &path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
}
}

#ifdef FIELD_SIGNAL_PIPEWIRE
#include <map>
#include <pipewire/pipewire.h>

// The PipeWire graph, kept from the registry's events on the Qt event loop (pw_loop's fd in a
// QSocketNotifier): the nodes, links and clients, and the state of each camera node (bound for
// its info events). PipeWire restarting: connect again after 5 s.
struct PipeWireWatch {
  Privacy *q;
  pw_loop *loop = nullptr;
  pw_context *context = nullptr;
  pw_core *core = nullptr;
  pw_registry *registry = nullptr;
  spa_hook coreListener{}, registryListener{};
  QSocketNotifier *notifier = nullptr;
  QTimer settle, retry;
  struct Bound { PipeWireWatch *watch; uint id; pw_proxy *proxy; spa_hook listener; };
  std::map<uint, std::unique_ptr<Bound>> bound;
  Privacy::Graph graph;
  QHash<uint, QPair<uint, uint>> links;

  static QString prop(const spa_dict *props, const char *key) {
    const char *value = props ? spa_dict_lookup(props, key) : nullptr;
    return value ? QString::fromUtf8(value) : QString();
  }
  static void nodeInfo(void *data, const pw_node_info *info) {
    auto *b = static_cast<Bound *>(data);
    if (!(info->change_mask & PW_NODE_CHANGE_MASK_STATE) || !b->watch->graph.nodes.contains(b->id)) return;
    b->watch->graph.nodes[b->id].state = QString::fromUtf8(pw_node_state_as_string(info->state));
    b->watch->settle.start();
  }
  static void global(void *data, uint32_t id, uint32_t, const char *type, uint32_t, const spa_dict *props) {
    auto *w = static_cast<PipeWireWatch *>(data);
    if (spa_streq(type, PW_TYPE_INTERFACE_Node)) {
      Privacy::Graph::Node node;
      node.mediaClass = prop(props, PW_KEY_MEDIA_CLASS);
      node.device = !prop(props, PW_KEY_DEVICE_ID).isEmpty();
      node.app = prop(props, PW_KEY_APP_NAME);
      node.client = prop(props, PW_KEY_CLIENT_ID).toUInt();
      w->graph.nodes[id] = node;
      if (node.mediaClass == "Video/Source" && node.device) w->bind(id);
    } else if (spa_streq(type, PW_TYPE_INTERFACE_Link)) {
      w->links[id] = {prop(props, PW_KEY_LINK_OUTPUT_NODE).toUInt(), prop(props, PW_KEY_LINK_INPUT_NODE).toUInt()};
    } else if (spa_streq(type, PW_TYPE_INTERFACE_Client)) {
      auto name = prop(props, PW_KEY_APP_NAME);
      if (name.isEmpty()) name = prop(props, "pipewire.access.portal.app_id");
      w->graph.clients[id] = name;
    } else return;
    w->settle.start();
  }
  static void globalRemove(void *data, uint32_t id) {
    auto *w = static_cast<PipeWireWatch *>(data);
    w->unbind(id);
    w->graph.nodes.remove(id);
    w->graph.clients.remove(id);
    w->links.remove(id);
    w->settle.start();
  }
  static void coreError(void *data, uint32_t id, int, int res, const char *) {
    // the daemon went away (restart, update): start again a little later, outside this callback
    if (id == PW_ID_CORE && res == -EPIPE) static_cast<PipeWireWatch *>(data)->retry.start();
  }

  explicit PipeWireWatch(Privacy *owner) : q(owner) {
    static bool initialised = false;
    if (!initialised) { pw_init(nullptr, nullptr); initialised = true; }
    settle.setSingleShot(true);
    settle.setInterval(150);
    QObject::connect(&settle, &QTimer::timeout, q, [this] {
      auto g = graph;
      g.links = links.values();
      q->graphChanged(g);
    });
    retry.setSingleShot(true);
    retry.setInterval(5000);
    QObject::connect(&retry, &QTimer::timeout, q, [this] { disconnect(); connect(); });
    loop = pw_loop_new(nullptr);
    if (!loop) return;
    context = pw_context_new(loop, nullptr, 0);
    notifier = new QSocketNotifier(pw_loop_get_fd(loop), QSocketNotifier::Read, q);
    QObject::connect(notifier, &QSocketNotifier::activated, q, [this] {
      pw_loop_enter(loop);
      pw_loop_iterate(loop, 0);
      pw_loop_leave(loop);
    });
    connect();
  }
  ~PipeWireWatch() {
    disconnect();
    delete notifier;
    if (context) pw_context_destroy(context);
    if (loop) pw_loop_destroy(loop);
  }
  void connect() {
    if (!context || core) return;
    pw_loop_enter(loop);
    core = pw_context_connect(context, nullptr, 0);
    if (core) {
      static const pw_core_events coreEvents = [] { pw_core_events e{}; e.version = PW_VERSION_CORE_EVENTS; e.error = coreError; return e; }();
      pw_core_add_listener(core, &coreListener, &coreEvents, this);
      registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
      static const pw_registry_events registryEvents = [] {
        pw_registry_events e{};
        e.version = PW_VERSION_REGISTRY_EVENTS;
        e.global = global;
        e.global_remove = globalRemove;
        return e;
      }();
      pw_registry_add_listener(registry, &registryListener, &registryEvents, this);
    } else retry.start();     // no PipeWire yet (the session starts it a moment later)
    pw_loop_leave(loop);
  }
  void disconnect() {
    if (!core) return;
    pw_loop_enter(loop);
    for (auto &[id, b] : bound) { spa_hook_remove(&b->listener); pw_proxy_destroy(b->proxy); }
    bound.clear();
    spa_hook_remove(&registryListener);
    pw_proxy_destroy(reinterpret_cast<pw_proxy *>(registry));
    spa_hook_remove(&coreListener);
    pw_core_disconnect(core);
    pw_loop_leave(loop);
    registry = nullptr;
    core = nullptr;
    graph = {};
    links.clear();
    settle.start();
  }
  void bind(uint id) {
    if (bound.count(id)) return;
    auto *proxy = static_cast<pw_proxy *>(pw_registry_bind(registry, id, PW_TYPE_INTERFACE_Node, PW_VERSION_NODE, 0));
    if (!proxy) return;
    auto b = std::make_unique<Bound>(Bound{this, id, proxy, {}});
    static const pw_node_events nodeEvents = [] { pw_node_events e{}; e.version = PW_VERSION_NODE_EVENTS; e.info = nodeInfo; return e; }();
    pw_proxy_add_object_listener(proxy, &b->listener, &nodeEvents, b.get());
    bound[id] = std::move(b);
  }
  void unbind(uint id) {
    auto it = bound.find(id);
    if (it == bound.end()) return;
    spa_hook_remove(&it->second->listener);
    pw_proxy_destroy(it->second->proxy);
    bound.erase(it);
  }
};
#else
struct PipeWireWatch {
  explicit PipeWireWatch(Privacy *) {}
};
#endif

Privacy::Privacy(QObject *parent, const QString &sys, const QString &proc, bool live)
    : QObject(parent), m_sys(sys), m_proc(proc) {
  m_poll.setInterval(4000);
  connect(&m_poll, &QTimer::timeout, this, &Privacy::pollGnss);
  m_sensorPoll.setInterval(1500);
  connect(&m_sensorPoll, &QTimer::timeout, this, &Privacy::pollSensors);
  setCameraSensors({});
  if (live) {
    m_pipewire = std::make_unique<PipeWireWatch>(this);
    // without a receiver socket of the device: GeoClue says whether the location is in use
    QDBusConnection::systemBus().connect(GeoClue, Manager, "org.freedesktop.DBus.Properties", "PropertiesChanged", this,
                                         SLOT(geoclueChanged(QString, QVariantMap, QStringList)));
    auto call = QDBusMessage::createMethodCall(GeoClue, Manager, "org.freedesktop.DBus.Properties", "Get");
    call << GeoClue + ".Manager" << "InUse";
    auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(call, 3000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
      QDBusPendingReply<QDBusVariant> reply = *w;
      w->deleteLater();
      if (reply.isError()) return;
      m_geoclueInUse = reply.value().variant().toBool();
      pollGnss();
    });
  }
}
Privacy::~Privacy() = default;

QStringList Privacy::sensorFiles(const QString &sys, const QStringList &names) {
  QStringList files;
  const QDir devices(sys + "/bus/i2c/devices");
  for (const auto &entry : devices.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
    const auto path = devices.filePath(entry);
    const bool sensor = names.isEmpty() ? QFileInfo::exists(path + "/video4linux") : names.contains(readTrimmed(path + "/name"));
    if (sensor && QFileInfo::exists(path + "/power/runtime_status")) files << path + "/power/runtime_status";
  }
  return files;
}
void Privacy::setCameraSensors(const QStringList &names) {
  m_sensorFiles = sensorFiles(m_sys, names);
  setActive(m_active);
}
void Privacy::pollSensors() {
  bool active = false;
  for (const auto &file : std::as_const(m_sensorFiles)) active = active || readTrimmed(file) == "active";
  if (active == m_sensorActive) return;
  m_sensorActive = active;
  update();
}

QPair<bool, QStringList> Privacy::cameraInUse(const Graph &graph) {
  bool running = false;
  QStringList apps;
  for (auto it = graph.nodes.begin(); it != graph.nodes.end(); ++it) {
    // a camera (a device's video source — not a screencast's), running: someone takes its picture
    if (it->mediaClass != "Video/Source" || !it->device || it->state != "running") continue;
    running = true;
    for (const auto &[out, in] : graph.links) {
      if (out != it.key() || !graph.nodes.contains(in)) continue;
      const auto &taker = graph.nodes[in];
      const auto name = !taker.app.isEmpty() ? taker.app : graph.clients.value(taker.client);
      if (!name.isEmpty() && !apps.contains(name)) apps << name;
    }
  }
  return {running, apps};
}
void Privacy::graphChanged(const Graph &graph) {
  const auto [running, apps] = cameraInUse(graph);
  m_pwRunning = running;
  m_pwApps = apps;
  if (m_active) pollSensors();     // an event: the sensors at once, not at the next tick
  update();
}
void Privacy::update() {
  const bool camera = m_pwRunning || m_sensorActive;
  set(camera, camera ? m_pwApps : QStringList(), m_gnss);
}

void Privacy::setGnssSocket(const QString &path) {
  m_gnssSocket = path;
  pollGnss();
}
void Privacy::setActive(bool active) {
  m_active = active;
  if (m_active && !m_sensorFiles.isEmpty()) {
    if (!m_sensorPoll.isActive()) m_sensorPoll.start();
    pollSensors();
  } else m_sensorPoll.stop();
  pollGnss();
}
void Privacy::setGnssService(bool present) {
  if (present == m_gnssService) return;
  m_gnssService = present;
  pollGnss();
}
void Privacy::setReceiver(bool on, const QStringList &apps) {
  m_receiverOn = on;
  const bool appsChanged = apps != m_gnssApps;
  m_gnssApps = apps;
  pollGnss();
  if (appsChanged) Q_EMIT changed();
}
void Privacy::pollGnss() {
  if (m_gnssService) {
    m_poll.stop();
    set(m_camera, m_cameraApps, m_receiverOn);
    return;
  }
  if (!m_gnssSocket.isEmpty() && QFileInfo::exists(m_gnssSocket)) {
    if (m_active && !m_poll.isActive()) m_poll.start();
    if (!m_active) m_poll.stop();
    QFile f(m_proc + "/net/unix");
    if (f.open(QIODevice::ReadOnly)) set(m_camera, m_cameraApps, unixClients(f.readAll(), m_gnssSocket) > 0);
    return;
  }
  m_poll.stop();
  set(m_camera, m_cameraApps, m_geoclueInUse && !m_ownLocation);
}
void Privacy::geoclueChanged(const QString &, const QVariantMap &changed, const QStringList &) {
  if (!changed.contains("InUse")) return;
  m_geoclueInUse = changed.value("InUse").toBool();
  pollGnss();
}

void Privacy::set(bool camera, const QStringList &apps, bool gnss) {
  if (camera == m_camera && apps == m_cameraApps && gnss == m_gnss) return;
  m_camera = camera;
  m_cameraApps = apps;
  m_gnss = gnss;
  Q_EMIT changed();
}

int Privacy::unixClients(const QByteArray &procNetUnix, const QString &path) {
  // Num RefCount Protocol Flags Type St Inode Path — St 03: connected (01 is the listener)
  int clients = 0;
  for (const auto &line : procNetUnix.split('\n')) {
    const auto fields = line.simplified().split(' ');
    if (fields.size() >= 8 && fields[5] == "03" && QString::fromUtf8(fields[7]) == path) ++clients;
  }
  return clients;
}
