#include "lockproto.h"
#include "autolight.h"
#include "power.h"
#include "titanlink.h"
#include "tomlfile.h"
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

// Power policy and the settings it shares with the Titan lock screen. Nothing here may
// lock the desktop running the tests or power it off: start() gets no display, and
// reboot/poweroff go to a recording executor.
class PowerTest : public QObject {
  Q_OBJECT
  QTemporaryDir m_home;
private Q_SLOTS:
  void initTestCase() { qputenv("XDG_CONFIG_HOME", m_home.path().toUtf8()); }

  void scheduleAsTitan() {
    auto kinds = [](const QList<Power::Step> &steps) {
      QStringList out;
      for (const auto &s : steps) out << s.kind + '@' + QString::number(s.seconds);
      return out.join(' ');
    };
    QCOMPARE(kinds(Power::schedule(120, 0)), QString("dim@110 off@120 lock@120"));
    QCOMPARE(kinds(Power::schedule(60, 30)), QString("dim@50 off@60 lock@90"));
    QCOMPARE(kinds(Power::schedule(10, -1)), QString("off@10"));
    QCOMPARE(kinds(Power::schedule(0, 0)), QString());           // never: no idle lock either
  }

  // Automatic brightness: a room is 50–60 % (for-DE/AUTOBRIGHTNESS), the offset ±25
  void autoLightCurve() {
    QCOMPARE(qRound(AutoLight::curve(0)), 5);
    QCOMPARE(qRound(AutoLight::curve(150)), 50);
    QCOMPARE(qRound(AutoLight::curve(400)), 60);
    QCOMPARE(qRound(AutoLight::curve(10000)), 100);
    QCOMPARE(qRound(AutoLight::curve(1e6)), 100);
    QCOMPARE(AutoLight::target(0, -40), 5);                       // never below 5 %
    QCOMPARE(AutoLight::target(150, 12), 62);
    QCOMPARE(AutoLight::clampOffset(80), 25);
    QCOMPARE(AutoLight::clampOffset(-50), -25);
    QVERIFY(AutoLight::offsetStuck(-50));
    QVERIFY(AutoLight::offsetStuck(25));
    QVERIFY(!AutoLight::offsetStuck(10));
    QCOMPARE(AutoLight::step(10, 50, 0.1), 14.0);                 // up 40 %/s
    QCOMPARE(AutoLight::step(50, 10, 0.1), 48.8);                 // down 12 %/s
    AutoLight::Hysteresis h;
    QVERIFY(h.feed(100, 0));                                      // the first reading is taken
    QVERIFY(!h.feed(105, 100));                                   // +5 %: noise
    QVERIFY(!h.feed(120, 200));                                   // +20 %, not held yet
    QVERIFY(h.feed(120, 1300));                                   // held a second: brighter
    QVERIFY(!h.feed(90, 1400));                                   // −25 %: darker only after 4 s
    QVERIFY(!h.feed(90, 4000));
    QVERIFY(h.feed(90, 5500));
  }
  void autoLightRampAndUserOffset() {
    QTemporaryDir root;
    QDir(root.path()).mkpath("panel");
    auto put = [&](const char *file, int value) {
      QFile f(root.path() + "/panel/" + file);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write(QByteArray::number(value));
    };
    put("max_brightness", 16);
    put("brightness", 2);
    AutoLight light(nullptr, root.path());
    QVERIFY(light.available());
    QCOMPARE(qRound(light.brightness()), 13);
    int saved = -1000;
    light.saveOffset = [&](int offset) { saved = offset; };
    QSignalSpy finished(&light, &AutoLight::rampFinished);
    light.sample(400, 0);                                         // 400 lx: 60 %
    QVERIFY(finished.wait(3000));
    QCOMPARE(qRound(light.brightness()), 63);                     // 10/16: the nearest step
    // someone else moved it (the dimming, the lock screen): not a choice, back to the curve
    put("brightness", 1);
    light.sample(400, 100);
    QCOMPARE(light.offset(), 0);
    QVERIFY(finished.wait(3000));
    QCOMPARE(qRound(light.brightness()), 63);
    QCOMPARE(saved, -1000);
    // the person moves the slider to 100 %: that becomes the offset, within ±25
    light.userSet(100);
    QCOMPARE(light.offset(), 25);
    QTRY_COMPARE_WITH_TIMEOUT(saved, 25, 4000);
  }

