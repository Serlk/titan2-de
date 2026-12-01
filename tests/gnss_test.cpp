// The GNSS service (org.titan2.Gnss1) through Gnss, against a fake on the session bus
// (tests/fixtures/fakegnss.py; FIELD_SIGNAL_GNSS_BUS=session): the state with named fields, the
// receiver mark by signals (no polling), the methods, the service restarting.
#include "gnss.h"
#include "privacy.h"
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusReply>
#include <QProcess>
#include <QSignalSpy>
#include <QtTest>
#include <cmath>

class GnssTest : public QObject {
  Q_OBJECT
  QProcess m_fake;
  QStringList calls() {
    QDBusInterface control("org.titan2.Gnss1", "/org/fieldsignal/FakeGnss", "org.fieldsignal.FakeGnss");
    QDBusReply<QStringList> reply = control.call("Calls");
    return reply.value();
  }
  void receiver(bool on) {
    QDBusInterface control("org.titan2.Gnss1", "/org/fieldsignal/FakeGnss", "org.fieldsignal.FakeGnss");
    control.call("Switch", on);
  }
  void startFake() {
    m_fake.setProcessChannelMode(QProcess::ForwardedChannels);
    m_fake.start("python3", {FAKE_GNSS});
    QTRY_VERIFY_WITH_TIMEOUT(QDBusConnection::sessionBus().interface()->isServiceRegistered("org.titan2.Gnss1"), 10000);
  }
private Q_SLOTS:
  void initTestCase() {
    if (QProcess::execute("python3", {"-c", "import dbus, dbus.mainloop.glib; from gi.repository import GLib"}) != 0)
      QSKIP("python3 with dbus-python and GObject is needed for the fake GNSS service");
    qputenv("FIELD_SIGNAL_GNSS_BUS", "session");
    startFake();
  }
  void cleanupTestCase() {
    m_fake.kill();
    m_fake.waitForFinished();
  }

  void state() {
    Gnss gnss;
    QTRY_VERIFY(gnss.available());
    const auto s = gnss.state();
    QCOMPARE(s.value("ReceiverState").toString(), QString("off"));
    QVERIFY(!gnss.receiverOn());
    const auto fix = s.value("LastFix").toMap();
    QCOMPARE(fix.value("latitude").toDouble(), 48.85);
    QVERIFY(std::isnan(fix.value("altitude").toDouble()));
    QCOMPARE(fix.value("time").toLongLong(), 1700000000000LL);
    const auto files = s.value("AgpsFiles").toList();
    QCOMPARE(files.size(), 2);
    QCOMPARE(files[0].toMap().value("name").toString(), QString("EPO"));
    QVERIFY(files[0].toMap().value("valid").toBool());
    QCOMPARE(files[0].toMap().value("until").toLongLong(), 1700259200LL);
    QCOMPARE(s.value("AgpsLastFetch").toMap().value("result").toString(), QString("ok"));
    QVERIFY(s.value("LastTimeInjection").toMap().value("synced").toBool());
    QCOMPARE(s.value("Chip").toString(), QString("TEST-CHIP"));
  }

  void receiverBySignals() {
    Gnss gnss;
    Privacy privacy(nullptr, "/nonexistent", "/nonexistent", false);
    connect(&gnss, &Gnss::changed, &privacy, [&] {
      privacy.setGnssService(gnss.available());
      privacy.setReceiver(gnss.receiverOn(), gnss.listeners());
    });
    QTRY_VERIFY(gnss.available());
    const int asked = calls().count("GetAll");
    QVERIFY(!privacy.gnss());
    receiver(true);
    QTRY_VERIFY(gnss.receiverOn());
    QTRY_VERIFY(privacy.gnss());
    QCOMPARE(gnss.listeners(), QStringList{"maps"});     // geoclue (the broker) left out
    QCOMPARE(privacy.gnssApps(), QStringList{"maps"});
    const auto sats = gnss.state().value("Satellites").toList();
    QCOMPARE(sats.size(), 2);
    QCOMPARE(sats[0].toMap().value("system").toString(), QString("GPS"));
    QCOMPARE(sats[0].toMap().value("azimuth").toDouble(), 120.0);
    QVERIFY(sats[0].toMap().value("used").toBool());
    QCOMPARE(gnss.state().value("Constellations").toList().value(1).toMap().value("withSignal").toUInt(), 3u);
    receiver(false);
    QTRY_VERIFY(!privacy.gnss());
    QVERIFY(privacy.gnssApps().isEmpty());
    // by signals only: no second GetAll
    QCOMPARE(calls().count("GetAll"), asked);
  }

  void methods() {
    Gnss gnss;
    QTRY_VERIFY(gnss.available());
    gnss.refreshAgps();
    QVERIFY(gnss.busy());
    QTRY_VERIFY(!gnss.busy());
    QCOMPARE(gnss.message(), QString("gnssAgpsStarted"));
    QVERIFY(calls().contains("RefreshAgps"));
    gnss.setAgpsOverMobile(true);
    QTRY_VERIFY(!gnss.busy());
    QTRY_VERIFY(gnss.state().value("AgpsOverMobile").toBool());
    QVERIFY(calls().contains("SetAgpsOverMobile True"));
    gnss.deleteAidingData("hot");
    QTRY_VERIFY(!gnss.busy());
    QCOMPARE(gnss.message(), QString("gnssRestarted"));
    QVERIFY(calls().contains("DeleteAidingData hot"));
    gnss.deleteAidingData("everything");       // not one of hot / warm / cold: not sent
    QVERIFY(!gnss.busy());
    QVERIFY(!calls().contains("DeleteAidingData everything"));
  }

  void serviceRestarts() {
    Gnss gnss;
    QTRY_VERIFY(gnss.available());
    m_fake.kill();
    m_fake.waitForFinished();
    QTRY_VERIFY(!gnss.available());
    QVERIFY(!gnss.receiverOn());
    startFake();
    QTRY_VERIFY_WITH_TIMEOUT(gnss.available(), 8000);
    QCOMPARE(gnss.state().value("ReceiverState").toString(), QString("off"));
  }

  void noService() {
    // another device: no such service, nothing shown
    qputenv("FIELD_SIGNAL_GNSS_BUS", "session");
    m_fake.kill();
    m_fake.waitForFinished();
    QTRY_VERIFY(!QDBusConnection::sessionBus().interface()->isServiceRegistered("org.titan2.Gnss1"));
    Gnss gnss;
    QTest::qWait(500);
    QVERIFY(!gnss.available());
    QVERIFY(gnss.state().isEmpty());
  }
};

QTEST_GUILESS_MAIN(GnssTest)
#include "gnss_test.moc"
