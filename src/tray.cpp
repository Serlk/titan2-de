#include "tray.h"
#include "iconpath.h"
#include <QCryptographicHash>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QImage>
#include <QUrl>
#include <unistd.h>

namespace {
const QString Watcher = "org.kde.StatusNotifierWatcher", ItemIface = "org.kde.StatusNotifierItem";
QString serviceOf(const QString &key) { return key.section('/', 0, 0); }
QString pathOf(const QString &key) { return '/' + key.section('/', 1); }

// an icon by name: the item's own theme path, then the icon themes (status icons too)
QString iconFile(const QString &name, const QString &themePath) {
  if (name.isEmpty()) return {};
  if (name.startsWith('/')) return QFileInfo::exists(name) ? name : QString();
  if (!themePath.isEmpty()) {
    for (const auto *ext : {".svg", ".png"})
      if (QFileInfo::exists(themePath + '/' + name + ext)) return themePath + '/' + name + ext;
    QDirIterator it(themePath, {name + ".svg", name + ".png"}, QDir::Files, QDirIterator::Subdirectories);
    if (it.hasNext()) return it.next();
  }
  static const QStringList dirs{"scalable/status", "scalable/apps", "symbolic/status", "48x48/status", "48x48/apps",
                                "64x64/apps", "32x32/status", "32x32/apps", "24x24/status", "22x22/status", "status/scalable",
                                "status/48", "status/24", "apps/scalable", "apps/48", "panel/24"};
  for (const auto &theme : iconpath::themes(QSettings("gtk-3.0", "settings").value("Settings/gtk-icon-theme-name", "breeze").toString()))
    for (const auto &base : iconpath::bases())
      for (const auto &dir : dirs)
        for (const auto *ext : {".svg", ".png"})
          if (const auto path = base + '/' + theme + '/' + dir + '/' + name + ext; QFileInfo::exists(path)) return path;
  return iconpath::find(name, iconpath::themes("hicolor"));
}

// IconPixmap: a(iiay), ARGB32 in network byte order; the largest one becomes a PNG
QString pixmapFile(const QVariant &value, const QString &key) {
  if (value.metaType() != QMetaType::fromType<QDBusArgument>()) return {};
  auto arg = qvariant_cast<QDBusArgument>(value);
  QImage best;
  arg.beginArray();
  while (!arg.atEnd()) {
    int w = 0, h = 0;
    QByteArray bytes;
    arg.beginStructure();
    arg >> w >> h >> bytes;
    arg.endStructure();
    if (w <= 0 || h <= 0 || w > 512 || h > 512 || bytes.size() < w * h * 4 || w * h <= best.width() * best.height()) continue;
    QImage image(w, h, QImage::Format_ARGB32);
    const auto *src = reinterpret_cast<const uchar *>(bytes.constData());
    for (int y = 0; y < h; ++y) {
      auto *line = reinterpret_cast<QRgb *>(image.scanLine(y));
      for (int x = 0; x < w; ++x, src += 4) line[x] = qRgba(src[1], src[2], src[3], src[0]);
    }
    best = image;
  }
  arg.endArray();
  if (best.isNull()) return {};
  const auto dir = qEnvironmentVariable("XDG_RUNTIME_DIR", QDir::tempPath()) + "/field-signal/tray";
  QDir().mkpath(dir);
  const auto file = dir + '/' + QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex().left(12) + '-' +
                    QString::number(qHash(QByteArray(reinterpret_cast<const char *>(best.constBits()), best.sizeInBytes()))) + ".png";
  if (!QFileInfo::exists(file)) best.save(file);
  return file;
}

QVariantList parseLayout(const QDBusArgument &arg, int depth) {
  QVariantList out;
  int id = 0;
  QVariantMap props;
  arg.beginStructure();
  arg >> id >> props;
  QVariantList children;
  arg.beginArray();
  while (!arg.atEnd()) {
    QDBusVariant child;
    arg >> child;
    children << child.variant();
  }
  arg.endArray();
  arg.endStructure();
  if (depth > 0 && props.value("visible", true).toBool()) {
    auto label = props.value("label").toString();
    label.replace("__", "\x01").remove('_').replace("\x01", "_");   // mnemonics
    out << QVariantMap{{"id", id}, {"label", label}, {"enabled", props.value("enabled", true).toBool()},
                       {"separator", props.value("type").toString() == "separator"},
                       {"toggle", !props.value("toggle-type").toString().isEmpty()},
                       {"checked", props.value("toggle-state").toInt() == 1}, {"depth", depth - 1},
                       {"submenu", props.value("children-display").toString() == "submenu"}};
  }
  if (depth < 3)
    for (const auto &c : children)
      if (c.metaType() == QMetaType::fromType<QDBusArgument>()) out += parseLayout(qvariant_cast<QDBusArgument>(c), depth + 1);
  return out;
}
}  // namespace

