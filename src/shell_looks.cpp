// Looks, words, captions, wallpaper and the adaptive rules of the shell (see src/looks.h).
#include "shell.h"
#include "sun.h"
#include "wallpaper.h"
#include "bootsplash.h"
#include <QColor>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QScreen>
#include <QStandardPaths>
#include <QUrl>

namespace {
// the names a person meets first: offered at the top of the label editor
const QStringList kVisibleNames{
    "home", "tasks", "settings", "notes", "localNotes", "files", "system", "phone", "messages", "clock",
    "allApps", "terminal", "channel_main", "channel_system", "channel_programs", "channel_log",
    "fieldControls", "deck", "quickToggles", "notificationsSettings", "appearance", "effects", "doNotDisturb",
    "search", "favorites", "intensity_calm", "intensity_standard", "intensity_overdrive", "intensity_nightops",
    "allQuiet", "noResults", "mastheadTag", "item_media", "lockScreen", "powerMenu"};
// light thresholds (lux) for "Sunlight": in after 8000 held 3 s, out under 2500 held 15 s
constexpr double SunIn = 8000, SunOut = 2500;
constexpr qint64 SunInMs = 3000, SunOutMs = 15000;
const QStringList kImages{"png", "jpg", "jpeg", "webp"};
}  // namespace

QString Shell::lookName() const { return Looks::nameOf(m_looks.get(m_look), m_language); }

QVariantMap Shell::currentLookData() const {
  QVariantMap data{{"id", m_look}, {"style", m_style}, {"palette", m_palette}, {"intensity", m_intensity},
                   {"texture", m_texture}, {"motion", m_motion}, {"flicker", m_flicker},
                   {"vocabulary", m_vocabulary}, {"heading", m_heading}, {"labels", m_lookLabels},
                   {"colors", m_lookColors}, {"wallpaper", m_lookWallpaper}};
  // the text size is a person's own: a look carries it only when it was made for it ("Large & clear")
  if (m_looks.get(m_look).contains("textScale")) data["textScale"] = m_textScale;
  const auto stored = m_looks.get(m_look);
  data["name"] = stored.value("name");
  return data;
}

void Shell::saveCurrentLook() {
  if (m_look.isEmpty()) return;
  m_looks.store(m_look, currentLookData());
  m_lookModified = m_looks.modified(m_look);
}

void Shell::lookChanged() {
  if (m_applyingLook) return;
  saveCurrentLook();
}

void Shell::setVocabulary(const QString &v) {
  if (v == m_vocabulary || !Looks::vocabularies.contains(v)) return;
  m_vocabulary = v;
  m_settings.setValue("vocabulary", v);
  loadStrings();
  lookChanged();
  Q_EMIT appearanceChanged();
  Q_EMIT languageChanged();
  Q_EMIT favoritesChanged();
  filterApps();
}

QVariantMap Shell::labels() const { return m_lookLabels.value(m_language).toMap(); }

void Shell::setInfoEffects(bool on) {
  if (on == m_infoEffects) return;
  m_infoEffects = on;
  m_settings.setValue("infoEffects", on);
  loadTheme();
  Q_EMIT appearanceChanged();
}

bool Shell::applyLook(const QString &id) {
  if (!m_looks.exists(id)) return false;
  // a look picked by hand wins over the adaptive rules until the light or the hour changes
  if (!m_adaptActive.isEmpty() || m_adaptSun || m_adaptNight) {
    m_adaptHold = m_adaptDesired;
    m_adaptActive.clear();
    m_adaptReturn.clear();
    m_settings.setValue("adaptive/active", QString());
    m_settings.setValue("adaptive/return", QString());
    Q_EMIT adaptiveChanged();
  }
  return switchLook(id);
}

