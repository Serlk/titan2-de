// The keyboard backlight's settings (KEYBOARD-BACKLIGHT-spec §3.2): ~/.config/titan/kbdlight.toml,
// shared with titan-gestured, which owns the light itself (it sees every key and the touchpad) and
// applies the file at once. The shell edits the file (Settings → Keyboard, the shade's tile) and tells
// titan-gestured over titan-shell.sock; the screen state and, in the automatic mode, the light
// sensor's lux go the same way (one ClaimLight per session, the screen's own).
#pragma once
#include <QFileSystemWatcher>
#include <QObject>
#include <QVariantList>

class KeyLight : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::KeyLight")
  Q_PROPERTY(bool available READ available CONSTANT)
  Q_PROPERTY(int level READ level NOTIFY changed)              // 8…100 %
  Q_PROPERTY(bool autoLevel READ autoLevel NOTIFY changed)     // by the light sensor: lux / 10
  Q_PROPERTY(int timeout READ timeout NOTIFY changed)          // s; 0 never, -1 while the screen is on
  Q_PROPERTY(bool swipe READ swipe NOTIFY changed)             // a long swipe on the touchpad lights it
  Q_PROPERTY(bool on READ on NOTIFY changed)
  Q_PROPERTY(QVariantList timeouts READ timeouts CONSTANT)
public:
  static constexpr int MinOn = 8, DefaultLevel = 50, DefaultTimeout = 5;
  // ledRoot: /sys/class/leds (FIELD_SIGNAL_LEDS for tests)
  explicit KeyLight(QObject *parent = nullptr, const QString &ledRoot = QString());
  static QString configPath();
  bool available() const { return m_available; }
  int level() const { return m_level; }
  bool autoLevel() const { return m_auto; }
  int timeout() const { return m_timeout; }
  bool swipe() const { return m_swipe; }
  bool on() const { return m_timeout != 0; }
  QVariantList timeouts() const { return {0, 3, 5, 10, 15, 30, -1}; }
  Q_INVOKABLE void setLevel(int percent);
  Q_INVOKABLE void setAutoLevel(bool on);
  Q_INVOKABLE void setTimeout(int seconds);
  Q_INVOKABLE void setSwipe(bool on);
  // the shade's tile and the side key: "never" ↔ the last timeout that was not "never"
  Q_INVOKABLE void toggle();
Q_SIGNALS:
  void changed();
  void edited();    // the shell wrote the file: titan-gestured should apply it now
private:
  void load();
  void write(const QString &key, const QString &value);
  bool m_available = false;
  int m_level = DefaultLevel, m_timeout = DefaultTimeout, m_lastTimeout = DefaultTimeout;
  bool m_auto = false, m_swipe = true;
  QFileSystemWatcher m_watcher;
};
