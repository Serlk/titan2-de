#include "clock.h"
#include "notifications.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTimeZone>
#include <ctime>

namespace {
const QVariantMap kSettings{{"snooze_min", 10}, {"ring_min", 10}, {"ramp_s", 60}, {"min_volume", 50},
                            {"sound", ""}, {"late_min", 15}, {"respect_silent", false}};
const QHash<QString, std::pair<int, int>> kLimits{{"snooze_min", {1, 60}}, {"ring_min", {1, 60}},
                                                 {"ramp_s", {0, 600}}, {"min_volume", {0, 100}},
                                                 {"late_min", {0, 120}}};
constexpr const char *kAlarmSound = "/usr/share/sounds/freedesktop/stereo/alarm-clock-elapsed.oga";

QString runtimePath(const QString &name) { return qEnvironmentVariable("XDG_RUNTIME_DIR", "/tmp") + '/' + name; }
QString newId() { return QString::number(QRandomGenerator::global()->bounded(0x1000000), 16).rightJustified(6, '0'); }

// local hour:minute day_offset days after the date of base, as Python's time.mktime would
double at(double base, int dayOffset, int hour, int minute) {
  time_t t = time_t(base);
  struct tm local;
  localtime_r(&t, &local);
  local.tm_mday += dayOffset;
  local.tm_hour = hour; local.tm_min = minute; local.tm_sec = 0; local.tm_isdst = -1;
  return double(mktime(&local));
}
int weekday(double t) {   // 0 Monday
  time_t s = time_t(t);
  struct tm local;
  localtime_r(&s, &local);
  return (local.tm_wday + 6) % 7;
}

// a TOML value of the forms alarms.toml uses: "string", 12, true, [0, 1]
QVariant value(QString text) {
  text = text.trimmed();
  if (text.startsWith('"')) {
    QString out;
    for (int i = 1; i < text.size(); ++i) {
      if (text[i] == '\\' && i + 1 < text.size()) { out += text[++i]; continue; }
      if (text[i] == '"') break;
      out += text[i];
    }
    return out;
  }
  if (text == "true" || text == "false") return text == "true";
  if (text.startsWith('[')) {
    QVariantList list;
    for (const auto &part : text.mid(1, text.indexOf(']') - 1).split(',', Qt::SkipEmptyParts)) list << value(part);
    return list;
  }
  bool ok = false;
  const int number = text.section('#', 0, 0).trimmed().toInt(&ok);
  return ok ? QVariant(number) : QVariant();
}
QString encode(const QVariant &v) {
  if (v.typeId() == QMetaType::Bool) return v.toBool() ? "true" : "false";
  if (v.typeId() == QMetaType::Int || v.typeId() == QMetaType::LongLong) return QString::number(v.toLongLong());
  if (v.typeId() == QMetaType::QVariantList) {
    QStringList parts;
    for (const auto &x : v.toList()) parts << encode(x);
    return '[' + parts.join(", ") + ']';
  }
  auto s = v.toString();
  s.replace("\\", "\\\\").replace("\"", "\\\"").replace('\n', ' ');
  return '"' + s + '"';
}
}

QString Clock::Alarm::signature() const {
  QStringList d;
  for (int x : days) d << QString::number(x);
  return hhmm() + '/' + d.join(',') + '/' + (enabled ? "1" : "0");
}

std::optional<std::pair<int, int>> Clock::parseTime(const QString &input) {
  auto t = input.trimmed().replace('.', ':');
  if (!t.contains(':') && QRegularExpression("^\\d{3,4}$").match(t).hasMatch()) t = t.left(t.size() - 2) + ':' + t.right(2);
  const auto parts = t.split(':');
  if (parts.size() != 2) return std::nullopt;
  bool ok1 = false, ok2 = false;
  const int h = parts[0].toInt(&ok1), m = parts[1].toInt(&ok2);
  if (!ok1 || !ok2 || h < 0 || h > 23 || m < 0 || m > 59) return std::nullopt;
  return std::make_pair(h, m);
}

