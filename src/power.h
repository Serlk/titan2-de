#pragma once
#include "autolight.h"
#include <QFileSystemWatcher>
#include <QObject>
#include <QElapsedTimer>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>
#include <functional>
#include <memory>

// Phone power behaviour shared with the Titan components' settings files:
// - idle (ext-idle-notify-v1, respects idle inhibitors): dim 10 s before the
//   screen goes off (power.toml screen_off_s), then lock (lock.toml lock_after_s);
// - the power key: short press locks and switches the screen off, long press
//   opens the power menu; restart/power off wait 3 s and can be cancelled.
class Power : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Power")
  Q_PROPERTY(int screenOff READ screenOff NOTIFY changed)
  Q_PROPERTY(int lockAfter READ lockAfter NOTIFY changed)
  // which keys of a physical keyboard wake a dark screen (power.toml wake_keys, read by
  // titan-gestured, which holds the keyboard): alt | any | power (the power button only)
  Q_PROPERTY(QString wakeKeys READ wakeKeys NOTIFY changed)
  Q_PROPERTY(QString protection READ protection NOTIFY changed)
  // the old scrypt PIN is still there: the PIN must be set again, through PAM (LOCK-AUTH-spec §2)
  Q_PROPERTY(bool legacyPin READ legacyPin NOTIFY changed)
  // the panel is on (not switched off by the idle timeout or the power key)
  Q_PROPERTY(bool screenOn READ screenOn NOTIFY screenChanged)
  // a PAM check or change is running; its last word (PAM's text or a string key of the shell)
  Q_PROPERTY(bool protectionBusy READ protectionBusy NOTIFY changed)
  Q_PROPERTY(QString protectionMessage READ protectionMessage NOTIFY changed)
  // what the system said about the sensor's PIN while the PIN changed (pam_t2fp), translated
  Q_PROPERTY(QString protectionDetail READ protectionDetail NOTIFY changed)
  // what the system offers: the PAM services of the lock and of the password change
  Q_PROPERTY(bool canCheck READ canCheck CONSTANT)
  Q_PROPERTY(bool canChangePin READ canChangePin CONSTANT)
  Q_PROPERTY(QString pending READ pending NOTIFY changed)
  Q_PROPERTY(int remaining READ remaining NOTIFY changed)
  Q_PROPERTY(bool device READ device CONSTANT)
  Q_PROPERTY(bool autoBrightness READ autoBrightness NOTIFY changed)          // display.toml, shared with Titan
  // what the lock screen shows (lock.toml, Titan's keys): privacy — notifications without
  // their text (the app and a count); showMedia — the media card
  Q_PROPERTY(bool lockPrivacy READ lockPrivacy NOTIFY changed)
  Q_PROPERTY(bool lockShowMedia READ lockShowMedia NOTIFY changed)
  // the lock screen's look on the desktops' own settings (GNOME's, which Phosh shares), so another
  // desktop keeps them: {available, clock24, showDate, showWeekday, notifications, picture}
  Q_PROPERTY(QVariantMap lockLook READ lockLook NOTIFY changed)
  Q_PROPERTY(bool autoBrightnessAvailable READ autoBrightnessAvailable CONSTANT)