bool Shell::switchLook(const QString &id) {
  const auto data = m_looks.get(id);
  if (data.isEmpty()) return false;
  m_applyingLook = true;
  m_look = id;
  m_settings.setValue("look", id);
  setStyle(data["style"].toString());
  setPalette(data["palette"].toString());
  setIntensity(data["intensity"].toString());
  setTexture(data["texture"].toBool());
  setMotion(data["motion"].toBool());
  setFlicker(data["flicker"].toString());
  if (data.contains("textScale")) setTextScale(data["textScale"].toDouble());
  m_vocabulary = data["vocabulary"].toString();
  m_settings.setValue("vocabulary", m_vocabulary);
  m_heading = data["heading"].toMap();
  m_lookColors = data["colors"].toMap();
  m_lookLabels = data["labels"].toMap();
  m_lookWallpaper = data["wallpaper"].toMap();
  m_applyingLook = false;
  m_lookModified = m_looks.modified(id);
  loadTheme();
  loadStrings();
  renderWallpaper();
  Q_EMIT appearanceChanged();
  Q_EMIT languageChanged();
  Q_EMIT favoritesChanged();
  filterApps();
  return true;
}

QString Shell::saveLookAs(const QString &name) {
  auto data = currentLookData();
  data.remove("id");
  data["name"] = name.trimmed().isEmpty() ? lookName() : name.trimmed().left(64);
  data["textScale"] = m_textScale;
  // an own copy of the wallpaper: the new look must not lose it when the old one goes
  auto wp = data["wallpaper"].toMap();
  const auto path = wp.value("path").toString();
  const auto id = m_looks.save(data);
  if (id.isEmpty()) return {};
  if (!path.isEmpty() && QFileInfo(path).isFile()) {
    QDir().mkpath(m_looks.wallpaperDirectory());
    const auto copy = m_looks.wallpaperDirectory() + '/' + id + '.' + QFileInfo(path).suffix().toLower();
    QFile::remove(copy);
    if (QFile::copy(path, copy)) {
      wp["path"] = copy;
      data["wallpaper"] = wp;
      data["id"] = id;
      m_looks.save(data);
    }
  }
  switchLook(id);
  return id;
}

bool Shell::deleteLook(const QString &id) {
  if (m_looks.builtin(id)) return false;
  if (id == m_look) switchLook("everyday");
  if (id == m_sunLook) setAdaptive("sunLook", "sun");
  if (id == m_nightLook) setAdaptive("nightLook", "night");
  return m_looks.remove(id);
}

QString Shell::importLook(const QString &path) {
  const auto file = path.startsWith("file:") ? QUrl(path).toLocalFile() : path;
  return m_looks.importFrom(file);
}

QString Shell::exportLook(const QString &id) {
  const auto look = m_looks.get(id);
  if (look.isEmpty()) return {};
  auto dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
  if (dir.isEmpty() || !QDir().mkpath(dir)) dir = QDir::homePath();
  auto name = Looks::nameOf(look, m_language);
  name.replace(QRegularExpression("[/\\\\:*?\"<>|\\x00-\\x1f]"), "_");
  if (name.trimmed().isEmpty()) name = id;
  auto path = dir + '/' + name + ".fstheme";
  for (int n = 2; QFileInfo::exists(path); ++n) path = dir + '/' + name + " (" + QString::number(n) + ").fstheme";
  if (!m_looks.exportTo(id, path)) return {};
  notify(trKey("lookExported").arg(path));
  return path;
}

void Shell::setLabel(const QString &key, const QString &text) {
  if (key.isEmpty() || key.size() > 64 || !m_baseStrings.contains(key)) return;
  auto mine = m_lookLabels.value(m_language).toMap();
  const auto clean = text.left(80);
  // the original text (or nothing) gives the string back to the catalog
  if (clean.isEmpty() || clean == m_baseStrings.value(key).toString()) mine.remove(key);
  else mine[key] = clean;
  if (mine.isEmpty()) m_lookLabels.remove(m_language);
  else m_lookLabels[m_language] = mine;
  loadStrings();
  lookChanged();
  Q_EMIT languageChanged();
  Q_EMIT favoritesChanged();
  filterApps();
}

void Shell::resetLabels() {
  if (!m_lookLabels.contains(m_language)) return;
  m_lookLabels.remove(m_language);
  loadStrings();
  lookChanged();
  Q_EMIT languageChanged();
  Q_EMIT favoritesChanged();
  filterApps();
}

QString Shell::originalText(const QString &key) const { return m_baseStrings.value(key, key).toString(); }

