#pragma once
#include "dbus.h"
#include "rows.h"
#include <QDBusServiceWatcher>
#include <QLibrary>
#include <QPointer>
#include <QTimer>
namespace phone {
// (uu) of Modem.SetCurrentModes: allowed and preferred MMModemMode bits
struct ModemModes {
  uint allowed = 0, preferred = 0;
};
inline QDBusArgument &operator<<(QDBusArgument &a, const ModemModes &m) {
  a.beginStructure();
  a << m.allowed << m.preferred;
  a.endStructure();
  return a;
}
inline const QDBusArgument &operator>>(const QDBusArgument &a, ModemModes &m) {
  a.beginStructure();
  a >> m.allowed >> m.preferred;
  a.endStructure();
  return a;
}
} // namespace phone
Q_DECLARE_METATYPE(phone::ModemModes)
namespace phone {
// ModemManager's enums by nick, from the installed libmm-glib (fallback: the 1.x API values).
// Groups: call, reason, sms, modem, direction, pdu, power, lock, registration.
class MmEnums {
public:
  MmEnums();
  int call(const QString &name) const { return get("call", name); }
  int sms(const QString &name) const { return get("sms", name); }
  int state(const QString &name) const { return get("modem", name); }
  int direction(const QString &name) const { return get("direction", name); }
  int pdu(const QString &name) const { return get("pdu", name); }
  int get(const QString &group, const QString &nick) const;   // −999: unknown nick
  QVariant value(const QString &group, const QString &nick) const;
  QString nick(const QString &group, int value, const QString &fallback = "unknown") const;
  bool valid() const { return m_valid; }

private:
  QHash<QString, int> load(const char *symbol);
  QLibrary m_library;
  QHash<QString, QHash<QString, int>> m_groups;
  bool m_valid = false;
};

class Modems;

// One SIM = one ModemManager modem (mtk-ccci shows each SIM as its own modem since 16.11.2026).
// A line is bound to the modem by Modem.Device — "mtk-ccci" is SIM 1, "mtk-ccci-sim2" SIM 2 —
// never by its path, its order or its operator; it outlives the modem object: ModemManager
// restarts, reprobes and the second modem appearing later rebind it to the new objects.
// The cards for SIM 1 and SIM 2 always exist ("no data" without a modem); another device gets
// a card of its own while it is present (slot 0, named by its model).
class Line : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Line")
  Q_PROPERTY(int slot READ slot CONSTANT)
  Q_PROPERTY(QString device READ device NOTIFY changed)
  Q_PROPERTY(bool present READ present NOTIFY changed)           // a modem object is bound
  Q_PROPERTY(bool standby READ standby NOTIFY changed)           // single-modem mode: the other slot
  Q_PROPERTY(QString status READ status NOTIFY changed)          // Modem.State nick
  Q_PROPERTY(QString indicator READ indicator NOTIFY changed)    // see indicator()
  Q_PROPERTY(bool registered READ registered NOTIFY changed)
  Q_PROPERTY(bool roaming READ roaming NOTIFY changed)
  Q_PROPERTY(bool powered READ powered NOTIFY changed)
  Q_PROPERTY(int signal READ signal NOTIFY changed)              // 0–100, −1 unknown
  Q_PROPERTY(bool signalRecent READ signalRecent NOTIFY changed)
  Q_PROPERTY(int bars READ bars NOTIFY changed)                  // 0–4, −1 unknown
  Q_PROPERTY(QString technology READ technology NOTIFY changed)  // 5G / 4G / 3G / 2G
  Q_PROPERTY(QString operatorName READ operatorName NOTIFY changed)
  Q_PROPERTY(QString operatorCode READ operatorCode NOTIFY changed)
  Q_PROPERTY(QString name READ name NOTIFY changed)              // the user's name for this SIM
  Q_PROPERTY(QString label READ label NOTIFY changed)            // name, else the operator
  Q_PROPERTY(QString title READ title NOTIFY changed)            // "SIM 2 · МегаФон"
  Q_PROPERTY(QString tag READ tag NOTIFY changed)                // "SIM 2" (or the model)
  Q_PROPERTY(QString color READ color NOTIFY changed)            // "" — the theme's accent
  Q_PROPERTY(QString iccid READ iccid NOTIFY changed)
  Q_PROPERTY(QString imsi READ imsi NOTIFY changed)
  Q_PROPERTY(QString unlock READ unlock NOTIFY changed)          // "" / sim-pin / sim-puk / …
  Q_PROPERTY(int unlockRetries READ unlockRetries NOTIFY changed)
  Q_PROPERTY(bool canCall READ canCall NOTIFY changed)
  Q_PROPERTY(bool canSms READ canSms NOTIFY changed)
  Q_PROPERTY(bool data READ data CONSTANT)                       // mobile data is SIM 1 only
  Q_PROPERTY(bool busy READ busy NOTIFY changed)                 // a call not terminated, or dialing
  Q_PROPERTY(bool smsBusy READ smsBusy NOTIFY changed)
  Q_PROPERTY(QVariantMap activeCall READ activeCall NOTIFY changed)
  Q_PROPERTY(QVariantList modes READ modes NOTIFY changed)       // [{key, allowed, preferred, label}]
  Q_PROPERTY(QString mode READ mode NOTIFY changed)              // current "allowed:preferred"
  Q_PROPERTY(QVariantMap signalDetails READ signalDetails NOTIFY changed)
  Q_PROPERTY(QString lastError READ lastError NOTIFY changed)
public:
  Line(Modems *owner, int slot, const QString &device);
  int slot() const { return m_slot; }
  QString device() const { return m_device; }
  QString path() const { return m_path; }
  bool present() const { return !m_path.isEmpty(); }
  bool standby() const { return m_standby; }
  QString status() const;
  // no-service · no-modem · standby · failed · no-sim · locked · off · searching · emergency ·
  // registered · roaming
  QString indicator() const;
  bool registered() const;
  bool roaming() const;
  bool powered() const;
  int signal() const;
  bool signalRecent() const;
  int bars() const;
  QString technology() const;
  QString operatorName() const;
  QString operatorCode() const;
  QString name() const { return m_name; }
  QString label() const;
  QString title() const;
  QString tag() const;
  QString color() const { return m_color; }
  QString iccid() const { return m_sim.value("SimIdentifier").toString(); }
  QString imsi() const { return m_sim.value("Imsi").toString(); }
  QString unlock() const;
  int unlockRetries() const;
  bool canCall() const;
  bool canSms() const;
  bool data() const { return m_slot == 1; }
  bool busy() const { return m_dialPending || !activeCall().isEmpty(); }
  bool smsBusy() const { return m_smsPending; }
  QVariantMap activeCall() const;
  QVariantList modes() const;
  QString mode() const;
  QVariantMap signalDetails() const;
  QString lastError() const { return m_error; }
  const QMap<QString, QVariantMap> &calls() const { return m_calls; }
  const QMap<QString, QVariantMap> &sms() const { return m_messages; }
  QVariant prop(const QString &iface, const QString &key, const QVariant &fallback = {}) const;
  int generation() const { return m_generation; }
  // the line's settings key: "sim1", "sim2", the device otherwise
  QString key() const;

