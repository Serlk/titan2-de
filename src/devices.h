#pragma once
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QTimer>
#include <QVariantMap>
#include <QtDBus>
#include <functional>

using DBusInterfaces = QMap<QString, QVariantMap>;
using DBusObjects = QMap<QDBusObjectPath, DBusInterfaces>;
Q_DECLARE_METATYPE(DBusInterfaces)
Q_DECLARE_METATYPE(DBusObjects)

class PairingAgent : public QObject, protected QDBusContext {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.bluez.Agent1")
public:
  explicit PairingAgent(QObject *parent = nullptr);
  QString expectedDevice;
  QVariantMap prompt;
  void answer(bool accept, const QString &value = {});
  void reset();
Q_SIGNALS:
  void changed();
public Q_SLOTS:
  void Release();
  QString RequestPinCode(const QDBusObjectPath &device);
  uint RequestPasskey(const QDBusObjectPath &device);
  void DisplayPinCode(const QDBusObjectPath &device, const QString &pin);
  void DisplayPasskey(const QDBusObjectPath &device, uint passkey, ushort entered);
  void RequestConfirmation(const QDBusObjectPath &device, uint passkey);
  void RequestAuthorization(const QDBusObjectPath &device);
  void AuthorizeService(const QDBusObjectPath &device, const QString &uuid);
  void Cancel();
private:
  void request(const QDBusObjectPath &, const QString &, const QString & = {}, bool reply = true);
  QDBusMessage m_pending;
  bool m_waiting = false;
  QTimer m_timeout;
};

class Devices : public QObject {
  Q_OBJECT
  Q_PROPERTY(QVariantMap data READ data NOTIFY changed)
  Q_PROPERTY(QVariantMap displayTrial READ displayTrial NOTIFY changed)
  Q_PROPERTY(bool busy READ busy NOTIFY changed)
  Q_PROPERTY(QString message READ message NOTIFY changed)
  Q_PROPERTY(QVariantMap pairing READ pairing NOTIFY changed)
public:
  // A private tool directory is injectable only from C++ for isolated tests.
  explicit Devices(QObject *parent = nullptr, const QString &toolDirectory = {});
  ~Devices() override;
  QVariantMap displayTrial() const { return m_displayTrial; }
  Q_INVOKABLE void confirmDisplay(bool keep);
  QVariantMap data() const { return m_data; }
  bool busy() const { return m_busy; }
  QString message() const { return m_message; }
  QVariantMap pairing() const { return m_agent.prompt; }
  void setCompositor(const QString &socket) { m_compositor = socket; }
  // the ICCID of SIM 1: mobile data is its NetworkManager profile (gsm.sim-id), SIM 1 only
  void setDataSim(const QString &iccid);
  // the GSM profile the mobile data switch controls: by its sim-id, else the active one, else
  // one that connects by itself, else the first; {} without one
  static QVariantMap dataProfile(const QVariantList &profiles, const QMap<QString, QString> &simIds,
                                 const QString &dataSim);
  Q_INVOKABLE void refresh(const QString &section);
  Q_INVOKABLE void perform(const QString &action, const QVariantMap &args = {});
  // the volume keys: the default output by ±delta %, at most 100 %; volumeShown follows
  Q_INVOKABLE void stepVolume(int delta);
  Q_INVOKABLE void clearMessage();
  Q_INVOKABLE void answerPairing(bool accept, const QString &value = {});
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
  void actionFinished(bool success);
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
  void finish(bool ok, const QString &section, const QString &message = {});
  void execute(const QString &section, const QString &program, const QStringList &args, QByteArray input = {});
  void executeBus(const QString &section, const QString &service, const QString &path,
                  const QString &interface, const QString &method, const QVariantList &args);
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
  void upConnection(const QString &uuid, const QString &secret, const QString &secretKey = {});
  bool known(const QString &section, const QString &list, const QString &key, const QString &value) const;
  QString tool(const QString &name) const;
  // a monitor process: its output refreshes the section (debounced); lines matching ignore do not
  void listen(const QString &section, const QString &program, const QStringList &args,
              const QString &ignore = {});
  QVariantMap m_data, m_displayTrial;
  QTimer m_displayTimer;
  QString m_toolDirectory, m_compositor, m_message;
  bool m_busy = false;
  QSet<QString> m_loading, m_pendingRefresh;
  QSet<QProcess *> m_jobs;
  QMap<QString, QProcess *> m_monitors;
  QMap<QString, QString> m_simIds;
  QMap<QString, QString> m_gsmSims;   // GSM profile uuid → its gsm.sim-id ("" none)
  QString m_dataSim;
  PairingAgent m_agent;
  bool m_agentRegistered = false;
  QTimer m_discoveryTimer;
  QString m_discoveryAdapter;
};
