#include "devices.h"
#include "notifications.h"
#include "stableorder.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

class DevicesTest : public QObject {
  Q_OBJECT
  QTemporaryDir fixture;
  QList<QVariantMap> requests() {
    QFile f(fixture.filePath("requests.jsonl"));
    QList<QVariantMap> result;
    if (!f.open(QIODevice::ReadOnly)) return result;
    for (const auto &line : f.readAll().split('\n')) if (!line.isEmpty()) result << QJsonDocument::fromJson(line).object().toVariantMap();
    return result;
  }
private Q_SLOTS:
  // found networks and devices stay where they are on screen: new ones below, gone ones leave,
  // the group (connected / paired) first; a fresh order only when asked (an empty order)
  void stableOrder() {
    QStringList order;
    auto row = [](const QString &k, int signal, bool top = false) { return QVariant(QVariantMap{{"k", k}, {"signal", signal}, {"top", top}}); };
    auto keys = [](const QVariantList &rows) { QStringList out; for (const auto &r : rows) out << r.toMap()["k"].toString(); return out; };
    const auto key = [](const QVariantMap &m) { return m["k"].toString(); };
    const auto group = [](const QVariantMap &m) { return m["top"].toBool() ? 0 : 1; };
    QCOMPARE(keys(::stableOrder(order, {row("a", 90), row("b", 60), row("c", 30)}, key, group)), (QStringList{"a", "b", "c"}));
    // c got stronger, d appeared at the top of the ranking: a and b do not move, d goes below
    QCOMPARE(keys(::stableOrder(order, {row("c", 95), row("d", 92), row("a", 50), row("b", 40)}, key, group)), (QStringList{"a", "b", "c", "d"}));
    // b gone; c connected (the person's own action): first
    QCOMPARE(keys(::stableOrder(order, {row("c", 95, true), row("d", 92), row("a", 50)}, key, group)), (QStringList{"c", "a", "d"}));
    order.clear();                   // "Search": by the ranking again
    QCOMPARE(keys(::stableOrder(order, {row("d", 92), row("a", 50), row("c", 95, true)}, key, group)), (QStringList{"c", "d", "a"}));
  }
  // programs bound to an output: moved there when it is present and they are elsewhere
  void audioRoutes() {
    const QVariantList sinks{QVariantMap{{"name", "speaker"}}, QVariantMap{{"name", "bluez_output.AA"}}};
    const QVariantList streams{QVariantMap{{"index", 7}, {"name", "mpv"}, {"sink", "bluez_output.AA"}},
                               QVariantMap{{"index", 8}, {"name", "Firefox"}, {"sink", "bluez_output.AA"}},
                               QVariantMap{{"index", 9}, {"name", "Telegram"}, {"sink", "speaker"}}};
    const QVariantMap routes{{"Firefox", "speaker"}, {"Telegram", "usb_dac"}, {"mpv", "bluez_output.AA"}};
    // Firefox goes to the speaker; mpv is where it belongs; Telegram's DAC is not connected now
    QCOMPARE(Devices::routeMoves(streams, sinks, routes), (QList<QPair<int, QString>>{{8, "speaker"}}));
    QVERIFY(Devices::routeMoves(streams, sinks, {}).isEmpty());
  }
  void initTestCase() {
    QVERIFY(fixture.isValid());
    const QString source = QStringLiteral(SETTINGS_FIXTURE);
    for (const auto &name : {"nmcli", "pactl", "niri"}) {
      QVERIFY(QFile::copy(source, fixture.filePath(name)));
      QVERIFY(QFile::setPermissions(fixture.filePath(name), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    }
  }
  void init() {
    QTest::failOnWarning();
    QFile::remove(fixture.filePath("requests.jsonl"));
    QFile::remove(fixture.filePath("fail-up"));
    QFile::remove(fixture.filePath("fail-output"));
    QFile::remove(fixture.filePath("slow-up"));
    QFile::remove(fixture.filePath("fail-secrets"));
  }
  // An action holds its own target only: a slow connection leaves the other buttons working; a
  // second press on it is answered (performed "busy" + a message), never dropped in silence
  void actionsPerTarget() {
    Devices devices(nullptr, fixture.path()); devices.refresh("network");
    QTRY_VERIFY(!devices.data()["network"].toMap()["loading"].toBool());
    QFile slow(fixture.filePath("slow-up")); QVERIFY(slow.open(QIODevice::WriteOnly)); slow.close();
    QSignalSpy performed(&devices, &Devices::performed);
    const QString wifi = "33333333-3333-4333-8333-333333333333";
    devices.perform("connectionUp", {{"id", wifi}});
    QCOMPARE(performed.last()[0].toString(), wifi);
    QCOMPARE(performed.last()[1].toString(), QString("started"));
    QVERIFY(devices.busy());
    QCOMPARE(devices.pending().value(wifi).toString(), QString("connectionUp"));
    devices.perform("connectionUp", {{"id", wifi}});
    QCOMPARE(performed.last()[1].toString(), QString("busy"));
    QCOMPARE(devices.message(), QString("settingsBusyItem"));
    devices.perform("wifiPower", {{"enabled", true}});          // another target: at once
    QCOMPARE(performed.last()[1].toString(), QString("started"));
    QVERIFY(devices.pending().contains("wifiPower"));
    devices.perform("connectionUp", {{"id", "not-a-uuid"}});
    QCOMPARE(performed.last()[1].toString(), QString("invalid"));
    QTRY_VERIFY_WITH_TIMEOUT(!devices.busy(), 8000);
    QVERIFY(devices.pending().isEmpty());
  }
  // a saved network whose password no longer works: said so, and the page can ask for it again
  void wrongSavedPassword() {
    Devices devices(nullptr, fixture.path()); devices.refresh("network");
    QTRY_VERIFY(!devices.data()["network"].toMap()["loading"].toBool());
    QFile fail(fixture.filePath("fail-secrets")); QVERIFY(fail.open(QIODevice::WriteOnly)); fail.close();
    const QString wifi = "33333333-3333-4333-8333-333333333333";
    devices.perform("connectionUp", {{"id", wifi}});
    QTRY_VERIFY(!devices.busy());
    QCOMPARE(devices.message(), QString("networkWrongPassword"));
    QCOMPARE(devices.failure().value("id").toString(), wifi);
    QCOMPARE(devices.failure().value("action").toString(), QString("connectionUp"));
    // entered again (by standard input, never on the command line): a success clears the failure
    QFile::remove(fixture.filePath("fail-secrets"));
    devices.perform("connectionUp", {{"id", wifi}, {"password", "new pass 123"}, {"secretKey", "802-11-wireless-security.psk"}});
    QTRY_VERIFY(!devices.busy());
    QVERIFY(devices.failure().isEmpty());
    const auto last = requests().last();
    QVERIFY(last["args"].toStringList().contains("/dev/stdin"));
    QVERIFY(!last["args"].toStringList().join(' ').contains("new pass"));
    QCOMPARE(last["input"].toString(), QString("802-11-wireless-security.psk:new pass 123\n"));
  }
  void errorReasons() {
    QCOMPARE(Devices::errorKey("Error: Connection activation failed: Secrets were required, but not provided."), QString("networkWrongPassword"));
    QCOMPARE(Devices::errorKey("Error: Connection activation failed: The Wi-Fi network could not be found"), QString("networkNotFound"));
    QCOMPARE(Devices::errorKey("Error: Timeout expired (50 seconds)"), QString("networkTimeout"));
    QCOMPARE(Devices::errorKey("Error: Connection activation failed: IP configuration could not be reserved (no available address, timeout, etc.)."), QString("networkNoAddress"));
    QCOMPARE(Devices::errorKey("Error: Connection activation failed: No suitable device found for this connection"), QString("networkDeviceUnavailable"));
    QCOMPARE(Devices::errorKey("org.freedesktop.NetworkManager.PermissionDenied Not authorized to control networking."), QString("settingsPermission"));
    QCOMPARE(Devices::errorKey("something else"), QString("settingsActionFailed"));
    QCOMPARE(Devices::actionKey("bluetoothConnect", {{"id", "/org/bluez/hci0/dev_X"}}), QString("/org/bluez/hci0/dev_X"));
    QCOMPARE(Devices::actionKey("deviceConnect", {{"device", "eth0"}}), QString("eth0"));
    QCOMPARE(Devices::actionKey("wifiPower", {{"enabled", true}}), QString("wifiPower"));
  }
  void escapedFieldsAndAudio() {
    const auto rows = Devices::parseRows("*:Lab\\:deck:AA\\:BB:82:WPA2:wlan0\n:Back\\\\slash:CC:35:WPA3:wlan0\n");
    QCOMPARE(rows.size(), 2); QCOMPARE(rows[0].size(), 6);
    QCOMPARE(rows[0][1], "Lab:deck"); QCOMPARE(rows[0][2], "AA:BB");
    QCOMPARE(rows[1][1], "Back\\slash");
    QVERIFY(!Devices::validSecret("line\ninjection"));
    QVERIFY(!Devices::validSecret(QString("abc") + QChar(0)));
    QVERIFY(Devices::validSecret("spaces : $() ` ; back\\slash"));
    const auto audio = Devices::parseAudio(R"([{"name":"speaker","volume":{"left":{"value":32768},"right":{"value":65536}},"mute":false}])", "speaker");
    QCOMPARE(audio.size(), 1); QCOMPARE(audio[0].toMap()["volume"].toInt(), 75);
    QVERIFY(audio[0].toMap()["default"].toBool());
    const auto sources = Devices::parseAudio(R"([{"name":"out.monitor","properties":{"device.class":"monitor"}},
                                                 {"name":"mic","properties":{"device.class":"sound"}}])", "mic");
    QCOMPARE(sources.size(), 1); QCOMPARE(sources[0].toMap()["name"].toString(), "mic");
    auto mount = [](const QString &path, const QString &device, const QString &type) {
      return QVariantMap{{"path", path}, {"device", device}, {"type", type}, {"total", 1e9}, {"free", 5e8}};
    };
    const auto volumes = Devices::userVolumes({mount("/run", "tmpfs", "tmpfs"), mount("/boot", "/dev/sda1", "vfat"),
                                               mount("/home", "/dev/sda2", "btrfs"), mount("/", "/dev/sda2", "btrfs"),
                                               mount("/vendor", "/dev/sda5", "ext4"), mount("/run/media/u/CARD", "/dev/mmcblk1p1", "exfat"),
                                               mount("/mnt/data", "/dev/sdb1", "ext4")});
    QCOMPARE(volumes.size(), 3);
    QCOMPARE(volumes[0].toMap()["path"].toString(), "/");
    QVERIFY(volumes[0].toMap()["internal"].toBool());
    QCOMPARE(volumes[1].toMap()["path"].toString(), "/run/media/u/CARD");
    QCOMPARE(volumes[2].toMap()["path"].toString(), "/mnt/data");
  }
  void dualSimTopology() {
    DBusObjects tree;
    const QString modem = "/org/freedesktop/ModemManager1/Modem/0";
    const QString first = "/org/freedesktop/ModemManager1/SIM/0", second = "/org/freedesktop/ModemManager1/SIM/1";
    const auto path = [](const QString &s) { return QVariant::fromValue(QDBusObjectPath(s)); };
    tree[QDBusObjectPath(modem)]["org.freedesktop.ModemManager1.Modem"] = {
      {"Model", "Dual SIM"}, {"Sim", path(first)}, {"PrimarySimSlot", uint(1)}, {"State", 11},
      {"SimSlots", QVariant::fromValue(QList<QDBusObjectPath>{QDBusObjectPath(first), QDBusObjectPath(second)})}};
    tree[QDBusObjectPath(first)]["org.freedesktop.ModemManager1.Sim"] = {{"OperatorName", "Operator A"}, {"SimIdentifier", "test-0001"}};
    tree[QDBusObjectPath(second)]["org.freedesktop.ModemManager1.Sim"] = {{"OperatorName", "Operator B"}, {"SimIdentifier", "test-0002"}};
    auto result = Devices::decodeMobile(tree);
    auto sims = result["sims"].toList();
    QCOMPARE(result["modems"].toList().size(), 1); QCOMPARE(sims.size(), 2);
    QVERIFY(sims[0].toMap()["active"].toBool()); QVERIFY(!sims[1].toMap()["active"].toBool());
    QVERIFY(sims[1].toMap()["canSwitch"].toBool()); QCOMPARE(sims[1].toMap()["suffix"].toString(), "0002");
    tree[QDBusObjectPath(modem)]["org.freedesktop.ModemManager1.Modem"]["Sim"] = path(second);
    tree[QDBusObjectPath(modem)]["org.freedesktop.ModemManager1.Modem"]["PrimarySimSlot"] = uint(2);
    sims = Devices::decodeMobile(tree)["sims"].toList();
    QVERIFY(sims[1].toMap()["active"].toBool()); QVERIFY(!sims[1].toMap()["canSwitch"].toBool());
    tree[QDBusObjectPath("/org/freedesktop/ModemManager1/Modem/1")]["org.freedesktop.ModemManager1.Modem"] = {
      {"Model", "Second modem"}, {"Sim", path("/org/freedesktop/ModemManager1/SIM/2")}, {"PrimarySimSlot", uint(1)}};
    result = Devices::decodeMobile(tree);
    QCOMPARE(result["modems"].toList().size(), 2); QCOMPARE(result["sims"].toList().size(), 3);
    QVERIFY(!result["sims"].toList()[2].toMap()["canSwitch"].toBool());
  }
  void asynchronousCommandsAndSecrets() {
    Devices devices(nullptr, fixture.path());
    devices.refresh("network");
    QTRY_VERIFY(!devices.data()["network"].toMap()["loading"].toBool());
    QVERIFY(devices.data()["network"].toMap()["available"].toBool());
    QCOMPARE(devices.data()["network"].toMap()["networks"].toList()[0].toMap()["ssid"].toString(), "Lab:deck");
    QSignalSpy done(&devices, &Devices::actionFinished);
    const QString password = "test : $() ` ; secret";
    devices.perform("connectionUp", {{"id", "33333333-3333-4333-8333-333333333333"}, {"password", password}, {"secretKey", "802-11-wireless-security.psk"}});
    QTRY_COMPARE(done.size(), 1);
    QVERIFY(done[0][0].toBool());
    bool found = false;
    for (const auto &request : requests()) {
      const auto args = request["args"].toStringList();
      QVERIFY(!args.join(' ').contains(password));
      if (args.contains("up")) {
        found = true; QVERIFY(args.contains("/dev/stdin"));
        QCOMPARE(request["input"].toString(), "802-11-wireless-security.psk:" + password + '\n');
      }
    }
    QVERIFY(found);
    devices.perform("connectionDelete", {{"id", "bad-id"}});
    QCOMPARE(devices.message(), "settingsInvalidInput");
    devices.perform("connectionUp", {{"id", "33333333-3333-4333-8333-333333333333"}, {"password", "newline\nsecret"}, {"secretKey", "802-11-wireless-security.psk"}});
    QCOMPARE(devices.message(), "settingsInvalidInput");
    QVERIFY(!devices.busy());
  }
  void dataSimSwitchPreservesOldConnectionOnFailure() {
    Devices devices(nullptr, fixture.path()); devices.refresh("network");
    QTRY_VERIFY(!devices.data()["network"].toMap()["loading"].toBool());
    QFile fail(fixture.filePath("fail-up")); QVERIFY(fail.open(QIODevice::WriteOnly)); fail.close();
    QSignalSpy done(&devices, &Devices::actionFinished);
    devices.perform("mobileUse", {{"id", "22222222-2222-4222-8222-222222222222"}});
    QTRY_COMPARE(done.size(), 1); QVERIFY(!done[0][0].toBool());
    for (const auto &r : requests()) QVERIFY(!r["args"].toStringList().contains("down"));
    QFile::remove(fixture.filePath("fail-up"));
    devices.perform("mobileUse", {{"id", "22222222-2222-4222-8222-222222222222"}});
    QTRY_COMPARE(done.size(), 2); QVERIFY(done[1][0].toBool());
    const auto log = requests(); int upIndex = -1, downIndex = -1;
    for (int i = 0; i < log.size(); ++i) {
      const auto args = log[i]["args"].toStringList();
      if (args.contains("up")) upIndex = i;
      if (args.contains("down")) { downIndex = i; QVERIFY(args.contains("11111111-1111-4111-8111-111111111111")); }
    }
    QVERIFY(upIndex >= 0 && downIndex > upIndex);
  }
  void displayTrialRevertsAndValidates() {
    Devices devices(nullptr, fixture.path()); devices.setCompositor("test-socket"); devices.refresh("display");
    QTRY_VERIFY(!devices.data()["display"].toMap()["loading"].toBool());
    devices.perform("outputChange", {{"id", "winit"}, {"setting", "transform"}, {"value", "90"}});
    QTRY_VERIFY(!devices.displayTrial().isEmpty());
    QCOMPARE(devices.displayTrial()["previous"].toString(), "normal");
    devices.confirmDisplay(false);
    QTRY_VERIFY(!devices.busy());
    bool reverted = false;
    for (const auto &r : requests()) if (r["args"].toStringList() == QStringList{"msg", "output", "winit", "transform", "normal"}) reverted = true;
    QVERIFY(reverted);
    devices.perform("outputChange", {{"id", "winit"}, {"setting", "scale"}, {"value", "0.01"}});
    QCOMPARE(devices.message(), "settingsInvalidInput");
  }
  void displayTrialKeepFailureAndTimeout() {
    Devices devices(nullptr, fixture.path());
    devices.setCompositor("test-socket"); devices.refresh("display");
    QTRY_VERIFY(!devices.data()["display"].toMap()["loading"].toBool());
    QSignalSpy done(&devices, &Devices::actionFinished);
    const QVariantMap change{{"id", "winit"}, {"setting", "scale"}, {"value", "1.5"}};
    devices.perform("outputChange", change);
    QTRY_VERIFY(!devices.displayTrial().isEmpty());
    QCOMPARE(devices.displayTrial()["previous"].toString(), "2");
    // Unrelated mutations cannot run while the display awaits confirmation.
    devices.perform("wifiPower", {{"enabled", false}});
    devices.confirmDisplay(true);
    QCOMPARE(done.size(), 1); QVERIFY(done[0][0].toBool());
    QVERIFY(devices.displayTrial().isEmpty());
    for (const auto &r : requests()) {
      QVERIFY(!r["args"].toStringList().contains("radio"));
      QVERIFY(r["args"].toStringList() != (QStringList{"msg", "output", "winit", "scale", "2"}));
    }
    QFile fail(fixture.filePath("fail-output")); QVERIFY(fail.open(QIODevice::WriteOnly)); fail.close();
    devices.perform("outputChange", change);
    QTRY_COMPARE(done.size(), 2); QVERIFY(!done[1][0].toBool());
    QVERIFY(devices.displayTrial().isEmpty()); QVERIFY(!devices.busy());
    QFile::remove(fixture.filePath("fail-output"));
    devices.perform("outputChange", change);
    QTRY_VERIFY(!devices.displayTrial().isEmpty());
    // Exercise the actual countdown, including the asynchronous rollback.
    QTRY_COMPARE_WITH_TIMEOUT(done.size(), 3, 18000);
    QVERIFY(done[2][0].toBool());
    QVERIFY(devices.displayTrial().isEmpty()); QVERIFY(!devices.busy());
    bool reverted = false;
    for (const auto &r : requests())
      if (r["args"].toStringList() == (QStringList{"msg", "output", "winit", "scale", "2"})) reverted = true;
    QVERIFY(reverted);
  }
  void missingToolsAndInvalidTargets() {
    QTemporaryDir empty;
    Devices devices(nullptr, empty.path());
    devices.refresh("network");
    QVERIFY(!devices.data()["network"].toMap()["available"].toBool());
    QVERIFY(!devices.data()["network"].toMap()["loading"].toBool());
    QCOMPARE(devices.data()["network"].toMap()["status"].toString(), "settingsToolMissing");
    QSignalSpy done(&devices, &Devices::actionFinished);
    devices.perform("scanWifi");
    QCOMPARE(done.size(), 1); QVERIFY(!done[0][0].toBool()); QVERIFY(!devices.busy());
    for (const auto &action : {"simSlot", "simPin", "bluetoothPair", "connectionDelete", "outputChange"}) {
      devices.perform(action, {{"id", "missing"}});
      QCOMPARE(devices.message(), "settingsInvalidInput");
      QVERIFY(!devices.busy());
    }
    QCOMPARE(done.size(), 1);
  }
  void notificationsLifecycle() {
    Notifications n;
    n.setQuiet(false); n.clear(); n.setBlocked("Test app", false);
    QSignalSpy closed(&n, &Notifications::NotificationClosed), invoked(&n, &Notifications::ActionInvoked);
    const uint id = n.Notify("Test app", 0, {}, "Summary", "<b>literal body</b>", {"open", "Open"}, {}, 0);
    QCOMPARE(n.unread(), 1); QVERIFY(!n.banner().isEmpty());
    n.setQuiet(true); QVERIFY(n.banner().isEmpty());
    n.setQuiet(false); n.setBlocked("Test app", true); QVERIFY(n.banner().isEmpty());
    n.setBlocked("Test app", false);
    QCOMPARE(n.Notify("Test app", id, {}, "Updated", "body", {"open", "Open"}, {}, 0), id);
    QCOMPARE(n.history().size(), 1);
    n.markRead(); QCOMPARE(n.unread(), 0);
    n.invoke(id, "unregistered"); QVERIFY(invoked.isEmpty());
    n.invoke(id, "open"); QCOMPARE(invoked.size(), 1); QVERIFY(n.history().isEmpty());
    QCOMPARE(closed.size(), 1);
    for (int i = 0; i < 110; ++i) n.Notify("Test app", 0, {}, QString::number(i), {}, {}, {}, 0);
    QCOMPARE(n.history().size(), 100); n.clear(); QCOMPARE(n.unread(), 0);
  }
};
int main(int argc, char **argv) {
  QTemporaryDir settings;
  qputenv("XDG_CONFIG_HOME", settings.path().toUtf8());
  QCoreApplication app(argc, argv);
  app.setOrganizationName("FieldSignalTests"); app.setApplicationName("Devices");
  DevicesTest test; return QTest::qExec(&test, argc, argv);
}
#include "devices_test.moc"
