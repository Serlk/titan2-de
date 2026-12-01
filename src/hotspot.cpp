#include "hotspot.h"
#include "devices.h"
#include "tomlfile.h"
#include <QDBusArgument>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusServiceWatcher>
#include <QDBusVariant>
#include <QFile>
#include <QRandomGenerator>
#include <QSysInfo>
#include <QUuid>
#include <memory>

namespace {
const QString nm = "org.freedesktop.NetworkManager";
const QString nmPath = "/org/freedesktop/NetworkManager";
const QString settingsPath = "/org/freedesktop/NetworkManager/Settings";
const QString props = "org.freedesktop.DBus.Properties";
const QString activeIface = "org.freedesktop.NetworkManager.Connection.Active";
const QString connectionIface = "org.freedesktop.NetworkManager.Settings.Connection";
constexpr uint DeviceWifi = 2, WifiCapAp = 0x40;
constexpr uint Activating = 1, Activated = 2, Deactivating = 3;

QList<QDBusObjectPath> paths(const QVariant &v) {
  const auto inner = v.canConvert<QDBusVariant>() ? v.value<QDBusVariant>().variant() : v;
  if (inner.canConvert<QDBusArgument>()) return qdbus_cast<QList<QDBusObjectPath>>(inner.value<QDBusArgument>());
  return inner.value<QList<QDBusObjectPath>>();
}
QVariant unwrap(const QVariant &v) { return v.canConvert<QDBusVariant>() ? v.value<QDBusVariant>().variant() : v; }
QVariantMap map(const QVariant &v) {
  const auto inner = unwrap(v);
  if (inner.canConvert<QDBusArgument>()) return qdbus_cast<QVariantMap>(inner.value<QDBusArgument>());
  return inner.toMap();
}
DBusInterfaces settingsOf(const QVariant &v) {
  if (v.canConvert<QDBusArgument>()) return qdbus_cast<DBusInterfaces>(v.value<QDBusArgument>());
  return v.value<DBusInterfaces>();
}
QString errorKey(const QDBusMessage &reply) {
  const auto name = reply.errorName();
  if (name.contains("PermissionDenied") || name.contains("AccessDenied") || name.contains("NotAuthorized")) return "hotspotDenied";
  return "hotspotFailed";
}
} // namespace

Hotspot::Hotspot(QObject *parent)
    : QObject(parent),
      m_bus(qEnvironmentVariable("FIELD_SIGNAL_NM_BUS") == "session" ? QDBusConnection::sessionBus() : QDBusConnection::systemBus()) {
  qDBusRegisterMetaType<DBusInterfaces>();
  const auto saved = tomlfile::read(configPath());
  m_uuid = saved.value("uuid");
  m_vpn = saved.value("vpn");
  m_settle.setSingleShot(true);
  m_settle.setInterval(150);
  connect(&m_settle, &QTimer::timeout, this, &Hotspot::refresh);
  m_clientsTimer.setInterval(10000);
  connect(&m_clientsTimer, &QTimer::timeout, this, &Hotspot::readClients);
  m_vpnDeadline.setSingleShot(true);
  m_vpnDeadline.setInterval(45000);
  connect(&m_vpnDeadline, &QTimer::timeout, this, [this] { if (m_phase == "vpn") fail("hotspotVpnFailed"); });
  // NetworkManager's own news: its state, an active connection's state, the profiles
  m_bus.connect(nm, nmPath, props, "PropertiesChanged", {nm}, QString(), this, SLOT(nmSignal()));
  m_bus.connect(nm, QString(), props, "PropertiesChanged", {activeIface}, QString(), this, SLOT(nmSignal()));
  m_bus.connect(nm, settingsPath, "org.freedesktop.NetworkManager.Settings", "NewConnection", this, SLOT(nmSignal()));
  m_bus.connect(nm, settingsPath, "org.freedesktop.NetworkManager.Settings", "ConnectionRemoved", this, SLOT(nmSignal()));
  m_bus.connect(nm, QString(), connectionIface, "Updated", this, SLOT(nmSignal()));
  auto *watcher = new QDBusServiceWatcher(nm, m_bus, QDBusServiceWatcher::WatchForOwnerChange, this);
  connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, &Hotspot::nmSignal);
  QTimer::singleShot(0, this, &Hotspot::refresh);
}

void Hotspot::nmSignal() {
  if (!m_settle.isActive()) m_settle.start();
}

QString Hotspot::configPath() { return tomlfile::titanConfig("hotspot"); }

void Hotspot::save() {
  tomlfile::write(configPath(), "uuid", m_uuid);
  tomlfile::write(configPath(), "vpn", m_vpn);
}

