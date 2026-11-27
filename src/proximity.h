// The proximity sensor through iio-sensor-proxy (net.hadess.SensorProxy: ClaimProximity,
// HasProximity, ProximityNear), claimed only while it is wanted: during a call held to the ear.
// Asynchronous calls only (the shell never waits on the system bus).
// FIELD_SIGNAL_SENSOR_BUS=session: a fake iio-sensor-proxy on the session bus (tests).
#pragma once
#include <QDBusConnection>
#include <QDBusServiceWatcher>
#include <QObject>

class Proximity : public QObject {
  Q_OBJECT
public:
  explicit Proximity(QObject *parent = nullptr);
  ~Proximity() override;
  void setWanted(bool on);
  bool wanted() const { return m_wanted; }
  bool near() const { return m_claimed && m_has && m_near; }
Q_SIGNALS:
  void changed();
private Q_SLOTS:
  void read();
private:
  void claim(bool on);
  void set(bool has, bool near);
  QDBusConnection m_bus;
  QDBusServiceWatcher m_watcher;
  bool m_wanted = false, m_claimed = false, m_has = false, m_near = false;
};