  // A call on this SIM: Voice.CreateCall on this modem, then Call.Start; one action, one call
  Q_INVOKABLE bool dial(const QString &number);
  Q_INVOKABLE void accept(const QString &path);
  Q_INVOKABLE void hangup(const QString &path);
  Q_INVOKABLE void dtmf(const QString &path, const QString &tones);
  Q_INVOKABLE void deleteCall(const QString &path);
  void start(const QString &path);           // Call.Start of a call another program created
  bool dialPending() const { return m_dialPending; }
  // radio of this SIM only: SetPowerState(ON / LOW); the other one stays registered
  Q_INVOKABLE void setPowered(bool on);
  Q_INVOKABLE void sendPin(const QString &pin);
  Q_INVOKABLE void sendPuk(const QString &puk, const QString &pin);
  Q_INVOKABLE void ussd(const QString &command);
  // the network screen is open: Signal.Setup(10), then Setup(0) (battery)
  Q_INVOKABLE void watchSignal(bool on);
  Q_INVOKABLE void setMode(const QString &key);   // "allowed:preferred", kept for the next modem too
  Q_INVOKABLE void rename(const QString &name);
  Q_INVOKABLE void setColor(const QString &color);
  // single-modem fallback: make this slot the modem's primary one (the modem is recreated)
  Q_INVOKABLE void activate();
  void sendSms(const QString &number, const QString &text, std::function<void(bool, QString)> done,
               std::function<void(QString)> created = {});
  void deleteSms(const QString &path, std::function<void(bool)> done = {});
  void setError(const QString &error);

Q_SIGNALS:
  void changed();
  void ussdReply(bool ok, const QString &text);

private:
  friend class Modems;
  void bind(const QString &path, const Interfaces &interfaces, bool standby);
  void unbind(const QString &reason);
  void setStandby(bool on);
  void update(const QString &path, const QString &iface, QVariantMap props, bool announce);
  void drop(const QString &path);
  void loadSettings();
  void simLoaded();
  void applyMode();
  void run(const QString &path, const QString &iface, const QString &method, const QVariantList &args = {},
           Reply done = {});
  void touch();   // this line changed: the manager tells everyone once
  // A call under ModemManager's Device.Control. The Titan 2 policy keeps that action closed to
  // the session user; refused by polkit, the same goes through titan-modem-control (its method
  // and arguments after the slot), and later ones go there directly.
  void control(const QString &path, const QString &iface, const QString &method, const QVariantList &args,
               const QString &helperMethod, const QVariantList &helperArgs, Reply done = {});
  void power(bool on, Reply done = {});   // SetPowerState(ON | LOW) / SetSimPower
  Modems *m_owner;
  const int m_slot;
  QString m_device, m_path, m_error, m_name, m_color, m_simPath;
  Interfaces m_props;
  QMap<QString, QVariantMap> m_calls, m_messages;
  QVariantMap m_sim;
  QSet<QString> m_announced;
  int m_generation = 0, m_modeGeneration = -1, m_watchers = 0;
  bool m_standby = false, m_dialPending = false, m_smsPending = false;
  std::function<void(bool, QString)> m_smsDone;
};

