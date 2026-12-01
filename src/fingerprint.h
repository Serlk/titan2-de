#pragma once
#include <QDBusMessage>
#include <QObject>
#include <QStringList>
#include <QVariantMap>
#include <functional>

// Fingerprints in the settings, as GNOME Settings and KDE do it: the standard fprintd D-Bus API
// (net.reactivated.Fprint: Claim, ListEnrolledFingers, EnrollStart / EnrollStop / EnrollStatus,
// DeleteEnrolledFinger, Release) on the system bus. Titan 2's service (t2-fprintd) also wants the
// enrollment opened with the PIN first (io.github.Serlk.Titan2.Fprint.EnrollUnlock, then
// EnrollLock) — LOCK-AUTH-spec §5. Every call is asynchronous: the UI never waits on the sensor.
class Fingerprint : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Fingerprint")
  Q_PROPERTY(bool available READ available NOTIFY changed)        // a device on the bus
  Q_PROPERTY(QString deviceName READ deviceName NOTIFY changed)
  Q_PROPERTY(QStringList enrolled READ enrolled NOTIFY changed)   // fprintd finger names
  Q_PROPERTY(int stages READ stages NOTIFY changed)               // num-enroll-stages
  Q_PROPERTY(int stage READ stage NOTIFY changed)                 // passed in this enrollment
  // idle | unlocking | enrolling | done | failed | deleting
  Q_PROPERTY(QString state READ state NOTIFY changed)
  Q_PROPERTY(QString status READ status NOTIFY changed)           // the last EnrollStatus result
  Q_PROPERTY(QString error READ error NOTIFY changed)             // a string key or the service's text
  Q_PROPERTY(QString finger READ finger NOTIFY changed)           // being enrolled
  Q_PROPERTY(bool needsUnlock READ needsUnlock NOTIFY changed)    // the Titan 2 extension is there
  Q_PROPERTY(QStringList fingers READ fingers CONSTANT)           // all ten, Android's order
  Q_PROPERTY(QVariantMap fingerNames READ fingerNames NOTIFY changed)   // finger → its name, in the language
public:
  explicit Fingerprint(QObject *parent = nullptr, const QString &user = {});
  bool available() const { return !m_device.isEmpty(); }
  QString deviceName() const { return m_name; }
  QStringList enrolled() const { return m_enrolled; }
  int stages() const { return m_stages; }
  int stage() const { return m_stage; }
  QString state() const { return m_state; }
  QString status() const { return m_status; }
  QString error() const { return m_error; }
  QString finger() const { return m_finger; }
  bool needsUnlock() const { return m_extension; }
  QStringList fingers() const;
  Q_INVOKABLE QString fingerName(const QString &finger) const;
  QVariantMap fingerNames() const {
    QVariantMap names;
    for (const auto &f : fingers()) names[f] = fingerName(f);
    return names;
  }
  void setLanguage(const QString &language) { m_russian = language == "ru"; Q_EMIT changed(); }
  Q_INVOKABLE void refresh();
  // the PIN opens the enrollment (Titan 2), then the finger is enrolled stage by stage
  Q_INVOKABLE void enroll(const QString &finger, const QString &pin);
  Q_INVOKABLE void cancel();
  Q_INVOKABLE void remove(const QString &finger);
  Q_INVOKABLE void reset();   // back to idle after done / failed
  // EnrollStatus results: what the person sees, and whether the enrollment is over
  static QString statusKey(const QString &result);
  static bool finalStatus(const QString &result);
  static QString errorKey(const QString &dbusError, const QString &message = {});
Q_SIGNALS:
  void changed();
private Q_SLOTS:
  void enrollStatus(const QString &result, bool done);
private:
  void call(const QString &interface, const QString &method, const QVariantList &args,
            std::function<void(const QDBusMessage &)> ok, std::function<void(const QString &)> failed = {});
  void fail(const QString &error);
  void removeFailed(const QString &error);
  void finish(const QString &state);
  void setState(const QString &state);
  QString m_user, m_device, m_name, m_state = "idle", m_status, m_error, m_finger;
  QStringList m_enrolled;
  int m_stages = 0, m_stage = 0;
  int m_attempt = 0;        // the current enrollment (late answers of a cancelled one are let go)
  bool m_extension = false, m_claimed = false, m_unlocked = false, m_russian = false;
};
