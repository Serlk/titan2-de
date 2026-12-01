#include "looks.h"
#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

const QStringList Looks::styles{"hardline", "raster", "relay", "studio", "paper"};
const QStringList Looks::palettes{"amber", "phosphor", "red", "graphite", "paper", "contrast"};
const QStringList Looks::vocabularies{"field", "plain"};
const QStringList Looks::headingCases{"asis", "upper", "title", "lower"};
// auto: the style decides (raster brackets its captions, the others leave them bare)
const QStringList Looks::headingDecors{"auto", "none", "slashes", "brackets", "chevron", "underscore", "hash", "dots", "angle"};
const QStringList Looks::treatments{"duotone", "dither", "halftone", "photo"};

namespace {
const QStringList kIntensities{"calm", "standard", "overdrive", "nightops"};
const QStringList kColorTokens{"bg", "surface", "ink", "muted", "accent", "line", "selected", "onSelected", "danger",
                               "success", "warning", "info"};
constexpr int MaxLabel = 80, MaxLabels = 400;
constexpr qint64 MaxWallpaper = 16 * 1024 * 1024;

QVariantMap readJson(const QString &path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly) || f.size() > 4 * MaxWallpaper) return {};
  return QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
}
bool writeJson(const QString &path, const QVariantMap &data) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QSaveFile out(path);
  if (!out.open(QIODevice::WriteOnly)) return false;
  out.write(QJsonDocument(QJsonObject::fromVariantMap(data)).toJson(QJsonDocument::Indented));
  return out.commit();
}
QString pick(const QVariant &v, const QStringList &allowed, const QString &fallback) {
  const auto s = v.toString();
  return allowed.contains(s) ? s : fallback;
}
}  // namespace

Looks::Looks(QObject *parent, const QString &directory) : QObject(parent), m_directory(directory) {
  if (m_directory.isEmpty())
    m_directory = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/looks";
  for (const auto &v : readJson(":/themes/looks.json").value("looks").toList()) {
    auto look = sanitize(v.toMap());
    look["builtin"] = true;
    m_builtin << look;
  }
}

QVariantMap Looks::sanitize(const QVariantMap &in) {
  QVariantMap out;
  static const QRegularExpression idPattern("^[a-z0-9][a-z0-9-]{0,47}$");
  const auto id = in.value("id").toString();
  if (idPattern.match(id).hasMatch()) out["id"] = id;
  // a name: one string (an own look) or {en, ru, …} (the built-ins)
  if (in.value("name").typeId() == QMetaType::QVariantMap) {
    QVariantMap names;
    const auto map = in.value("name").toMap();
    for (auto it = map.begin(); it != map.end(); ++it)
      if (it.key().size() <= 8) names[it.key()] = it.value().toString().left(64);
    out["name"] = names;
  } else {
    out["name"] = in.value("name").toString().trimmed().left(64);
  }
  if (in.value("hint").typeId() == QMetaType::QVariantMap) out["hint"] = in.value("hint");
  out["style"] = pick(in.value("style"), styles, "studio");
  out["palette"] = pick(in.value("palette"), palettes, "graphite");
  out["intensity"] = pick(in.value("intensity"), kIntensities, "calm");
  out["texture"] = in.value("texture", false).toBool();
  out["motion"] = in.value("motion", true).toBool();
  out["flicker"] = in.value("flicker").toString() == "always" ? "always" : "touch";
  if (in.contains("textScale")) out["textScale"] = qBound(0.85, in.value("textScale").toDouble(), 2.0);
  out["vocabulary"] = pick(in.value("vocabulary"), vocabularies, "plain");
  const auto heading = in.value("heading").toMap();
  out["heading"] = QVariantMap{{"case", pick(heading.value("case"), headingCases, "upper")},
                               {"decor", pick(heading.value("decor"), headingDecors, "auto")},
                               {"spacing", qBound(0.0, heading.value("spacing", 0.6).toDouble(), 4.0)}};
  // labels: {language: {string key: text}} — what this look calls things
  QVariantMap labels;
  int count = 0;
  const auto languages = in.value("labels").toMap();
  for (auto lang = languages.begin(); lang != languages.end(); ++lang) {
    if (lang.key().size() > 8) continue;
    QVariantMap texts;
    const auto map = lang.value().toMap();
    for (auto it = map.begin(); it != map.end() && count < MaxLabels; ++it) {
      if (it.key().size() > 64) continue;
      texts[it.key()] = it.value().toString().left(MaxLabel);
      ++count;
    }
    if (!texts.isEmpty()) labels[lang.key()] = texts;
  }
  out["labels"] = labels;
  QVariantMap colors;
  const auto given = in.value("colors").toMap();
  for (auto it = given.begin(); it != given.end(); ++it)
    if (kColorTokens.contains(it.key()) && QColor::isValidColorName(it.value().toString()))
      colors[it.key()] = QColor::fromString(it.value().toString()).name();
  out["colors"] = colors;
  const auto wp = in.value("wallpaper").toMap();
  QVariantMap wallpaper{{"treatment", pick(wp.value("treatment"), treatments, "duotone")},
                        {"strength", qBound(0.0, wp.value("strength", 0.55).toDouble(), 1.0)},
                        {"accentFromPhoto", wp.value("accentFromPhoto", false).toBool()},
                        {"home", wp.value("home", true).toBool()},
                        {"lock", wp.value("lock", true).toBool()}};
  const auto path = wp.value("path").toString();
  if (path.startsWith('/') && !path.contains("/../")) wallpaper["path"] = path;
  out["wallpaper"] = wallpaper;
  return out;
}