QString Hotspot::leasesPath() const {
  const auto custom = qEnvironmentVariable("FIELD_SIGNAL_NM_LEASES");
  return !custom.isEmpty() ? custom : "/var/lib/NetworkManager/dnsmasq-" + m_iface + ".leases";
}

QString Hotspot::state() const {
  if (m_phase == "vpn") return "vpn";
  if (m_phase == "stopping" || m_activeState == Deactivating) return "stopping";
  if (m_phase == "starting" || m_phase == "restart" || m_activeState == Activating) return "starting";
  return m_activeState == Activated ? "on" : "off";
}

QString Hotspot::vpnName() const {
  for (const auto &v : m_vpns)
    if (v.toMap().value("uuid") == m_vpn) return v.toMap().value("name").toString();
  return {};
}
bool Hotspot::vpnUp() const { return !m_vpn.isEmpty() && m_actives.value(m_vpn).second == Activated; }
bool Hotspot::vpnPartial() const { return m_neverDefault.value(m_vpn, false); }

void Hotspot::call(const QString &path, const QString &iface, const QString &method, const QVariantList &args, Done done) {
  auto message = QDBusMessage::createMethodCall(nm, path, iface, method);
  message.setArguments(args);
  auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(message, 60000), this);
  connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, done] {
    const auto reply = watcher->reply();
    watcher->deleteLater();
    if (done) done(reply);
  });
}

QMap<QString, QVariantMap> Hotspot::profileSettings(const QString &uuid, const QString &ssid, const QString &password,
                                                    const QString &band, bool hidden, const QString &iface) {
  QMap<QString, QVariantMap> s;
  s["connection"] = {{"id", "Field Signal hotspot"}, {"uuid", uuid}, {"type", "802-11-wireless"}, {"autoconnect", false}};
  if (!iface.isEmpty()) s["connection"]["interface-name"] = iface;
  // the user's own profile: settings.modify.own is enough to make and change it (49-field-signal-hotspot.rules)
  const auto user = qEnvironmentVariable("USER");
  if (!user.isEmpty()) s["connection"]["permissions"] = QStringList{"user:" + user};
  s["802-11-wireless"] = {{"ssid", ssid.toUtf8()}, {"mode", "ap"}, {"hidden", hidden}};
  if (!band.isEmpty()) s["802-11-wireless"]["band"] = band;
  // WPA2 with CCMP only: what every client takes, and no TKIP for drivers that stumble on it
  s["802-11-wireless-security"] = {{"key-mgmt", "wpa-psk"}, {"psk", password}, {"proto", QStringList{"rsn"}},
                                   {"pairwise", QStringList{"ccmp"}}, {"group", QStringList{"ccmp"}}};
  s["ipv4"] = {{"method", "shared"}};   // NetworkManager: an address, dnsmasq (DHCP, DNS) and the NAT
  s["ipv6"] = {{"method", "ignore"}};
  return s;
}

QString Hotspot::generatePassword() {
  // no look-alikes (0/O, 1/l/I): it is read off the screen and typed on another device
  static const QString letters = "abcdefghijkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789";
  QString out;
  for (int i = 0; i < 12; ++i) out += letters[QRandomGenerator::system()->bounded(int(letters.size()))];
  return out;
}

