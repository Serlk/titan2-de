// Network settings beyond the lists (src/network.h) against the fake nmcli
// (tests/fixtures/settings-tool.py): a profile in full, its changes checked and applied, a saved
// password shown, 802.1X and WireGuard with no secret on a command line, the proxy.
#include "network.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

class NetworkTest : public QObject {
  Q_OBJECT
  QTemporaryDir fixture;
  QList<QJsonObject> requests() {
    QList<QJsonObject> out;
    QFile log(fixture.filePath("requests.jsonl"));
    if (!log.open(QIODevice::ReadOnly)) return out;
    for (const auto &line : log.readAll().split('\n'))
      if (!line.isEmpty()) out << QJsonDocument::fromJson(line).object();
    return out;
  }
  QStringList args(const QJsonObject &request) {
    QStringList out;
    for (const auto &v : request.value("args").toArray()) out << v.toString();
    return out;
  }
  const QString wifi = "33333333-3333-4333-8333-333333333333";
  const QString key1 = "yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=", key2 = "xTIBA5rboUvnH4htodjb6e697QjLERt1NAB4mZqp8Dg=";

private Q_SLOTS:
  void initTestCase() {
    QVERIFY(fixture.isValid());
    QVERIFY(QFile::copy(QStringLiteral(SETTINGS_FIXTURE), fixture.filePath("nmcli")));
    QVERIFY(QFile::setPermissions(fixture.filePath("nmcli"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
  }
  void init() { QFile::remove(fixture.filePath("requests.jsonl")); }

  void parse() {
    const auto map = Network::parseShow("connection.id:Lab\\:deck\nipv4.dns:1.1.1.1,9.9.9.9\nipv4.gateway:--\n"
                                        "IP4.ADDRESS[1]:10.0.0.2/24\nIP4.ADDRESS[2]:10.0.0.3/24\nGENERAL.HWADDR:AA\\:BB\n");
    QCOMPARE(map.value("connection.id").toString(), QString("Lab:deck"));
    QCOMPARE(map.value("ipv4.gateway").toString(), QString());
    QCOMPARE(map.value("IP4.ADDRESS").toStringList(), (QStringList{"10.0.0.2/24", "10.0.0.3/24"}));
    QCOMPARE(map.value("GENERAL.HWADDR").toString(), QString("AA:BB"));
  }

  void values() {
    QCOMPARE(Network::checked("ipv4.method", "manual"), QString("manual"));
    QVERIFY(Network::checked("ipv4.method", "dhcp").isEmpty());
    QCOMPARE(Network::checked("ipv4.addresses", "10.0.0.2/24 10.0.0.3/24"), QString("10.0.0.2/24,10.0.0.3/24"));
    QVERIFY(Network::checked("ipv4.addresses", "300.0.0.1/24").isEmpty());
    QVERIFY(Network::checked("ipv4.addresses", "10.0.0.2").isEmpty());
    QCOMPARE(Network::checked("ipv4.gateway", ""), QString(" "));            // unset
    QCOMPARE(Network::checked("ipv6.dns", "2606:4700:4700::1111"), QString("2606:4700:4700::1111"));
    QVERIFY(Network::checked("ipv6.dns", "1.1.1.1").isEmpty());
    QCOMPARE(Network::checked("ipv4.dns-search", "lab.example, corp.example"), QString("lab.example,corp.example"));
    QCOMPARE(Network::checked("ipv4.routes", "10.10.0.0/16 192.168.1.1 50"), QString("10.10.0.0/16 192.168.1.1 50"));
    QVERIFY(Network::checked("ipv4.routes", "10.10.0.0/16 gateway").isEmpty());
    QCOMPARE(Network::checked("connection.autoconnect", true), QString("yes"));
    QCOMPARE(Network::checked("connection.metered", "yes"), QString("yes"));
    QCOMPARE(Network::checked("802-11-wireless.cloned-mac-address", "random"), QString("random"));
    QCOMPARE(Network::checked("802-11-wireless.bssid", "aa:bb:cc:dd:ee:ff"), QString("AA:BB:CC:DD:EE:FF"));
    QVERIFY(Network::checked("802-11-wireless.bssid", "aa:bb").isEmpty());
    QCOMPARE(Network::checked("802-3-ethernet.mtu", "auto"), QString("0"));
    QVERIFY(Network::checked("802-3-ethernet.mtu", "70000").isEmpty());
    QVERIFY(Network::checked("connection.id", "two\nlines").isEmpty());
    QVERIFY(Network::checked("connection.type", "vpn").isEmpty());          // not a key this page changes
    QVERIFY(Network::checked("802-1x.ca-cert", "/nonexistent/ca.pem").isEmpty());
  }

  void profileInFull() {
    Network network(nullptr, fixture.path());
    network.open(wifi);
    QTRY_VERIFY(network.profile().value("available").toBool());
    const auto settings = network.profile().value("settings").toMap();
    QCOMPARE(settings.value("connection.id").toString(), QString("Lab:deck"));
    QCOMPARE(settings.value("ipv4.method").toString(), QString("auto"));
    QCOMPARE(settings.value("IP4.DNS").toStringList(), (QStringList{"192.168.1.1", "9.9.9.9"}));
    QVERIFY(network.profile().value("active").toBool());
    QTRY_COMPARE(network.profile().value("device").toMap().value("GENERAL.HWADDR").toString(), QString("AA:BB:CC:00:11:22"));
    network.close();
    QVERIFY(network.profile().isEmpty());
  }

  void changesCheckedAndApplied() {
    Network network(nullptr, fixture.path());
    network.open(wifi);
    QTRY_VERIFY(network.profile().value("active").toBool());
    // one bad value: nothing is run
    network.set(wifi, {{"ipv4.method", "manual"}, {"ipv4.addresses", "300.1.1.1/24"}});
    QCOMPARE(network.message(), QString("networkInvalid:ipv4.addresses"));
    for (const auto &r : requests()) QVERIFY(!args(r).contains("modify"));
    network.set(wifi, {{"ipv4.method", "manual"}, {"ipv4.addresses", "192.168.1.50/24"}, {"ipv4.gateway", "192.168.1.1"},
                       {"ipv4.dns", "1.1.1.1 9.9.9.9"}, {"connection.metered", "yes"}, {"ipv4.never-default", false}});
    QVERIFY(network.busy());
    QTRY_VERIFY(!network.busy());
    QCOMPARE(network.message(), QString("networkSaved"));
    QStringList modify, reapply;
    for (const auto &r : requests()) {
      const auto a = args(r);
      if (a.mid(0, 2) == QStringList{"connection", "modify"}) modify = a;
      if (a.mid(0, 2) == QStringList{"device", "reapply"}) reapply = a;
    }
    QVERIFY(modify.contains("ipv4.dns"));
    QCOMPARE(modify.value(modify.indexOf("ipv4.dns") + 1), QString("1.1.1.1,9.9.9.9"));
    QCOMPARE(modify.value(modify.indexOf("ipv4.never-default") + 1), QString("no"));
    QCOMPARE(reapply, (QStringList{"device", "reapply", "wlan0"}));     // connected: at once
  }

  void savedPassword() {
    Network network(nullptr, fixture.path());
    network.revealSecret(wifi);                  // not the open profile: nothing
    QTest::qWait(200);
    QVERIFY(network.secret().isEmpty());
    network.open(wifi);
    QTRY_VERIFY(network.profile().value("available").toBool());
    network.revealSecret(wifi);
    QTRY_COMPARE(network.secret(), QString("deck-password"));
    network.close();
    QVERIFY(network.secret().isEmpty());
  }

  void enterprise() {
    Network network(nullptr, fixture.path());
    network.connectEnterprise({{"ssid", "Campus"}, {"device", "wlan0"}, {"eap", "peap"}, {"identity", "student"}});
    QCOMPARE(network.message(), QString("settingsInvalidInput"));       // no password for PEAP
    network.connectEnterprise({{"ssid", "Campus"}, {"device", "wlan0"}, {"eap", "peap"}, {"identity", "student"},
                               {"anonymous", "anonymous@campus.example"}, {"password", "s3cret pass"}, {"domain", "radius.campus.example"}});
    QTRY_VERIFY(!network.busy());
    QCOMPARE(network.message(), QString("networkConnected"));
    QStringList add, up;
    QString upInput;
    for (const auto &r : requests()) {
      const auto a = args(r);
      if (a.mid(0, 2) == QStringList{"connection", "add"}) add = a;
      if (a.contains("up")) { up = a; upInput = r.value("input").toString(); }
    }
    QCOMPARE(add.value(add.indexOf("802-1x.eap") + 1), QString("peap"));
    QCOMPARE(add.value(add.indexOf("802-1x.phase2-auth") + 1), QString("mschapv2"));
    QCOMPARE(add.value(add.indexOf("802-1x.system-ca-certs") + 1), QString("yes"));    // no CA: the system's
    QVERIFY(!add.join(' ').contains("s3cret"));                                       // never on a command line
    QVERIFY(up.contains("55555555-5555-4555-8555-555555555555") && up.contains("/dev/stdin"));
    QCOMPARE(upInput, QString("802-1x.password:s3cret pass\n"));
  }

  void wireGuard() {
    const QVariantMap form{{"name", "Office"}, {"privateKey", key1}, {"addresses", "10.8.0.2/32, fd00::2/128"}, {"dns", "10.8.0.1"},
                           {"publicKey", key2}, {"endpoint", "vpn.example.org:51820"}, {"keepalive", "25"}};
    const auto conf = Network::wireGuardConfig(form);
    QVERIFY(conf.contains("PrivateKey = " + key1));
    QVERIFY(conf.contains("AllowedIPs = 0.0.0.0/0, ::/0"));
    QVERIFY(conf.contains("PersistentKeepalive = 25"));
    auto bad = form;
    bad["publicKey"] = "not a key";
    QVERIFY(Network::wireGuardConfig(bad).isEmpty());
    bad = form;
    bad["endpoint"] = "vpn.example.org";
    QVERIFY(Network::wireGuardConfig(bad).isEmpty());
    Network network(nullptr, fixture.path());
    network.addWireGuard(form);
    QTRY_VERIFY(!network.busy());
    QCOMPARE(network.message(), QString("networkVpnAdded"));
    QString file;
    QStringList rename;
    for (const auto &r : requests()) {
      const auto a = args(r);
      if (a.contains("import")) file = a.value(a.indexOf("file") + 1);
      if (a.contains("connection.id")) rename = a;
    }
    QVERIFY(file.endsWith("/wg-office.conf"));
    QVERIFY(!QFile::exists(file));                    // the private key does not stay on disk
    QCOMPARE(rename.value(rename.indexOf("connection.id") + 1), QString("Office"));
  }

  void networkingAndProxy() {
    Network network(nullptr, fixture.path());
    network.setNetworking(false);
    QTRY_VERIFY(!network.busy());
    bool off = false;
    for (const auto &r : requests()) off = off || args(r) == QStringList{"networking", "off"};
    QVERIFY(off);
    const auto env = Network::proxyVariables({{"mode", "manual"}, {"http", "proxy.lan"}, {"httpPort", 3128},
                                              {"socks", "::1"}, {"socksPort", 1080}, {"ignore", "localhost, 10.0.0.0/8"}});
    QCOMPARE(env.value("http_proxy"), QString("http://proxy.lan:3128/"));
    QCOMPARE(env.value("https_proxy"), QString("http://proxy.lan:3128/"));
    QCOMPARE(env.value("all_proxy"), QString("socks5://[::1]:1080/"));
    QCOMPARE(env.value("NO_PROXY"), QString("localhost,10.0.0.0/8"));
    QVERIFY(Network::proxyVariables({{"mode", "none"}, {"http", "proxy.lan"}, {"httpPort", 3128}}).isEmpty());
  }

  void proxySettings() {
    // GNOME's proxy settings, in memory (never the person's own)
    qputenv("GSETTINGS_BACKEND", "memory");
    Network network(nullptr, fixture.path());
    if (!network.proxy().value("available").toBool()) QSKIP("no org.gnome.system.proxy schema here");
    network.setProxy({{"mode", "manual"}, {"http", "bad host!"}, {"httpPort", 3128}});
    QCOMPARE(network.message(), QString("settingsInvalidInput"));
    network.setProxy({{"mode", "manual"}, {"http", "proxy.lan"}, {"httpPort", 3128}, {"ignore", "localhost"}});
    QCOMPARE(network.proxy().value("mode").toString(), QString("manual"));
    QCOMPARE(network.proxy().value("http").toString(), QString("proxy.lan"));
    QCOMPARE(network.proxyEnvironment().value("http_proxy"), QString("http://proxy.lan:3128/"));
    network.setProxy({{"mode", "none"}});
    QVERIFY(network.proxyEnvironment().isEmpty());
  }
};

QTEST_GUILESS_MAIN(NetworkTest)
#include "network_test.moc"