  // titan-shell.sock as titan-gestured speaks it: state merged key by key, "cmd" lines are commands
  void titanLinkProtocol() {
    TitanLink link;
    QSignalSpy state(&link, &TitanLink::stateChanged), command(&link, &TitanLink::command);
    link.receive(R"({"titan": true, "mouse": false, "hint": "x"})");
    link.receive(R"({"kbd": {"shift": "off"}})");                          // titan-keyboard's own line
    QCOMPARE(state.count(), 2);
    QCOMPARE(link.state()["titan"].toBool(), true);
    QCOMPARE(link.state()["kbd"].toMap()["shift"].toString(), QString("off"));
    link.receive(R"({"titan": true, "mouse": false, "hint": "x"})");      // nothing new
    QCOMPARE(state.count(), 2);
    link.receive(R"({"mouse": true, "whichkey": {"labels": {"F": "click"}, "until": null}})");
    QCOMPARE(link.state()["mouse"].toBool(), true);
    QCOMPARE(link.state()["whichkey"].toMap()["labels"].toMap()["F"].toString(), QString("click"));
    link.receive(R"({"cmd": "peek_move", "d": -1})");
    QCOMPARE(command.count(), 1);
    QCOMPARE(command[0][0].toString(), QString("peek_move"));
    QCOMPARE(command[0][1].toMap()["d"].toInt(), -1);
    link.receive("garbage");
    QCOMPARE(command.count(), 1);
  }

  void timeoutsKeepTheLockFile() {
    const auto lock = tomlfile::titanConfig("lock");
    QVERIFY(tomlfile::write(lock, "method", "\"none\"", true));
    QVERIFY(tomlfile::write(lock, "privacy", "true", true));
    Power p;
    p.setScreenOff(300);
    p.setLockAfter(60);
    QCOMPARE(p.screenOff(), 300);
    QCOMPARE(p.lockAfter(), 60);
    QCOMPARE(tomlfile::read(tomlfile::titanConfig("power")).value("screen_off_s"), QString("300"));
    QCOMPARE(tomlfile::read(lock).value("privacy"), QString("true"));
    QCOMPARE(QFileInfo(lock).permissions() & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
    p.setScreenOff(-5);                                            // ignored
    QCOMPARE(p.screenOff(), 300);
  }

  // The PIN goes through PAM only (LOCK-AUTH-spec §5); here PAM has no services at all, so
  // nothing can touch the account of the machine running the test.
  void pinThroughPamOnly() {
    if (Power::lockProgram().isEmpty()) QSKIP("field-signal-lock not built");
    QTemporaryDir pam;
    qputenv("FIELD_SIGNAL_PAM_DIR", pam.path().toUtf8());
    Power p;
    QVERIFY(!p.canChangePin());
    QSignalSpy done(&p, &Power::protectionDone);
    p.changePin("old", "12x4");                                    // not digits: refused before PAM
    QCOMPARE(done.count(), 1);
    QVERIFY(!done.last().first().toBool());
    QCOMPARE(p.protectionMessage(), QString("pinRejected"));
    p.changePin("old", "2580");                                    // no passwd service: refused
    QCOMPARE(done.count(), 2);
    QCOMPARE(p.protectionMessage(), QString("pinNoPasswd"));
    QCOMPARE(p.protection(), QString("none"));
    p.removeProtection("");                                        // already none: nothing to check
    QCOMPARE(done.count(), 3);
    QVERIFY(done.last().first().toBool());
    // an old scrypt PIN reads as "pin" that must be set again
    QVERIFY(tomlfile::write(tomlfile::titanConfig("lock"), "method", "\"pin\"", true));
    QVERIFY(tomlfile::write(tomlfile::titanConfig("lock"), "pin_hash", "\"32c1\"", true));
    Power legacy;
    QCOMPARE(legacy.protection(), QString("pin"));
    QVERIFY(legacy.legacyPin());
    // a wrong current PIN to switch the lock off: the helper answers, the method stays
    legacy.removeProtection("0000");
    QTRY_COMPARE_WITH_TIMEOUT(done.count(), 3, 100);              // that one's spy is p's
    QSignalSpy legacyDone(&legacy, &Power::protectionDone);
    QTRY_VERIFY_WITH_TIMEOUT(legacyDone.count() == 1 || !legacy.protectionBusy(), 6000);
    QCOMPARE(legacy.protection(), QString("pin"));
    QVERIFY(tomlfile::write(tomlfile::titanConfig("lock"), "method", "\"none\"", true));
    qunsetenv("FIELD_SIGNAL_PAM_DIR");
  }

  void countdownCanBeCancelled() {
    Power p;
    QStringList ran;
    p.execute = [&ran](const QString &action) { ran << action; return true; };
    p.choose("reboot");                                           // not the phone session: nothing
    QVERIFY(p.pending().isEmpty());
    p.start({}, true);                                            // phone mode, no display: no idle, no lock
    p.choose("reboot");
    QCOMPARE(p.pending(), QString("reboot"));
    QCOMPARE(p.remaining(), Power::Countdown);
    QTRY_COMPARE_WITH_TIMEOUT(p.remaining(), Power::Countdown - 1, 1500);
    p.cancel();
    QVERIFY(p.pending().isEmpty());
    QTest::qWait(Power::Countdown * 1000);
    QVERIFY(ran.isEmpty());
    p.choose("poweroff");
    QTRY_COMPARE_WITH_TIMEOUT(ran, QStringList({"poweroff"}), (Power::Countdown + 1) * 1000);
  }
};

QTEST_GUILESS_MAIN(PowerTest)
#include "power_test.moc"
