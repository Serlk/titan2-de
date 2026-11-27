// Looks (whole themes), their overlays, labels and captions; the sun's times; wallpaper
// treatment; the adaptive rules. Everything runs in temporary XDG directories.
#include <QSignalSpy>
#include "looks.h"
#include "notifications.h"
#include "shell.h"
#include "sun.h"
#include "wallpaper.h"
#include <QFile>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

class LooksTest : public QObject {
  Q_OBJECT
  static int minutesApart(const QDateTime &a, const QDateTime &b) { return int(std::abs(a.secsTo(b)) / 60); }
  static QDateTime utc(int y, int m, int d, int h, int min) { return QDateTime(QDate(y, m, d), QTime(h, min), QTimeZone::UTC); }
  static QString photo(const QString &dir) {
    QImage image(400, 300, QImage::Format_RGB32);
    QPainter p(&image);
    p.fillRect(image.rect(), QColor("#203040"));
    p.fillRect(QRect(0, 0, 200, 300), QColor("#e0602a"));   // a strong orange half
    p.end();
    const auto path = dir + "/photo.png";
    image.save(path);
    return path;
  }
  // titan's TOML files follow XDG_CONFIG_HOME, not QStandardPaths' test mode: a folder of their own
  QTemporaryDir isolated;
private Q_SLOTS:
  void initTestCase() {
    QStandardPaths::setTestModeEnabled(true);
    qputenv("XDG_CONFIG_HOME", isolated.filePath("config").toUtf8());
    qputenv("XDG_DATA_HOME", isolated.filePath("data").toUtf8());
  }
  void init() {
    // each test starts from a clean profile
    for (auto location : {QStandardPaths::AppConfigLocation, QStandardPaths::AppDataLocation, QStandardPaths::CacheLocation})
      QDir(QStandardPaths::writableLocation(location)).removeRecursively();
    QSettings().clear();
  }

  void sunTimes() {
    // Moscow (55.7558 N, 37.6173 E): midsummer and midwinter, within a few minutes of the almanac
    auto summer = sun::times(QDate(2026, 6, 21), 55.7558, 37.6173);
    QVERIFY(summer.sunrise && summer.sunset);
    QVERIFY(minutesApart(*summer.sunrise, utc(2026, 6, 21, 0, 44)) <= 6);
    QVERIFY(minutesApart(*summer.sunset, utc(2026, 6, 21, 18, 18)) <= 6);
    auto winter = sun::times(QDate(2026, 12, 21), 55.7558, 37.6173);
    QVERIFY(minutesApart(*winter.sunrise, utc(2026, 12, 21, 5, 59)) <= 6);
    QVERIFY(minutesApart(*winter.sunset, utc(2026, 12, 21, 12, 57)) <= 6);
    // Tokyo: the sunrise falls on the previous UTC day
    auto tokyo = sun::times(QDate(2026, 3, 20), 35.6762, 139.6503);
    QVERIFY(minutesApart(*tokyo.sunrise, utc(2026, 3, 19, 20, 45)) <= 8);
    QVERIFY(minutesApart(*tokyo.sunset, utc(2026, 3, 20, 8, 53)) <= 8);
    // Tromsø: the midnight sun and the polar night
    QVERIFY(sun::times(QDate(2026, 6, 21), 69.6492, 18.9553).polarDay);
    QVERIFY(sun::times(QDate(2026, 12, 21), 69.6492, 18.9553).polarNight);
    QVERIFY(!sun::dark(utc(2026, 6, 21, 23, 0), 69.6492, 18.9553));
    QVERIFY(sun::dark(utc(2026, 12, 21, 11, 0), 69.6492, 18.9553));
    // Moscow at noon and at midnight; the next change after noon is that evening's sunset
    QVERIFY(!sun::dark(utc(2026, 6, 21, 9, 0), 55.7558, 37.6173));
    QVERIFY(sun::dark(utc(2026, 6, 21, 21, 0), 55.7558, 37.6173));
    const auto next = sun::nextChange(utc(2026, 6, 21, 9, 0), 55.7558, 37.6173);
    QVERIFY(next && minutesApart(*next, utc(2026, 6, 21, 18, 18)) <= 6);
  }

