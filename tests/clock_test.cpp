#include "clock.h"
#include "notifications.h"
#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

// The clock: Titan's alarms.toml format, the schedule, ringing, snooze, dismiss, the timer.
// Time is the test's own (clock.now), sound and the screen are recorded, never real.
class ClockTest : public QObject {
  Q_OBJECT
  QTemporaryDir m_home;
  static double local(int y, int mo, int d, int h, int mi) {
    return QDateTime(QDate(y, mo, d), QTime(h, mi)).toSecsSinceEpoch();
  }
private Q_SLOTS:
  void initTestCase() {
    qputenv("XDG_CONFIG_HOME", m_home.filePath("config").toUtf8());
    qputenv("XDG_STATE_HOME", m_home.filePath("state").toUtf8());
    qputenv("XDG_RUNTIME_DIR", m_home.filePath("run").toUtf8());
    QDir().mkpath(m_home.filePath("run"));
  }

  void titanFormat() {
    const QByteArray titan = "snooze_min = 5\nring_min = 99\nramp_s = 30\nmin_volume = 50\nsound = \"\"\n"
                             "late_min = 15\nrespect_silent = true\n\n[[alarm]]\nid = \"a1b2c3\"\ntime = \"7:05\"\n"
                             "days = [0, 1, 2, 3, 4, 9]\nlabel = \"Работа \\\"утро\\\"\"\nenabled = true\nvibrate = false\n\n"
                             "[[alarm]]\nid = \"a1b2c3\"\ntime = \"08:00\"\n\n[[alarm]]\ntime = \"25:00\"\n";
    const auto cfg = Clock::parse(titan);
    QCOMPARE(cfg.settings["snooze_min"].toInt(), 5);
    QCOMPARE(cfg.settings["ring_min"].toInt(), 60);                // clamped
    QCOMPARE(cfg.settings["respect_silent"].toBool(), true);
    QCOMPARE(cfg.alarms.size(), 1);                                // a duplicate id, a bad time
    QCOMPARE(cfg.alarms[0].hhmm(), QString("07:05"));
    QCOMPARE(cfg.alarms[0].days, QList<int>({0, 1, 2, 3, 4}));
    QCOMPARE(cfg.alarms[0].label, QString("Работа \"утро\""));
    QCOMPARE(cfg.alarms[0].vibrate, false);
    const auto again = Clock::parse(Clock::dump(cfg));             // what we write, Titan reads
    QCOMPARE(again.alarms[0].signature(), cfg.alarms[0].signature());
    QCOMPARE(again.alarms[0].label, cfg.alarms[0].label);
    QVERIFY(Clock::dump(cfg).contains("[[alarm]]\nid = \"a1b2c3\"\ntime = \"07:05\"\ndays = [0, 1, 2, 3, 4]"));
    QCOMPARE(*Clock::parseTime("730"), std::make_pair(7, 30));
    QVERIFY(!Clock::parseTime("7:60"));
  }

  void schedule() {
    Clock::Alarm weekdays{"w", 7, 30, {0, 1, 2, 3, 4}};
    const double friday = local(2026, 11, 13, 8, 0);               // Friday 08:00
    QCOMPARE(*Clock::nextTime(weekdays, friday), local(2026, 11, 16, 7, 30));   // → Monday
    QCOMPARE(*Clock::prevTime(weekdays, friday), local(2026, 11, 13, 7, 30));
    Clock::Alarm once{"o", 6, 0};
    QCOMPARE(*Clock::nextTime(once, friday), local(2026, 11, 14, 6, 0));
    once.enabled = false;
    QVERIFY(!Clock::nextTime(once, friday));
  }

  void ringSnoozeDismiss() {
    QFile::remove(m_home.filePath("config/titan/alarms.toml"));
    QFile::remove(m_home.filePath("state/titan/alarms.json"));
    Clock clock(nullptr);
    double t = local(2026, 11, 16, 7, 0);
    clock.now = [&] { return t; };
    bool screen = false, vibrating = false;
    double volume = -1;
    clock.keepScreen = [&](bool on) { screen = on; };
    clock.sound = [&](bool on, double v) { volume = on ? v : -1; };
    clock.vibrate = [&](bool on) { vibrating = on; };
    clock.start(true);
    QSignalSpy rang(&clock, &Clock::rang);
    const auto id = clock.addAlarm("07:30", {}, "подъём");
    QVERIFY(!id.isEmpty());
    QCOMPARE(clock.next(), qint64(local(2026, 11, 16, 7, 30) * 1000));
    QVERIFY(QFile::exists(m_home.filePath("run/titan-alarm-next")));
    t = local(2026, 11, 16, 7, 29); clock.check();
    QCOMPARE(rang.count(), 0);
    t = local(2026, 11, 16, 7, 30) + 2; clock.check();
    QCOMPARE(rang.count(), 1);
    QCOMPARE(clock.ringing()["label"].toString(), QString("подъём"));
    QVERIFY(screen && vibrating);
    QVERIFY(volume > 0 && volume < 0.5);                           // starts quiet, rises
    const auto mark = m_home.filePath("run/titan-alarm-ringing");
    QFile f(mark);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(QJsonDocument::fromJson(f.readAll())["time"].toString(), QString("07:30"));
    f.close();
    QVERIFY(clock.snooze());                                       // power / volume key
    QVERIFY(!QFile::exists(mark));
    QVERIFY(!screen && !vibrating && volume < 0);
    QCOMPARE(clock.next(), qint64((local(2026, 11, 16, 7, 30) + 2 + 600) * 1000));
    t += 599; clock.check();
    QCOMPARE(rang.count(), 1);
    t += 2; clock.check();
    QCOMPARE(rang.count(), 2);                                     // snoozed, rings again
    QVERIFY(clock.dismiss());
    QCOMPARE(clock.alarms()[0].toMap()["enabled"].toBool(), false);   // once: done
    QVERIFY(!clock.dismiss());
    // overslept within late_min rings; beyond it does not
    clock.updateAlarm(id, {{"enabled", true}, {"time", "09:00"}});
    t = local(2026, 11, 16, 9, 10); clock.check();
    QCOMPARE(rang.count(), 3);
    clock.dismiss();
    clock.updateAlarm(id, {{"enabled", true}, {"time", "09:20"}, {"days", QVariantList{0, 1, 2, 3, 4, 5, 6}}});
    t = local(2026, 11, 16, 9, 50); clock.check();
    QCOMPARE(rang.count(), 3);
    clock.removeAlarm(id);
    QVERIFY(clock.alarms().isEmpty());
  }

  void timer() {
    Clock clock(nullptr);
    double t = 1000000;
    clock.now = [&] { return t; };
    clock.start(false);
    QSignalSpy rang(&clock, &Clock::rang);
    clock.startTimer(90);
    QCOMPARE(clock.timerEnds(), qint64((t + 90) * 1000));
    t += 30; clock.pauseTimer();
    QCOMPARE(clock.timerLeft(), 60);
    t += 1000; clock.check();
    QCOMPARE(rang.count(), 0);                                     // paused
    clock.resumeTimer();
    t += 61; clock.check();
    QCOMPARE(rang.count(), 1);
    QVERIFY(clock.ringing()["timer"].toBool());
    QVERIFY(clock.dismiss());
    QCOMPARE(clock.timerEnds(), qint64(0));
  }
};

QTEST_GUILESS_MAIN(ClockTest)
#include "clock_test.moc"