// ── reading NetworkManager ──────────────────────────────────────────────────
void Hotspot::refresh() {
  if (m_refreshing) { m_again = true; return; }
  m_refreshing = true;
  struct Gather {
    int pending = 3;
    QString device, iface;
    QMap<QString, QString> connections;                // uuid → path
    QMap<QString, QPair<QString, uint>> actives;
    QVariantList vpns;
    QMap<QString, bool> neverDefault;
    QString ssid, band;
    bool hidden = false, nmUp = true;
  };
  auto g = std::make_shared<Gather>();
  auto finish = [this, g] {
    if (--g->pending > 0) return;
    m_refreshing = false;
    if (!g->nmUp) { g->device.clear(); }
    m_device = g->device;
    m_iface = g->iface;
    m_connections = g->connections;
    m_actives = g->actives;
    m_vpns = g->vpns;
    m_neverDefault = g->neverDefault;
    m_profile = m_uuid.isEmpty() ? QString() : m_connections.value(m_uuid);
    if (!m_profile.isEmpty()) { m_ssid = g->ssid; m_band = g->band; m_hidden = g->hidden; }
    const auto mine = m_actives.value(m_uuid);
    m_activePath = mine.first;
    m_activeState = m_uuid.isEmpty() ? 0 : mine.second;
    if (m_cancel && !m_activePath.isEmpty()) { m_cancel = false; m_phase = "stopping"; deactivate(m_activePath); }
    evaluate();
    if (m_again) { m_again = false; refresh(); }
  };
  call(nmPath, nm, "GetDevices", {}, [this, g, finish](const QDBusMessage &r) {
    if (r.type() == QDBusMessage::ErrorMessage) { g->nmUp = false; finish(); return; }
    for (const auto &device : paths(r.arguments().value(0))) {
      ++g->pending;
      const auto path = device.path();
      call(path, props, "GetAll", {"org.freedesktop.NetworkManager.Device"}, [this, g, finish, path](const QDBusMessage &d) {
        const auto p = map(d.arguments().value(0));
        if (d.type() == QDBusMessage::ErrorMessage || p.value("DeviceType").toUInt() != DeviceWifi) { finish(); return; }
        const auto iface = p.value("Interface").toString();
        ++g->pending;
        call(path, props, "Get", {"org.freedesktop.NetworkManager.Device.Wireless", "WirelessCapabilities"},
             [g, finish, path, iface](const QDBusMessage &w) {
          if (w.type() != QDBusMessage::ErrorMessage && (unwrap(w.arguments().value(0)).toUInt() & WifiCapAp) && g->device.isEmpty()) {
            g->device = path;
            g->iface = iface;
          }
          finish();
        });
        finish();
      });
    }
    finish();
  });
  call(settingsPath, "org.freedesktop.NetworkManager.Settings", "ListConnections", {}, [this, g, finish](const QDBusMessage &r) {
    for (const auto &connection : paths(r.arguments().value(0))) {
      ++g->pending;
      const auto path = connection.path();
      call(path, connectionIface, "GetSettings", {}, [this, g, finish, path](const QDBusMessage &c) {
        const auto s = settingsOf(c.arguments().value(0));
        const auto info = s.value("connection");
        const auto uuid = info.value("uuid").toString(), type = info.value("type").toString();
        if (!uuid.isEmpty()) g->connections[uuid] = path;
        if (type == "vpn" || type == "wireguard") {
          const auto service = s.value("vpn").value("service-type").toString();
          const auto kind = type == "wireguard" ? "WireGuard" : service.section('.', -1).isEmpty() ? "VPN" : service.section('.', -1);
          g->vpns << QVariantMap{{"uuid", uuid}, {"name", info.value("id").toString()}, {"type", kind}};
          g->neverDefault[uuid] = s.value("ipv4").value("never-default").toBool();
        }
        if (uuid == m_uuid) {
          const auto wifi = s.value("802-11-wireless");
          g->ssid = QString::fromUtf8(wifi.value("ssid").toByteArray());
          g->band = wifi.value("band").toString();
          g->hidden = wifi.value("hidden").toBool();
        }
        finish();
      });
    }
    finish();
  });
  call(nmPath, props, "Get", {nm, "ActiveConnections"}, [this, g, finish](const QDBusMessage &r) {
    for (const auto &active : paths(r.arguments().value(0))) {
      ++g->pending;
      const auto path = active.path();
      call(path, props, "GetAll", {activeIface}, [g, finish, path](const QDBusMessage &a) {
        const auto p = map(a.arguments().value(0));
        const auto uuid = p.value("Uuid").toString();
        if (!uuid.isEmpty()) g->actives[uuid] = {path, p.value("State").toUInt()};
        finish();
      });
    }
    finish();
  });
}

void Hotspot::evaluate() {
  // the VPN marked active in the list of VPNs
  for (auto &v : m_vpns) {
    auto row = v.toMap();
    row["active"] = m_actives.value(row.value("uuid").toString()).second == Activated;
    v = row;
  }
  if (!m_vpn.isEmpty() && !m_connections.contains(m_vpn) && !m_connections.isEmpty() && m_phase.isEmpty()) {
    // the VPN chosen was deleted: the hotspot goes without (and says so in its settings)
    m_vpn.clear();
    save();
  }
  if (m_phase == "vpn") {
    if (vpnUp()) { m_vpnDeadline.stop(); startProfile(); return; }
  } else if (m_phase == "starting") {
    if (m_activeState == Activated) m_phase.clear();
  } else if (m_phase == "stopping") {
    if (m_activeState == 0) m_phase.clear();
  } else if (m_phase == "restart") {
    if (m_activeState == 0) { m_phase.clear(); setEnabled(true); return; }
  }
  // the VPN mode: no traffic of the clients outside the VPN — it went down, the hotspot stops
  if (m_phase.isEmpty() && m_activeState == Activated && !m_vpn.isEmpty() && !vpnUp()) {
    m_message = "hotspotVpnLost";
    m_phase = "stopping";
    call(nmPath, nm, "DeactivateConnection", {QVariant::fromValue(QDBusObjectPath(m_activePath))}, {});
    Q_EMIT notice("hotspotVpnLost");
  }
  if (m_activeState == Activated) {
    if (!m_clientsTimer.isActive()) { m_clientsTimer.start(); readClients(); }
  } else {
    m_clientsTimer.stop();
    m_clients = -1;
  }
  Q_EMIT changed();
}