  void wallpaperTreatment() {
    QTemporaryDir dir;
    QImage source(photo(dir.path()));
    const QColor bg("#111316"), ink("#7cb7ff");
    for (const auto &treatment : Looks::treatments) {
      const auto image = wallpaper::treat(source, QSize(120, 90), treatment, bg, ink, 0.6);
      QCOMPARE(image.size(), QSize(120, 90));
    }
    // dither uses exactly two inks: the background and the dimmed accent
    const auto dither = wallpaper::treat(source, QSize(64, 64), "dither", bg, ink, 1.0);
    QSet<QRgb> colors;
    for (int y = 0; y < dither.height(); ++y)
      for (int x = 0; x < dither.width(); ++x) colors.insert(dither.pixel(x, y));
    QCOMPARE(colors.size(), 2);
    // strength 0 leaves the background alone
    const auto blank = wallpaper::treat(source, QSize(16, 16), "duotone", bg, ink, 0.0);
    QCOMPARE(QColor(blank.pixel(8, 8)), bg);
    // the accent of an orange photo is orange-ish and readable on the dark background
    const auto accent = wallpaper::accentOf(source, bg);
    QVERIFY(accent.isValid());
    QVERIFY(accent.hsvHue() >= 5 && accent.hsvHue() <= 40);
    QVERIFY(wallpaper::contrast(accent, bg) >= 4.5);
    // …and darker on a light one
    const auto onPaper = wallpaper::accentOf(source, QColor("#f3efe6"));
    QVERIFY(wallpaper::contrast(onPaper, QColor("#f3efe6")) >= 4.5);
    // a grey photo has no accent
    QImage grey(32, 32, QImage::Format_RGB32);
    grey.fill(QColor("#808080"));
    QVERIFY(!wallpaper::accentOf(grey, bg).isValid());
    // render caches by content: the same request returns the same file
    const auto a = wallpaper::render(dir.path() + "/photo.png", QSize(100, 100), "dither", bg, ink, 0.5, dir.path() + "/cache");
    QVERIFY(QFile::exists(a));
    QCOMPARE(wallpaper::render(dir.path() + "/photo.png", QSize(100, 100), "dither", bg, ink, 0.5, dir.path() + "/cache"), a);
    QVERIFY(wallpaper::render(dir.path() + "/missing.png", QSize(100, 100), "dither", bg, ink, 0.5, dir.path()).isEmpty());
  }

  void looksStoreOverlayAndShare() {
    QTemporaryDir dir;
    Looks looks(nullptr, dir.path() + "/looks");
    const auto all = looks.all();
    QVERIFY(all.size() >= 7);
    QCOMPARE(all.first().toMap()["id"].toString(), "everyday");
    QVERIFY(looks.builtin("terminal"));
    QVERIFY(!looks.modified("terminal"));
    // sanitize: anything unknown falls back, nothing executable passes
    const auto clean = Looks::sanitize({{"style", "<script>"}, {"palette", "neon"}, {"heading", QVariantMap{{"case", "zigzag"}}},
                                        {"colors", QVariantMap{{"accent", "#ff0000"}, {"evil", "#000"}, {"bg", "not a color"}}},
                                        {"textScale", 9}});
    QCOMPARE(clean["style"].toString(), "studio");
    QCOMPARE(clean["palette"].toString(), "graphite");
    QCOMPARE(clean["heading"].toMap()["case"].toString(), "upper");
    QCOMPARE(clean["colors"].toMap(), (QVariantMap{{"accent", "#ff0000"}}));
    QCOMPARE(clean["textScale"].toDouble(), 2.0);
    // a change to a built-in look is its overlay; storing the shipped look again removes it
    auto terminal = looks.get("terminal");
    terminal["labels"] = QVariantMap{{"ru", QVariantMap{{"notes", "Бортжурнал"}}}};
    QVERIFY(looks.store("terminal", terminal));
    QVERIFY(looks.modified("terminal"));
    QCOMPARE(looks.get("terminal")["labels"].toMap()["ru"].toMap()["notes"].toString(), "Бортжурнал");
    QCOMPARE(Looks::nameOf(looks.get("terminal"), "ru"), "Терминал");   // the name stays the shipped one
    QVERIFY(looks.resetBuiltin("terminal"));
    QVERIFY(!looks.modified("terminal"));
    QVERIFY(looks.get("terminal")["labels"].toMap().isEmpty());
    // own looks: saved by a readable id, copied, renamed, refused under a built-in id
    const auto mine = looks.duplicate("terminal", "My Deck");
    QCOMPARE(mine, "my-my-deck");
    QVERIFY(!looks.builtin(mine));
    QVERIFY(looks.rename(mine, "Night shift"));
    QCOMPARE(looks.get(mine)["name"].toString(), "Night shift");
    QVERIFY(!looks.remove("terminal"));
    // one file carries the look and its wallpaper to someone else
    auto withPhoto = looks.get(mine);
    auto wp = withPhoto["wallpaper"].toMap();
    wp["path"] = photo(dir.path());
    withPhoto["wallpaper"] = wp;
    QVERIFY(looks.store(mine, withPhoto));
    const auto file = dir.path() + "/deck.fstheme";
    QVERIFY(looks.exportTo(mine, file));
    QFile f(file);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const auto exported = QJsonDocument::fromJson(f.readAll()).object();
    QCOMPARE(exported["format"].toString(), "field-signal-look");
    QVERIFY(!exported["wallpaper"].toObject()["data"].toString().isEmpty());
    QVERIFY(!exported["wallpaper"].toObject().contains("path"));   // no local paths leave the device
    Looks other(nullptr, dir.path() + "/elsewhere");
    const auto imported = other.importFrom(file);
    QVERIFY(!imported.isEmpty());
    const auto copy = other.get(imported);
    QCOMPARE(copy["name"].toString(), "Night shift");
    QVERIFY(QFile::exists(copy["wallpaper"].toMap()["path"].toString()));
    QVERIFY(copy["wallpaper"].toMap()["path"].toString().startsWith(dir.path() + "/elsewhere/wallpapers/"));
    // a file that is not a look is refused
    QFile junk(dir.path() + "/junk.fstheme");
    QVERIFY(junk.open(QIODevice::WriteOnly));
    junk.write("{\"style\":\"raster\"}");
    junk.close();
    QVERIFY(other.importFrom(junk.fileName()).isEmpty());
    QVERIFY(looks.remove(mine));
    QVERIFY(!looks.exists(mine));
  }

