#include "location.h"
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QSettings>

namespace {
const QString Service = "org.freedesktop.GeoClue2";
}

Location::Location(QObject *parent) : QObject(parent) {
  if (QSettings().value("location/enabled", false).toBool()) setEnabled(true);
}
Location::~Location() { stop(); }

bool Location::available() const {
  auto *bus = QDBusConnection::systemBus().interface();
  return bus && (bus->isServiceRegistered(Service).value() || bus->activatableServiceNames().value().contains(Service));
}

void Location::setEnabled(bool on) {
  QSettings().setValue("location/enabled", on);
  if (!on) { stop(); m_enabled = false; Q_EMIT changed(); return; }
  if (m_enabled) return;
  m_error.clear();
  QDBusInterface manager(Service, "/org/freedesktop/GeoClue2/Manager", Service + ".Manager", QDBusConnection::systemBus());
  QDBusReply<QDBusObjectPath> client = manager.call("GetClient");
  if (!client.isValid()) { m_error = "locationUnavailable"; m_enabled = false; Q_EMIT changed(); return; }
  m_client = client.value().path();
  QDBusInterface props(Service, m_client, "org.freedesktop.DBus.Properties", QDBusConnection::systemBus());
  props.call("Set", Service + ".Client", "DesktopId", QVariant::fromValue(QDBusVariant(QString("org.fieldsignal.Shell"))));
  props.call("Set", Service + ".Client", "RequestedAccuracyLevel", QVariant::fromValue(QDBusVariant(uint(4))));   // city
  props.call("Set", Service + ".Client", "DistanceThreshold", QVariant::fromValue(QDBusVariant(uint(5000))));
  QDBusConnection::systemBus().connect(Service, m_client, Service + ".Client", "LocationUpdated", this,
                                       SLOT(updated(QDBusObjectPath, QDBusObjectPath)));
  QDBusInterface c(Service, m_client, Service + ".Client", QDBusConnection::systemBus());
  if (c.call("Start").type() == QDBusMessage::ErrorMessage) { m_error = "locationDenied"; stop(); m_enabled = false; Q_EMIT changed(); return; }
  m_enabled = true;
  Q_EMIT changed();
}

void Location::updated(const QDBusObjectPath &, const QDBusObjectPath &current) {
  QDBusInterface where(Service, current.path(), Service + ".Location", QDBusConnection::systemBus());
  const auto lat = where.property("Latitude"), lon = where.property("Longitude");
  if (lat.isValid() && lon.isValid()) Q_EMIT located(lat.toDouble(), lon.toDouble());
}

void Location::stop() {
  if (m_client.isEmpty()) return;
  QDBusConnection::systemBus().disconnect(Service, m_client, Service + ".Client", "LocationUpdated", this,
                                          SLOT(updated(QDBusObjectPath, QDBusObjectPath)));
  QDBusInterface(Service, m_client, Service + ".Client", QDBusConnection::systemBus()).call("Stop");
  m_client.clear();
}
