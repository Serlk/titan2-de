// Bluetooth through BluezQt against a fake BlueZ on the session bus (tests/fixtures/fakebluez.py,
// BluezQt's own test mode): the state Settings and the panel show, pairing through the agent,
// the agent refusing what the person did not start, a paired device asking to connect, the
// search's sleep lease.
#include "bluetooth.h"
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusReply>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

namespace BluezQt {
void bluezqt_initFakeBluezTestRun();   // exported by BluezQt for its own tests
}

namespace {
const QString buds = "/org/bluez/hci0/dev_11_11_11_11_11_11";
const QString phone = "/org/bluez/hci0/dev_22_22_22_22_22_22";
const QString keys = "/org/bluez/hci0/dev_33_33_33_33_33_33";
const QString hci0 = "/org/bluez/hci0";
QVariantMap device(const Bluetooth &bt, const QString &path) {
  for (const auto &v : bt.data().value("devices").toList()) if (v.toMap().value("path") == path) return v.toMap();
  return {};
}
}

class BluetoothTest : public QObject {
  Q_OBJECT
  QProcess m_fake;
  QStringList calls() {
    QDBusInterface control("org.kde.bluezqt.fakebluez", "/org/fieldsignal/FakeBluez", "org.fieldsignal.FakeBluez");
    QDBusReply<QStringList> reply = control.call("Calls");
    return reply.value();
  }
  void ask(const QString &method, const QVariantList &args) {
    QDBusInterface control("org.kde.bluezqt.fakebluez", "/org/fieldsignal/FakeBluez", "org.fieldsignal.FakeBluez");
    control.callWithArgumentList(QDBus::NoBlock, method, args);
  }
  struct Result { bool done = false, ok = false; QString error; };
  Bluetooth::Done into(Result &r) { return [&r](bool ok, const QString &error) { r = {true, ok, error}; }; }

private Q_SLOTS:
  void initTestCase() {
    if (QProcess::execute("python3", {"-c", "import dbus, dbus.mainloop.glib; from gi.repository import GLib"}) != 0)
      QSKIP("python3 with dbus-python and GObject is needed for the fake BlueZ");
    m_fake.setProcessChannelMode(QProcess::ForwardedChannels);
    m_fake.start("python3", {FAKE_BLUEZ});
    QTRY_VERIFY_WITH_TIMEOUT(QDBusConnection::sessionBus().interface()->isServiceRegistered("org.kde.bluezqt.fakebluez"), 10000);
    BluezQt::bluezqt_initFakeBluezTestRun();
  }
  void cleanupTestCase() {
    m_fake.kill();
    m_fake.waitForFinished();
  }

  void state() {
    Bluetooth bt;
    QTRY_VERIFY(bt.data().value("available").toBool());
    const auto data = bt.data();
    QCOMPARE(data.value("status").toString(), QString("settingsReady"));
    const auto adapters = data.value("adapters").toList();
    QCOMPARE(adapters.size(), 1);
    QCOMPARE(adapters[0].toMap().value("path").toString(), hci0);
    QCOMPARE(adapters[0].toMap().value("name").toString(), QString("Titan"));
    QVERIFY(adapters[0].toMap().value("powered").toBool());
    QCOMPARE(data.value("devices").toList().size(), 3);
    const auto headphones = device(bt, buds);
    QCOMPARE(headphones.value("name").toString(), QString("Buds"));
    QCOMPARE(headphones.value("icon").toString(), QString("audio-headphones"));
    QCOMPARE(headphones.value("battery").toInt(), 70);
    QCOMPARE(headphones.value("adapter").toString(), hci0);
    QVERIFY(!headphones.value("paired").toBool());
    QCOMPARE(device(bt, phone).value("battery").toInt(), -1);
    // the battery's level follows (the panel's pictogram)
    QSignalSpy changed(&bt, &Bluetooth::changed);
    ask("SetBattery", {QVariant::fromValue(QDBusObjectPath(buds)), QVariant::fromValue(uchar(15))});
    QTRY_COMPARE(device(bt, buds).value("battery").toInt(), 15);
    QTRY_VERIFY(changed.count() > 0);   // (a moment later: changes are gathered)
  }

