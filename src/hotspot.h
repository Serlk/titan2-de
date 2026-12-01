// The Wi-Fi hotspot through NetworkManager's D-Bus API (the standard calls only: Settings
// AddConnection / Connection Update / GetSecrets, ActivateConnection, DeactivateConnection).
//
// One profile of its own (an access point with ipv4 "shared": NetworkManager runs dnsmasq and the
// NAT), its uuid kept in ~/.config/titan/hotspot.toml with the VPN chosen for it.
//
// The VPN mode: a VPN profile of NetworkManager is chosen for the hotspot. Turning the hotspot on
// brings that VPN up first and starts the access point only once it is up; the clients' traffic
// is NATed out through the VPN (its default route). If the VPN goes down while the hotspot is
// on, the hotspot is stopped at once — no client traffic outside the VPN, and the user is told.
// Turning the hotspot off takes the VPN down too when the hotspot brought it up.
#pragma once
#include <QDBusConnection>
#include <QDBusMessage>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

class Hotspot : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Hotspot")
  Q_PROPERTY(bool available READ available NOTIFY changed)        // NetworkManager and a Wi-Fi device that can be an AP
  Q_PROPERTY(bool configured READ configured NOTIFY changed)      // the profile exists
  Q_PROPERTY(QString state READ state NOTIFY changed)             // off | vpn (bringing the VPN up) | starting | on | stopping
  Q_PROPERTY(bool active READ active NOTIFY changed)              // on (serving)
  Q_PROPERTY(QString ssid READ ssid NOTIFY changed)
  Q_PROPERTY(QString band READ band NOTIFY changed)               // "" automatic, "bg" 2.4 GHz, "a" 5 GHz
  Q_PROPERTY(bool hidden READ hidden NOTIFY changed)
  Q_PROPERTY(QString password READ password NOTIFY changed)       // known after revealPassword() (or set here)
  Q_PROPERTY(QString vpn READ vpn NOTIFY changed)                 // the VPN's uuid; "" without
  Q_PROPERTY(QString vpnName READ vpnName NOTIFY changed)
  Q_PROPERTY(bool vpnUp READ vpnUp NOTIFY changed)
  Q_PROPERTY(bool vpnPartial READ vpnPartial NOTIFY changed)      // the VPN never takes the default route
  Q_PROPERTY(QVariantList vpns READ vpns NOTIFY changed)          // [{uuid, name, type, active}]
  Q_PROPERTY(int clients READ clients NOTIFY changed)             // −1 unknown
  Q_PROPERTY(QString message READ message NOTIFY changed)         // the last failure (a translation key)
public:
  // bus: the system bus; FIELD_SIGNAL_NM_BUS=session for tests (a fake NetworkManager there)
  explicit Hotspot(QObject *parent = nullptr);
  bool available() const { return !m_device.isEmpty(); }
  bool configured() const { return !m_profile.isEmpty(); }
  QString state() const;
  bool active() const { return m_activeState == 2; }
  QString ssid() const { return m_ssid; }
  QString band() const { return m_band; }
  bool hidden() const { return m_hidden; }
  QString password() const { return m_password; }
  QString vpn() const { return m_vpn; }
  QString vpnName() const;
  bool vpnUp() const;
  bool vpnPartial() const;
  QVariantList vpns() const { return m_vpns; }
  int clients() const { return m_clients; }
  QString message() const { return m_message; }
  Q_INVOKABLE void setEnabled(bool on);
  Q_INVOKABLE void toggle() { setEnabled(m_activeState == 0 && m_phase.isEmpty()); }
  // {ssid, password ("" keeps it), band, hidden, vpn}; a running hotspot restarts with them
  Q_INVOKABLE bool configure(const QVariantMap &values);
  Q_INVOKABLE void revealPassword();
  Q_INVOKABLE void clearMessage() { if (!m_message.isEmpty()) { m_message.clear(); Q_EMIT changed(); } }
  Q_INVOKABLE void refresh();
  // the profile NetworkManager gets (tests check it)
  static QMap<QString, QVariantMap> profileSettings(const QString &uuid, const QString &ssid, const QString &password,
                                                    const QString &band, bool hidden, const QString &iface);
  static QString generatePassword();
  static QString configPath();
  QString leasesPath() const;
Q_SIGNALS:
  void changed();
  void notice(const QString &key);     // for the shell's banner: the VPN went down, the hotspot stopped …
private Q_SLOTS:
  void nmSignal();     // something changed in NetworkManager: read it again (a burst gives one reading)
private:
  using Done = std::function<void(const QDBusMessage &)>;
  void call(const QString &path, const QString &iface, const QString &method, const QVariantList &args, Done done);
  void evaluate();
  void activate();
  void startProfile();
  void deactivate(const QString &active);
  void fail(const QString &key);
  void save();
  void readClients();
  QDBusConnection m_bus;
  QTimer m_settle, m_clientsTimer, m_vpnDeadline;
  bool m_refreshing = false, m_again = false;
  // what NetworkManager has
  QString m_device, m_iface;                     // the Wi-Fi device that can be an access point
  QString m_profile;                             // our connection's object path
  QString m_activePath;                          // our active connection
  uint m_activeState = 0;                        // 0 none, 1 activating, 2 activated, 3 deactivating
  QVariantList m_vpns;
  QMap<QString, QString> m_connections;          // uuid → object path
  QMap<QString, QPair<QString, uint>> m_actives; // uuid → (active path, state)
  QMap<QString, bool> m_neverDefault;            // VPN uuid → ipv4.never-default
  // ours
  QString m_uuid, m_ssid, m_band, m_password, m_vpn, m_message;
  bool m_hidden = false;
  int m_clients = -1;
  QString m_phase;                               // "" | vpn | starting | stopping | restart
  bool m_cancel = false;   // switched off while starting: stopped once NetworkManager names it
  bool m_startedVpn = false;                     // the VPN was brought up by the hotspot
};
