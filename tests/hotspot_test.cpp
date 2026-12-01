// The hotspot against a fake NetworkManager on the session bus (FIELD_SIGNAL_NM_BUS=session):
// the standard calls it makes, the VPN mode (the VPN first, the hotspot stopped when it drops).
#include "devices.h"
#include "hotspot.h"
#include "tomlfile.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QDBusVirtualObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

namespace {
const QString root = "/org/freedesktop/NetworkManager";
const QString settingsPath = root + "/Settings";
const QString device = root + "/Devices/1";
const QString vpnPath = settingsPath + "/2";
}

class FakeNM : public QDBusVirtualObject {
public:
  QMap<QString, DBusInterfaces> connections;      // path → settings (with secrets)
  struct Active { QString uuid; uint state; };
  QMap<QString, Active> actives;                   // path → state
  QStringList activated;                           // the uuids, in the order asked
  bool failVpn = false;
  int next = 10;

  FakeNM() {
    DBusInterfaces vpn;
    vpn["connection"] = {{"id", "Home VPN"}, {"uuid", "vpn-uuid"}, {"type", "wireguard"}};
    connections[vpnPath] = vpn;
  }
  QString introspect(const QString &) const override { return {}; }
  DBusInterfaces hotspot() const {     // the access point's profile
    for (const auto &c : connections) if (c.value("connection").value("type") == "802-11-wireless") return c;
    return {};
  }
  QString uuidOf(const QString &path) const { return connections.value(path).value("connection").value("uuid").toString(); }
  QString activeOf(const QString &uuid) const {
    for (auto it = actives.begin(); it != actives.end(); ++it) if (it->uuid == uuid) return it.key();
    return {};
  }
  void changed(const QString &path, const QString &iface) {
    auto signal = QDBusMessage::createSignal(path, "org.freedesktop.DBus.Properties", "PropertiesChanged");
    signal << iface << QVariantMap{{"State", 0u}} << QStringList{};
    QDBusConnection::sessionBus().send(signal);
  }
  void setState(const QString &path, uint state) {
    if (!actives.contains(path)) return;
    actives[path].state = state;
    changed(path, "org.freedesktop.NetworkManager.Connection.Active");
  }
  void remove(const QString &path) {
    actives.remove(path);
    changed(root, "org.freedesktop.NetworkManager");
  }
  bool handleMessage(const QDBusMessage &m, const QDBusConnection &bus) override {
    const auto path = m.path(), member = m.member();
    const auto a = m.arguments();
    auto reply = [&](const QVariantList &out) { bus.send(m.createReply(out)); return true; };
    auto pathArg = [](const QVariant &v) { return v.value<QDBusObjectPath>().path(); };
    if (member == "GetDevices") return reply({QVariant::fromValue(QList<QDBusObjectPath>{QDBusObjectPath(device)})});
    if (member == "ListConnections") {
      QList<QDBusObjectPath> out;
      for (const auto &p : connections.keys()) out << QDBusObjectPath(p);
      return reply({QVariant::fromValue(out)});
    }
    if (member == "GetSettings") {
      auto s = connections.value(path);
      s["802-11-wireless-security"].remove("psk");          // secrets come with GetSecrets only
      if (s["802-11-wireless-security"].isEmpty()) s.remove("802-11-wireless-security");
      return reply({QVariant::fromValue(s)});
    }
    if (member == "GetSecrets") {
      DBusInterfaces s;
      s["802-11-wireless-security"] = {{"psk", connections.value(path).value("802-11-wireless-security").value("psk")}};
      return reply({QVariant::fromValue(s)});
    }
    if (member == "AddConnection") {
      const auto p = settingsPath + "/" + QString::number(next++);
      connections[p] = qdbus_cast<DBusInterfaces>(a.value(0).value<QDBusArgument>());
      return reply({QVariant::fromValue(QDBusObjectPath(p))});
    }
    if (member == "Update") {
      connections[path] = qdbus_cast<DBusInterfaces>(a.value(0).value<QDBusArgument>());
      return reply({});
    }
    if (member == "ActivateConnection") {
      const auto uuid = uuidOf(pathArg(a.value(0)));
      activated << uuid;
      if (uuid == "vpn-uuid" && failVpn) { bus.send(m.createErrorReply("org.freedesktop.NetworkManager.Failed", "no")); return true; }
      const auto p = root + "/ActiveConnection/" + QString::number(next++);
      actives[p] = {uuid, 1};
      changed(root, "org.freedesktop.NetworkManager");
      QTimer::singleShot(30, [this, p] { setState(p, 2); });
      return reply({QVariant::fromValue(QDBusObjectPath(p))});
    }
    if (member == "DeactivateConnection") {
      const auto p = pathArg(a.value(0));
      setState(p, 3);
      QTimer::singleShot(30, [this, p] { remove(p); });
      return reply({});
    }
    if (member == "Get" && a.value(1) == "ActiveConnections") {
      QList<QDBusObjectPath> out;
      for (const auto &p : actives.keys()) out << QDBusObjectPath(p);
      return reply({QVariant::fromValue(QDBusVariant(QVariant::fromValue(out)))});
    }
    if (member == "Get" && a.value(1) == "WirelessCapabilities") return reply({QVariant::fromValue(QDBusVariant(0x40u | 0x1u))});
    if (member == "GetAll" && a.value(0) == "org.freedesktop.NetworkManager.Device")
      return reply({QVariantMap{{"DeviceType", 2u}, {"Interface", "wlan0"}}});
    if (member == "GetAll" && a.value(0) == "org.freedesktop.NetworkManager.Connection.Active") {
      const auto act = actives.value(path);
      return reply({QVariantMap{{"Uuid", act.uuid}, {"State", act.state}, {"Type", "802-11-wireless"}}});
    }
    bus.send(m.createErrorReply("org.freedesktop.DBus.Error.UnknownMethod", member));
    return true;
  }
};