  void shellAppliesLooksAndLabels() {
    {
      Shell s;
      // a fresh profile starts with Everyday: the quiet form, plain words
      QCOMPARE(s.look(), "everyday");
      QCOMPARE(s.style(), "studio");
      QCOMPARE(s.vocabulary(), "plain");
      QCOMPARE(s.trKey("localNotes"), "Notes");
      QVERIFY(s.applyLook("terminal"));
      QCOMPARE(s.style(), "hardline");
      QCOMPARE(s.palette(), "amber");
      QCOMPARE(s.vocabulary(), "field");
      QCOMPARE(s.trKey("localNotes"), "Field log");
      QVERIFY(!s.lookModified());
      // the look's own name for things, in its language; the original stays reachable
      s.setLabel("notes", "Logbook");
      QCOMPARE(s.trKey("notes"), "Logbook");
      QCOMPARE(s.originalText("notes"), "Notes");
      QVERIFY(s.lookModified());
      QVERIFY(s.labelCandidates("").first().toMap().contains("original"));
      QVERIFY(!s.labelCandidates("Logbook").isEmpty());
      s.setLanguage("ru");
      QCOMPARE(s.trKey("notes"), "Заметки");          // labels are per language
      s.setLanguage("en");
      // captions: case, decoration, spacing; unknown values are refused
      s.setHeading("decor", "slashes");
      s.setHeading("case", "zigzag");
      QCOMPARE(s.heading()["decor"].toString(), "slashes");
      QCOMPARE(s.heading()["case"].toString(), "upper");
      // another look has its own names
      QVERIFY(s.applyLook("everyday"));
      QCOMPARE(s.trKey("notes"), "Notes");
      QVERIFY(s.applyLook("terminal"));
      QCOMPARE(s.trKey("notes"), "Logbook");
      QCOMPARE(s.heading()["decor"].toString(), "slashes");
      // a hidden label: an empty text in the catalog stays empty
      QCOMPARE(s.trKey("mastheadTag"), "FS / 01");
      // the theme carries extended tokens and a light flag
      QVERIFY(s.theme().contains("success"));
      QVERIFY(!s.theme()["light"].toBool());
      QVERIFY(s.applyLook("sun"));
      QVERIFY(s.theme()["light"].toBool());
      // fine tuning a built-in look keeps the change with it
      s.setPalette("contrast");
      QVERIFY(s.lookModified());
      // save the current appearance as an own look
      const auto id = s.saveLookAs("Mine");
      QCOMPARE(s.look(), id);
      QCOMPARE(s.palette(), "contrast");
      QCOMPARE(s.lookName(), "Mine");
    }
    // everything survives a restart
    Shell restored;
    QCOMPARE(restored.lookName(), "Mine");
    QCOMPARE(restored.palette(), "contrast");
    QVERIFY(restored.applyLook("terminal"));
    QCOMPARE(restored.trKey("notes"), "Logbook");
  }

