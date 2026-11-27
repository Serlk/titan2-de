#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonArray>
#include <QUrl>
#include <QFileInfo>
#include <QDir>
#include "notifications.h"
#include <QDateTime>
#include <QProcess>
#include <QStandardPaths>
#include <algorithm>

namespace {
constexpr int BannerMs = 6000;
const QStringList kSounds{"/usr/share/sounds/freedesktop/stereo/message-new-instant.oga",
                          "/usr/share/sounds/freedesktop/stereo/message.oga"};
}

Notifications::Notifications(QObject *parent) : QObject(parent) {
  // "Do not disturb" lives in the shared file; an older shell-only setting is carried over once
  const auto prefs = tomlfile::titanConfig("notifications");
  if (!tomlfile::read(prefs).contains("dnd") && m_settings.value("notifications/quiet", false).toBool())
    tomlfile::write(prefs, "dnd", "true");
  m_settings.remove("notifications/quiet");
  m_quiet = pref("dnd", "false") == "true";
  m_blocked = m_settings.value("notifications/blocked").toStringList();
  m_saveTimer.setSingleShot(true);
  m_saveTimer.setInterval(1000);
  connect(&m_saveTimer, &QTimer::timeout, this, &Notifications::save);
  connect(this, &Notifications::changed, this, [this] { if (!m_store.isEmpty()) m_saveTimer.start(); });
  m_bannerTimer.setSingleShot(true);
  connect(&m_bannerTimer, &QTimer::timeout, this, [this] { m_bannerId = 0; Q_EMIT changed(); });
  // do not disturb and the ringer are also switched by titan-gestured (side buttons, volume keys)
  const auto dir = QFileInfo(prefs).absolutePath();
  QDir().mkpath(dir);
  m_prefsWatcher.addPath(dir);
  connect(&m_prefsWatcher, &QFileSystemWatcher::directoryChanged, this, [this] {
    m_quiet = pref("dnd", "false") == "true";
    Q_EMIT changed();
  });
}
QString Notifications::pref(const QString &key, const QString &fallback) const {
  return tomlfile::unquote(tomlfile::read(tomlfile::titanConfig("notifications")).value(key, fallback));
}
QString Notifications::ringer() const {
  const auto value = pref("ringer", "sound");
  return value == "vibrate" || value == "silent" ? value : "sound";
}
void Notifications::setPreference(const QString &key, const QVariant &value) {
  const auto file = tomlfile::titanConfig("notifications");
  if (key == "banners" || key == "sound") tomlfile::write(file, key, value.toBool() ? "true" : "false");
  else if (key == "ringer" && QStringList{"sound", "vibrate", "silent"}.contains(value.toString()))
    tomlfile::write(file, key, '"' + value.toString() + '"');
  else return;
  Q_EMIT changed();
}
// Sound or vibration by the ringer mode, as Titan's notifyd; a phone only (pw-play, motor)
void Notifications::alert(const QVariantMap &hints) {
  // only the phone makes noise: never a development desktop or a test run
  if (qEnvironmentVariable("FIELD_SIGNAL_SESSION") != "device") return;
  const auto mode = ringer();
  if (mode == "silent") return;
  if (mode == "vibrate") { m_haptics.buzz("notify"); return; }
  if (!sound() || hints.value("suppress-sound").toBool() || QStandardPaths::findExecutable("pw-play").isEmpty()) return;
  for (const auto &file : kSounds)
    if (QFile::exists(file)) {
      bool ok = false;
      const double volume = qBound(0., pref("sound_volume", "0.6").toDouble(&ok), 1.);
      QProcess::startDetached("pw-play", {QString("--volume=%1").arg(ok ? volume : .6, 0, 'f', 2), file});
      return;
    }
}
Notifications::~Notifications() {
  if (m_registered) {
    QDBusConnection::sessionBus().unregisterObject("/org/freedesktop/Notifications");
    QDBusConnection::sessionBus().unregisterService("org.freedesktop.Notifications");
  }
}
void Notifications::start() {
  auto bus = QDBusConnection::sessionBus();
  if (m_registered || !bus.registerService("org.freedesktop.Notifications")) return;
  m_registered = bus.registerObject("/org/freedesktop/Notifications", this, QDBusConnection::ExportAllSlots | QDBusConnection::ExportAllSignals);
  if (!m_registered) bus.unregisterService("org.freedesktop.Notifications");
  Q_EMIT changed();
}
void Notifications::setQuiet(bool value) {
  if (value == m_quiet) return;
  m_quiet = value; tomlfile::write(tomlfile::titanConfig("notifications"), "dnd", value ? "true" : "false"); Q_EMIT changed();
}
void Notifications::setBlocked(const QString &app, bool blocked) {
  if (app.isEmpty() || app.size() > 256) return;
  m_blocked.removeAll(app); if (blocked) m_blocked.append(app);
  m_settings.setValue("notifications/blocked", m_blocked); Q_EMIT changed();
}
QVariantList Notifications::history() const { return m_history; }
int Notifications::unread() const {
  return std::count_if(m_history.begin(), m_history.end(), [](const QVariant &v) { return !v.toMap().value("read").toBool(); });
}
// The notification shown as a banner: the latest one, for a few seconds after it arrived
QVariantMap Notifications::bannerItem() const {
  if (!m_bannerId || (m_quiet && !m_bannerCritical)) return {};
  for (const auto &row : m_history)
    if (const auto item = row.toMap(); item["id"].toUInt() == m_bannerId && item["active"].toBool() &&
                                       !m_blocked.contains(item["app"].toString()))
      return {{"id", item["id"]}, {"app", item["app"]}, {"summary", item["summary"]}, {"body", item["body"]},
              {"image", item["image"]}, {"actions", item["actions"]}, {"time", item["time"]},
              {"favorite", item["favorite"]}};
  return {};
}
void Notifications::hideBanner() {
  if (!m_bannerId) return;
  m_bannerId = 0;
  m_bannerTimer.stop();
  Q_EMIT changed();
}
QString Notifications::banner() const {
  const auto item = bannerItem();
  return item.isEmpty() ? QString() : item["app"].toString() + " · " + item["summary"].toString();
}
QStringList Notifications::GetCapabilities() const { return {"body", "actions", "persistence", "inline-reply", "body-markup"}; }
QString Notifications::GetServerInformation(QString &vendor, QString &version, QString &specVersion) const {
  vendor = "Field Signal"; version = "0.2"; specVersion = "1.2"; return "Field / Signal";
}
// A picture to show with it: the app icon or the image-path hint when it is a local image file
// (niri's "Screenshot captured" carries the screenshot this way)
static QString imageOf(const QString &icon, const QVariantMap &hints) {
  for (const auto &candidate : {hints.value("image-path").toString(), hints.value("image_path").toString(), icon}) {
    const auto path = candidate.startsWith("file://") ? QUrl(candidate).toLocalFile() : candidate;
    if (!path.startsWith('/')) continue;
    const QFileInfo info(path);
    if (info.isFile() && QStringList{"png", "jpg", "jpeg", "webp", "svg"}.contains(info.suffix().toLower()))
      return QUrl::fromLocalFile(info.absoluteFilePath()).toString();
  }
  return {};
}
uint Notifications::Notify(const QString &appName, uint replacesId, const QString &appIcon, const QString &summary,
                           const QString &body, const QStringList &actions, const QVariantMap &hints, int timeout) {
  const QString owner = calledFromDBus() ? message().service() : "local-test";
  uint id = replacesId;
  bool replacing = id && m_owners.value(id) == owner;
  if (!replacing) { id = m_nextId++; if (!id) id = m_nextId++; }
  if (m_timers.contains(id)) { m_timers.take(id)->deleteLater(); }
  m_history.removeIf([id](const QVariant &v) { return v.toMap()["id"].toUInt() == id; });
  m_owners[id] = owner;
  QVariantList buttons;
  for (int i = 0; i + 1 < actions.size() && i < 16; i += 2) buttons << QVariantMap{{"id", actions[i].left(128)}, {"label", actions[i + 1].left(128)}};
  const auto replyHint = hints.value("x-kde-reply-placeholder-text").toString().left(128);
  m_history.prepend(QVariantMap{{"id", id}, {"app", appName.left(256)}, {"summary", summary.left(1024)}, {"body", body.left(8192)},
                               {"time", QDateTime::currentDateTime().toString("HH:mm")}, {"active", true}, {"read", false}, {"actions", buttons},
                               {"image", imageOf(appIcon, hints)},
                               {"favorite", hints.value("x-field-signal-favorite").toBool()},
                               {"replyPlaceholder", replyHint},
                               // the sender's desktop file id (the spec's hint): its window is raised on a tap
                               {"desktopEntry", hints.value("desktop-entry").toString().left(256)}});
  while (m_history.size() > 100) {
    const auto oldId = m_history.last().toMap()["id"].toUInt();
    close(oldId, 1); m_history.removeLast(); m_owners.remove(oldId);
  }
  if (timeout != 0) {
    auto *timer = new QTimer(this); timer->setSingleShot(true); m_timers[id] = timer;
    connect(timer, &QTimer::timeout, this, [this, id] { close(id, 1); });
    timer->start(timeout < 0 ? 6000 : qBound(1000, timeout, 3600000));
  }
  // Critical ones come through "do not disturb"; blocked applications stay in the history only
  const int urgency = hints.value("urgency", 1).toInt();
  m_quiet = pref("dnd", "false") == "true";
  if (!m_blocked.contains(appName) && (!m_quiet || urgency >= 2)) {
    if (banners()) { m_bannerId = id; m_bannerCritical = urgency >= 2; m_bannerTimer.start(BannerMs); }
    alert(hints);
  }
  Q_EMIT changed(); return id;
}
void Notifications::close(uint id, uint reason) {
  if (m_timers.contains(id)) m_timers.take(id)->deleteLater();
  for (auto &row : m_history) {
    auto item = row.toMap(); if (item["id"].toUInt() != id) continue;
    const bool active = item["active"].toBool(); item["active"] = false; row = item;
    if (id == m_bannerId) m_bannerId = 0;
    if (active) Q_EMIT NotificationClosed(id, reason);
    Q_EMIT changed(); break;
  }
}
void Notifications::CloseNotification(uint id) {
  if (calledFromDBus() && m_owners.value(id) != message().service()) return;
  close(id, 3);
  m_history.removeIf([id](const QVariant &v) { return v.toMap()["id"].toUInt() == id; });
  m_owners.remove(id); Q_EMIT changed();
}
void Notifications::dismiss(uint id) {
  close(id, 2); m_history.removeIf([id](const QVariant &v) { return v.toMap()["id"].toUInt() == id; });
  m_owners.remove(id); Q_EMIT changed();
}
void Notifications::clear() {
  const auto copy = m_history; for (const auto &v : copy) dismiss(v.toMap()["id"].toUInt());
}
void Notifications::markRead() {
  for (auto &v : m_history) { auto row = v.toMap(); row["read"] = true; v = row; }
  Q_EMIT changed();
}
void Notifications::reply(uint id, const QString &text) {
  if (text.trimmed().isEmpty()) return;
  for (const auto &v : m_history) {
    const auto row = v.toMap();
    if (row["id"].toUInt() != id || !row["active"].toBool()) continue;
    const auto actions = row["actions"].toList();
    if (std::none_of(actions.begin(), actions.end(), [](const QVariant &a) { return a.toMap()["id"] == "inline-reply"; })) return;
    Q_EMIT NotificationReplied(id, text.left(4096));
    dismiss(id);
    return;
  }
}

