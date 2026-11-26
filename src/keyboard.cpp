#include "keyboard.h"
#include "tomlfile.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>

namespace {
const QStringList kBoolOptions{"suggestions", "autocorrect", "autocapitalize", "learn", "clipboard_history"};
const QStringList kLongPress{"alt", "shift", "variations", "sym", "off"};
const QStringList kDefaultLayouts{"qwerty", "russian_standard"};

QString tomlList(const QStringList &items) {
  QStringList quoted;
  for (const auto &item : items) quoted << '"' + item + '"';
  return '[' + quoted.join(", ") + ']';
}
} // namespace

Keyboard::Keyboard(QObject *parent, const QString &dataDir, const QString &configPath)
    : QObject(parent) {
  QString data = dataDir;
  if (data.isEmpty()) data = qEnvironmentVariable("TITAN_KEYBOARD_DATA", "/usr/share/titan-keyboard/data");
  const QDir layouts(data + "/plektra/layouts");
  for (const auto &file : layouts.entryList({"*.json"}, QDir::Files, QDir::Name)) {
    QFile f(layouts.filePath(file));
    if (!f.open(QIODevice::ReadOnly)) continue;
    const auto name = QJsonDocument::fromJson(f.readAll()).object().value("name").toString();
    const auto id = file.chopped(5);
    m_names.insert(id, name.isEmpty() ? id : name);
  }
  m_config = configPath.isEmpty()
                 ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/titan/keyboard/config.toml"
                 : configPath;
  // The engine and other editors replace the file atomically: watch the directory too.
  QDir().mkpath(QFileInfo(m_config).absolutePath());
  m_watcher.addPath(QFileInfo(m_config).absolutePath());
  connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &Keyboard::load);
  connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, &Keyboard::load);
  load();
}

QVariant Keyboard::parseValue(const QString &text) {
  const auto v = text.trimmed();
  if (v == "true" || v == "false") return v == "true";
  if (v.size() >= 2 && v.startsWith('"') && v.endsWith('"')) return v.mid(1, v.size() - 2);
  if (v.startsWith('[') && v.endsWith(']')) {
    QStringList items;
    static const QRegularExpression item(R"re("([^"]*)")re");
    for (auto it = item.globalMatch(v); it.hasNext();) items << it.next().captured(1);
    return items;
  }
  bool ok = false;
  const int number = v.toInt(&ok);
  return ok ? QVariant(number) : QVariant();
}

void Keyboard::load() {
  QVariantMap options{{"long_press", "alt"}};
  for (const auto &key : kBoolOptions) options.insert(key, true);
  QStringList enabled = kDefaultLayouts;
  QFile f(m_config);
  if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
    static const QRegularExpression line(R"(^\s*([a-z_]+)\s*=\s*(\[[^\]]*\]|"[^"]*"|[^\s#]+))");
    for (const auto &text : QString::fromUtf8(f.readAll()).split('\n')) {
      const auto m = line.match(text);
      if (!m.hasMatch()) continue;
      const auto key = m.captured(1);
      const auto value = parseValue(m.captured(2));
      if (key == "layouts" && value.typeId() == QMetaType::QStringList) enabled = value.toStringList();
      else if (key == "long_press" && kLongPress.contains(value.toString())) options[key] = value;
      else if (kBoolOptions.contains(key) && value.typeId() == QMetaType::Bool) options[key] = value;
    }
  }
  // Only layouts the engine actually has, as the engine itself does
  enabled.erase(std::remove_if(enabled.begin(), enabled.end(), [this](const QString &id) { return !m_names.contains(id); }),
                enabled.end());
  if (enabled.isEmpty() && m_names.contains("qwerty")) enabled = {"qwerty"};
  if (QFile::exists(m_config) && !m_watcher.files().contains(m_config)) m_watcher.addPath(m_config);
  if (enabled == m_enabled && options == m_options) return;
  m_enabled = enabled;
  m_options = options;
  Q_EMIT changed();
}

QVariantList Keyboard::layouts() const {
  QVariantList out;
  for (int i = 0; i < m_enabled.size(); ++i)
    out << QVariantMap{{"id", m_enabled[i]}, {"name", m_names.value(m_enabled[i])}, {"enabled", true}, {"position", i + 1}};
  for (auto it = m_names.cbegin(); it != m_names.cend(); ++it)
    if (!m_enabled.contains(it.key()))
      out << QVariantMap{{"id", it.key()}, {"name", it.value()}, {"enabled", false}, {"position", 0}};
  return out;
}

void Keyboard::setOption(const QString &key, const QVariant &value) {
  if (kBoolOptions.contains(key)) write(key, value.toBool() ? "true" : "false");
  else if (key == "long_press" && kLongPress.contains(value.toString())) write(key, '"' + value.toString() + '"');
}

void Keyboard::setLayout(const QString &id, bool enabled) {
  if (!m_names.contains(id)) return;
  auto layouts = m_enabled;
  if (enabled && !layouts.contains(id)) layouts << id;
  else if (!enabled && layouts.size() > 1) layouts.removeAll(id);   // the engine needs at least one
  if (layouts != m_enabled) write("layouts", tomlList(layouts));
}

void Keyboard::moveLayout(const QString &id, int delta) {
  auto layouts = m_enabled;
  const int from = layouts.indexOf(id), to = from + delta;
  if (from < 0 || to < 0 || to >= layouts.size()) return;
  layouts.move(from, to);
  write("layouts", tomlList(layouts));
}

// Replace one `key = value` line, keeping the rest of the file (comments, keys
// the shell does not show) as the engine and its own settings tool wrote it.
void Keyboard::write(const QString &key, const QString &value) {
  if (tomlfile::write(m_config, key, value)) load();
}