QString Looks::nameOf(const QVariantMap &look, const QString &language) {
  const auto name = look.value("name");
  if (name.typeId() == QMetaType::QVariantMap) {
    const auto map = name.toMap();
    return map.value(language, map.value("en")).toString();
  }
  return name.toString();
}

QString Looks::fileOf(const QString &id) const { return m_directory + '/' + id + ".json"; }
QString Looks::overlayOf(const QString &id) const { return m_directory + "/builtin/" + id + ".json"; }

QVariantMap Looks::original(const QString &id) const {
  for (const auto &l : m_builtin)
    if (l["id"] == id) return l;
  return {};
}
bool Looks::modified(const QString &id) const { return builtin(id) && QFile::exists(overlayOf(id)); }

bool Looks::store(const QString &id, const QVariantMap &look) {
  if (builtin(id)) {
    auto data = sanitize(look);
    const auto shipped = original(id);
    // the shipped name and hint stay: an overlay changes the look, not what it is called
    data["id"] = id;
    data["name"] = shipped["name"];
    data["hint"] = shipped["hint"];
    data.remove("builtin");
    data["version"] = 1;
    auto pristine = shipped;
    pristine.remove("builtin");
    pristine["version"] = 1;
    if (data == pristine) { QFile::remove(overlayOf(id)); Q_EMIT changed(); return true; }
    const bool ok = writeJson(overlayOf(id), data);
    Q_EMIT changed();
    return ok;
  }
  if (!exists(id)) return false;
  auto data = look;
  data["id"] = id;
  data["name"] = get(id)["name"];
  return save(data) == id;
}

// another look shows this picture too (a copy of a look keeps its wallpaper's path; pictures are
// stored once, named by their content): it stays on disk
bool Looks::wallpaperShared(const QString &path, const QString &exceptId) const {
  for (const auto &v : all()) {
    const auto look = v.toMap();
    if (look.value("id").toString() != exceptId && look.value("wallpaper").toString() == path) return true;
  }
  return false;
}

bool Looks::resetBuiltin(const QString &id) {
  if (!modified(id)) return false;
  const auto overlay = readJson(overlayOf(id));
  const auto wallpaper = overlay.value("wallpaper").toMap().value("path").toString();
  if (wallpaper.startsWith(wallpaperDirectory() + '/') && !wallpaperShared(wallpaper, id)) QFile::remove(wallpaper);
  const bool ok = QFile::remove(overlayOf(id));
  Q_EMIT changed();
  return ok;
}

bool Looks::builtin(const QString &id) const {
  return std::any_of(m_builtin.begin(), m_builtin.end(), [&](const QVariantMap &l) { return l["id"] == id; });
}

QVariantMap Looks::get(const QString &id) const {
  for (const auto &l : m_builtin)
    if (l["id"] == id) {
      const auto overlay = readJson(overlayOf(id));
      if (overlay.isEmpty()) return l;
      auto look = sanitize(overlay);
      look["id"] = id;
      look["name"] = l["name"];
      look["hint"] = l["hint"];
      look["builtin"] = true;
      return look;
    }
  static const QRegularExpression idPattern("^[a-z0-9][a-z0-9-]{0,47}$");
  if (!idPattern.match(id).hasMatch()) return {};
  auto look = readJson(fileOf(id));
  if (look.isEmpty()) return {};
  look["id"] = id;
  look = sanitize(look);
  look["builtin"] = false;
  return look;
}

QVariantList Looks::all() const {
  QVariantList out;
  auto summary = [this](const QVariantMap &l) {
    return QVariantMap{{"id", l["id"]}, {"name", nameOf(l, m_language)},
                       {"hint", l.value("hint").toMap().value(m_language, l.value("hint").toMap().value("en"))},
                       {"builtin", l["builtin"]}, {"modified", modified(l["id"].toString())}, {"style", l["style"]}, {"palette", l["palette"]},
                       {"intensity", l["intensity"]}, {"vocabulary", l["vocabulary"]}, {"colors", l["colors"]},
                       {"wallpaper", l.value("wallpaper").toMap().value("path")}};
  };
  for (const auto &l : m_builtin) out << summary(get(l["id"].toString()));
  QDir dir(m_directory);
  for (const auto &file : dir.entryList({"*.json"}, QDir::Files, QDir::Name)) {
    const auto look = get(QFileInfo(file).completeBaseName());
    if (!look.isEmpty()) out << summary(look);
  }
  return out;
}