QVariantList Shell::labelCandidates(const QString &search) const {
  QVariantList out;
  const auto needle = search.trimmed();
  const auto mine = m_lookLabels.value(m_language).toMap();
  auto row = [&](const QString &key) {
    return QVariantMap{{"key", key}, {"original", m_baseStrings.value(key)}, {"current", m_strings.value(key)},
                       {"custom", mine.contains(key)}};
  };
  auto fits = [&](const QString &key) {
    const auto text = m_baseStrings.value(key).toString();
    return text.size() <= 80 && !text.contains('\n');
  };
  if (needle.isEmpty()) {
    for (const auto &key : kVisibleNames)
      if (m_baseStrings.contains(key)) out << row(key);
    // what the look already renamed elsewhere stays visible
    for (auto it = mine.begin(); it != mine.end(); ++it)
      if (!kVisibleNames.contains(it.key())) out << row(it.key());
    return out;
  }
  for (auto it = m_baseStrings.begin(); it != m_baseStrings.end() && out.size() < 80; ++it) {
    if (!fits(it.key())) continue;
    if (it.value().toString().contains(needle, Qt::CaseInsensitive) || m_strings.value(it.key()).toString().contains(needle, Qt::CaseInsensitive)
        || it.key().contains(needle, Qt::CaseInsensitive))
      out << row(it.key());
  }
  return out;
}

void Shell::setHeading(const QString &key, const QVariant &value) {
  auto h = m_heading;
  if (key == "case" && Looks::headingCases.contains(value.toString())) h["case"] = value.toString();
  else if (key == "decor" && Looks::headingDecors.contains(value.toString())) h["decor"] = value.toString();
  else if (key == "spacing") h["spacing"] = qBound(0.0, value.toDouble(), 4.0);
  else return;
  if (h == m_heading) return;
  m_heading = h;
  lookChanged();
  Q_EMIT appearanceChanged();
}

void Shell::setLookColor(const QString &token, const QString &color) {
  static const QStringList tokens{"accent", "bg", "surface", "ink", "muted", "line", "selected", "onSelected", "danger"};
  if (!tokens.contains(token)) return;
  if (color.isEmpty()) m_lookColors.remove(token);
  else if (QColor::isValidColorName(color)) m_lookColors[token] = QColor::fromString(color).name();
  else return;
  loadTheme();
  renderWallpaper();
  lookChanged();
  Q_EMIT appearanceChanged();
}

QVariantList Shell::wallpaperCandidates() const {
  QStringList roots{QStandardPaths::writableLocation(QStandardPaths::PicturesLocation),
                    QStandardPaths::writableLocation(QStandardPaths::DownloadLocation), QDir::homePath() + "/DCIM",
                    m_looks.wallpaperDirectory()};
  roots.removeDuplicates();
  QList<QFileInfo> found;
  for (const auto &root : roots) {
    if (root.isEmpty() || !QFileInfo(root).isDir()) continue;
    QDirIterator it(root, {"*.png", "*.jpg", "*.jpeg", "*.webp", "*.PNG", "*.JPG", "*.JPEG", "*.WEBP"}, QDir::Files,
                    QDirIterator::Subdirectories);
    int seen = 0;
    while (it.hasNext() && seen < 400) {
      const QFileInfo info(it.next());
      // two levels deep at most: Pictures/Camera, DCIM/Camera
      if (info.absoluteFilePath().mid(root.size()).count('/') > 3) continue;
      found << info;
      ++seen;
    }
  }
  std::sort(found.begin(), found.end(), [](const QFileInfo &a, const QFileInfo &b) { return a.lastModified() > b.lastModified(); });
  QVariantList out;
  QStringList paths;
  for (const auto &info : found) {
    if (paths.contains(info.absoluteFilePath())) continue;
    paths << info.absoluteFilePath();
    out << QVariantMap{{"path", info.absoluteFilePath()}, {"url", QUrl::fromLocalFile(info.absoluteFilePath()).toString()},
                       {"name", info.fileName()}};
    if (out.size() >= 120) break;
  }
  return out;
}