public:
  struct Step { QString kind; int seconds; };   // dim | off | lock
  static QList<Step> schedule(int screenOff, int lockAfter);
  static constexpr int DimBefore = 10, Countdown = 3;

  explicit Power(QObject *parent = nullptr);
  ~Power() override;
  // device: the phone session; only then the screen, brightness and power are touched
  void start(const QString &absoluteDisplay, bool device);
  bool device() const { return m_device; }
  int screenOff() const { return m_screenOff; }
  int lockAfter() const { return m_lockAfter; }
  QString wakeKeys() const { return m_wakeKeys; }
  QString protection() const { return m_protection; }
  bool legacyPin() const { return m_legacyPin; }
  bool screenOn() const { return !m_blanked; }
  bool protectionBusy() const { return m_protectionBusy; }
  QString protectionMessage() const { return m_protectionMessage; }
  QString protectionDetail() const { return m_protectionDetail; }
  void setRussian(bool on) { m_russian = on; }
  bool canCheck() const;
  bool canChangePin() const;
  QString pending() const { return m_pending; }
  int remaining() const { return m_remaining; }
  bool autoBrightness() const { return m_autoBrightness; }
  bool lockPrivacy() const { return m_lockPrivacy; }
  bool lockShowMedia() const { return m_lockShowMedia; }
  Q_INVOKABLE void setLockOption(const QString &key, bool on);   // privacy | show_media
  QVariantMap lockLook() const;
  // clock24 | showDate | showWeekday | notifications (bool), picture (a file path, "" = the look's)
  Q_INVOKABLE void setLockLook(const QString &key, const QVariant &value);
  void watchLockLook();
  void unwatchLockLook();
  bool autoBrightnessAvailable() const { return m_autoLight.available(); }
  Q_INVOKABLE void setAutoBrightness(bool on);
  // the person set the brightness (the settings or the shade slider): automatic brightness learns
  void chooseBrightness(int percent) { if (m_autoBrightness) m_autoLight.userSet(percent); }
  // the light sensor is also wanted by the adaptive "Sunlight" look (lightLevel follows)
  void setLightWanted(bool on) { m_autoLight.setWanted(on); }
  void setProximityDark(bool dark) { m_autoLight.setDark(dark); }
  static bool locked();
  static QString lockProgram();

  Q_INVOKABLE void setScreenOff(int seconds);   // 0: never
  Q_INVOKABLE void setLockAfter(int seconds);   // -1: never, 0: with the screen
  Q_INVOKABLE void setWakeKeys(const QString &keys);   // alt | any | power
  // The PIN is the account password made of digits; nothing secret is kept here or in lock.toml.
  // changePin: pam_chauthtok (service passwd) from the current password / PIN to the new PIN,
  // then the lock asks for the PIN. usePassword: the lock asks for the account password (letters)
  // once the current one is confirmed. removeProtection: no lock prompt, after the current PIN —
  // the account password itself stays. Each ends with protectionDone(ok).
  Q_INVOKABLE void changePin(const QString &current, const QString &pin);
  Q_INVOKABLE void usePassword(const QString &current);
  // the PIN is already the account password: the lock asks for it again, once it is confirmed
  Q_INVOKABLE void enablePin(const QString &current);
  Q_INVOKABLE void removeProtection(const QString &current);
  Q_INVOKABLE void clearProtectionMessage() { m_protectionMessage.clear(); m_protectionDetail.clear(); Q_EMIT changed(); }
  Q_INVOKABLE void openMenu();
  Q_INVOKABLE void choose(const QString &action);   // lock | screen | reboot | poweroff
  Q_INVOKABLE void cancel();
  void key(bool held);
  void wake();          // switch the screen on, whatever we believed about it
  void hold(bool on);   // an alarm rings: on, and no dimming, blanking or idle lock until released
  // Runs reboot/poweroff; tests replace it so a countdown can never reach the host
  std::function<bool(const QString &action)> execute;
Q_SIGNALS:
  void changed();
  void menuRequested();
  void failed(const QString &messageKey);
  void protectionDone(bool ok);
  void screenChanged();
  void lightLevel(double lux);
private:
  struct Idle;
  void load();
  void arm();
  void idled(const QString &kind);
  void resumed(const QString &kind);
  void lock(bool thenBlank);
  void blank();
  void finish();
  void pauseLight();   // the sensor rests while the screen is off or dimmed
  void setBlanked(bool on);
  std::unique_ptr<Idle> d;
  QFileSystemWatcher m_watcher;
  QTimer m_countdown;
  int m_screenOff = 120, m_lockAfter = 0, m_remaining = 0;
  QString m_protection = "none", m_pending, m_wakeKeys = "alt";
  bool m_legacyPin = false, m_protectionBusy = false;
  QString m_protectionMessage, m_protectionDetail;
  bool m_russian = false;
  // the PAM helper (field-signal-lock --pam-helper …): lines on stdin, done(code) at the end
  void pam(const QStringList &args, const QList<QByteArray> &input, std::function<void(int code)> done);
  void setMethod(const QString &method, std::function<void(bool)> done);
  bool m_device = false, m_dimmed = false;
  bool m_session = false;   // start() ran in the shell's own session: lock/blank are allowed
  // niri switches the screen back on at any input, the power key included, and does not
  // report it: we remember switching it off and see input through a 1 s idle notification
  bool m_blanked = false;
  QElapsedTimer m_woke;
  AutoLight m_autoLight;
  bool m_hold = false;
  bool m_autoBrightness = false;
  bool m_lockPrivacy = true, m_lockShowMedia = true;
  void *m_lookWatch[3] = {};   // GSettings watched for lockLook (interface, notifications, screensaver)
};
