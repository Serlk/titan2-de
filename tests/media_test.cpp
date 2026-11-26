#include "media.h"
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusContext>
#include <QDBusMessage>
#include <QTest>

// A fake MPRIS player on a private bus (dbus-run-session): QtDBus answers Properties.GetAll
// from these Q_PROPERTYs; PropertiesChanged is sent by hand, as players do
class Player : public QObject {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.mpris.MediaPlayer2.Player")
  Q_PROPERTY(QString PlaybackStatus MEMBER status)
  Q_PROPERTY(QVariantMap Metadata READ metadata)
public:
  QString status = "Paused";
  int toggles = 0;
  QVariantMap metadata() const { return {{"xesam:title", "Signal"}, {"xesam:artist", QStringList{"Field"}}}; }
public Q_SLOTS:
  void PlayPause() {
    ++toggles;
    status = status == "Playing" ? "Paused" : "Playing";
    auto signal = QDBusMessage::createSignal("/org/mpris/MediaPlayer2", "org.freedesktop.DBus.Properties", "PropertiesChanged");
    signal << QString("org.mpris.MediaPlayer2.Player") << QVariantMap{{"PlaybackStatus", status}} << QStringList{};
    QDBusConnection::sessionBus().send(signal);
  }
};

class MediaTest : public QObject {
  Q_OBJECT
private Q_SLOTS:
  void nowPlaying() {
    auto bus = QDBusConnection::sessionBus();
    QVERIFY(bus.isConnected());
    Player player;
    QVERIFY(bus.registerObject("/org/mpris/MediaPlayer2", &player,
                               QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllProperties));
    QVERIFY(bus.registerService("org.mpris.MediaPlayer2.fake"));
    Media media;
    media.start();
    QTRY_COMPARE(media.current()["title"].toString(), QString("Signal"));
    QCOMPARE(media.current()["artist"].toString(), QString("Field"));
    QCOMPARE(media.current()["playing"].toBool(), false);
    QCOMPARE(media.current()["player"].toString(), QString("fake"));
    QVERIFY(media.action("playpause"));       // a tap on the panel item
    QTRY_COMPARE(player.toggles, 1);
    QTRY_VERIFY(media.current()["playing"].toBool());
    bus.unregisterService("org.mpris.MediaPlayer2.fake");
    QTRY_VERIFY(media.current().isEmpty());
  }
  void trackFromProperties() {
    const auto t = Media::track({{"PlaybackStatus", "Playing"},
                                 {"Metadata", QVariantMap{{"xesam:title", "A"}, {"xesam:artist", QStringList{"B", "C"}}}}});
    QCOMPARE(t["title"].toString(), QString("A"));
    QCOMPARE(t["artist"].toString(), QString("B, C"));
    QVERIFY(t["playing"].toBool());
  }
};

QTEST_GUILESS_MAIN(MediaTest)
#include "media_test.moc"