void Shell::setWallpaper(const QString &given) {
  const auto path = given.startsWith("file:") ? QUrl(given).toLocalFile() : given;
  const auto old = m_lookWallpaper.value("path").toString();
  if (path.isEmpty()) {
    m_lookWallpaper.remove("path");
    if (m_lookWallpaper.value("accentFromPhoto").toBool()) m_lookColors.remove("accent");
  } else {
    const QFileInfo info(path);
    if (!info.isFile() || !kImages.contains(info.suffix().toLower()) || info.size() > 16 * 1024 * 1024 ||
        QImageReader(path).size().isEmpty())
      return;
    // the look keeps its own copy: moving or deleting the photo does not take the wallpaper
    QDir().mkpath(m_looks.wallpaperDirectory());
    QCryptographicHash hash(QCryptographicHash::Sha1);
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) hash.addData(&f);
    const auto copy = m_looks.wallpaperDirectory() + '/' + hash.result().toHex().left(12) + '.' + info.suffix().toLower();
    if (QFileInfo(copy).absoluteFilePath() != info.absoluteFilePath() && !QFile::exists(copy) && !QFile::copy(path, copy)) return;
    m_lookWallpaper["path"] = copy;
    if (m_lookWallpaper.value("accentFromPhoto").toBool()) {
      QImageReader reader(copy);
      reader.setScaledSize(reader.size().scaled(256, 256, Qt::KeepAspectRatio));
      const auto accent = wallpaper::accentOf(reader.read(), QColor(m_theme.value("bg").toString()));
      if (accent.isValid()) m_lookColors["accent"] = accent.name();
    }
  }
  // a replaced copy nobody else uses is dropped
  if (!old.isEmpty() && old != m_lookWallpaper.value("path").toString() && old.startsWith(m_looks.wallpaperDirectory() + '/')) {
    bool used = false;
    for (const auto &v : m_looks.all())
      if (v.toMap().value("id") != m_look && v.toMap().value("wallpaper").toString() == old) used = true;
    if (!used) QFile::remove(old);
  }
  loadTheme();
  renderWallpaper();
  lookChanged();
  Q_EMIT appearanceChanged();
}

void Shell::setWallpaperOption(const QString &key, const QVariant &value) {
  if (key == "treatment" && Looks::treatments.contains(value.toString())) m_lookWallpaper["treatment"] = value.toString();
  else if (key == "strength") m_lookWallpaper["strength"] = qBound(0.0, value.toDouble(), 1.0);
  else if (key == "home" || key == "lock") m_lookWallpaper[key] = value.toBool();
  else if (key == "accentFromPhoto") {
    m_lookWallpaper[key] = value.toBool();
    if (!value.toBool()) m_lookColors.remove("accent");
    else if (const auto path = m_lookWallpaper.value("path").toString(); !path.isEmpty()) {
      QImageReader reader(path);
      reader.setScaledSize(reader.size().scaled(256, 256, Qt::KeepAspectRatio));
      const auto accent = wallpaper::accentOf(reader.read(), QColor(m_theme.value("bg").toString()));
      if (accent.isValid()) m_lookColors["accent"] = accent.name();
    }
    loadTheme();
  } else return;
  renderWallpaper();
  lookChanged();
  Q_EMIT appearanceChanged();
}

void Shell::renderWallpaper() {
  const auto path = m_lookWallpaper.value("path").toString();
  QVariantMap next;
  if (!path.isEmpty() && QFileInfo(path).isFile()) {
    QSize size(1440, 1440);
    if (auto *screen = QGuiApplication::primaryScreen()) {
      const auto s = screen->size() * screen->devicePixelRatio();
      if (s.width() >= 320 && s.height() >= 320) size = s.boundedTo(QSize(2560, 2560));
    }
    const auto cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    const auto treated = wallpaper::render(path, size, m_lookWallpaper.value("treatment", "duotone").toString(),
                                           QColor(m_theme.value("bg").toString()), QColor(m_theme.value("accent").toString()),
                                           m_lookWallpaper.value("strength", 0.55).toDouble(), cache);
    if (!treated.isEmpty()) {
      next = m_lookWallpaper;
      next["source"] = QUrl::fromLocalFile(treated).toString();
      next["file"] = treated;
    }
  }
  if (next.isEmpty()) {
    next = m_lookWallpaper;
    next["source"] = QString();
  }
  if (next == m_wallpaper) return;
  m_wallpaper = next;
  Q_EMIT wallpaperChanged();
}

// ---------------------------------------------------------------- adaptive looks

