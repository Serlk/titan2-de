// The proximity sensor against a fake iio-sensor-proxy on the session bus
// (FIELD_SIGNAL_SENSOR_BUS=session), and the backlight it darkens and gives back.
#include "autolight.h"
#include "proximity.h"
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QDBusVirtualObject>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

namespace {
const QString Service = "net.hadess.SensorProxy", Path = "/net/hadess/SensorProxy";
}

class FakeSensors : public QDBusVirtualObject {
public:
  bool has = true, near = false;
  int claims = 0, releases = 0;
  QString introspect(const QString &) const override { return {}; }
  void setNear(bool value) {
    near = value;
    auto signal = QDBusMessage::createSignal(Path, "org.freedesktop.DBus.Properties", "PropertiesChanged");
    signal << Service << QVariantMap{{"ProximityNear", value}} << QStringList{};
    QDBusConnection::sessionBus().send(signal);
  }
  bool handleMessage(const QDBusMessage &m, const QDBusConnection &bus) override {
    if (m.member() == "ClaimProximity") { ++claims; bus.send(m.createReply()); return true; }
    if (m.member() == "ReleaseProximity") { ++releases; bus.send(m.createReply()); return true; }
    if (m.member() == "GetAll") {
      bus.send(m.createReply(QVariantList{QVariantMap{{"HasProximity", has}, {"ProximityNear", near}}}));
      return true;
    }
    bus.send(m.createErrorReply("org.freedesktop.DBus.Error.UnknownMethod", m.member()));
    return true;
  }
};

class ProximityTest : public QObject {
  Q_OBJECT
  FakeSensors fake;
private Q_SLOTS:
  void initTestCase() {
    qputenv("FIELD_SIGNAL_SENSOR_BUS", "session");
    auto bus = QDBusConnection::sessionBus();
    QVERIFY(bus.isConnected());
    QVERIFY(bus.registerVirtualObject(Path, &fake));
    QVERIFY(bus.registerService(Service));
  }

  void claimedOnlyWhileWanted() {
    Proximity p;
    QSignalSpy changed(&p, &Proximity::changed);
    fake.setNear(true);
    QTest::qWait(100);
    QVERIFY(!p.near());                         // not claimed: not read
    QCOMPARE(fake.claims, 0);
    p.setWanted(true);
    QTRY_VERIFY(p.near());
    QCOMPARE(fake.claims, 1);
    fake.setNear(false);
    QTRY_VERIFY(!p.near());
    fake.setNear(true);
    QTRY_VERIFY(p.near());
    p.setWanted(false);                         // the call ended: released, never "near"
    QVERIFY(!p.near());
    QTRY_COMPARE(fake.releases, 1);
    // a device without the sensor: never near
    fake.has = false;
    p.setWanted(true);
    QTest::qWait(150);
    QVERIFY(!p.near());
    p.setWanted(false);
    fake.has = true;
    fake.near = false;
  }

  void backlightDarkAndBack() {
    QTemporaryDir root;
    QDir(root.path()).mkpath("panel");
    auto put = [&](const char *file, int value) {
      QFile f(root.path() + "/panel/" + file);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write(QByteArray::number(value));
    };
    put("max_brightness", 100);
    put("brightness", 40);
    AutoLight light(nullptr, root.path());
    QVERIFY(light.available());
    light.setDark(true);
    QCOMPARE(qRound(light.brightness()), 0);
    light.setDark(false);
    QCOMPARE(qRound(light.brightness()), 40);
  }
};

QTEST_GUILESS_MAIN(ProximityTest)
#include "proximity_test.moc"