Clock::Config Clock::parse(const QByteArray &toml) {
  Config cfg;
  cfg.settings = kSettings;
  QVariantMap top;
  QList<QVariantMap> raw;
  QVariantMap *section = &top;
  for (auto line : QString::fromUtf8(toml).split('\n')) {
    line = line.trimmed();
    if (line.isEmpty() || line.startsWith('#')) continue;
    if (line == "[[alarm]]") { raw << QVariantMap{}; section = &raw.last(); continue; }
    if (line.startsWith('[')) { section = nullptr; continue; }   // a table we do not know
    const int eq = line.indexOf('=');
    if (eq <= 0 || !section) continue;
    (*section)[line.left(eq).trimmed()] = value(line.mid(eq + 1));
  }
  for (auto it = kSettings.begin(); it != kSettings.end(); ++it) {
    const auto x = top.value(it.key());
    if (!x.isValid()) continue;
    if (it.value().typeId() == QMetaType::Bool) { if (x.typeId() == QMetaType::Bool) cfg.settings[it.key()] = x; }
    else if (it.value().typeId() == QMetaType::QString) { if (x.typeId() == QMetaType::QString) cfg.settings[it.key()] = x; }
    else if (x.typeId() == QMetaType::Int) {
      const auto [lo, hi] = kLimits.value(it.key());
      cfg.settings[it.key()] = qBound(lo, x.toInt(), hi);
    }
  }
  QSet<QString> seen;
  for (const auto &r : raw) {
    const auto hm = parseTime(r.value("time").toString());
    if (!hm) continue;
    Alarm a;
    a.id = r.value("id").toString();
    if (a.id.isEmpty()) a.id = newId();
    if (seen.contains(a.id)) continue;
    seen.insert(a.id);
    a.hour = hm->first; a.minute = hm->second;
    QSet<int> days;
    for (const auto &d : r.value("days").toList())
      if (d.typeId() == QMetaType::Int && d.toInt() >= 0 && d.toInt() <= 6) days.insert(d.toInt());
    a.days = days.values();
    std::sort(a.days.begin(), a.days.end());
    a.label = r.value("label").toString();
    a.enabled = !(r.value("enabled").typeId() == QMetaType::Bool && !r.value("enabled").toBool());
    a.vibrate = !(r.value("vibrate").typeId() == QMetaType::Bool && !r.value("vibrate").toBool());
    cfg.alarms << a;
  }
  return cfg;
}

QByteArray Clock::dump(const Config &cfg) {
  QStringList lines;
  for (const auto &key : {"snooze_min", "ring_min", "ramp_s", "min_volume", "sound", "late_min", "respect_silent"})
    lines << QString("%1 = %2").arg(key, encode(cfg.settings.value(key, kSettings.value(key))));
  for (const auto &a : cfg.alarms) {
    QVariantList days;
    for (int d : a.days) days << d;
    lines << "" << "[[alarm]]" << "id = " + encode(a.id) << "time = " + encode(a.hhmm()) << "days = " + encode(days)
          << "label = " + encode(a.label) << "enabled = " + encode(a.enabled) << "vibrate = " + encode(a.vibrate);
  }
  return (lines.join('\n') + '\n').toUtf8();
}

std::optional<double> Clock::nextTime(const Alarm &a, double after) {
  if (!a.enabled) return std::nullopt;
  for (int off = 0; off < 9; ++off) {
    const double t = at(after, off, a.hour, a.minute);
    if (t > after && (a.days.isEmpty() || a.days.contains(weekday(t)))) return t;
  }
  return std::nullopt;
}
std::optional<double> Clock::prevTime(const Alarm &a, double before) {
  if (!a.enabled) return std::nullopt;
  for (int off = 0; off > -9; --off) {
    const double t = at(before, off, a.hour, a.minute);
    if (t <= before && (a.days.isEmpty() || a.days.contains(weekday(t)))) return t;
  }
  return std::nullopt;
}

// new and changed alarms: earlier fire times do not count (one set for 07:30 at 07:35 must not
// ring as "overslept")
bool Clock::State::sync(const Config &cfg, double now) {
  bool changed = false;
  QSet<QString> ids;
  for (const auto &a : cfg.alarms) {
    ids.insert(a.id);
    const auto s = a.signature();
    if (sig.value(a.id) != s) {
      sig[a.id] = s;
      fired[a.id] = std::max(fired.value(a.id, 0.0), now);
      snoozed.remove(a.id);
      changed = true;
    }
    if (!a.enabled && snoozed.remove(a.id)) changed = true;
  }
  for (auto it = snoozed.begin(); it != snoozed.end();)
    if (it.value() < now - 86400) { it = snoozed.erase(it); changed = true; } else ++it;
  for (auto *hash : {&fired, &snoozed})
    for (auto it = hash->begin(); it != hash->end();)
      if (!ids.contains(it.key())) { it = hash->erase(it); changed = true; } else ++it;
  for (auto it = sig.begin(); it != sig.end();)
    if (!ids.contains(it.key())) { it = sig.erase(it); changed = true; } else ++it;
  return changed;
}
std::optional<std::pair<QString, double>> Clock::State::due(const Config &cfg, double now, double lateS) const {
  std::optional<std::pair<QString, double>> best;
  for (const auto &a : cfg.alarms) {
    QList<double> candidates;
    if (const auto p = prevTime(a, now); p && *p > fired.value(a.id, 0.0) && now - *p <= lateS) candidates << *p;
    if (snoozed.contains(a.id)) {
      const double s = snoozed[a.id];
      if (s <= now && now - s <= lateS) candidates << s;
    }
    for (double t : candidates)
      if (!best || t < best->second) best = std::make_pair(a.id, t);
  }
  return best;
}
std::optional<std::pair<double, QString>> Clock::State::upcoming(const Config &cfg, double now) const {
  std::optional<std::pair<double, QString>> best;
  for (const auto &a : cfg.alarms) {
    auto t = nextTime(a, std::max(now, fired.value(a.id, 0.0)));
    if (snoozed.contains(a.id) && snoozed[a.id] > now && (!t || snoozed[a.id] < *t)) t = snoozed[a.id];
    if (t && (!best || *t < best->first)) best = std::make_pair(*t, a.id);
  }
  return best;
}