void Hotspot::readClients() {
  QFile leases(leasesPath());
  if (!leases.open(QIODevice::ReadOnly)) { m_clients = -1; return; }
  int n = 0;
  for (const auto &line : leases.readAll().split('\n'))
    if (!line.trimmed().isEmpty()) ++n;
  if (n != m_clients) { m_clients = n; Q_EMIT changed(); }
}

// ── on and off ─────────────────────────────────────────────────────────────
void Hotspot::fail(const QString &key) {
  m_message = key;
  m_vpnDeadline.stop();
  if (m_startedVpn && m_actives.contains(m_vpn))
    call(nmPath, nm, "DeactivateConnection", {QVariant::fromValue(QDBusObjectPath(m_actives.value(m_vpn).first))}, {});
  m_startedVpn = false;
  m_phase.clear();
  Q_EMIT notice(key);
  Q_EMIT changed();
  refresh();
}

void Hotspot::setEnabled(bool on) {
  if (!on) {
    m_vpnDeadline.stop();
    if (m_phase == "vpn") m_phase.clear();
    if (!m_activePath.isEmpty() && m_activeState != 0) {
      m_phase = "stopping";
      deactivate(m_activePath);
    } else if (m_phase == "starting" || m_phase == "restart") {
      // still starting (NetworkManager has not named the connection yet): it stops as soon as
      // it is there, instead of the press being lost and the hotspot coming up anyway
      m_cancel = true;
      m_phase = "stopping";
    }
    if (m_startedVpn && m_actives.contains(m_vpn)) deactivate(m_actives.value(m_vpn).first);
    m_startedVpn = false;
    Q_EMIT changed();
    return;
  }
  if (m_activeState != 0 || !m_phase.isEmpty()) return;
  if (m_device.isEmpty()) { fail("hotspotNoDevice"); return; }
  m_message.clear();
  if (m_profile.isEmpty()) {
    // the first time: a profile of its own, the device's name and a fresh password (as Android)
    m_uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (m_ssid.isEmpty()) {
      const auto host = QSysInfo::machineHostName();
      m_ssid = host.isEmpty() || host == "localhost" ? "Field Signal" : host;
    }
    if (m_password.isEmpty()) m_password = generatePassword();
    m_phase = "starting";
    Q_EMIT changed();
    call(settingsPath, "org.freedesktop.NetworkManager.Settings", "AddConnection",
         {QVariant::fromValue(profileSettings(m_uuid, m_ssid, m_password, m_band, m_hidden, m_iface))},
         [this](const QDBusMessage &r) {
      if (r.type() == QDBusMessage::ErrorMessage) { m_uuid.clear(); fail(errorKey(r)); return; }
      save();
      m_profile = r.arguments().value(0).value<QDBusObjectPath>().path();
      m_connections[m_uuid] = m_profile;
      m_phase.clear();
      activate();
    });
    return;
  }
  activate();
}

void Hotspot::activate() {
  if (!m_vpn.isEmpty()) {
    if (!m_connections.contains(m_vpn)) { fail("hotspotVpnMissing"); return; }
    if (!vpnUp()) {
      // the VPN first; the access point once it is up (evaluate)
      m_phase = "vpn";
      m_startedVpn = true;
      m_vpnDeadline.start();
      Q_EMIT changed();
      call(nmPath, nm, "ActivateConnection",
           {QVariant::fromValue(QDBusObjectPath(m_connections.value(m_vpn))), QVariant::fromValue(QDBusObjectPath("/")),
            QVariant::fromValue(QDBusObjectPath("/"))},
           [this](const QDBusMessage &r) {
        if (r.type() == QDBusMessage::ErrorMessage && m_phase == "vpn") fail("hotspotVpnFailed");
        else refresh();
      });
      return;
    }
  }
  startProfile();
}