// The ModemManager client: follows the service name, the ObjectManager and every modem; routes
// each object (modem, its SIM, calls and SMS) to its line. Lines: SIM 1, SIM 2, then others.
class Modems : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Modems")
  Q_PROPERTY(bool service READ service NOTIFY changed)             // ModemManager on the bus
  Q_PROPERTY(bool available READ available NOTIFY changed)         // at least one modem
  Q_PROPERTY(QVariantList lines READ lineObjects NOTIFY linesChanged)
  // the lines' slots: the settings program takes each line as its own remote object ("line:<slot>")
  Q_PROPERTY(QVariantList lineSlots READ lineSlots NOTIFY linesChanged)
  Q_PROPERTY(int registeredCount READ registeredCount NOTIFY changed)
  Q_PROPERTY(bool dual READ dual NOTIFY changed)                   // a modem per SIM
  Q_PROPERTY(bool busy READ busy NOTIFY changed)                   // a call on any SIM
  Q_PROPERTY(int busySlot READ busySlot NOTIFY changed)            // the SIM of that call, 0 none
  Q_PROPERTY(QVariantMap activeCall READ activeCall NOTIFY changed)  // the call on the screen
  Q_PROPERTY(QVariantMap secondCall READ secondCall NOTIFY changed)  // a second line ringing
  Q_PROPERTY(bool airplane READ airplane NOTIFY changed)
  Q_PROPERTY(QString lastError READ lastError NOTIFY errorChanged)
  // the line of the call on screen, for older bindings: operator, signal, technology
  Q_PROPERTY(QString operatorName READ operatorName NOTIFY changed)
  Q_PROPERTY(int signal READ signal NOTIFY changed)
  Q_PROPERTY(QString technology READ technology NOTIFY changed)