Clock::Clock(Notifications *notifications, QObject *parent) : QObject(parent), m_notifications(notifications) {
  const auto config = qEnvironmentVariable("XDG_CONFIG_HOME", QDir::homePath() + "/.config");
  const auto state = qEnvironmentVariable("XDG_STATE_HOME", QDir::homePath() + "/.local/state");
  m_configPath = config + "/titan/alarms.toml";
  m_statePath = state + "/titan/alarms.json";
  keepScreen = [](bool) {};
  sound = [](bool, double) {};
  vibrate = [](bool) {};
  m_tick.setSingleShot(true);
  connect(&m_tick, &QTimer::timeout, this, &Clock::check);
  // the ringtone rises; after ring_min it gives up and leaves a "missed alarm" notification
  m_ramp.setInterval(1000);
  connect(&m_ramp, &QTimer::timeout, this, [this] {
    const double ramp = m_config.settings.value("ramp_s").toDouble();
    const double elapsed = now() - m_ringStarted;
    sound(true, ramp <= 0 ? 1.0 : std::clamp(0.15 + 0.85 * elapsed / ramp, 0.15, 1.0));
  });
  m_giveUp.setSingleShot(true);
  connect(&m_giveUp, &QTimer::timeout, this, [this] {
    const auto label = m_state.ringing.value("label").toString();
    const bool timer = m_state.ringing.value("timer").toBool();
    const QString id = m_state.ringing.value("id").toString();
    stopRinging();
    if (!timer) {
      // a one-time alarm is done even unanswered
      for (auto &a : m_config.alarms) if (a.id == id && a.days.isEmpty()) a.enabled = false;
      save();
    }
    if (m_notifications)
      m_notifications->Notify(text("clock"), 0, "alarm-clock", text(timer ? "timerDone" : "missedAlarm"),
                              label, {}, {{"urgency", QVariant::fromValue<uchar>(1)}}, -1);
    schedule();
  });
}
Clock::~Clock() {
  QFile::remove(runtimePath("titan-alarm-ringing"));
}

void Clock::start(bool device) {
  m_device = device;
  QDir().mkpath(QFileInfo(m_configPath).absolutePath());
  m_watcher.addPath(QFileInfo(m_configPath).absolutePath());
  connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] {
    QFile f(m_configPath);
    const auto bytes = f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    if (bytes == m_written) return;      // our own save
    load();
    schedule();
  });
  // the state survives restarts: what fired, what is snoozed
  QFile s(m_statePath);
  if (s.open(QIODevice::ReadOnly)) {
    const auto o = QJsonDocument::fromJson(s.readAll()).object();
    for (const auto &[key, hash] : {std::pair<QString, QHash<QString, double> *>{"fired", &m_state.fired},
                                    {"snoozed", &m_state.snoozed}}) {
      const auto map = o.value(key).toObject();
      for (auto it = map.begin(); it != map.end(); ++it) if (it.value().isDouble()) (*hash)[it.key()] = it.value().toDouble();
    }
    const auto sig = o.value("sig").toObject();
    for (auto it = sig.begin(); it != sig.end(); ++it) m_state.sig[it.key()] = it.value().toString();
  }
  load();
  schedule();
}