class HotspotTest : public QObject {
  Q_OBJECT
  QTemporaryDir config;
  FakeNM fake;
private Q_SLOTS:
  void initTestCase() {
    qDBusRegisterMetaType<DBusInterfaces>();
    qputenv("FIELD_SIGNAL_NM_BUS", "session");
    qputenv("XDG_CONFIG_HOME", config.path().toUtf8());
    auto bus = QDBusConnection::sessionBus();
    QVERIFY(bus.isConnected());
    QVERIFY(bus.registerVirtualObject(root, &fake, QDBusConnection::SubPath));
    QVERIFY(bus.registerService("org.freedesktop.NetworkManager"));
  }

  void profileIsAnAccessPointWithNat() {
    const auto s = Hotspot::profileSettings("u", "Titan", "secret123", "a", true, "wlan0");
    QCOMPARE(s["802-11-wireless"]["mode"].toString(), "ap");
    QCOMPARE(s["802-11-wireless"]["ssid"].toByteArray(), QByteArray("Titan"));
    QCOMPARE(s["802-11-wireless"]["band"].toString(), "a");
    QCOMPARE(s["ipv4"]["method"].toString(), "shared");
    QCOMPARE(s["802-11-wireless-security"]["key-mgmt"].toString(), "wpa-psk");
    QCOMPARE(s["802-11-wireless-security"]["proto"].toStringList(), QStringList{"rsn"});
    QVERIFY(!s["connection"]["autoconnect"].toBool());
    if (!qEnvironmentVariable("USER").isEmpty())
      QCOMPARE(s["connection"]["permissions"].toStringList(), QStringList{"user:" + qEnvironmentVariable("USER")});
    QVERIFY(!Hotspot::profileSettings("u", "T", "secret123", "", false, "")["802-11-wireless"].contains("band"));
    const auto password = Hotspot::generatePassword();
    QCOMPARE(password.size(), 12);
    QVERIFY(!password.contains('0') && !password.contains('O') && !password.contains('l'));
  }