public:
  explicit Modems(bool enabled = true, QObject *parent = nullptr);
  const MmEnums &enums() const { return m_enum; }
  bool service() const { return !m_owner.isEmpty(); }
  bool available() const;
  bool dual() const;
  QList<Line *> lines() const { return m_lines; }
  QVariantList lineObjects() const;
  QVariantList lineSlots() const {
    QVariantList out;
    for (auto *l : m_lines) out << l->slot();
    return out;
  }
  Q_INVOKABLE QObject *line(int slot) const;
  Line *lineFor(int slot) const;
  Line *lineOfCall(const QString &path) const;
  int registeredCount() const;
  bool busy() const;
  int busySlot() const;
  QVariantMap activeCall() const;
  QVariantMap secondCall() const;
  bool airplane() const { return m_airplane; }
  QString operatorName() const;
  int signal() const;
  QString technology() const;
  QString lastError() const { return m_error; }
  void setError(const QString &error);
  QString identity(const QString &path) const;
  // a strict slot (no choice here; Telephony picks the SIM)
  Q_INVOKABLE bool dial(const QString &number, int slot);
  Q_INVOKABLE void accept(const QString &path);
  Q_INVOKABLE void hangup(const QString &path);
  Q_INVOKABLE void dtmf(const QString &path, const QString &tones);
  // DSDS, before the plugin's busy policy: end the call on the other SIM, wait for it to
  // terminate, then accept this one; "could not answer" when it fails
  Q_INVOKABLE void endAndAccept(const QString &path);
  // airplane mode: every modem LOW, each SIM's state before it restored afterwards
  Q_INVOKABLE void setAirplane(bool on);
  // MCC-MNC → operator: the plugin reports some only by code (SIM 2: "25002")
  static QString operatorFor(const QString &code);
  static QString settingsFile();

Q_SIGNALS:
  void changed();
  void linesChanged();
  void errorChanged();
  void smsReceived(phone::Line *line, const QVariantMap &sms);
  void declined(const QString &path);
  void simReplaced(int slot);   // another card in the slot: its name and color reset

private Q_SLOTS:
  void ownerChanged(const QString &name, const QString &oldOwner, const QString &newOwner);
  void added(const QDBusObjectPath &path, const phone::Interfaces &interfaces);
  void removed(const QDBusObjectPath &path, const QStringList &interfaces);
  void properties(const QString &iface, const QVariantMap &changed, const QStringList &invalidated,
                  const QDBusMessage &message);
  void callAdded(const QDBusObjectPath &path, const QDBusMessage &message);
  void callDeleted(const QDBusObjectPath &path, const QDBusMessage &message);
  void smsAdded(const QDBusObjectPath &path, bool received, const QDBusMessage &message);
  void smsDeleted(const QDBusObjectPath &path, const QDBusMessage &message);
  void callState(int oldState, int state, uint reason, const QDBusMessage &message);

private:
  friend class Line;
  void reset();
  void discover();
  void bindModem(const QString &path, const Interfaces &interfaces);
  void unbindModem(const QString &path);
  void children(Line *line);
  void load(Line *line, const QString &path, const QString &iface, bool announce = false,
            std::function<void(bool)> done = {}, bool force = false);
  void notify();
  void run(const QString &path, const QString &iface, const QString &method, const QVariantList &args = {},
           Reply done = {});
  bool defer(std::function<void()> event);
  void refreshStandby();
  void restoreAirplane();
  QDBusConnection m_bus;
  QDBusServiceWatcher m_watcher;
  MmEnums m_enum;
  QString m_owner, m_error, m_busId;
  QList<Line *> m_lines;                       // SIM 1, SIM 2, then other devices
  QHash<QString, QPointer<Line>> m_byPath;     // modem and child object paths → line
  struct Pending {
    QPointer<Line> line;
    int generation = 0;
    QVariantMap delta;
    bool announce = false;
    QList<std::function<void(bool)>> done;
  };
  QHash<QString, Pending> m_loading;
  QSet<QString> m_removed;
  QList<std::function<void()>> m_events;
  QHash<QString, bool> m_beforeAirplane;       // line key → powered before airplane mode
  QSet<QString> m_quieted;                     // modems already set LOW for airplane mode
  int m_generation = 0;
  bool m_snapshot = false, m_airplane = false;
  bool m_viaHelper = false;                    // polkit refused Device.Control: titan-modem-control
  void helper(const QString &method, const QVariantList &args, Reply done);
  QString m_accepting;                         // endAndAccept: the call to accept
  QTimer m_acceptTimer;
};
} // namespace phone
// Shell.modem.lines holds the lines as phone::Line* (QML sees the objects). Over Qt Remote Objects
// a list of objects cannot travel; these let it pass as the slots alone — the settings program
// takes each line as its own remote object (lineSlots, "line:<slot>"), never from this list.
QDataStream &operator<<(QDataStream &stream, phone::Line *const &line);
QDataStream &operator>>(QDataStream &stream, phone::Line *&line);

