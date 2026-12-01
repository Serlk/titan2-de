#include "gnss.h"
#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QDBusVariant>

namespace {
const QString Service = "org.titan2.Gnss1";
const QString Path = "/org/titan2/Gnss1";
const QString Interface = "org.titan2.Gnss1";
const QString Props = "org.freedesktop.DBus.Properties";
QVariantMap fields(const QVariant &value, const QStringList &names) {
  const auto list = value.toList();
  QVariantMap map;
  for (int i = 0; i < names.size() && i < list.size(); ++i) map[names[i]] = list[i];
  return map;
}
QVariantList rows(const QVariant &value, const QStringList &names) {
  QVariantList out;
  for (const auto &row : value.toList()) out << fields(row, names);
  return out;
}
}

Gnss::Gnss(QObject *parent)
    : QObject(parent),
      m_bus(qEnvironmentVariable("FIELD_SIGNAL_GNSS_BUS") == "session" ? QDBusConnection::sessionBus() : QDBusConnection::systemBus()) {
  m_bus.connect(Service, Path, Props, "PropertiesChanged", this, SLOT(propertiesChanged(QString, QVariantMap, QStringList)));
  auto *watcher = new QDBusServiceWatcher(Service, m_bus, QDBusServiceWatcher::WatchForOwnerChange, this);
  connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, [this](const QString &, const QString &, const QString &owner) {
    if (!owner.isEmpty()) { m_again.stop(); load(); return; }
    // gone (an update, a restart): the state is not known until it answers again
    m_available = false;
    m_state.clear();
    Q_EMIT changed();
    m_again.start();
  });
  m_again.setSingleShot(true);
  m_again.setInterval(3000);
  connect(&m_again, &QTimer::timeout, this, &Gnss::load);
  load();
}

void Gnss::load() {
  auto request = QDBusMessage::createMethodCall(Service, Path, Props, "GetAll");
  request << Interface;
  auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(request, 10000), this);
  connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
    const QDBusMessage reply = w->reply();
    w->deleteLater();
    if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) {
      const bool was = m_available;
      m_available = false;
      if (was) { m_state.clear(); Q_EMIT changed(); }
      return;
    }
    QVariantMap state;
    const auto all = qdbus_cast<QVariantMap>(reply.arguments().first());
    for (auto it = all.begin(); it != all.end(); ++it) state[it.key()] = named(it.key(), plain(it.value()));
    m_state = state;
    m_available = true;
    Q_EMIT changed();
  });
}

void Gnss::propertiesChanged(const QString &interface, const QVariantMap &changedProps, const QStringList &invalidated) {
  if (interface != Interface) return;
  for (auto it = changedProps.begin(); it != changedProps.end(); ++it) m_state[it.key()] = named(it.key(), plain(it.value()));
  if (!invalidated.isEmpty()) { load(); return; }
  if (!m_available) { load(); return; }      // signals before our GetAll answered: take it all
  Q_EMIT changed();
}

bool Gnss::receiverOn() const {
  return m_available && !m_state.value("ReceiverState").toString().isEmpty() && m_state.value("ReceiverState").toString() != "off";
}
QStringList Gnss::listeners() const {
  QStringList names;
  for (const auto &v : m_state.value("Clients").toList()) {
    const auto name = v.toMap().value("name").toString();
    if (!name.isEmpty() && name != "geoclue" && !names.contains(name)) names << name;
  }
  return names;
}

void Gnss::call(const QString &method, const QVariantList &args) {
  if (!m_available || m_busy) return;
  m_busy = true;
  m_message.clear();
  Q_EMIT changed();
  auto request = QDBusMessage::createMethodCall(Service, Path, Interface, method);
  request.setArguments(args);
  auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(request, 30000), this);
  connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, method](QDBusPendingCallWatcher *w) {
    const QDBusMessage reply = w->reply();
    w->deleteLater();
    m_busy = false;
    if (reply.type() == QDBusMessage::ErrorMessage) {
      m_message = reply.errorName().endsWith("AccessDenied") ? "settingsPermission"
                  : reply.errorName().endsWith("NotRunning") ? "gnssNotRunning" : "settingsActionFailed";
    } else if (method == "RefreshAgps") {
      m_message = reply.arguments().value(0).toString() == "already running" ? "gnssAgpsAlready" : "gnssAgpsStarted";
    } else if (method == "DeleteAidingData") m_message = "gnssRestarted";
    Q_EMIT changed();
  });
}
void Gnss::refreshAgps() { call("RefreshAgps", {}); }
void Gnss::setAgpsOverMobile(bool allow) { call("SetAgpsOverMobile", {allow}); }
void Gnss::deleteAidingData(const QString &what) {
  if (what != "hot" && what != "warm" && what != "cold") return;
  call("DeleteAidingData", {what});
}
void Gnss::clearMessage() {
  if (m_message.isEmpty()) return;
  m_message.clear();
  Q_EMIT changed();
}

QVariant Gnss::plain(const QVariant &value) {
  if (value.canConvert<QDBusVariant>() && value.userType() == qMetaTypeId<QDBusVariant>())
    return plain(value.value<QDBusVariant>().variant());
  if (value.userType() != qMetaTypeId<QDBusArgument>()) return value;
  const auto arg = value.value<QDBusArgument>();
  switch (arg.currentType()) {
  case QDBusArgument::StructureType: {
    QVariantList list;
    arg.beginStructure();
    while (!arg.atEnd()) list << plain(arg.asVariant());
    arg.endStructure();
    return list;
  }
  case QDBusArgument::ArrayType: {
    QVariantList list;
    arg.beginArray();
    while (!arg.atEnd()) list << plain(arg.asVariant());
    arg.endArray();
    return list;
  }
  case QDBusArgument::MapType: {
    QVariantMap map;
    arg.beginMap();
    while (!arg.atEnd()) {
      arg.beginMapEntry();
      const auto key = plain(arg.asVariant()).toString();
      map[key] = plain(arg.asVariant());
      arg.endMapEntry();
    }
    arg.endMap();
    return map;
  }
  default:
    return plain(arg.asVariant());
  }
}

QVariant Gnss::named(const QString &property, const QVariant &v) {
  if (property == "Clients") return rows(v, {"pid", "user", "name"});
  if (property == "LastFix") return fields(v, {"latitude", "longitude", "altitude", "accuracy", "time"});
  if (property == "Constellations") return rows(v, {"name", "inView", "withSignal", "used"});
  if (property == "Satellites") return rows(v, {"system", "number", "cn0", "elevation", "azimuth", "used"});
  if (property == "AgpsFiles") return rows(v, {"name", "valid", "from", "until", "fetched", "url"});
  if (property == "AgpsLastFetch") return fields(v, {"time", "result", "text"});
  if (property == "LastTimeInjection") return fields(v, {"time", "uncertainty", "synced"});
  return v;
}
