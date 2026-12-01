#pragma once
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QTimer>
#include <QVariantMap>
#include <QtDBus>
#include <functional>
#include <memory>
#include "bluetooth.h"

using DBusInterfaces = QMap<QString, QVariantMap>;
using DBusObjects = QMap<QDBusObjectPath, DBusInterfaces>;
Q_DECLARE_METATYPE(DBusInterfaces)
Q_DECLARE_METATYPE(DBusObjects)

class Devices : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Devices")
  Q_PROPERTY(QVariantMap data READ data NOTIFY changed)
  Q_PROPERTY(QVariantMap displayTrial READ displayTrial NOTIFY changed)
  // something runs (the footer's "working…"); what: pending, target → action. An action runs per
  // target (a device, a profile, an adapter; else the action itself): a long Wi-Fi or Bluetooth
  // connection holds only its own buttons, and a second press on it is told, not dropped
  Q_PROPERTY(bool busy READ busy NOTIFY changed)
  Q_PROPERTY(QVariantMap pending READ pending NOTIFY changed)
  // the last action that failed: {action, id, message} (a saved network whose password no longer
  // works offers to enter it); {} after a success on that target
  Q_PROPERTY(QVariantMap failure READ failure NOTIFY changed)
  Q_PROPERTY(QString message READ message NOTIFY changed)
  Q_PROPERTY(QVariantMap pairing READ pairing NOTIFY changed)
public:
  // A private tool directory is injectable only from C++ for isolated tests.
  explicit Devices(QObject *parent = nullptr, const QString &toolDirectory = {});
  ~Devices() override;
  QVariantMap displayTrial() const { return m_displayTrial; }
  Q_INVOKABLE void confirmDisplay(bool keep);
  QVariantMap data() const { return m_data; }
  bool busy() const { return !m_pending.isEmpty(); }
  QVariantMap pending() const { return m_pending; }
  QVariantMap failure() const { return m_failure; }
  // the target an action runs on (QML asks the same way: id, else device, else the action)
  static QString actionKey(const QString &action, const QVariantMap &args);
  // what a failure means, for the person: a known reason of NetworkManager, BlueZ, polkit …
  static QString errorKey(const QString &error);
  QString message() const { return m_message; }
  QVariantMap pairing() const { return m_bluetooth ? m_bluetooth->prompt() : QVariantMap(); }
  void setCompositor(const QString &socket) { m_compositor = socket; }
  // the ICCID of SIM 1: mobile data is its NetworkManager profile (gsm.sim-id), SIM 1 only
  void setDataSim(const QString &iccid);
  // the GSM profile the mobile data switch controls: by its sim-id, else the active one, else
  // one that connects by itself, else the first; {} without one
  static QVariantMap dataProfile(const QVariantList &profiles, const QMap<QString, QString> &simIds,
                                 const QString &dataSim);
  Q_INVOKABLE void refresh(const QString &section);
  // then performed(key, result): "started", "invalid", "busy" (that target at work) or "done"
  // (finished at once) — a form closes on it, also in the settings program, where the call
  // arrives later than the press
  Q_INVOKABLE void perform(const QString &action, const QVariantMap &args = {});
  // the volume keys: the default output by ±delta %, at most 100 %; volumeShown follows
  Q_INVOKABLE void stepVolume(int delta);
  Q_INVOKABLE void clearMessage();
  Q_INVOKABLE void answerPairing(bool accept, const QString &value = {});
  // the phone's own session: the shell is BlueZ's default agent (no other pairing tray needed),
  // and a Bluetooth output that appears becomes the default; never on a desktop, whose own stay
  void becomeDefaultAgent();
  // a paired device asking to connect (see Bluetooth::service): allow once, or always (Trusted)
  Q_INVOKABLE void answerService(bool allow, bool always = false);
  QVariantMap serviceRequest() const;   // {device, name, uuid, kind}; {} none
  // programs bound to an output (Settings → Sound): their streams stay there whatever the
  // default output does; "" follows the default again. Rules: application name → sink name.
  Q_INVOKABLE void setAudioRoute(const QString &app, const QString &sink);
  QVariantMap audioRoutes() const { return m_routes; }
  // the moves that make the streams follow the rules: (stream index, sink name)
  static QList<QPair<int, QString>> routeMoves(const QVariantList &streams, const QVariantList &sinks, const QVariantMap &routes);
  Q_INVOKABLE void inspectProfile(const QString &uuid);
  static QList<QStringList> parseRows(const QByteArray &text);
  static QVariantList parseAudio(const QByteArray &text, const QString &defaultName);
  // the mounts a user has use for: the system's root (the phone's memory), and separate devices
  // under /home, /media, /run/media, /mnt (a card, a flash drive) — not tmpfs, /boot, a second
  // btrfs subvolume of the same device or a vendor partition. Rows: {path, device, type, …}
  static QVariantList userVolumes(const QVariantList &mounts);
  static QVariantMap decodeMobile(const DBusObjects &tree);
  static bool validSecret(const QString &value);
