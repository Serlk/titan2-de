#include "backup.h"
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

namespace backup {
namespace {
constexpr qint64 MaxFile = 16 * 1024 * 1024, MaxTotal = 96 * 1024 * 1024;
// never carried: secrets and what only makes sense on this device at this moment
bool excluded(const QString &relative) {
  static const QStringList names{"lock.toml.pin", "titan-lock.fails"};
  return names.contains(QFileInfo(relative).fileName()) || relative.contains("/cache/") || relative.endsWith(".lock");
}
QString rootOf(const Roots &r, const QString &name) {
  if (name == "titan") return r.titanConfig;
  if (name == "config") return r.appConfig;
  if (name == "data") return r.appData;
  if (name == "contacts") return r.contacts;
  return {};
}
}  // namespace

Roots defaultRoots() {
  return {QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/titan",
          QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation),
          QStandardPaths::writableLocation(QStandardPaths::AppDataLocation),
          QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/contacts"};
}

QVariantMap collect(const QVariantMap &settings, const Roots &roots) {
  QVariantMap files;
  qint64 total = 0;
  const QList<QPair<QString, QStringList>> what{
      {"titan", {"*.toml", "*.json"}},                 // titan components (keyboard/config.toml too)
      {"config", {"*.json", "*.png", "*.jpg", "*.jpeg", "*.webp"}},   // looks, themes, wallpapers
      {"data", {"field-notes.txt"}},
      {"contacts", {"*.vcf"}}};
  for (const auto &[name, patterns] : what) {
    const auto root = rootOf(roots, name);
    if (root.isEmpty() || !QFileInfo(root).isDir()) continue;
    QDirIterator it(root, patterns, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      const QFileInfo info(it.next());
      const auto relative = QDir(root).relativeFilePath(info.absoluteFilePath());
      if (excluded(relative) || info.size() > MaxFile || total + info.size() > MaxTotal) continue;
      QFile f(info.absoluteFilePath());
      if (!f.open(QIODevice::ReadOnly)) continue;
      files[name + ':' + relative] = QString::fromLatin1(f.readAll().toBase64());
      total += info.size();
    }
  }
  return {{"format", "field-signal-backup"}, {"version", 1}, {"created", QDateTime::currentDateTime().toString(Qt::ISODate)},
          {"settings", settings}, {"files", files}};
}

bool write(const QVariantMap &bundle, const QString &path) {
  QDir().mkpath(QFileInfo(path).absolutePath());
  QSaveFile f(path);
  if (!f.open(QIODevice::WriteOnly)) return false;
  f.write(QJsonDocument(QJsonObject::fromVariantMap(bundle)).toJson(QJsonDocument::Compact));
  return f.commit();
}

QVariantMap read(const QString &path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly) || f.size() > 2 * MaxTotal) return {};
  const auto bundle = QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
  return bundle.value("format").toString() == "field-signal-backup" ? bundle : QVariantMap();
}

int restore(const QVariantMap &bundle, const Roots &roots, QVariantMap *settings) {
  if (bundle.value("format").toString() != "field-signal-backup" || bundle.value("version").toInt() != 1) return -1;
  int count = 0;
  const auto files = bundle.value("files").toMap();
  for (auto it = files.begin(); it != files.end(); ++it) {
    const auto name = it.key().section(':', 0, 0), relative = it.key().section(':', 1);
    const auto root = rootOf(roots, name);
    if (root.isEmpty() || relative.isEmpty() || relative.startsWith('/') || relative.split('/').contains("..") || excluded(relative))
      continue;
    const auto target = QDir(root).absoluteFilePath(relative);
    if (!QFileInfo(target).absoluteFilePath().startsWith(QDir(root).absolutePath() + '/')) continue;
    const auto data = QByteArray::fromBase64(it.value().toString().toLatin1());
    if (data.size() > MaxFile) continue;
    QDir().mkpath(QFileInfo(target).absolutePath());
    QSaveFile out(target);
    if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size() && out.commit()) ++count;
  }
  if (settings) *settings = bundle.value("settings").toMap();
  return count;
}
}  // namespace backup
