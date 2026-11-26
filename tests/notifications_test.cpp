#include "notifications.h"
#include <QTemporaryDir>
#include <QTest>

// Banners and the preferences shared with Titan's notifyd. The ringer is "silent"
// throughout: no sound or vibration on the machine running the tests.
class NotificationsTest : public QObject {
  Q_OBJECT
  QTemporaryDir m_home;
  QString prefs() const { return m_home.filePath("titan/notifications.toml"); }
private Q_SLOTS:
  void initTestCase() {
    qputenv("XDG_CONFIG_HOME", m_home.path().toUtf8());
    QCoreApplication::setOrganizationName("FieldSignalTests");
    QCoreApplication::setApplicationName("Notifications");
  }
  void init() {
    QFile::remove(prefs());
    tomlfile::write(prefs(), "ringer", "\"silent\"");
  }

  void bannerAndPreferences() {
    Notifications n;
    QVERIFY(n.banners() && n.sound());
    QCOMPARE(n.ringer(), QString("silent"));
    const uint id = n.Notify("Chat", 0, {}, "Hello", "body", {}, {}, -1);
    QCOMPARE(n.bannerItem()["id"].toUInt(), id);
    QCOMPARE(n.banner(), QString("Chat · Hello"));
    n.CloseNotification(id);
    QVERIFY(n.bannerItem().isEmpty());                    // closed: the banner goes too
    n.setPreference("banners", false);
    QCOMPARE(tomlfile::read(prefs()).value("banners"), QString("false"));
    n.Notify("Chat", 0, {}, "Quiet", {}, {}, {}, 0);
    QVERIFY(n.bannerItem().isEmpty());
    QCOMPARE(n.unread(), 1);                              // closed by the app: gone; quiet one: kept
    n.setPreference("ringer", "loud");                    // not a mode: ignored
    QCOMPARE(n.ringer(), QString("silent"));
  }

  void doNotDisturbLetsCriticalThrough() {
    Notifications n;
    n.setQuiet(true);
    QCOMPARE(tomlfile::read(prefs()).value("dnd"), QString("true"));
    n.Notify("Mail", 0, {}, "Normal", {}, {}, {{"urgency", QVariant::fromValue<uchar>(1)}}, 0);
    QVERIFY(n.bannerItem().isEmpty());
    const uint alarm = n.Notify("Clock", 0, {}, "Alarm", {}, {}, {{"urgency", QVariant::fromValue<uchar>(2)}}, 0);
    QCOMPARE(n.bannerItem()["id"].toUInt(), alarm);
    n.setBlocked("Spam", true);
    n.Notify("Spam", 0, {}, "Buy", {}, {}, {{"urgency", QVariant::fromValue<uchar>(2)}}, 0);
    QCOMPARE(n.bannerItem()["id"].toUInt(), alarm);        // blocked: history only
    n.setQuiet(false);
  }

  void bannerExpires() {
    Notifications n;
    n.Notify("Chat", 0, {}, "Soon gone", {}, {}, {}, 0);   // persistent, but the banner is brief
    QVERIFY(!n.bannerItem().isEmpty());
    QTRY_VERIFY_WITH_TIMEOUT(n.bannerItem().isEmpty(), 7000);
    QCOMPARE(n.unread(), 1);
  }

  void oldQuietSettingIsCarriedOver() {
    QFile::remove(prefs());
    QSettings().setValue("notifications/quiet", true);
    Notifications n;
    QVERIFY(n.quiet());
    QCOMPARE(tomlfile::read(prefs()).value("dnd"), QString("true"));
    QVERIFY(!QSettings().contains("notifications/quiet"));
    n.setQuiet(false);
  }
};

QTEST_GUILESS_MAIN(NotificationsTest)
#include "notifications_test.moc"