private Q_SLOTS:
  void busEvent(const QDBusMessage &message);
Q_SIGNALS:
  void changed();
  void serviceRequested();
  void actionFinished(bool success);
  void performed(const QString &key, const QString &result);
  void profileLoaded(const QVariantMap &profile);
  void volumeShown(int percent, bool muted);
  void brightnessChosen(int percent);   // a person's choice through the "brightness" action
private:
  struct Result { bool ok = false; QByteArray output; QString error; };
  using Done = std::function<void(Result)>;
  using BusDone = std::function<void(const QDBusMessage &)>;
  void run(const QString &, const QStringList &, Done, QByteArray input = {}, int timeout = 8000);
  QString lockScreen() const;
  void bus(const QString &, const QString &, const QString &, const QString &, const QVariantList &, BusDone, int timeout = 10000);
  void batch(const QString &section, const QString &program, const QList<QStringList> &commands,
             std::function<QVariantMap(const QList<Result> &)> parse);
  void publish(const QString &, QVariantMap);
  void finish(bool ok, const QString &section, const QString &message, const QString &key);
  void execute(const QString &section, const QString &program, const QStringList &args, QByteArray input, const QString &key);
  void executeBus(const QString &section, const QString &service, const QString &path,
                  const QString &interface, const QString &method, const QVariantList &args, const QString &key);
  void performNow(const QString &action, const QVariantMap &args);
  void refreshNetwork();
  void refreshMobile();
  void refreshBluetooth();
  void refreshAudio();
  void refreshPower();
  void refreshDisplay();
  void refreshLocale();
  void refreshStorage();
  void refreshSession();
  void refreshDefaults();
  // fresh: a profile made just now for this connection — not kept when it fails (a wrong password)
  void upConnection(const QString &uuid, const QString &secret, const QString &secretKey, const QString &key, bool fresh = false);
  bool known(const QString &section, const QString &list, const QString &key, const QString &value) const;
  QString tool(const QString &name) const;
  // a monitor process: its output refreshes the section (debounced); lines matching ignore do not
  void listen(const QString &section, const QString &program, const QStringList &args,
              const QString &ignore = {});
  QVariantMap m_data, m_displayTrial;
  QTimer m_displayTimer;
  QString m_toolDirectory, m_compositor, m_message;
  QVariantMap m_pending, m_failure;
  QSet<QString> m_loading, m_pendingRefresh;
  QSet<QProcess *> m_jobs;
  QMap<QString, QProcess *> m_monitors;
  QMap<QString, QString> m_simIds;
  QMap<QString, QString> m_gsmSims;
  QMap<QString, QString> m_wifiSsids;   // Wi-Fi profile uuid → its SSID
  QStringList m_wifiOrder;              // the found networks' order on screen (stableOrder)
  QVariantList savedNetworks(const QVariantList &networks, const QVariantList &profiles) const;   // GSM profile uuid → its gsm.sim-id ("" none)
  QString m_dataSim;
  // BluezQt's adapters, devices and the pairing agent; none in tests with a tool directory
  std::unique_ptr<Bluetooth> m_bluetooth;
  bool m_defaultAgent = false;
  QStringList m_sinkNames;             // the outputs last seen: a new Bluetooth one becomes the default
  bool m_sinksSeen = false;
  QVariantMap m_routes;
  QSet<QString> m_routeTried;          // "index>sink" moves already asked for (a stream that may not move)
};
