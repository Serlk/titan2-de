#pragma once
#include <QDateTime>
#include <QFileSystemWatcher>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>
#include <functional>
#include <optional>

class Notifications;

// Alarms, a countdown timer and their ringing — Titan's titan-clock in the shell, sharing its
// files: ~/.config/titan/alarms.toml (settings and [[alarm]] entries), the service state in
// $XDG_STATE_HOME/titan/alarms.json (what fired when, what is snoozed), and while one rings
// $XDG_RUNTIME_DIR/titan-alarm-ringing (JSON: id, label, time; titan-gestured snoozes it on the
// power and volume keys) and titan-alarm-next (the next one, seconds since the epoch).
//
// The phone does not suspend yet, so a timer in the shell is enough; waking from suspend will go
// through the RTC owner (t2-powerd) when there is one.
class Clock : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Clock")
  Q_PROPERTY(QVariantList alarms READ alarms NOTIFY changed)
  Q_PROPERTY(QVariantMap settings READ settings NOTIFY changed)
  Q_PROPERTY(QVariantMap ringing READ ringing NOTIFY changed)          // {} or {id, label, time, timer}
  Q_PROPERTY(qint64 next READ next NOTIFY changed)                      // ms since the epoch, 0: none
  Q_PROPERTY(QString nextId READ nextId NOTIFY changed)
  Q_PROPERTY(qint64 timerEnds READ timerEnds NOTIFY changed)            // ms since the epoch, 0: off
  Q_PROPERTY(int timerLeft READ timerLeft NOTIFY changed)               // s, while paused
public:
  struct Alarm {
    QString id;
    int hour = 7, minute = 0;
    QList<int> days;              // 0 Monday … 6 Sunday; empty: once
    QString label;
    bool enabled = true, vibrate = true;
    QString hhmm() const { return QString("%1:%2").arg(hour, 2, 10, QChar('0')).arg(minute, 2, 10, QChar('0')); }
    QString signature() const;
  };
  struct Config {
    QVariantMap settings;
    QList<Alarm> alarms;
  };
  struct State {
    QHash<QString, double> fired, snoozed;   // seconds since the epoch
    QHash<QString, QString> sig;
    QVariantMap ringing;
    bool sync(const Config &, double now);
    std::optional<std::pair<QString, double>> due(const Config &, double now, double lateS) const;
    std::optional<std::pair<double, QString>> upcoming(const Config &, double now) const;
  };
  static Config parse(const QByteArray &toml);
  static QByteArray dump(const Config &);
  static std::optional<double> nextTime(const Alarm &, double after);
  static std::optional<double> prevTime(const Alarm &, double before);
  static std::optional<std::pair<int, int>> parseTime(const QString &);

  explicit Clock(Notifications *notifications, QObject *parent = nullptr);
  ~Clock() override;
  void start(bool device);                 // device: sound, vibration, the screen
  QVariantList alarms() const;
  QVariantMap settings() const { return m_config.settings; }
  QVariantMap ringing() const { return m_state.ringing; }
  qint64 next() const { return m_next; }
  QString nextId() const { return m_nextId; }
  qint64 timerEnds() const { return m_timerEnds; }
  int timerLeft() const { return m_timerLeft; }

  Q_INVOKABLE QString addAlarm(const QString &time, const QVariantList &days, const QString &label);
  Q_INVOKABLE bool updateAlarm(const QString &id, const QVariantMap &fields);   // time, days, label, enabled, vibrate
  Q_INVOKABLE void removeAlarm(const QString &id);
  Q_INVOKABLE void setSetting(const QString &key, const QVariant &value);
  Q_INVOKABLE bool snooze();
  Q_INVOKABLE bool dismiss();
  Q_INVOKABLE void test();                 // ring now (the check in settings)
  Q_INVOKABLE void startTimer(int seconds);
  Q_INVOKABLE void pauseTimer();
  Q_INVOKABLE void resumeTimer();
  Q_INVOKABLE void cancelTimer();

  // what the shell does while one rings; tests replace them
  std::function<void(bool on)> keepScreen;            // wake it and keep it on
  std::function<void(bool on, double volume)> sound;  // volume 0…1, called as it rises
  std::function<void(bool on)> vibrate;
  std::function<double()> now = [] { return QDateTime::currentMSecsSinceEpoch() / 1000.0; };
  std::function<QString(const QString &)> text = [](const QString &key) { return key; };   // the shell's strings
  void check();                            // what is due now; the timer calls it (tests too)
Q_SIGNALS:
  void changed();
  void rang(const QString &label);         // a new ring: the shell shows the alarm screen
private:
  void load();
  void save();
  void saveState();
  void schedule();
  void ring(const QString &id, const QString &label, double at, bool timer);
  void stopRinging();
  void writeMarks();
  QString m_configPath, m_statePath;
  Notifications *m_notifications;
  Config m_config;
  State m_state;
  QFileSystemWatcher m_watcher;
  QTimer m_tick, m_ramp, m_giveUp;
  qint64 m_next = 0, m_timerEnds = 0;
  int m_timerLeft = 0;
  QString m_nextId;
  double m_ringStarted = 0;
  bool m_device = false;
  QByteArray m_written;                    // what we wrote last: our own change is not a reload
};