QVariantMap Shell::adaptive() const {
  QVariantMap out{{"sun", m_adaptSun}, {"night", m_adaptNight}, {"sunLook", m_sunLook}, {"nightLook", m_nightLook},
                  {"active", m_adaptActive}, {"lux", m_lux}, {"sensor", m_lux >= 0}};
  const bool located = m_settings.contains("weather/latitude");
  out["located"] = located;
  if (located) {
    const auto day = sun::times(QDate::currentDate(), m_settings.value("weather/latitude").toDouble(),
                                m_settings.value("weather/longitude").toDouble());
    if (day.sunrise) out["sunrise"] = day.sunrise->toLocalTime().toString("HH:mm");
    if (day.sunset) out["sunset"] = day.sunset->toLocalTime().toString("HH:mm");
  }
  return out;
}

void Shell::setAdaptive(const QString &key, const QVariant &value) {
  if (key == "sun") { m_adaptSun = value.toBool(); updateLightWanted(); }
  else if (key == "night") m_adaptNight = value.toBool();
  else if (key == "sunLook" && m_looks.exists(value.toString())) m_sunLook = value.toString();
  else if (key == "nightLook" && m_looks.exists(value.toString())) m_nightLook = value.toString();
  else return;
  m_settings.setValue("adaptive/" + key, value);
  m_adaptHold = "-";
  // a rule switched off while it holds its look: the person's look comes back
  if ((key == "sun" && !m_adaptSun && m_adaptActive == "sun") || (key == "night" && !m_adaptNight && m_adaptActive == "night")) {
    const auto back = m_adaptReturn;
    m_adaptActive.clear();
    m_adaptReturn.clear();
    m_settings.setValue("adaptive/active", QString());
    m_settings.setValue("adaptive/return", QString());
    if (!back.isEmpty()) switchLook(back);
  }
  Q_EMIT adaptiveChanged();
  checkAdaptive();
}

void Shell::setPlace(double latitude, double longitude) {
  m_settings.setValue("weather/latitude", latitude);
  m_settings.setValue("weather/longitude", longitude);
  checkAdaptive();
}

void Shell::sampleLight(double lux, qint64 nowMs) {
  if (nowMs < 0) nowMs = QDateTime::currentMSecsSinceEpoch();
  const bool first = m_lux < 0;
  m_lux = lux;
  // hysteresis: sunlight must hold a few seconds, shade longer, so a passing cloud or a hand
  // over the sensor does not flip the whole interface
  if (lux >= SunIn) { if (!m_brightSince) m_brightSince = nowMs; m_dimSince = 0; }
  else if (lux <= SunOut) { if (!m_dimSince) m_dimSince = nowMs; m_brightSince = 0; }
  else { m_brightSince = 0; m_dimSince = 0; }
  if (!m_bright && m_brightSince && nowMs - m_brightSince >= SunInMs) m_bright = true;
  if (m_bright && m_dimSince && nowMs - m_dimSince >= SunOutMs) m_bright = false;
  if (first) Q_EMIT adaptiveChanged();
  checkAdaptive();
}

void Shell::checkAdaptive(const QDateTime &now) {
  QString desired;
  if (m_adaptSun && m_bright) desired = "sun";
  else if (m_adaptNight && m_settings.contains("weather/latitude") &&
           sun::dark(now, m_settings.value("weather/latitude").toDouble(), m_settings.value("weather/longitude").toDouble()))
    desired = "night";
  m_adaptDesired = desired;
  if (desired == m_adaptActive) return;
  // the person picked a look while a rule held: it stays theirs until the condition changes
  if (m_adaptHold != "-") {
    if (desired == m_adaptHold) return;
    m_adaptHold = "-";
  }
  if (m_adaptActive.isEmpty()) m_adaptReturn = m_look;
  const auto target = desired == "sun" ? m_sunLook : desired == "night" ? m_nightLook : m_adaptReturn;
  m_adaptActive = desired;
  if (desired.isEmpty()) m_adaptReturn.clear();
  m_settings.setValue("adaptive/active", m_adaptActive);
  m_settings.setValue("adaptive/return", m_adaptReturn);
  if (!target.isEmpty() && target != m_look) switchLook(target);
  Q_EMIT adaptiveChanged();
}