void Hotspot::startProfile() {
  m_phase = "starting";
  Q_EMIT changed();
  call(nmPath, nm, "ActivateConnection",
       {QVariant::fromValue(QDBusObjectPath(m_profile)), QVariant::fromValue(QDBusObjectPath(m_device)),
        QVariant::fromValue(QDBusObjectPath("/"))},
       [this](const QDBusMessage &r) {
    if (r.type() == QDBusMessage::ErrorMessage) { m_cancel = false; fail(errorKey(r)); return; }
    // switched off while it was starting: off now
    if (m_cancel) {
      m_cancel = false;
      deactivate(r.arguments().value(0).value<QDBusObjectPath>().path());
      return;
    }
    refresh();
  });
}

void Hotspot::deactivate(const QString &active) {
  if (active.isEmpty() || active == "/") { m_phase.clear(); Q_EMIT changed(); refresh(); return; }
  call(nmPath, nm, "DeactivateConnection", {QVariant::fromValue(QDBusObjectPath(active))}, [this](const QDBusMessage &r) {
    // gone already is as good as stopped; anything else is said, and the button works again
    if (r.type() == QDBusMessage::ErrorMessage && !r.errorName().endsWith("ConnectionNotActive")) { fail(errorKey(r)); return; }
    refresh();
  });
}

// ── its settings ────────────────────────────────────────────────────────────
bool Hotspot::configure(const QVariantMap &values) {
  const auto ssid = values.value("ssid", m_ssid).toString().trimmed();
  const auto password = values.value("password").toString();
  const auto band = values.value("band", m_band).toString();
  const bool hidden = values.value("hidden", m_hidden).toBool();
  const auto vpn = values.value("vpn", m_vpn).toString();
  bool printable = true;
  for (const auto c : password) printable = printable && c.unicode() >= 0x20 && c.unicode() < 0x7f;
  if (ssid.isEmpty() || ssid.toUtf8().size() > 32 || !QStringList{"", "bg", "a"}.contains(band)
      || (!password.isEmpty() && (password.size() < 8 || password.size() > 63 || !printable))
      || (!vpn.isEmpty() && !m_connections.contains(vpn))) {
    m_message = "hotspotInvalid";
    Q_EMIT changed();
    return false;
  }
  m_message.clear();
  const bool running = m_activeState != 0 || !m_phase.isEmpty();
  m_vpn = vpn;
  if (m_uuid.isEmpty()) m_uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
  save();
  auto write = [this, ssid, band, hidden, running](const QString &secret) {
    const auto settings = QVariant::fromValue(profileSettings(m_uuid, ssid, secret, band, hidden, m_iface));
    auto done = [this, ssid, band, hidden, secret, running](const QDBusMessage &r) {
      if (r.type() == QDBusMessage::ErrorMessage) { fail(errorKey(r)); return; }
      m_ssid = ssid; m_band = band; m_hidden = hidden; m_password = secret;
      if (m_profile.isEmpty()) m_profile = r.arguments().value(0).value<QDBusObjectPath>().path();
      // a running hotspot takes the new settings by starting again
      if (running && !m_activePath.isEmpty()) {
        m_phase = "restart";
        deactivate(m_activePath);
      }
      Q_EMIT changed();
      refresh();
    };
    if (m_profile.isEmpty())
      call(settingsPath, "org.freedesktop.NetworkManager.Settings", "AddConnection", {settings}, done);
    else
      call(m_profile, connectionIface, "Update", {settings}, done);
  };
  if (!password.isEmpty()) write(password);
  else if (!m_password.isEmpty()) write(m_password);
  else if (m_profile.isEmpty()) write(generatePassword());
  else
    call(m_profile, connectionIface, "GetSecrets", {"802-11-wireless-security"}, [this, write](const QDBusMessage &r) {
      const auto secret = settingsOf(r.arguments().value(0)).value("802-11-wireless-security").value("psk").toString();
      if (r.type() == QDBusMessage::ErrorMessage || secret.isEmpty()) {
        m_message = "hotspotPasswordNeeded";
        Q_EMIT changed();
        return;
      }
      write(secret);
    });
  Q_EMIT changed();
  return true;
}

void Hotspot::revealPassword() {
  if (m_profile.isEmpty() || !m_password.isEmpty()) return;
  call(m_profile, connectionIface, "GetSecrets", {"802-11-wireless-security"}, [this](const QDBusMessage &r) {
    if (r.type() == QDBusMessage::ErrorMessage) return;
    const auto secret = settingsOf(r.arguments().value(0)).value("802-11-wireless-security").value("psk").toString();
    if (!secret.isEmpty() && secret != m_password) { m_password = secret; Q_EMIT changed(); }
  });
}