// ---------------------------------------------------------------- the watcher
TrayWatcher::TrayWatcher(QObject *parent) : QObject(parent) {}

void TrayWatcher::RegisterStatusNotifierItem(const QString &service) {
  const auto key = Tray::keyFor(calledFromDBus() ? message().service() : QString(), service);
  if (key.isEmpty() || m_items.contains(key)) return;
  m_items << key;
  // the item goes when its owner leaves the bus
  auto *watch = new QDBusServiceWatcher(serviceOf(key), QDBusConnection::sessionBus(), QDBusServiceWatcher::WatchForUnregistration, this);
  connect(watch, &QDBusServiceWatcher::serviceUnregistered, this, [this, key, watch] {
    m_items.removeAll(key);
    watch->deleteLater();
    Q_EMIT StatusNotifierItemUnregistered(key);
  });
  Q_EMIT StatusNotifierItemRegistered(key);
}
void TrayWatcher::RegisterStatusNotifierHost(const QString &) { Q_EMIT StatusNotifierHostRegistered(); }

// ---------------------------------------------------------------- the host
Tray::Tray(QObject *parent) : QObject(parent) {
  m_debounce.setSingleShot(true);
  m_debounce.setInterval(120);
  connect(&m_debounce, &QTimer::timeout, this, &Tray::refresh);
}

QString Tray::keyFor(const QString &sender, const QString &registered) {
  if (registered.startsWith('/')) return sender.isEmpty() ? QString() : sender + registered;
  if (registered.contains('/')) return registered;
  return registered.isEmpty() ? QString() : registered + "/StatusNotifierItem";
}

bool Tray::start() {
  auto bus = QDBusConnection::sessionBus();
  if (!bus.isConnected()) return false;
  if (bus.registerService(Watcher)) {
    m_watcher = new TrayWatcher(this);
    bus.registerObject("/StatusNotifierWatcher", m_watcher,
                       QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals | QDBusConnection::ExportAllProperties);
    connect(m_watcher, &TrayWatcher::StatusNotifierItemRegistered, this, &Tray::registered);
    connect(m_watcher, &TrayWatcher::StatusNotifierItemUnregistered, this, &Tray::unregistered);
  } else {
    bus.connect(Watcher, "/StatusNotifierWatcher", Watcher, "StatusNotifierItemRegistered", this, SLOT(registered(QString)));
    bus.connect(Watcher, "/StatusNotifierWatcher", Watcher, "StatusNotifierItemUnregistered", this, SLOT(unregistered(QString)));
  }
  const auto host = QString("org.kde.StatusNotifierHost-%1").arg(getpid());
  bus.registerService(host);
  QDBusInterface watcher(Watcher, "/StatusNotifierWatcher", Watcher, bus);
  watcher.call(QDBus::NoBlock, "RegisterStatusNotifierHost", host);
  for (const auto &item : watcher.property("RegisteredStatusNotifierItems").toStringList()) registered(item);
  return true;
}

void Tray::registered(const QString &item) {
  const auto key = keyFor(QString(), item);
  if (key.isEmpty() || m_keys.contains(key)) return;
  m_keys << key;
  for (const auto *signal : {"NewIcon", "NewStatus", "NewTitle", "NewToolTip", "NewAttentionIcon"})
    QDBusConnection::sessionBus().connect(serviceOf(key), pathOf(key), ItemIface, signal, this, SLOT(itemChanged()));
  m_debounce.start();
}