QString Looks::freeId(const QString &name) const {
  // a readable slug: latin letters and digits of the name, else "look"
  QString slug;
  for (const QChar c : name.toLower()) {
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) slug += c;
    else if (!slug.endsWith('-') && !slug.isEmpty()) slug += '-';
  }
  while (slug.endsWith('-')) slug.chop(1);
  slug = slug.left(32);
  if (slug.isEmpty()) slug = "look";
  QString id = "my-" + slug;
  for (int n = 2; builtin(id) || QFile::exists(fileOf(id)); ++n) id = "my-" + slug + '-' + QString::number(n);
  return id;
}

QString Looks::save(QVariantMap look) {
  auto id = look.value("id").toString();
  if (id.isEmpty() || builtin(id)) id = freeId(look.value("name").toString());
  look["id"] = id;
  auto clean = sanitize(look);
  clean.remove("builtin");
  clean["version"] = 1;
  if (!writeJson(fileOf(id), clean)) return {};
  Q_EMIT changed();
  return id;
}

bool Looks::remove(const QString &id) {
  if (builtin(id) || !exists(id)) return false;
  const auto look = get(id);
  // its wallpaper goes too when it lives among the looks' own copies
  const auto wallpaper = look.value("wallpaper").toMap().value("path").toString();
  if (wallpaper.startsWith(wallpaperDirectory() + '/') && !wallpaperShared(wallpaper, id)) QFile::remove(wallpaper);
  const bool ok = QFile::remove(fileOf(id));
  Q_EMIT changed();
  return ok;
}

QString Looks::duplicate(const QString &id, const QString &name) {
  auto look = get(id);
  if (look.isEmpty()) return {};
  look.remove("id");
  look.remove("hint");
  look["name"] = name.trimmed().isEmpty() ? nameOf(look, m_language) : name.trimmed();
  return save(look);
}

bool Looks::rename(const QString &id, const QString &name) {
  if (builtin(id) || name.trimmed().isEmpty()) return false;
  auto look = get(id);
  if (look.isEmpty()) return false;
  look["name"] = name.trimmed();
  return save(look) == id;
}

bool Looks::exportTo(const QString &id, const QString &path) const {
  auto look = get(id);
  if (look.isEmpty()) return false;
  look.remove("builtin");
  if (look.value("name").typeId() == QMetaType::QVariantMap) look["name"] = nameOf(look, m_language);
  look["format"] = "field-signal-look";
  look["version"] = 1;
  auto wallpaper = look.value("wallpaper").toMap();
  const QFileInfo image(wallpaper.value("path").toString());
  if (image.isFile() && image.size() <= MaxWallpaper) {
    QFile f(image.absoluteFilePath());
    if (f.open(QIODevice::ReadOnly)) {
      wallpaper["data"] = QString::fromLatin1(f.readAll().toBase64());
      wallpaper["suffix"] = image.suffix().toLower().left(5);
    }
  }
  wallpaper.remove("path");
  look["wallpaper"] = wallpaper;
  return writeJson(path, look);
}

QString Looks::importFrom(const QString &path) {
  const QFileInfo info(path);
  if (!info.isFile() || info.size() > 4 * MaxWallpaper) return {};
  auto look = readJson(path);
  if (look.value("format").toString() != "field-signal-look") return {};
  auto wallpaper = look.value("wallpaper").toMap();
  const auto data = QByteArray::fromBase64(wallpaper.value("data").toString().toLatin1());
  wallpaper.remove("data");
  wallpaper.remove("path");
  look["wallpaper"] = wallpaper;
  look.remove("id");
  if (look.value("name").toString().trimmed().isEmpty()) look["name"] = info.completeBaseName();
  const auto id = save(look);
  if (id.isEmpty()) return {};
  static const QStringList images{"png", "jpg", "jpeg", "webp"};
  const auto suffix = wallpaper.value("suffix").toString();
  if (!data.isEmpty() && data.size() <= MaxWallpaper && images.contains(suffix)) {
    QDir().mkpath(wallpaperDirectory());
    const auto file = wallpaperDirectory() + '/' + id + '.' + suffix;
    QSaveFile out(file);
    if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size() && out.commit()) {
      auto saved = get(id);
      auto wp = saved.value("wallpaper").toMap();
      wp["path"] = file;
      saved["wallpaper"] = wp;
      save(saved);
    }
  }
  return id;
}