void Notifications::setStore(const QString &path) {
  m_store = path;
  load();
}

void Notifications::save() {
  if (m_store.isEmpty()) return;
  QVariantList rows;
  for (const auto &v : m_history) {
    auto row = v.toMap();
    row.remove("actions");
    row["active"] = false;
    rows << row;
  }
  QDir().mkpath(QFileInfo(m_store).absolutePath());
  QSaveFile f(m_store);
  if (!f.open(QIODevice::WriteOnly)) return;
  f.write(QJsonDocument(QJsonArray::fromVariantList(rows)).toJson(QJsonDocument::Compact));
  f.commit();
}

void Notifications::load() {
  QFile f(m_store);
  if (!f.open(QIODevice::ReadOnly) || f.size() > 4 * 1024 * 1024) return;
  for (const auto &v : QJsonDocument::fromJson(f.readAll()).array().toVariantList()) {
    auto row = v.toMap();
    if (row["summary"].toString().isEmpty() && row["body"].toString().isEmpty()) continue;
    // ids of a past session must not collide with the next ones
    row["id"] = m_nextId++;
    row["active"] = false;
    row["restored"] = true;
    row["actions"] = QVariantList{};
    m_history << row;
    if (m_history.size() >= 100) break;
  }
  if (!m_history.isEmpty()) Q_EMIT changed();
}

QVariantMap Notifications::entry(uint id) const {
  for (const auto &v : m_history)
    if (v.toMap()["id"].toUInt() == id) return v.toMap();
  return {};
}
void Notifications::invoke(uint id, const QString &action) {
  for (const auto &v : m_history) {
    const auto row = v.toMap(); if (row["id"].toUInt() != id || !row["active"].toBool()) continue;
    for (const auto &button : row["actions"].toList()) if (button.toMap()["id"] == action) {
      Q_EMIT ActionInvoked(id, action); dismiss(id); return;
    }
  }
}