void Tray::unregistered(const QString &item) {
  m_keys.removeAll(keyFor(QString(), item));
  m_debounce.start();
}

void Tray::itemChanged() { m_debounce.start(); }

QVariantMap Tray::read(const QString &key) const {
  QDBusInterface props(serviceOf(key), pathOf(key), "org.freedesktop.DBus.Properties", QDBusConnection::sessionBus());
  props.setTimeout(800);
  const QDBusMessage reply = props.call("GetAll", ItemIface);
  if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) return {};
  const auto p = qdbus_cast<QVariantMap>(reply.arguments().first());
  auto icon = iconFile(p.value("Status").toString() == "NeedsAttention" && !p.value("AttentionIconName").toString().isEmpty()
                           ? p.value("AttentionIconName").toString() : p.value("IconName").toString(),
                       p.value("IconThemePath").toString());
  if (icon.isEmpty()) icon = pixmapFile(p.value("IconPixmap"), key);
  auto title = p.value("Title").toString();
  if (title.isEmpty()) title = p.value("Id").toString();
  return {{"key", key}, {"title", title}, {"status", p.value("Status", "Active").toString()},
          {"icon", icon.isEmpty() ? QString() : QUrl::fromLocalFile(icon).toString()},
          {"menu", p.value("Menu").value<QDBusObjectPath>().path()}};
}

void Tray::refresh() {
  QVariantList rows;
  for (const auto &key : m_keys) {
    const auto row = read(key);
    if (!row.isEmpty() && row.value("status") != "Passive") rows << row;
  }
  if (rows == m_rows) return;
  m_rows = rows;
  Q_EMIT changed();
}

void Tray::activate(const QString &key) {
  QDBusInterface item(serviceOf(key), pathOf(key), ItemIface, QDBusConnection::sessionBus());
  item.call(QDBus::NoBlock, "Activate", 0, 0);
}
void Tray::secondary(const QString &key) {
  QDBusInterface item(serviceOf(key), pathOf(key), ItemIface, QDBusConnection::sessionBus());
  item.call(QDBus::NoBlock, "SecondaryActivate", 0, 0);
}

QVariantList Tray::menu(const QString &key) {
  QDBusInterface props(serviceOf(key), pathOf(key), "org.freedesktop.DBus.Properties", QDBusConnection::sessionBus());
  props.setTimeout(800);
  const QDBusMessage reply = props.call("Get", ItemIface, "Menu");
  if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) return {};
  const auto path = qvariant_cast<QDBusVariant>(reply.arguments().first()).variant().value<QDBusObjectPath>().path();
  if (path.isEmpty() || path == "/") return {};
  QDBusInterface menu(serviceOf(key), path, "com.canonical.dbusmenu", QDBusConnection::sessionBus());
  menu.setTimeout(1500);
  menu.call("AboutToShow", 0);
  const QDBusMessage layout = menu.call("GetLayout", 0, -1, QStringList{});
  if (layout.type() == QDBusMessage::ErrorMessage || layout.arguments().size() < 2) return {};
  return parseLayout(qvariant_cast<QDBusArgument>(layout.arguments().at(1)), 0);
}

void Tray::menuEvent(const QString &key, int id) {
  QDBusInterface props(serviceOf(key), pathOf(key), "org.freedesktop.DBus.Properties", QDBusConnection::sessionBus());
  const QDBusMessage reply = props.call("Get", ItemIface, "Menu");
  if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) return;
  const auto path = qvariant_cast<QDBusVariant>(reply.arguments().first()).variant().value<QDBusObjectPath>().path();
  QDBusInterface menu(serviceOf(key), path, "com.canonical.dbusmenu", QDBusConnection::sessionBus());
  menu.call(QDBus::NoBlock, "Event", id, QString("clicked"), QVariant::fromValue(QDBusVariant(0)), uint(0));
}
