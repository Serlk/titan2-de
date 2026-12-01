#pragma once
#include <QDBusConnection>
#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <functional>

class PwMonitor;
class QDBusServiceWatcher;

namespace phone {
// Where a call's voice goes (BT-CALLS-for-DE.md): the earpiece, the speaker, a wired headset,
// a Bluetooth hands-free device; the microphone and the call's own volume.
//
// The system's org.titan2.CallAudio1 (session bus) decides when it is there: its Routes, Route,
// RouteState, Codec, MicMuted, Volume; this class only asks (SetRoute, SetMicMuted, SetVolume)
// and follows its signals. Without it (§3.5) the built-in card's "Voice Call (…)" profiles are
// the routes, read from PipeWire; a hands-free device is listed but cannot take the call yet;
// the microphone and the volume are the built-in card's own nodes (never the default ones).
//
// The DE's rules (§4.2–4.3): at a call's start the voice goes to a hands-free device (the one of
// the last call first, else the latest), else a wired headset; one appearing mid-call takes it
// only from the earpiece and only if the person has not chosen; the speaker is never chosen
// for them. Routes are {id, kind: earpiece|speaker|wired|bluetooth, name, available, reason}.
class CallAudio : public QObject {
  Q_OBJECT
public:
  // live false: no D-Bus, no PipeWire (tests feed dumps and service states)
  explicit CallAudio(QObject *parent = nullptr, bool live = true);
  ~CallAudio() override;
  bool service() const { return m_service; }
  QVariantList routes() const { return m_routes; }
  QString route() const { return m_route; }
  QString state() const { return m_state; }       // idle | pending | switching | active | failed
  QString codec() const { return m_codec; }
  bool micMuted() const { return m_micMuted; }
  int volume() const { return m_volume; }          // 0–100, -1 unknown
  int volumeSteps() const { return m_steps; }
  QString switching() const { return m_switching; }   // the route asked for, until it answers
  // a short message: {kind: moved|offer|lost|failed|unsupported, id, name}; {} none
  QVariantMap notice() const { return m_notice; }
  // the proximity sensor is for the earpiece only, once the voice is there (§4.4)
  bool atEar() const { return m_inCall && m_route == "earpiece" && (!m_service || m_state == "active"); }
  bool inCall() const { return m_inCall; }

  void begin(bool emergency);           // a call appeared (ringing or about to dial)
  void end();                           // the last call is over
  void setRoute(const QString &id, bool byPerson = true);
  void setMicMuted(bool muted);
  void stepVolume(int direction);
  void refresh();                       // read the routes again (the route sheet opens)
  void dismissNotice();
  // the preferences (the DE's own: [phone] in its settings)
  static bool autoHandsfree();          // a device connecting mid-call takes the call (default on)

  // pure, for tests
  static QVariantList fallbackRoutes(const QByteArray &pwDump);   // §3.5
  static QString currentFallback(const QByteArray &pwDump);       // the built-in card's route now, "" outside a call
  struct Profile { int device = -1, index = -1; };
  static Profile fallbackProfile(const QByteArray &pwDump, const QString &id);
  struct Nodes { int sink = -1, source = -1; bool muted = false; int volume = -1; };
  static Nodes voiceNodes(const QByteArray &pwDump);              // the built-in card's, in a call
  static QString builtinSink(const QByteArray &pwDump);           // the phone's speaker (node.name) for the ringtone
  static QString defaultSink(const QByteArray &pwDump);
  static bool sinkPresent(const QByteArray &pwDump, const QString &name);
  // the route a call starts on: a hands-free device (lastHandsfree first, else the last listed),
  // else a wired headset, else "" (the earpiece stays)
  static QString startRoute(const QVariantList &routes, const QString &lastHandsfree);
  // the service's Routes a(sssbo) as rows
  static QVariantList serviceRoutes(const QVariant &routes);
  // tests: the service's state as if it had answered
  void serviceState(const QVariantMap &properties);
  void fallbackDump(const QByteArray &pwDump);
Q_SIGNALS:
  void changed();
private Q_SLOTS:
  void serviceProperties(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);
  void routeChanged(const QString &from, const QString &to, const QString &reason);
private:
  void serviceUp();
  void serviceDown();
  void apply(const QVariantMap &properties);
  void routesUpdated(const QVariantList &before);
  void fallbackSet(const QString &id);
  void say(const QString &kind, const QString &id);
  QVariantMap row(const QString &id) const;
  bool usable(const QString &id) const;
  void call(const QString &method, const QVariantList &args, std::function<void(bool, const QString &)> done = {});
  bool m_live, m_service = false, m_inCall = false, m_byPerson = false, m_emergency = false, m_micMuted = false;
  QVariantList m_routes;
  QString m_route, m_state = "idle", m_codec, m_switching, m_lostId;
  int m_volume = -1, m_steps = 20;
  QVariantMap m_notice;
  QDBusConnection m_bus;
  QDBusServiceWatcher *m_watcher = nullptr;
  PwMonitor *m_pw = nullptr;
  QByteArray m_dump;
  QTimer m_noticeTimer, m_lostTimer, m_switchTimer, m_emergencyTimer;
};
} // namespace phone