void Clock::load() {
  QFile f(m_configPath);
  m_config = parse(f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray());
  if (m_state.sync(m_config, now())) saveState();
  Q_EMIT changed();
}
void Clock::save() {
  m_written = dump(m_config);
  QSaveFile f(m_configPath);
  QDir().mkpath(QFileInfo(m_configPath).absolutePath());
  if (f.open(QIODevice::WriteOnly)) { f.write(m_written); f.commit(); }
  if (m_state.sync(m_config, now())) saveState();
  Q_EMIT changed();
}
void Clock::saveState() {
  QJsonObject o, fired, snoozed, sig;
  for (auto it = m_state.fired.begin(); it != m_state.fired.end(); ++it) fired[it.key()] = it.value();
  for (auto it = m_state.snoozed.begin(); it != m_state.snoozed.end(); ++it) snoozed[it.key()] = it.value();
  for (auto it = m_state.sig.begin(); it != m_state.sig.end(); ++it) sig[it.key()] = it.value();
  o["fired"] = fired; o["snoozed"] = snoozed; o["sig"] = sig;
  o["ringing"] = m_state.ringing.isEmpty() ? QJsonValue() : QJsonValue(QJsonObject::fromVariantMap(m_state.ringing));
  QDir().mkpath(QFileInfo(m_statePath).absolutePath());
  QSaveFile f(m_statePath);
  if (f.open(QIODevice::WriteOnly)) { f.write(QJsonDocument(o).toJson(QJsonDocument::Compact)); f.commit(); }
}

QVariantList Clock::alarms() const {
  QVariantList out;
  const double t = now();
  for (const auto &a : m_config.alarms) {
    QVariantList days;
    for (int d : a.days) days << d;
    auto next = nextTime(a, std::max(t, m_state.fired.value(a.id, 0.0)));
    if (m_state.snoozed.contains(a.id) && m_state.snoozed[a.id] > t) next = m_state.snoozed[a.id];
    out << QVariantMap{{"id", a.id}, {"time", a.hhmm()}, {"hour", a.hour}, {"minute", a.minute}, {"days", days},
                       {"label", a.label}, {"enabled", a.enabled}, {"vibrate", a.vibrate},
                       {"next", next ? qint64(*next * 1000) : 0}, {"snoozed", m_state.snoozed.contains(a.id)}};
  }
  return out;
}

void Clock::schedule() {
  const double t = now();
  const auto up = m_state.upcoming(m_config, t);
  m_next = up ? qint64(up->first * 1000) : 0;
  m_nextId = up ? up->second : QString();
  qint64 wake = m_next;
  if (m_timerEnds && (!wake || m_timerEnds < wake)) wake = m_timerEnds;
  // a minute at most: the wall clock may jump (time zone, NTP)
  const qint64 in = wake ? std::clamp<qint64>(wake - qint64(t * 1000) + 50, 50, 60000) : 60000;
  m_tick.start(int(in));
  writeMarks();
  Q_EMIT changed();
}

void Clock::writeMarks() {
  QFile next(runtimePath("titan-alarm-next"));
  if (m_next) { if (next.open(QIODevice::WriteOnly)) next.write(QByteArray::number(m_next / 1000)); }
  else next.remove();
  QFile ringing(runtimePath("titan-alarm-ringing"));
  if (!m_state.ringing.isEmpty()) {
    if (ringing.open(QIODevice::WriteOnly))
      ringing.write(QJsonDocument(QJsonObject::fromVariantMap(m_state.ringing)).toJson(QJsonDocument::Compact));
  } else ringing.remove();
}

void Clock::check() {
  const double t = now();
  if (m_timerEnds && t * 1000 >= m_timerEnds) {
    m_timerEnds = 0;
    ring("timer", QString(), t, true);
  }
  if (m_state.ringing.isEmpty()) {
    if (const auto d = m_state.due(m_config, t, m_config.settings.value("late_min").toDouble() * 60)) {
      QString label;
      for (const auto &a : m_config.alarms) if (a.id == d->first) label = a.label;
      m_state.fired[d->first] = std::max(m_state.fired.value(d->first, 0.0), d->second);
      m_state.snoozed.remove(d->first);
      ring(d->first, label, d->second, false);
    }
  }
  schedule();
}

void Clock::ring(const QString &id, const QString &label, double atTime, bool timer) {
  if (!m_state.ringing.isEmpty()) stopRinging();
  QString hhmm;
  for (const auto &a : m_config.alarms) if (a.id == id) hhmm = a.hhmm();
  if (hhmm.isEmpty()) hhmm = QDateTime::fromSecsSinceEpoch(qint64(atTime)).toString("HH:mm");
  m_state.ringing = {{"id", id}, {"label", label}, {"time", hhmm}, {"at", atTime}, {"since", now()}, {"timer", timer}};
  m_ringStarted = now();
  saveState();
  writeMarks();
  bool vibrates = true;
  for (const auto &a : m_config.alarms) if (a.id == id) vibrates = a.vibrate;
  const bool silent = m_notifications && m_notifications->ringer() == "silent";
  const bool audible = !(silent && m_config.settings.value("respect_silent").toBool());
  if (m_device) {
    keepScreen(true);
    if (audible) { sound(true, m_config.settings.value("ramp_s").toInt() > 0 ? 0.15 : 1.0); m_ramp.start(); }
    if (vibrates) vibrate(true);
  }
  m_giveUp.start(m_config.settings.value("ring_min").toInt() * 60 * 1000);
  Q_EMIT rang(label);
  Q_EMIT changed();
}

