#pragma once
#include <QDBusConnection>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QVariantMap>
#include <functional>

// Network settings beyond the lists (Devices keeps those): what nm-applet, GNOME's and Plasma's
// network settings offer, over NetworkManager (nmcli; D-Bus where nmcli has no way).
//
//  - a connection profile in full: open(uuid) gives its settings (nmcli's keys: "ipv4.method",
//    "connection.metered" …) and, connected, what it has now (IP4.ADDRESS, the device's MAC,
//    speed); set(uuid, values) changes the keys allowed here, each value checked; a connected
//    profile takes the change at once (reapply);
//  - Wi-Fi with a company login (WPA/WPA2/WPA3-Enterprise, 802.1X: PEAP, TTLS, TLS, PWD),
//    WireGuard added by hand, a saved password shown on request or changed;
//  - networking on/off, the connectivity check (and a network asking for a login: its page);
//  - the proxy (GNOME's org.gnome.system.proxy, read by GTK/GNOME programs; the shell passes it
//    to the programs it starts as http_proxy & co.).
//
// Secrets never go on a command line: nmcli reads them from its standard input
// (passwd-file /dev/stdin), a saved one changes over D-Bus (Update).
class Network : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Network")
  Q_PROPERTY(QVariantMap state READ state NOTIFY changed)       // networking, connectivity, check*, portalUrl
  Q_PROPERTY(QVariantMap profile READ profile NOTIFY changed)   // the open profile: settings + live details
  Q_PROPERTY(QVariantMap proxy READ proxy NOTIFY changed)
  Q_PROPERTY(QString secret READ secret NOTIFY changed)         // a saved password shown on request
  Q_PROPERTY(bool busy READ busy NOTIFY changed)
  Q_PROPERTY(QString message READ message NOTIFY changed)
public:
  // toolDirectory: fake tools for tests (no D-Bus, no GSettings then)
  explicit Network(QObject *parent = nullptr, const QString &toolDirectory = {});
  ~Network() override;
  QVariantMap state() const { return m_state; }
  QVariantMap profile() const { return m_profile; }
  QVariantMap proxy() const { return m_proxy; }
  QString secret() const { return m_secret; }
  bool busy() const { return m_busy; }
  QString message() const { return m_message; }

  Q_INVOKABLE void open(const QString &uuid);
  Q_INVOKABLE void close();     // the profile and any password shown are forgotten
  Q_INVOKABLE void set(const QString &uuid, const QVariantMap &values);
  Q_INVOKABLE void revealSecret(const QString &uuid);
  Q_INVOKABLE void changeSecret(const QString &uuid, const QString &value);
  // {ssid, device, eap: peap|ttls|tls|pwd, phase2, identity, anonymous, password, caCert,
  //  systemCa, domain, clientCert, privateKey, keyPassword, hidden}
  Q_INVOKABLE void connectEnterprise(const QVariantMap &args);
  // {name, privateKey, addresses, dns, publicKey, presharedKey, endpoint, allowedIps, keepalive}
  Q_INVOKABLE void addWireGuard(const QVariantMap &args);
  Q_INVOKABLE void setNetworking(bool on);
  Q_INVOKABLE void setConnectivityCheck(bool on);
  // {mode: none|manual|auto, url, http, httpPort, https, httpsPort, socks, socksPort, ignore}
  Q_INVOKABLE void setProxy(const QVariantMap &proxy);
  Q_INVOKABLE void clearMessage();

  // the programs the shell starts: the proxy as environment variables ({} without one)
  QMap<QString, QString> proxyEnvironment() const;
  // nmcli --terse --escape yes "key:value" lines; "IP4.ADDRESS[2]" keys gather into a list "IP4.ADDRESS"
  static QVariantMap parseShow(const QByteArray &text);
  // a value for an nmcli key this page may change, normalised; "" for an invalid one (valid
  // values that are empty come back as the single space " ", nmcli's "unset")
  static QString checked(const QString &key, const QVariant &value);
  // a wg-quick configuration from the form; {} when something is not valid
  static QString wireGuardConfig(const QVariantMap &args);
  static QMap<QString, QString> proxyVariables(const QVariantMap &proxy);
public Q_SLOTS:
  void refresh();     // networking, the connectivity check, the proxy
Q_SIGNALS:
  void changed();
private:
  struct Result { bool ok = false; QByteArray output; QString error; };
  using Done = std::function<void(Result)>;
  void run(const QStringList &args, Done done, const QByteArray &input = {}, int timeout = 15000);
  QString tool() const;
  void begin();
  bool refuseBusy();
  void finish(bool ok, const QString &message = {});
  void loadProxy();
  void readChecks();
  QString m_toolDirectory, m_message, m_secret, m_openUuid;
  QVariantMap m_state, m_profile, m_proxy;
  bool m_busy = false;
  QSet<QProcess *> m_jobs;
  QDBusConnection m_bus;
};