  void adaptiveSunAndNight() {
    Shell s;
    QVERIFY(s.applyLook("terminal"));
    s.setAdaptive("sun", true);
    // bright light must hold three seconds; a moment of it changes nothing
    s.sampleLight(20000, 1000);
    QCOMPARE(s.look(), "terminal");
    s.sampleLight(20000, 4500);
    QCOMPARE(s.look(), "sun");
    QCOMPARE(s.adaptive()["active"].toString(), "sun");
    // shade for a short while does not flip back; fifteen seconds of it does
    s.sampleLight(500, 5000);
    s.sampleLight(500, 9000);
    QCOMPARE(s.look(), "sun");
    s.sampleLight(500, 21000);
    QCOMPARE(s.look(), "terminal");
    // a look picked by hand in the sun wins until the light changes
    s.sampleLight(20000, 30000);
    s.sampleLight(20000, 34000);
    QCOMPARE(s.look(), "sun");
    QVERIFY(s.applyLook("field"));
    s.sampleLight(20000, 40000);
    QCOMPARE(s.look(), "field");
    s.setAdaptive("sun", false);
    // night: after sunset at the weather city's coordinates
    s.setPlace(55.7558, 37.6173);
    s.setAdaptive("night", true);
    s.checkAdaptive(utc(2026, 6, 21, 21, 0));
    QCOMPARE(s.look(), "night");
    QCOMPARE(s.intensity(), "nightops");
    s.checkAdaptive(utc(2026, 6, 22, 9, 0));
    QCOMPARE(s.look(), "field");
    // a rule switched off while it holds gives the look back
    s.checkAdaptive(utc(2026, 6, 22, 21, 0));
    QCOMPARE(s.look(), "night");
    s.setAdaptive("night", false);
    QCOMPARE(s.look(), "field");
  }

  void lowBatteryFadesTheAccent() {
    QTemporaryDir dir;
    QDir(dir.path()).mkpath("BAT0");
    auto put = [&](const char *file, const QByteArray &value) {
      QFile f(dir.path() + "/BAT0/" + file);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write(value);
    };
    put("type", "Battery\n");
    put("capacity", "80\n");
    put("status", "Discharging\n");
    qputenv("FIELD_SIGNAL_POWER_SUPPLY", dir.path().toUtf8());
    Shell s;
    QVERIFY(s.applyLook("terminal"));
    const auto normal = s.theme()["accent"].toString();
    QCOMPARE(s.batteryLevel(), 80);
    put("capacity", "9\n");
    s.setActive(false);
    s.setActive(true);    // re-reads the status
    QCOMPARE(s.batteryLevel(), 9);
    QVERIFY(s.theme()["lowBattery"].toBool());
    QVERIFY(s.theme()["accent"].toString() != normal);
    put("status", "Charging\n");
    s.setActive(false);
    s.setActive(true);
    QVERIFY(s.charging());
    QCOMPARE(s.theme()["accent"].toString(), normal);
    s.setInfoEffects(false);
    put("status", "Discharging\n");
    s.setActive(false);
    s.setActive(true);
    QCOMPARE(s.theme()["accent"].toString(), normal);
    qunsetenv("FIELD_SIGNAL_POWER_SUPPLY");
  }