void Clock::stopRinging() {
  m_ramp.stop();
  m_giveUp.stop();
  if (m_device) { sound(false, 0); vibrate(false); keepScreen(false); }
  m_state.ringing.clear();
  saveState();
  writeMarks();
  Q_EMIT changed();
}

bool Clock::snooze() {
  if (m_state.ringing.isEmpty()) return false;
  const auto id = m_state.ringing.value("id").toString();
  const bool timer = m_state.ringing.value("timer").toBool();
  stopRinging();
  const double later = now() + m_config.settings.value("snooze_min").toInt() * 60;
  if (timer) m_timerEnds = qint64(later * 1000);
  else m_state.snoozed[id] = later;
  saveState();
  schedule();
  return true;
}
bool Clock::dismiss() {
  if (m_state.ringing.isEmpty()) return false;
  const auto id = m_state.ringing.value("id").toString();
  stopRinging();
  // a one-time alarm is done
  for (auto &a : m_config.alarms) if (a.id == id && a.days.isEmpty()) { a.enabled = false; save(); }
  schedule();
  return true;
}
void Clock::test() { ring("test", text("alarmTest"), now(), true); }

QString Clock::addAlarm(const QString &time, const QVariantList &days, const QString &label) {
  const auto hm = parseTime(time);
  if (!hm) return {};
  Alarm a;
  a.id = newId();
  a.hour = hm->first; a.minute = hm->second;
  for (const auto &d : days) if (d.toInt() >= 0 && d.toInt() <= 6 && !a.days.contains(d.toInt())) a.days << d.toInt();
  std::sort(a.days.begin(), a.days.end());
  a.label = label.left(80);
  m_config.alarms << a;
  save();
  schedule();
  return a.id;
}
bool Clock::updateAlarm(const QString &id, const QVariantMap &fields) {
  for (auto &a : m_config.alarms) {
    if (a.id != id) continue;
    if (fields.contains("time")) {
      const auto hm = parseTime(fields["time"].toString());
      if (!hm) return false;
      a.hour = hm->first; a.minute = hm->second;
    }
    if (fields.contains("days")) {
      a.days.clear();
      for (const auto &d : fields["days"].toList()) if (d.toInt() >= 0 && d.toInt() <= 6 && !a.days.contains(d.toInt())) a.days << d.toInt();
      std::sort(a.days.begin(), a.days.end());
    }
    if (fields.contains("label")) a.label = fields["label"].toString().left(80);
    if (fields.contains("enabled")) a.enabled = fields["enabled"].toBool();
    if (fields.contains("vibrate")) a.vibrate = fields["vibrate"].toBool();
    save();
    schedule();
    return true;
  }
  return false;
}
void Clock::removeAlarm(const QString &id) {
  for (int i = 0; i < m_config.alarms.size(); ++i)
    if (m_config.alarms[i].id == id) { m_config.alarms.removeAt(i); save(); schedule(); return; }
}
void Clock::setSetting(const QString &key, const QVariant &value) {
  if (!kSettings.contains(key)) return;
  QVariant v = value;
  if (kLimits.contains(key)) { const auto [lo, hi] = kLimits[key]; v = qBound(lo, value.toInt(), hi); }
  else if (kSettings[key].typeId() == QMetaType::Bool) v = value.toBool();
  else v = value.toString();
  m_config.settings[key] = v;
  save();
}

void Clock::startTimer(int seconds) {
  if (seconds <= 0 || seconds > 24 * 3600) return;
  m_timerLeft = 0;
  m_timerEnds = qint64((now() + seconds) * 1000);
  schedule();
}
void Clock::pauseTimer() {
  if (!m_timerEnds) return;
  m_timerLeft = std::max(1, int((m_timerEnds - qint64(now() * 1000)) / 1000));
  m_timerEnds = 0;
  schedule();
}
void Clock::resumeTimer() { if (m_timerLeft > 0) startTimer(m_timerLeft); }
void Clock::cancelTimer() { m_timerEnds = 0; m_timerLeft = 0; schedule(); }