  void pairConfirmed() {
    Bluetooth bt;
    QTRY_VERIFY(bt.data().value("available").toBool());
    Result result;
    bt.perform("bluetoothPair", buds, false, into(result));
    QTRY_COMPARE(bt.prompt().value("kind").toString(), QString("confirm"));
    QCOMPARE(bt.prompt().value("value").toString(), QString("123456"));
    QCOMPARE(bt.prompt().value("device").toString(), buds);
    QVERIFY(calls().contains("RegisterAgent DisplayYesNo"));
    bt.answer(true);
    QTRY_VERIFY(result.done);
    QVERIFY(result.ok);
    QVERIFY(bt.prompt().isEmpty());
    // paired: trusted at once (headphones connect by themselves later, with sound)
    QTRY_VERIFY(calls().contains("dev_11_11_11_11_11_11 Trusted=True"));
    QTRY_VERIFY(device(bt, buds).value("paired").toBool());
    QTRY_VERIFY(device(bt, buds).value("trusted").toBool());
    // and connected, as on Android
    QTRY_VERIFY(calls().contains("Connect dev_11_11_11_11_11_11"));
    QTRY_VERIFY(device(bt, buds).value("connected").toBool());
  }

  void pairRefused() {
    Bluetooth bt;
    QTRY_VERIFY(bt.data().value("available").toBool());
    Result result;
    bt.perform("bluetoothPair", keys, false, into(result));
    QTRY_COMPARE(bt.prompt().value("kind").toString(), QString("confirm"));
    // a PIN-shaped answer to a confirmation is still just "no"
    bt.answer(false);
    QTRY_VERIFY(result.done);
    QVERIFY(!result.ok);
    QVERIFY(calls().contains("CancelPairing dev_33_33_33_33_33_33"));
    QVERIFY(!device(bt, keys).value("paired").toBool());
    QVERIFY(!calls().contains("dev_33_33_33_33_33_33 Trusted=True"));
  }

  void strangersRefused() {
    // a confirmation for a pairing the shell did not start: refused, nothing shown
    Bluetooth bt;
    QTRY_VERIFY(bt.data().value("available").toBool());
    bt.becomeDefaultAgent();
    QTRY_VERIFY(calls().contains("RequestDefaultAgent"));
    ask("AskConfirmation", {QVariant::fromValue(QDBusObjectPath(keys))});
    QTRY_VERIFY(calls().contains("confirm dev_33_33_33_33_33_33 rejected"));
    QVERIFY(bt.prompt().isEmpty());
    // a device not paired connecting a profile: refused without asking
    QSignalSpy asked(&bt, &Bluetooth::serviceRequested);
    ask("AskService", {QVariant::fromValue(QDBusObjectPath(keys)), "00001124-0000-1000-8000-00805f9b34fb"});
    QTRY_VERIFY(calls().contains("service dev_33_33_33_33_33_33 rejected"));
    QCOMPARE(asked.count(), 0);
    QVERIFY(bt.service().isEmpty());
  }

  void pairedDeviceAsks() {
    Bluetooth bt;
    bt.becomeDefaultAgent();
    QTRY_VERIFY(bt.data().value("available").toBool());
    QTRY_VERIFY(calls().count("RequestDefaultAgent") >= 2);
    QSignalSpy asked(&bt, &Bluetooth::serviceRequested);
    // the paired phone connects a profile by itself: the person is asked (a notification)
    ask("AskService", {QVariant::fromValue(QDBusObjectPath(phone)), "0000110A-0000-1000-8000-00805F9B34FB"});
    QTRY_COMPARE(asked.count(), 1);
    const auto request = bt.service();
    QCOMPARE(request.value("device").toString(), phone);
    QCOMPARE(request.value("uuid").toString(), QString("0000110a-0000-1000-8000-00805f9b34fb"));
    QCOMPARE(request.value("name").toString(), QString("Phone"));
    QCOMPARE(request.value("kind").toString(), QString("phone"));
    // "always": allowed, and trusted from now on
    bt.answerService(true, true);
    QTRY_VERIFY(calls().contains("service dev_22_22_22_22_22_22 accepted"));
    QTRY_VERIFY(calls().contains("dev_22_22_22_22_22_22 Trusted=True"));
    QVERIFY(bt.service().isEmpty());
  }

