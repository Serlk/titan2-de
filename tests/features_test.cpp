// The everyday features around the looks: units on the command line, quiet hours, the torch,
// the charge limit and battery log, backups, update listings, device profiles, notifications
// that survive a restart and take an inline reply, light palettes for other applications.
#include "apptheme.h"
#include "backup.h"
#include "commands.h"
#include "deviceprofile.h"
#include "fingerprint.h"
#include "hardware.h"
#include "notifications.h"
#include "shell.h"
#include "updates.h"
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class FeaturesTest : public QObject {
  Q_OBJECT
  static void put(const QString &path, const QByteArray &data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(data);
  }
  static QByteArray get(const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll().trimmed() : QByteArray();
  }
  // titan's TOML files follow XDG_CONFIG_HOME, not QStandardPaths' test mode: a folder of their own
  QTemporaryDir isolated;
private Q_SLOTS:
  void initTestCase() {
    QStandardPaths::setTestModeEnabled(true);
    qputenv("XDG_CONFIG_HOME", isolated.filePath("config").toUtf8());
    qputenv("XDG_DATA_HOME", isolated.filePath("data").toUtf8());
  }

  void unitConversion() {
    auto c = commands::convert("5 km in mi");
    QVERIFY(c);
    QCOMPARE(c->to, QString("mi"));
    QVERIFY(std::abs(c->value - 3.10686) < 0.001);
    c = commands::convert("10 кг в фунтах");
    QVERIFY(c && c->to == "lb" && std::abs(c->value - 22.0462) < 0.001);
    c = commands::convert("72 f");                       // one unit: its usual partner
    QVERIFY(c && c->to == "c" && std::abs(c->value - 22.2222) < 0.001);
    c = commands::convert("-40 c");
    QVERIFY(c && std::abs(c->value + 40) < 1e-9);
    c = commands::convert("100 км/ч");
    QVERIFY(c && c->to == "mph" && std::abs(c->value - 62.137) < 0.01);
    c = commands::convert("3,5 л");
    QVERIFY(c && c->to == "gal");
    QVERIFY(!commands::convert("5 km in kg"));           // not the same kind
    QVERIFY(!commands::convert("200+15%"));
    QVERIFY(!commands::convert("timer 5"));
    QVERIFY(!commands::convert("5 apples"));
    // on the command line it is a result to copy
    const auto list = commands::parse("5 km in mi");
    QVERIFY(!list.isEmpty());
    QCOMPARE(list.first().action, QString("copy"));
    QCOMPARE(list.first().args["text"].toString(), QString("3.11"));
  }

  void quietHours() {
    QVERIFY(Shell::inQuietHours(QTime(23, 0), QTime(22, 0), QTime(7, 0)));
    QVERIFY(Shell::inQuietHours(QTime(3, 0), QTime(22, 0), QTime(7, 0)));
    QVERIFY(!Shell::inQuietHours(QTime(12, 0), QTime(22, 0), QTime(7, 0)));
    QVERIFY(Shell::inQuietHours(QTime(13, 0), QTime(12, 30), QTime(14, 0)));
    QVERIFY(!Shell::inQuietHours(QTime(14, 0), QTime(12, 30), QTime(14, 0)));
    QVERIFY(!Shell::inQuietHours(QTime(14, 0), QTime(9, 0), QTime(9, 0)));
  }

  void torchChargeLimitAndHistory() {
    QTemporaryDir sys;
    put(sys.path() + "/leds/white:flash/max_brightness", "255\n");
    put(sys.path() + "/leds/white:flash/brightness", "0\n");
    put(sys.path() + "/leds/input0::capslock/brightness", "0\n");
    put(sys.path() + "/power_supply/battery/type", "Battery\n");
    put(sys.path() + "/power_supply/battery/charge_control_end_threshold", "100\n");
    Hardware hw(nullptr, sys.path());
    QVERIFY(hw.torchAvailable());
    QVERIFY(!hw.torch());
    hw.setTorch(true);                                   // the file is writable here: direct
    QVERIFY(hw.torch());
    QCOMPARE(get(sys.path() + "/leds/white:flash/brightness"), QByteArray("255"));
    hw.setTorch(false);
    QCOMPARE(get(sys.path() + "/leds/white:flash/brightness"), QByteArray("0"));
    QVERIFY(hw.chargeLimitAvailable() && hw.chargeLimitWritable());
    QCOMPARE(hw.chargeLimit(), 100);
    QVERIFY(hw.setChargeLimit(80));
    QCOMPARE(hw.chargeLimit(), 80);
    QVERIFY(!hw.setChargeLimit(20));                     // out of range
    // the battery log keeps three days
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    const int before = hw.batteryHistory().size();
    hw.sampleBattery(90, false, now - 4 * 24 * 3600);
    hw.sampleBattery(80, false, now - 3600);
    hw.sampleBattery(81, true, now);
    QVERIFY(hw.batteryHistory().size() <= before + 2);   // the four-day-old sample is dropped
    QCOMPARE(hw.batteryHistory().last().toMap()["charging"].toBool(), true);
    QCOMPARE(Hardware::transformFor("left-up"), QString("90"));
    QCOMPARE(Hardware::transformFor("normal"), QString("normal"));
    QCOMPARE(Hardware::transformFor("left-up", {{"left-up", "270"}}), QString("270"));
    // no torch, no limit on a desktop without them
    QTemporaryDir empty;
    Hardware none(nullptr, empty.path());
    QVERIFY(!none.torchAvailable());
    QVERIFY(!none.chargeLimitAvailable());
  }

  void backupRoundTrip() {
    QTemporaryDir a, b;
    const backup::Roots from{a.path() + "/titan", a.path() + "/config", a.path() + "/data", a.path() + "/contacts"};
    put(from.titanConfig + "/power.toml", "screen_off_s = 60\n");
    put(from.titanConfig + "/keyboard/config.toml", "layouts = [\"us\", \"ru\"]\n");
    put(from.titanConfig + "/lock.toml.pin", "secret");            // never carried
    put(from.appConfig + "/looks/my-deck.json", "{\"name\":\"Deck\"}");
    put(from.appData + "/field-notes.txt", "remember the milk");
    put(from.contacts + "/local/x.vcf", "BEGIN:VCARD\nFN:Ann\nEND:VCARD\n");
    const auto bundle = backup::collect({{"look", "my-deck"}, {"favorites", QStringList{"phone"}}}, from);
    const auto file = a.path() + "/b.fsbackup";
    QVERIFY(backup::write(bundle, file));
    const auto read = backup::read(file);
    QVERIFY(!read.isEmpty());
    QVERIFY(!read["files"].toMap().contains("titan:lock.toml.pin"));
    const backup::Roots to{b.path() + "/titan", b.path() + "/config", b.path() + "/data", b.path() + "/contacts"};
    QVariantMap settings;
    QCOMPARE(backup::restore(read, to, &settings), 5);
    QCOMPARE(settings["look"].toString(), QString("my-deck"));
    QCOMPARE(get(to.titanConfig + "/keyboard/config.toml"), QByteArray("layouts = [\"us\", \"ru\"]"));
    QCOMPARE(get(to.appData + "/field-notes.txt"), QByteArray("remember the milk"));
    QVERIFY(!QFile::exists(to.titanConfig + "/lock.toml.pin"));
    // a bundle that tries to leave its folders writes nothing there
    auto evil = read;
    evil["files"] = QVariantMap{{"titan:../../escape.txt", QString::fromLatin1(QByteArray("x").toBase64())},
                                {"nowhere:file", QString::fromLatin1(QByteArray("x").toBase64())}};
    QCOMPARE(backup::restore(evil, to, nullptr), 0);
    QVERIFY(!QFile::exists(b.path() + "/escape.txt"));
    QCOMPARE(backup::restore({{"format", "other"}}, to, nullptr), -1);
  }

  void updateListings() {
    const auto flat = Updates::parseFlatpak("org.gnome.Maps\t46.1\norg.mozilla.firefox\t130.0\n\n");
    QCOMPARE(flat.size(), 2);
    QCOMPARE(flat[1].toMap()["name"].toString(), QString("org.mozilla.firefox"));
    const auto apk = Updates::parseApk(
        "musl-1.2.5-r1 aarch64 {musl} (MIT) [upgradable from: musl-1.2.4-r2]\n"
        "linux-postmarketos-qcom-6.9.0-r0 aarch64 {linux} (GPL-2.0-only) [upgradable from: linux-postmarketos-qcom-6.8.0-r1]\n"
        "WARNING: opening something\n");
    QCOMPARE(apk.size(), 2);
    QCOMPARE(apk[0].toMap()["name"].toString(), QString("musl"));
    QCOMPARE(apk[0].toMap()["version"].toString(), QString("1.2.5-r1"));
    QCOMPARE(apk[1].toMap()["name"].toString(), QString("linux-postmarketos-qcom"));
  }

  void deviceProfiles() {
    const auto profiles = deviceprofile::all();
    QVERIFY(std::any_of(profiles.begin(), profiles.end(), [](const QVariantMap &p) { return p["id"] == "titan2"; }));
    const auto titan = deviceprofile::match("Unihertz Titan 2", profiles);
    QCOMPARE(titan["id"].toString(), QString("titan2"));
    QVERIFY(titan["keyboard"].toMap()["physical"].toBool());
    QVERIFY(deviceprofile::match("Pine64 PinePhone", profiles).isEmpty());
    QTemporaryDir dir;
    // a real keyboard (letters, repeat) and a touch screen
    put(dir.path() + "/with",
        "N: Name=\"AT Translated Set 2 keyboard\"\nB: EV=120013\nB: KEY=402000000 3803078f800d001 feffffdfffefffff fffffffffffffffe\n\n"
        "N: Name=\"Goodix Capacitive TouchScreen\"\nB: EV=b\nB: KEY=400 0 0 0 0 0\n\n");
    QVERIFY(deviceprofile::physicalKeyboard(dir.path() + "/with"));
    // only volume keys and a virtual keyboard: no physical one
    put(dir.path() + "/without",
        "N: Name=\"gpio-keys\"\nB: EV=3\nB: KEY=1c000000000000 0\n\n"
        "N: Name=\"virtual-keyboard\"\nB: EV=120013\nB: KEY=402000000 3803078f800d001 feffffdfffefffff fffffffffffffffe\n\n");
    QVERIFY(!deviceprofile::physicalKeyboard(dir.path() + "/without"));
  }

  void notificationsPersistAndReply() {
    QTemporaryDir dir;
    const auto store = dir.path() + "/notifications.json";
    {
      Notifications n;
      n.setStore(store);
      n.Notify("Messages", 0, "", "Ann", "Hello", {"default", "Open", "inline-reply", "Reply"},
               {{"x-kde-reply-placeholder-text", "Reply to Ann"}}, 0);
      const auto id = n.history().first().toMap()["id"].toUInt();
      QCOMPARE(n.history().first().toMap()["replyPlaceholder"].toString(), QString("Reply to Ann"));
      QSignalSpy replied(&n, &Notifications::NotificationReplied);
      n.reply(id, "  ");                                   // nothing to send
      QCOMPARE(replied.count(), 0);
      n.reply(id, "On my way");
      QCOMPARE(replied.count(), 1);
      QCOMPARE(replied.first().at(1).toString(), QString("On my way"));
      QVERIFY(n.history().isEmpty());                      // answered: it goes
      n.Notify("Clock", 0, "", "Alarm", "07:30", {}, {}, 0);
      QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(store), 3000);
    }
    Notifications restored;
    restored.setStore(store);
    QCOMPARE(restored.history().size(), 1);
    const auto row = restored.history().first().toMap();
    QCOMPARE(row["summary"].toString(), QString("Alarm"));
    QVERIFY(row["restored"].toBool());
    QVERIFY(!row["active"].toBool());
    QVERIFY(row["actions"].toList().isEmpty());
    // a new notification after a restart never reuses a restored id
    const auto fresh = restored.Notify("Clock", 0, "", "Timer", "", {}, {}, 0);
    QVERIFY(fresh != row["id"].toUInt());
    QVERIFY(restored.GetCapabilities().contains("inline-reply"));
  }

  // fprintd's enrollment as the settings read it (the sensor itself is the system's)
  void fingerprintStatuses() {
    QCOMPARE(Fingerprint::statusKey("enroll-stage-passed"), QString("fpStagePassed"));
    QCOMPARE(Fingerprint::statusKey("enroll-swipe-too-short"), QString("fpTooShort"));
    QCOMPARE(Fingerprint::statusKey("something-new"), QString("fpUnknown"));
    QVERIFY(Fingerprint::finalStatus("enroll-completed"));
    QVERIFY(Fingerprint::finalStatus("enroll-duplicate"));
    QVERIFY(!Fingerprint::finalStatus("enroll-stage-passed"));
    QVERIFY(!Fingerprint::finalStatus("enroll-retry-scan"));
    QCOMPARE(Fingerprint::errorKey("net.reactivated.Fprint.Error.PermissionDenied"), QString("fpDenied"));
    QCOMPARE(Fingerprint::errorKey("net.reactivated.Fprint.Error.AlreadyInUse"), QString("fpBusy"));
    // t2-fprintd's ClaimDevice also means "claim first" and "not in the group": not "busy"
    QCOMPARE(Fingerprint::errorKey("net.reactivated.Fprint.Error.ClaimDevice", "Device was not claimed before use"), QString("fpInternal"));
    QCOMPARE(Fingerprint::errorKey("net.reactivated.Fprint.Error.ClaimDevice", "Not Authorized: net.reactivated.fprint.device.enroll (root or group wheel)"), QString("fpDenied"));
    QCOMPARE(Fingerprint::errorKey("io.github.Serlk.Titan2.Fprint.Error.LockedOut"), QString("fpLockedOut"));
    QCOMPARE(Fingerprint::errorKey("net.reactivated.Fprint.Error.NoEnrolledPrints"), QString());
    QCOMPARE(Fingerprint::errorKey("org.freedesktop.DBus.Error.ServiceUnknown"), QString("fpNoService"));
    Fingerprint fp(nullptr, "nobody");
    QCOMPARE(fp.fingers().size(), 10);
    fp.setLanguage("ru");
    QCOMPARE(fp.fingerName("left-index-finger"), QString("Левый указательный"));
    QVERIFY(!fp.available());                     // nothing asked of the bus until refresh()
    QCOMPARE(fp.state(), QString("idle"));
  }

  void lightPaletteForApplications() {
    QTemporaryDir config;
    apptheme::apply({{"bg", "#f3efe6"}, {"ink", "#1c1a16"}, {"accent", "#1f4f96"}, {"light", true}}, 1.0, true, config.path());
    const auto gtk3 = get(config.path() + "/gtk-3.0/settings.ini");
    QVERIFY(gtk3.contains("gtk-theme-name=Adwaita\n") || gtk3.endsWith("gtk-theme-name=Adwaita") || gtk3.contains("gtk-theme-name=Adwaita\r"));
    QVERIFY(gtk3.contains("gtk-application-prefer-dark-theme=0"));
    apptheme::apply({{"bg", "#080c07"}, {"ink", "#e1e9cd"}, {"accent", "#c1e77b"}}, 1.0, true, config.path());
    const auto dark = get(config.path() + "/gtk-3.0/settings.ini");
    QVERIFY(dark.contains("gtk-theme-name=Adwaita-dark"));
    QVERIFY(dark.contains("gtk-application-prefer-dark-theme=1"));
  }
};

QTEST_MAIN(FeaturesTest)
#include "features_test.moc"
