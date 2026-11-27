#include "proximity.h"
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QVariantMap>

namespace {
constexpr const char *Service = "net.hadess.SensorProxy", *Path = "/net/hadess/SensorProxy";
QDBusConnection sensorBus() {
  return qEnvironmentVariable("FIELD_SIGNAL_SENSOR_BUS") == "session" ? QDBusConnection::sessionBus()
                                                                       : QDBusConnection::systemBus();
}
}

Proximity::Proximity(QObject *parent) : QObject(parent), m_bus(sensorBus()) {
  m_watcher.setConnection(m_bus);
  m_watcher.addWatchedService(Service);
  connect(&m_watcher, &QDBusServiceWatcher::serviceRegistered, this, [this] {
    m_claimed = false;
    if (m_wanted) claim(true);
  });
  connect(&m_watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] {
    m_claimed = false;
    set(false, false);
  });
  m_bus.connect(Service, Path, "org.freedesktop.DBus.Properties", "PropertiesChanged", this, SLOT(read()));
}
Proximity::~Proximity() { if (m_claimed) claim(false); }

void Proximity::setWanted(bool on) {
  if (m_wanted == on) return;
  m_wanted = on;
  claim(on);
  if (!on) set(m_has, false);
}

void Proximity::claim(bool on) {
  if (on == m_claimed) return;
  m_claimed = on;      // released at once; a claim that fails is undone in its reply
  auto call = QDBusMessage::createMethodCall(Service, Path, Service, on ? "ClaimProximity" : "ReleaseProximity");
  if (!on) { m_bus.send(call); return; }
  auto *watch = new QDBusPendingCallWatcher(m_bus.asyncCall(call, 3000), this);
  connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch] {
    watch->deleteLater();
    if (watch->isError()) { m_claimed = false; set(false, false); return; }
    read();
  });
}

void Proximity::read() {
  if (!m_claimed) return;
  auto call = QDBusMessage::createMethodCall(Service, Path, "org.freedesktop.DBus.Properties", "GetAll");
  call << QString(Service);
  auto *watch = new QDBusPendingCallWatcher(m_bus.asyncCall(call, 3000), this);
  connect(watch, &QDBusPendingCallWatcher::finished, this, [this, watch] {
    watch->deleteLater();
    QDBusPendingReply<QVariantMap> reply = *watch;
    if (reply.isError() || !m_claimed) return;
    const auto props = reply.value();
    set(props.value("HasProximity").toBool(), props.value("ProximityNear").toBool());
  });
}

void Proximity::set(bool has, bool near) {
  const bool before = this->near();
  m_has = has;
  m_near = near;
  if (before != this->near()) Q_EMIT changed();
}