  void searchHoldsSleepLease() {
    QTemporaryDir dir;
    QLocalServer powerd;
    const auto socket = dir.filePath("powerd.sock");
    QVERIFY(powerd.listen(socket));
    qputenv("FIELD_SIGNAL_POWERD_SOCKET", socket.toUtf8());
    Bluetooth bt;
    bt.setDiscoveryTime(500);
    QTRY_VERIFY(bt.data().value("available").toBool());
    Result result;
    bt.perform("bluetoothScan", hci0, true, into(result));
    QTRY_VERIFY(result.done);
    QVERIFY(result.ok);
    QTRY_VERIFY(powerd.hasPendingConnections());
    auto *lease = powerd.nextPendingConnection();
    QTRY_VERIFY(lease->canReadLine());
    QCOMPARE(lease->readLine(), QByteArray("inhibit bt-scan field-signal\n"));
    QTRY_VERIFY(bt.data().value("adapters").toList().value(0).toMap().value("discovering").toBool());
    // a second search while one runs: "already searching"
    Result again;
    bt.perform("bluetoothScan", hci0, true, into(again));
    QVERIFY(again.done && !again.ok);
    QCOMPARE(again.error, QString("settingsDiscoveryActive"));
    // the search ends by itself, and the lease with it
    QTRY_VERIFY(calls().contains("StopDiscovery"));
    QTRY_COMPARE(lease->state(), QLocalSocket::UnconnectedState);
    QTRY_VERIFY(!bt.data().value("adapters").toList().value(0).toMap().value("discovering").toBool());
    qunsetenv("FIELD_SIGNAL_POWERD_SOCKET");
  }

  // connecting as BlueZ really answers: a page timeout once (retried), twice (said so), a device
  // connecting by itself (waited for), connected already (fine); pairing what is paired already
  void connectingForReal() {
    Bluetooth bt;
    QTRY_VERIFY(bt.data().value("available").toBool());
    ask("SetConnected", {QVariant::fromValue(QDBusObjectPath(phone)), false});
    ask("FailConnect", {QVariant::fromValue(QDBusObjectPath(phone)), QStringList{"page-timeout"}});
    Result once;
    bt.perform("bluetoothConnect", phone, false, into(once));
    QTRY_VERIFY_WITH_TIMEOUT(once.done, 8000);
    QVERIFY(once.ok);
    QCOMPARE(calls().count("Connect dev_22_22_22_22_22_22"), 2);
    ask("SetConnected", {QVariant::fromValue(QDBusObjectPath(phone)), false});
    QTRY_VERIFY(!device(bt, phone).value("connected").toBool());
    ask("FailConnect", {QVariant::fromValue(QDBusObjectPath(phone)), QStringList{"page-timeout", "page-timeout"}});
    Result twice;
    bt.perform("bluetoothConnect", phone, false, into(twice));
    QTRY_VERIFY_WITH_TIMEOUT(twice.done, 8000);
    QVERIFY(!twice.ok);
    QCOMPARE(twice.error, QString("bluetoothUnreachable"));
    ask("FailConnect", {QVariant::fromValue(QDBusObjectPath(phone)), QStringList{"in-progress"}});
    Result waiting;
    bt.perform("bluetoothConnect", phone, false, into(waiting));
    QTRY_VERIFY_WITH_TIMEOUT(waiting.done, 8000);
    QVERIFY2(waiting.ok, qPrintable(waiting.error));
    const int before = calls().count("Connect dev_22_22_22_22_22_22");
    Result already;
    bt.perform("bluetoothConnect", phone, false, into(already));
    QTRY_VERIFY(already.done);
    QVERIFY(already.ok);
    QCOMPARE(calls().count("Connect dev_22_22_22_22_22_22"), before);      // no call needed
    Result paired;
    bt.perform("bluetoothPair", phone, false, into(paired));
    QTRY_VERIFY(paired.done);
    QVERIFY(paired.ok);
  }

  void actions() {
    Bluetooth bt;
    QTRY_VERIFY(bt.data().value("available").toBool());
    Result connect;
    bt.perform("bluetoothConnect", buds, false, into(connect));
    QTRY_VERIFY(connect.done);
    QVERIFY(connect.ok);
    QTRY_VERIFY(device(bt, buds).value("connected").toBool());
    Result visible;
    bt.perform("bluetoothVisible", hci0, true, into(visible));
    QTRY_VERIFY(visible.done && visible.ok);
    QVERIFY(calls().contains("hci0 Discoverable=True"));
    Result forget;
    bt.perform("bluetoothForget", keys, false, into(forget));
    QTRY_VERIFY(forget.done && forget.ok);
    QTRY_VERIFY(device(bt, keys).isEmpty());
    Result unknown;
    bt.perform("bluetoothConnect", "/org/bluez/hci0/dev_99", false, into(unknown));
    QVERIFY(unknown.done && !unknown.ok);
  }
};

QTEST_GUILESS_MAIN(BluetoothTest)
#include "bluetooth_test.moc"
