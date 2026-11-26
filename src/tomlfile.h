// The flat `key = value` TOML files the Titan components share (~/.config/titan/*.toml):
// read raw values, and replace one key in place keeping comments and other keys.
#pragma once
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStringList>

namespace tomlfile {
inline const QString &valuePattern() {
  // an array, a quoted string or a bare word (a plain literal: moc misreads raw strings with quotes)
  static const QString pattern = "(\\[[^\\]]*\\]|\"[^\"]*\"|[^\\s#]+)";
  return pattern;
}

// key → value as written (strings keep their quotes)
inline QMap<QString, QString> read(const QString &path) {
  QMap<QString, QString> out;
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return out;
  static const QRegularExpression line(R"(^\s*([A-Za-z0-9_]+)\s*=\s*)" + valuePattern());
  for (const auto &text : QString::fromUtf8(f.readAll()).split('\n'))
    if (const auto m = line.match(text); m.hasMatch()) out.insert(m.captured(1), m.captured(2));
  return out;
}

inline QString unquote(const QString &value) {
  return value.size() >= 2 && value.startsWith('"') && value.endsWith('"') ? value.mid(1, value.size() - 2) : value;
}

// Set `key = value` (value already in TOML form). privateFile: the file holds secrets, 0600.
inline bool write(const QString &path, const QString &key, const QString &value, bool privateFile = false) {
  QStringList lines;
  QFile in(path);
  if (in.open(QIODevice::ReadOnly | QIODevice::Text)) lines = QString::fromUtf8(in.readAll()).split('\n');
  in.close();
  if (!lines.isEmpty() && lines.last().isEmpty()) lines.removeLast();
  const QRegularExpression line("^(\\s*" + QRegularExpression::escape(key) + R"(\s*=\s*))" + valuePattern() + "(.*)$");
  bool found = false;
  for (auto &text : lines) {
    const auto m = line.match(text);
    if (!m.hasMatch()) continue;
    text = m.captured(1) + value + m.captured(3);
    found = true;
    break;
  }
  if (!found) lines << key + " = " + value;
  QDir().mkpath(QFileInfo(path).absolutePath());
  QSaveFile out(path);
  if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) return false;
  if (privateFile) out.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
  out.write((lines.join('\n') + '\n').toUtf8());
  return out.commit();
}

inline QString titanConfig(const QString &name) {
  return qEnvironmentVariable("XDG_CONFIG_HOME", QDir::homePath() + "/.config") + "/titan/" + name + ".toml";
}
} // namespace tomlfile
