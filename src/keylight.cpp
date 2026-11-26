#include "keylight.h"
#include "tomlfile.h"
#include <QDir>
#include <QFileInfo>

KeyLight::KeyLight(QObject *parent, const QString &ledRoot) : QObject(parent) {
  const auto root = !ledRoot.isEmpty() ? ledRoot : qEnvironmentVariable("FIELD_SIGNAL_LEDS", "/sys/class/leds");
  m_available = !QDir(root).entryList({"*kbd_backlight*"}, QDir::Dirs | QDir::NoDotAndDotDot | QDir::System).isEmpty();
  // titan-gestured (the side key) writes the file too, replacing it: watch the directory
  const auto dir = QFileInfo(configPath()).absolutePath();
  QDir().mkpath(dir);
  m_watcher.addPath(dir);
  connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &KeyLight::load);
  load();
}

QString KeyLight::configPath() { return tomlfile::titanConfig("kbdlight"); }

void KeyLight::load() {
  const auto v = tomlfile::read(configPath());
  const auto number = [&v](const char *key, int fallback, bool *ok = nullptr) {
    bool good = false;
    const int n = v.value(key).toInt(&good);
    if (ok) *ok = good;
    return good ? n : fallback;
  };
  const auto allowed = [this](int t) { return timeouts().contains(t); };
  const int level = qBound(int(MinOn), number("level", DefaultLevel), 100);
  int timeout = number("timeout", DefaultTimeout), last = number("last_timeout", DefaultTimeout);
  if (!allowed(timeout)) timeout = DefaultTimeout;
  if (!allowed(last) || last == 0) last = DefaultTimeout;
  const bool autoLevel = v.value("auto") == "true", swipe = v.value("swipe") != "false";
  if (level == m_level && timeout == m_timeout && last == m_lastTimeout && autoLevel == m_auto && swipe == m_swipe) return;
  m_level = level; m_timeout = timeout; m_lastTimeout = last; m_auto = autoLevel; m_swipe = swipe;
  Q_EMIT changed();
}

void KeyLight::write(const QString &key, const QString &value) {
  tomlfile::write(configPath(), key, value);
  load();
  Q_EMIT edited();
}

void KeyLight::setLevel(int percent) {
  percent = qBound(int(MinOn), percent, 100);
  if (percent != m_level) write("level", QString::number(percent));
}
void KeyLight::setAutoLevel(bool on) {
  if (on != m_auto) write("auto", on ? "true" : "false");
}
void KeyLight::setTimeout(int seconds) {
  if (!timeouts().contains(seconds) || seconds == m_timeout) return;
  if (m_timeout != 0) tomlfile::write(configPath(), "last_timeout", QString::number(m_timeout));
  write("timeout", QString::number(seconds));
}
void KeyLight::setSwipe(bool on) {
  if (on != m_swipe) write("swipe", on ? "true" : "false");
}
void KeyLight::toggle() { setTimeout(m_timeout != 0 ? 0 : m_lastTimeout); }
