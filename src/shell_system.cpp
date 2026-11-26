// Accessibility switches, backup and restore, restarting the shell.
#include "backup.h"
#include "shell.h"
#include "tray.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>
#include <gio/gio.h>

void Shell::setLargeTargets(bool on) {
  if (on == m_largeTargets) return;
  m_largeTargets = on;
  m_settings.setValue("a11y/largeTargets", on);
  Q_EMIT appearanceChanged();
}

void Shell::setStateMarks(bool on) {
  if (on == m_stateMarks) return;
  m_stateMarks = on;
  m_settings.setValue("a11y/stateMarks", on);
  Q_EMIT appearanceChanged();
}

bool Shell::screenReaderAvailable() const { return !QStandardPaths::findExecutable("orca").isEmpty(); }

// Orca over AT-SPI, as GNOME starts it: the GSettings key other desktops read, and the reader
void Shell::setScreenReader(bool on) {
  if (on == m_screenReader) return;
  m_screenReader = on;
  m_settings.setValue("a11y/screenReader", on);
  if (ownSession()) {
    if (auto *source = g_settings_schema_source_get_default())
      if (auto *schema = g_settings_schema_source_lookup(source, "org.gnome.desktop.a11y.applications", TRUE)) {
        auto *settings = g_settings_new_full(schema, nullptr, nullptr);
        if (g_settings_schema_has_key(schema, "screen-reader-enabled")) g_settings_set_boolean(settings, "screen-reader-enabled", on);
        g_settings_sync();
        g_object_unref(settings);
        g_settings_schema_unref(schema);
      }
    if (on && screenReaderAvailable()) QProcess::startDetached("orca", {"--replace"});
    else if (!on) QProcess::startDetached("pkill", {"-x", "orca"});
  }
  Q_EMIT appearanceChanged();
}

QString Shell::exportBackup() {
  QVariantMap settings;
  for (const auto &key : m_settings.allKeys())
    if (!key.startsWith("weather/last") && !key.startsWith("adaptive/active") && !key.startsWith("adaptive/return"))
      settings[key] = m_settings.value(key);
  auto dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
  if (dir.isEmpty() || !QDir().mkpath(dir)) dir = QDir::homePath();
  const auto path = dir + "/field-signal-" + QDateTime::currentDateTime().toString("yyyy-MM-dd-HHmm") + ".fsbackup";
  if (!backup::write(backup::collect(settings, backup::defaultRoots()), path)) {
    notify(trKey("backupFailed"));
    return {};
  }
  notify(trKey("backupWritten").arg(path));
  return path;
}

QVariantList Shell::backupFiles() const {
  QVariantList out;
  for (const auto &root : {QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
                           QStandardPaths::writableLocation(QStandardPaths::DownloadLocation), QDir::homePath()})
    for (const auto &info : QDir(root).entryInfoList({"*.fsbackup"}, QDir::Files, QDir::Time))
      if (std::none_of(out.begin(), out.end(), [&](const QVariant &v) { return v.toMap()["path"] == info.absoluteFilePath(); }))
        out << QVariantMap{{"path", info.absoluteFilePath()}, {"name", info.fileName()},
                           {"date", info.lastModified().toString("dd.MM.yyyy HH:mm")},
                           {"size", QString::number(info.size() / 1024) + " KB"}};
  return out;
}

bool Shell::importBackup(const QString &path) {
  const auto bundle = backup::read(path);
  QVariantMap settings;
  const int count = backup::restore(bundle, backup::defaultRoots(), &settings);
  if (count < 0) { notify(trKey("backupInvalid")); return false; }
  for (auto it = settings.begin(); it != settings.end(); ++it) m_settings.setValue(it.key(), it.value());
  m_settings.setValue("setup/done", true);
  m_settings.sync();
  notify(trKey("backupRestored").arg(count));
  return true;
}

// the session's supervisor (device-session, session-start) starts the shell again
void Shell::restartShell() {
  flushNote();
  m_settings.sync();
  QTimer::singleShot(300, qApp, [] { QCoreApplication::exit(0); });
}

QVariantList Shell::trayMenu(const QString &key) const { return Tray::menu(key); }
void Shell::trayMenuEvent(const QString &key, int id) { Tray::menuEvent(key, id); }

void Shell::moveToOtherScreen(const QString &task) {
  if (!task.startsWith("window:") || !m_niri.enabled()) return;
  bool ok = false;
  const auto id = task.section(':', -1).toULongLong(&ok);   // "window:<generation>:<id>"
  if (!ok) return;
  // focus it, then to the monitor on the right, else on the left (niri's own actions)
  QProcess::startDetached("sh", {"-c", QString("niri msg action focus-window --id %1 && "
                                               "{ niri msg action move-window-to-monitor-right || niri msg action move-window-to-monitor-left; }").arg(id)});
}