QVariantMap Shell::previewColors(const QString &lookId) const {
  const auto look = m_looks.get(lookId);
  if (look.isEmpty()) return {};
  auto read = [](const QString &path) {
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object().toVariantMap() : QVariantMap();
  };
  auto colors = read(":/themes/palettes.json").value("palettes").toMap().value(look["palette"].toString()).toMap();
  const auto style = read(":/themes/" + look["style"].toString() + ".json");
  if (style.value("selection").toString() == "tint") {
    const QColor a(colors["surface"].toString()), b(colors["accent"].toString());
    const qreal t = colors["light"].toBool() ? 0.16 : 0.12;
    colors["selected"] = QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                                          a.blueF() + (b.blueF() - a.blueF()) * t).name();
    colors["onSelected"] = colors["ink"];
  }
  const auto own = look["colors"].toMap();
  for (auto it = own.begin(); it != own.end(); ++it) colors[it.key()] = it.value();
  if (look["intensity"] == "nightops")
    colors = {{"bg", "#040000"}, {"surface", "#110303"}, {"ink", "#c4382b"}, {"muted", "#7d241c"}, {"accent", "#e8392a"},
              {"line", "#3d0d09"}, {"selected", "#b52c20"}, {"onSelected", "#040000"}, {"light", false}};
  colors["style"] = look["style"];
  return colors;
}

QVariantList Shell::lookFiles() const {
  QVariantList out;
  QList<QFileInfo> found;
  for (const auto &root : {QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                           QStandardPaths::writableLocation(QStandardPaths::DownloadLocation), QDir::homePath()}) {
    if (root.isEmpty()) continue;
    for (const auto &info : QDir(root).entryInfoList({"*.fstheme"}, QDir::Files, QDir::Time)) found << info;
  }
  QStringList seen;
  for (const auto &info : found) {
    if (seen.contains(info.absoluteFilePath())) continue;
    seen << info.absoluteFilePath();
    out << QVariantMap{{"path", info.absoluteFilePath()}, {"name", info.completeBaseName()},
                       {"folder", QDir::home().relativeFilePath(info.absolutePath())}};
  }
  return out;
}

QString Shell::exportBootSplash() {
  const auto dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/bootsplash";
  QDir(dir).removeRecursively();
  if (!bootsplash::write(m_theme, lookName(), dir)) return {};
  notify(trKey("bootSplashWritten").arg(dir));
  return dir;
}

void Shell::finishSetup() {
  m_settings.setValue("setup/done", true);
  if (!m_firstRun) return;
  m_firstRun = false;
  Q_EMIT firstRunChanged();
}

void Shell::showWelcome() {
  if (m_firstRun) return;
  m_firstRun = true;
  presentPage("home");
  Q_EMIT firstRunChanged();
}

// ---------------------------------------------------------------- quiet hours
bool Shell::inQuietHours(const QTime &now, const QTime &from, const QTime &to) {
  if (!from.isValid() || !to.isValid() || from == to) return false;
  return from < to ? (now >= from && now < to) : (now >= from || now < to);   // across midnight
}

QVariantMap Shell::dndSchedule() const {
  return {{"on", m_settings.value("dnd/scheduleOn", false).toBool()}, {"from", m_settings.value("dnd/from", "22:00").toString()},
          {"to", m_settings.value("dnd/to", "07:00").toString()}};
}

void Shell::setDndSchedule(const QString &key, const QVariant &value) {
  if (key == "on") m_settings.setValue("dnd/scheduleOn", value.toBool());
  else if ((key == "from" || key == "to") && QTime::fromString(value.toString(), "HH:mm").isValid())
    m_settings.setValue("dnd/" + key, value.toString());
  else return;
  m_quietWindow = -1;   // re-evaluate now: switching the schedule on inside the hours makes it quiet
  checkQuietHours(QTime::currentTime());
  Q_EMIT dndScheduleChanged();
}

// at the edges of the quiet hours only, so a hand-made change in between stays as it was
void Shell::checkQuietHours(const QTime &now) {
  const auto s = dndSchedule();
  if (!s["on"].toBool()) { m_quietWindow = -1; return; }
  const int inside = inQuietHours(now, QTime::fromString(s["from"].toString(), "HH:mm"), QTime::fromString(s["to"].toString(), "HH:mm")) ? 1 : 0;
  if (inside == m_quietWindow) return;
  const bool edge = m_quietWindow >= 0 || inside;
  m_quietWindow = inside;
  if (edge) m_notifications.setQuiet(inside == 1);
}