  // a charger plugged in: one splash with the level, the speed and the time to full; none at the
  // first reading, none while it stays plugged, none for a charger taken out
  void chargerPluggedIn() {
    QTemporaryDir dir;
    QDir(dir.path()).mkpath("battery");
    QDir(dir.path()).mkpath("charger");
    auto put = [&](const char *file, const QByteArray &value) {
      QFile f(dir.path() + '/' + QLatin1String(file));
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write(value);
    };
    put("battery/type", "Battery\n"); put("battery/capacity", "42\n"); put("battery/status", "Discharging\n");
    put("charger/type", "USB\n"); put("charger/online", "0\n"); put("charger/charge_type", "Fast\n");
    qputenv("FIELD_SIGNAL_POWER_SUPPLY", dir.path().toUtf8());
    {
      Shell s;
      QSignalSpy splash(&s, &Shell::chargeStarted), battery(&s, &Shell::batteryChanged);
      auto reread = [&s] { s.setActive(false); s.setActive(true); };
      reread();
      QCOMPARE(splash.count(), 0);
      put("charger/online", "1\n"); put("battery/status", "Charging\n"); put("battery/time_to_full_now", "5040\n");
      reread();
      QCOMPARE(splash.count(), 1);
      const auto info = splash.first().first().toMap();
      QCOMPARE(info["level"].toInt(), 42);
      QVERIFY(info["charging"].toBool());
      QVERIFY(info["fast"].toBool());
      QCOMPARE(info["minutesToFull"].toInt(), 84);
      QVERIFY(battery.count() >= 1);
      QVERIFY(s.charging());
      reread();
      QCOMPARE(splash.count(), 1);           // still plugged: no second splash
      put("charger/online", "0\n"); put("battery/status", "Discharging\n");
      reread();
      QCOMPARE(splash.count(), 1);
      QVERIFY(!s.charging());
      // plugged at the charge limit: power, not charging, no time to full
      put("charger/online", "1\n"); put("battery/status", "Not charging\n");
      reread();
      QCOMPARE(splash.count(), 2);
      const auto held = splash.last().first().toMap();
      QVERIFY(!held["charging"].toBool());
      QVERIFY(!held["fast"].toBool());
      QCOMPARE(held["minutesToFull"].toInt(), -1);
    }
    // low battery: one notification at 15 %, replaced at 5 % (critical), gone when charging
    {
      put("charger/online", "0\n"); put("battery/status", "Discharging\n"); put("battery/capacity", "30\n");
      Shell s;
      auto *n = qobject_cast<Notifications *>(s.notifications());
      auto reread = [&s] { s.setActive(false); s.setActive(true); };
      auto warnings = [n] {
        QVariantList out;
        for (const auto &v : n->history()) if (v.toMap()["active"].toBool()) out << v;
        return out;
      };
      reread();
      QVERIFY(warnings().isEmpty());
      put("battery/capacity", "14\n"); reread();
      QCOMPARE(warnings().size(), 1);
      QVERIFY(warnings()[0].toMap()["summary"].toString().contains("14"));
      put("battery/capacity", "12\n"); reread();
      QCOMPARE(warnings().size(), 1);               // not again on every percent
      put("battery/capacity", "5\n"); reread();
      QCOMPARE(warnings().size(), 1);               // the same notification, now critical
      QVERIFY(warnings()[0].toMap()["summary"].toString().contains("5"));
      put("charger/online", "1\n"); put("battery/status", "Charging\n"); reread();
      QVERIFY(warnings().isEmpty());
    }
    qunsetenv("FIELD_SIGNAL_POWER_SUPPLY");
  }

  void wallpaperInShell() {
    QTemporaryDir dir;
    Shell s;
    QVERIFY(s.applyLook("terminal"));
    s.setWallpaperOption("accentFromPhoto", true);
    s.setWallpaper(photo(dir.path()));
    QVERIFY(!s.wallpaper()["source"].toString().isEmpty());
    QVERIFY(QFile::exists(s.wallpaper()["file"].toString()));
    // the look keeps its own copy, and the accent came from the photo
    QVERIFY(!s.looksControl()->get("terminal")["wallpaper"].toMap()["path"].toString().startsWith(dir.path()));
    const QColor accent(s.theme()["accent"].toString());
    QVERIFY(accent.hsvHue() >= 5 && accent.hsvHue() <= 40);
    s.setWallpaperOption("treatment", "halftone");
    QCOMPARE(s.wallpaper()["treatment"].toString(), "halftone");
    s.setWallpaper("");
    QVERIFY(s.wallpaper()["source"].toString().isEmpty());
    s.setWallpaper(dir.path() + "/does-not-exist.png");
    QVERIFY(s.wallpaper()["source"].toString().isEmpty());
  }
};

QTEST_MAIN(LooksTest)
#include "looks_test.moc"