  void onOffAndTheVpnMode() {
    Hotspot h;
    QSignalSpy notices(&h, &Hotspot::notice);
    QTRY_VERIFY(h.available());
    QVERIFY(!h.configured());
    QCOMPARE(h.vpns().size(), 1);
    QCOMPARE(h.vpns()[0].toMap()["name"].toString(), "Home VPN");
    QCOMPARE(h.vpns()[0].toMap()["type"].toString(), "WireGuard");
    // the first time: a profile of its own and a fresh password, then it serves
    h.setEnabled(true);
    QTRY_VERIFY(h.active());
    QCOMPARE(h.state(), "on");
    QVERIFY(h.configured());
    QCOMPARE(h.password().size(), 12);
    const auto profile = fake.hotspot();
    QCOMPARE(profile["802-11-wireless"]["mode"].toString(), "ap");
    QCOMPARE(profile["802-11-wireless-security"]["psk"].toString(), h.password());
    QCOMPARE(profile["connection"]["interface-name"].toString(), "wlan0");
    h.setEnabled(false);
    QTRY_COMPARE(h.state(), "off");
    // switched off while still starting (NetworkManager has not named the connection yet): it
    // stops as soon as it is there — the press is not lost, the hotspot does not come up
    h.setEnabled(true);
    QCOMPARE(h.state(), "starting");
    h.setEnabled(false);
    QTRY_COMPARE(h.state(), "off");
    QTest::qWait(300);
    QCOMPARE(h.state(), "off");
    QVERIFY(!h.active());
    // the VPN mode: the VPN comes up first, the hotspot after it
    QVERIFY(h.configure({{"vpn", "vpn-uuid"}}));
    QCOMPARE(h.vpn(), "vpn-uuid");
    QCOMPARE(h.vpnName(), "Home VPN");
    fake.activated.clear();
    h.setEnabled(true);
    QTRY_VERIFY(h.active());
    QVERIFY(h.vpnUp());
    QCOMPARE(fake.activated.first(), "vpn-uuid");
    QCOMPARE(fake.activated.size(), 2);
    // the VPN drops: the hotspot stops at once, and says why
    fake.remove(fake.activeOf("vpn-uuid"));
    QTRY_COMPARE(h.state(), "off");
    QCOMPARE(h.message(), "hotspotVpnLost");
    QVERIFY(notices.contains({"hotspotVpnLost"}));
    // the VPN cannot come up: no hotspot without it
    fake.failVpn = true;
    fake.activated.clear();
    h.setEnabled(true);
    QTRY_COMPARE(h.message(), "hotspotVpnFailed");
    QCOMPARE(h.state(), "off");
    QCOMPARE(fake.activated, QStringList{"vpn-uuid"});
    fake.failVpn = false;
    // a hotspot it brought the VPN up for takes it down when it goes off
    h.setEnabled(true);
    QTRY_VERIFY(h.active());
    h.setEnabled(false);
    QTRY_COMPARE(h.state(), "off");
    QTRY_VERIFY(fake.activeOf("vpn-uuid").isEmpty());
  }

  void settingsAndThePassword() {
    QString uuid;
    {
      Hotspot h;
      QTRY_VERIFY(h.configured());
      QVERIFY(!h.configure({{"password", "short"}}));
      QCOMPARE(h.message(), "hotspotInvalid");
      QVERIFY(!h.configure({{"ssid", QString(40, 'x')}}));
      QVERIFY(!h.configure({{"vpn", "no-such-vpn"}}));
      QVERIFY(h.configure({{"ssid", "Field"}, {"password", "newpassword1"}, {"band", "bg"}, {"vpn", ""}}));
      QTRY_COMPARE(h.ssid(), "Field");
      QCOMPARE(h.band(), "bg");
      uuid = tomlfile::read(Hotspot::configPath()).value("uuid");
    }
    const auto stored = fake.hotspot();
    QCOMPARE(stored["connection"]["uuid"].toString(), uuid);
    QCOMPARE(stored["802-11-wireless-security"]["psk"].toString(), "newpassword1");
    QCOMPARE(stored["802-11-wireless"]["band"].toString(), "bg");
    // a new start knows the profile, not its secret: the settings ask NetworkManager for it
    Hotspot again;
    QTRY_COMPARE(again.ssid(), "Field");
    QVERIFY(again.password().isEmpty());
    again.revealPassword();
    QTRY_COMPARE(again.password(), "newpassword1");
    // a change without a new password keeps the old one
    QVERIFY(again.configure({{"hidden", true}}));
    QTRY_VERIFY(fake.hotspot()["802-11-wireless"]["hidden"].toBool());
    QCOMPARE(fake.hotspot()["802-11-wireless-security"]["psk"].toString(), "newpassword1");
  }
};

QTEST_GUILESS_MAIN(HotspotTest)
#include "hotspot_test.moc"
