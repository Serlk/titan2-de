#include "power.h"
#include <gio/gio.h>
#include <QFileInfo>
#include <QUrl>
#include "lockproto.h"
#include "tomlfile.h"
#include "ext-idle-notify-v1-client.h"
#include <QCoreApplication>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <cstring>
#include <wayland-client.h>

// One Wayland connection of our own, as the snapshot capture has: the shell's Qt
// connection is not shared, and the idle objects live and die with the policy.
struct Power::Idle {
  Power *owner = nullptr;
  wl_display *display = nullptr;
  wl_registry *registry = nullptr;
  wl_seat *seat = nullptr;
  ext_idle_notifier_v1 *notifier = nullptr;
  QSocketNotifier *reader = nullptr;
  struct Note { Idle *idle; QString kind; ext_idle_notification_v1 *handle; };
  QList<Note *> notes;

  static constexpr wl_registry_listener registryListener{
      [](void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t) {
        auto *self = static_cast<Idle *>(data);
        if (!strcmp(interface, wl_seat_interface.name) && !self->seat)
          self->seat = static_cast<wl_seat *>(wl_registry_bind(registry, name, &wl_seat_interface, 1));
        else if (!strcmp(interface, ext_idle_notifier_v1_interface.name))
          self->notifier = static_cast<ext_idle_notifier_v1 *>(wl_registry_bind(registry, name, &ext_idle_notifier_v1_interface, 1));
      },
      [](void *, wl_registry *, uint32_t) {}};
  static constexpr ext_idle_notification_v1_listener noteListener{
      [](void *data, ext_idle_notification_v1 *) {
        auto *note = static_cast<Note *>(data);
        note->idle->owner->idled(note->kind);
      },
      [](void *data, ext_idle_notification_v1 *) {
        auto *note = static_cast<Note *>(data);
        note->idle->owner->resumed(note->kind);
      }};

  void clear() {
    for (auto *note : notes) { ext_idle_notification_v1_destroy(note->handle); delete note; }
    notes.clear();
  }
  void shutdown() {
    clear();
    delete reader; reader = nullptr;
    if (notifier) ext_idle_notifier_v1_destroy(notifier);
    if (seat) wl_seat_destroy(seat);
    if (registry) wl_registry_destroy(registry);
    if (display) wl_display_disconnect(display);
    notifier = nullptr; seat = nullptr; registry = nullptr; display = nullptr;
  }
};

QList<Power::Step> Power::schedule(int screenOff, int lockAfter) {
  QList<Step> steps;
  if (screenOff <= 0) return steps;                      // never: no dimming, no idle lock
  if (screenOff > DimBefore) steps << Step{"dim", screenOff - DimBefore};
  steps << Step{"off", screenOff};
  if (lockAfter >= 0) steps << Step{"lock", screenOff + lockAfter};
  return steps;
}

Power::Power(QObject *parent) : QObject(parent), d(std::make_unique<Idle>()) {
  watchLockLook();     // the lock screen's look (GNOME's settings): read now, followed after
  d->owner = this;
  const auto dir = QFileInfo(tomlfile::titanConfig("power")).absolutePath();
  QDir().mkpath(dir);
  m_watcher.addPath(dir);
  connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { load(); });
  // No logind on the phone: doas rules allow wheel to run exactly these two commands
  execute = [](const QString &action) {
    return !QStandardPaths::findExecutable("doas").isEmpty()
        ? QProcess::startDetached("doas", {"-n", action == "reboot" ? "/sbin/reboot" : "/sbin/poweroff"})
        : QProcess::startDetached("loginctl", {action});
  };
  m_autoLight.saveOffset = [](int offset) {
    tomlfile::write(tomlfile::titanConfig("display"), "auto_brightness_offset", QString::number(offset));
  };
  connect(&m_autoLight, &AutoLight::lightLevel, this, &Power::lightLevel);
  m_autoLight.log = [](const QString &line) { qInfo("%s", qPrintable(line)); };
  m_countdown.setInterval(1000);
  connect(&m_countdown, &QTimer::timeout, this, [this] {
    if (--m_remaining > 0) { Q_EMIT changed(); return; }
    m_countdown.stop();
    finish();
  });
  load();
}
Power::~Power() { unwatchLockLook(); d->shutdown(); }

void Power::start(const QString &absoluteDisplay, bool device) {
  m_session = true;
  m_device = device;
  if (!device || d->display || !absoluteDisplay.startsWith('/')) return;
  m_autoLight.start();
  pauseLight();
  d->display = wl_display_connect(absoluteDisplay.toUtf8().constData());
  if (!d->display) return;
  d->registry = wl_display_get_registry(d->display);
  wl_registry_add_listener(d->registry, &Idle::registryListener, d.get());
  wl_display_roundtrip(d->display);
  d->reader = new QSocketNotifier(wl_display_get_fd(d->display), QSocketNotifier::Read, this);
  connect(d->reader, &QSocketNotifier::activated, this, [this] {
    if (wl_display_dispatch(d->display) < 0) d->shutdown();
    else wl_display_flush(d->display);
  });
  if (!d->notifier || !d->seat) qWarning("Compositor without ext-idle-notify: no screen timeout");
  arm();
}

bool Power::locked() {
  return QFileInfo::exists(qEnvironmentVariable("XDG_RUNTIME_DIR") + "/titan-lock.state");
}
QString Power::lockProgram() {
  const auto path = QCoreApplication::applicationDirPath() + "/field-signal-lock";
  return QFileInfo(path).isExecutable() ? path : QString();
}

void Power::load() {
  const auto display = tomlfile::read(tomlfile::titanConfig("display"));
  const bool autoBrightness = display.value("auto_brightness").trimmed() == "true";
  // an offset stuck at its limit (it was taught by the dimming, not by a person): back to 0
  if (const int offset = display.value("auto_brightness_offset").toInt(); AutoLight::offsetStuck(offset) || offset != AutoLight::clampOffset(offset)) {
    tomlfile::write(tomlfile::titanConfig("display"), "auto_brightness_offset", "0");
    m_autoLight.setOffset(0);
  } else {
    m_autoLight.setOffset(offset);
  }
  if (autoBrightness != m_autoBrightness) {
    m_autoBrightness = autoBrightness;
    m_autoLight.setEnabled(autoBrightness);
    Q_EMIT changed();
  }
  const auto power = tomlfile::read(tomlfile::titanConfig("power"));
  const auto lock = tomlfile::read(tomlfile::titanConfig("lock"));
  bool ok = false;
  int screenOff = power.value("screen_off_s").toInt(&ok);
  if (!ok || screenOff < 0) screenOff = 120;
  int lockAfter = lock.value("lock_after_s").toInt(&ok);
  if (!ok || lockAfter < -1) lockAfter = 0;
  auto wakeKeys = tomlfile::unquote(power.value("wake_keys"));
  if (wakeKeys != "any" && wakeKeys != "power") wakeKeys = "alt";
  if (wakeKeys != m_wakeKeys) {
    m_wakeKeys = wakeKeys;
    Q_EMIT changed();
  }
  const bool privacy = lock.value("privacy", "true").trimmed() != "false";
  const bool showMedia = lock.value("show_media", "true").trimmed() != "false";
  if (privacy != m_lockPrivacy || showMedia != m_lockShowMedia) {
    m_lockPrivacy = privacy; m_lockShowMedia = showMedia;
    Q_EMIT changed();
  }
  const auto protection = lockproto::loadProtection(tomlfile::titanConfig("lock"));
  const auto method = protection.method;
  if (screenOff == m_screenOff && lockAfter == m_lockAfter && method == m_protection && protection.legacyPin == m_legacyPin) return;
  m_screenOff = screenOff; m_lockAfter = lockAfter; m_protection = method; m_legacyPin = protection.legacyPin;
  arm();
  Q_EMIT changed();
}

void Power::arm() {
  d->clear();
  if (!m_device || !d->notifier || !d->seat) return;
  auto steps = schedule(m_screenOff, m_lockAfter);
  steps << Step{"activity", 1};           // any input after a second of quiet: the screen is on
  for (const auto &step : steps) {
    auto *note = new Idle::Note{d.get(), step.kind, ext_idle_notifier_v1_get_idle_notification(d->notifier, uint32_t(step.seconds) * 1000, d->seat)};
    ext_idle_notification_v1_add_listener(note->handle, &Idle::noteListener, note);
    d->notes << note;
  }
  wl_display_flush(d->display);
}

void Power::hold(bool on) {
  m_hold = on;
  if (on) wake();
}
void Power::idled(const QString &kind) {
  if (m_hold && kind != "activity") return;   // an alarm rings: the screen stays
  if (kind == "dim" && !m_dimmed) {
    // dim to 30 % of the current level, remembered by brightnessctl (-s) for the way back
    auto *probe = new QProcess(this);
    connect(probe, &QProcess::finished, this, [this, probe] {
      const auto fields = QString::fromUtf8(probe->readAllStandardOutput()).trimmed().split(',');
      probe->deleteLater();
      if (fields.size() < 3) return;
      const int level = qMax(1, fields[2].toInt() * 3 / 10);
      m_dimmed = QProcess::startDetached("brightnessctl", {"-q", "-s", "set", QString::number(level)});
      pauseLight();
    });
    m_autoLight.setPaused(true);   // before the probe: no ramp may cross the dimming
    probe->start("brightnessctl", {"-m", "-c", "backlight", "info"});
  } else if (kind == "activity") return;
  else if (kind == "off") blank();
  else if (kind == "lock") lock(false);
}
void Power::resumed(const QString &kind) {
  if (kind == "activity" && m_blanked) {   // input woke the screen (niri turns it on by itself)
    setBlanked(false);
    m_woke.restart();
    pauseLight();
  }
  if (!m_dimmed) { if (kind == "dim") pauseLight(); return; }
  m_dimmed = false;
  QProcess::startDetached("brightnessctl", {"-q", "-r"});
  // back on the sensor once the restored level is on the screen (not mistaken for a choice)
  QTimer::singleShot(800, this, &Power::pauseLight);
}
void Power::setBlanked(bool on) {
  if (on == m_blanked) return;
  m_blanked = on;
  Q_EMIT screenChanged();
}
void Power::pauseLight() { m_autoLight.setPaused(!m_device || m_blanked || m_dimmed); }
void Power::setLockOption(const QString &key, bool on) {
  if (key != "privacy" && key != "show_media") return;
  if (tomlfile::write(tomlfile::titanConfig("lock"), key, on ? "true" : "false", true)) load();
}
void Power::setAutoBrightness(bool on) {
  if (tomlfile::write(tomlfile::titanConfig("display"), "auto_brightness", on ? "true" : "false")) load();
}

void Power::blank() {
  if (!m_device) return;
  setBlanked(true);
  pauseLight();
  QProcess::startDetached("niri", {"msg", "action", "power-off-monitors"});
}
void Power::lock(bool thenBlank) {
  // A UI preview or a test on someone's desktop must never lock that desktop
  if (!m_session) return;
  const auto program = lockProgram();
  if (locked() || program.isEmpty()) {
    if (thenBlank) blank();
    return;
  }
  auto *process = new QProcess(this);
  connect(process, &QProcess::finished, this, [this, process, thenBlank] {
    process->deleteLater();
    if (thenBlank) blank();
  });
  process->start(program, {"--daemonize"});
}

void Power::key(bool held) {
  // A press on a dark screen only wakes it: niri already switched it on for this very press
  // (whether its activity reached us before this command or not yet)
  if (m_blanked || (m_woke.isValid() && m_woke.elapsed() < 600)) {
    // switch it on ourselves too: the key may never have reached niri (titan-gestured holds
    // the hardware buttons), and a second "on" costs nothing
    if (m_blanked && m_device) QProcess::startDetached("niri", {"msg", "action", "power-on-monitors"});
    setBlanked(false);
    m_woke.restart();
    pauseLight();
    return;
  }
  if (held && !locked()) Q_EMIT menuRequested();
  else lock(true);
}
void Power::wake() {
  if (!m_device) return;
  setBlanked(false);
  m_woke.restart();
  QProcess::startDetached("niri", {"msg", "action", "power-on-monitors"});
  pauseLight();
}
void Power::openMenu() { Q_EMIT menuRequested(); }

void Power::choose(const QString &action) {
  cancel();
  if (action == "lock") lock(false);
  else if (action == "screen") lock(true);
  else if ((action == "reboot" || action == "poweroff") && m_device) {
    m_pending = action; m_remaining = Countdown;
    m_countdown.start();
    Q_EMIT changed();
  }
}
void Power::cancel() {
  if (m_pending.isEmpty()) return;
  m_countdown.stop();
  m_pending.clear(); m_remaining = 0;
  Q_EMIT changed();
}
void Power::finish() {
  const auto action = m_pending;
  m_pending.clear(); m_remaining = 0;
  Q_EMIT changed();
  if (!execute(action)) Q_EMIT failed("powerFailed");
}

void Power::setScreenOff(int seconds) {
  if (seconds < 0 || seconds > 3600) return;
  if (tomlfile::write(tomlfile::titanConfig("power"), "screen_off_s", QString::number(seconds))) load();
}
void Power::setWakeKeys(const QString &keys) {
  if (keys != "alt" && keys != "any" && keys != "power") return;
  if (tomlfile::write(tomlfile::titanConfig("power"), "wake_keys", '"' + keys + '"')) load();
}
void Power::setLockAfter(int seconds) {
  if (seconds < -1 || seconds > 3600) return;
  if (tomlfile::write(tomlfile::titanConfig("lock"), "lock_after_s", QString::number(seconds), true)) load();
}
bool Power::canCheck() const { return !lockProgram().isEmpty() && !lockproto::authService().isEmpty(); }
bool Power::canChangePin() const { return !lockProgram().isEmpty() && !lockproto::passwordService().isEmpty(); }

void Power::pam(const QStringList &args, const QList<QByteArray> &input, std::function<void(int)> done) {
  const auto program = lockProgram();
  if (program.isEmpty()) { m_protectionMessage = "lockUnavailable"; Q_EMIT changed(); done(lockproto::Killed); return; }
  m_protectionBusy = true;
  m_protectionMessage.clear();
  m_protectionDetail.clear();
  Q_EMIT changed();
  auto *process = new QProcess(this);
  auto code = std::make_shared<int>(lockproto::Killed);
  connect(process, &QProcess::readyReadStandardOutput, this, [this, process, code] {
    while (process->canReadLine()) {
      const auto e = lockproto::parseLine(process->readLine());
      if (e.kind == "info" || e.kind == "error") {
        // pam_t2fp's word on the sensor's PIN is kept apart: it is shown with the result (§8.3)
        if (e.text.contains("fingerprint PIN", Qt::CaseInsensitive)) m_protectionDetail = lockproto::pamText(e.text, m_russian);
        else m_protectionMessage = lockproto::pamText(e.text, m_russian);
        Q_EMIT changed();
      }
      else if (e.kind == "result") *code = e.code;
    }
  });
  connect(process, &QProcess::finished, this, [this, process, code, done] {
    process->deleteLater();
    m_protectionBusy = false;
    done(*code);
    Q_EMIT changed();
  });
  process->start(program, QStringList{"--pam-helper"} + args);
  for (auto line : input) {
    line += '\n';
    process->write(line);
    line.fill('\0');
  }
  process->closeWriteChannel();
}

void Power::setMethod(const QString &method, std::function<void(bool)> done) {
  auto *process = new QProcess(this);
  connect(process, &QProcess::finished, this, [this, process, done](int code, QProcess::ExitStatus status) {
    process->deleteLater();
    load();
    done(status == QProcess::NormalExit && code == 0);
  });
  process->start(lockProgram(), {"--set-method", method});
}

// the words of PAM when it gave some, else the shell's own for the code
static QString pamMessage(int code, const QString &said, const char *wrong) {
  if (code == lockproto::AuthErr) return wrong;   // a wrong current secret: said plainly
  if (!said.isEmpty()) return said;
  if (code == lockproto::AuthErr) return wrong;
  if (code == lockproto::MaxTries) return "pinTooMany";
  return "pinCheckFailed";
}

void Power::changePin(const QString &current, const QString &pin) {
  if (!lockproto::validPin(pin)) { m_protectionMessage = "pinRejected"; Q_EMIT changed(); Q_EMIT protectionDone(false); return; }
  if (!canChangePin()) { m_protectionMessage = "pinNoPasswd"; Q_EMIT changed(); Q_EMIT protectionDone(false); return; }
  pam({"passwd"}, {current.toUtf8(), pin.toUtf8()}, [this](int code) {
    if (code != lockproto::Success) {
      m_protectionMessage = pamMessage(code, m_protectionMessage, "pinWrongCurrent");
      Q_EMIT protectionDone(false);
      return;
    }
    setMethod("pin", [this](bool ok) { m_protectionMessage = ok ? "pinChanged" : "pinCheckFailed"; Q_EMIT changed(); Q_EMIT protectionDone(ok); });
  });
}

void Power::enablePin(const QString &current) {
  pam({"auth", lockproto::authService()}, {current.toUtf8()}, [this](int code) {
    if (code != lockproto::Success) { m_protectionMessage = pamMessage(code, m_protectionMessage, "pinWrongCurrent"); Q_EMIT protectionDone(false); return; }
    setMethod("pin", [this](bool ok) { m_protectionMessage = ok ? "protectionPinOn" : "pinCheckFailed"; Q_EMIT changed(); Q_EMIT protectionDone(ok); });
  });
}

void Power::usePassword(const QString &current) {
  pam({"auth", lockproto::authService()}, {current.toUtf8()}, [this](int code) {
    if (code != lockproto::Success) { m_protectionMessage = pamMessage(code, m_protectionMessage, "pinWrongCurrent"); Q_EMIT protectionDone(false); return; }
    setMethod("password", [this](bool ok) { m_protectionMessage = ok ? "protectionPasswordOn" : "pinCheckFailed"; Q_EMIT changed(); Q_EMIT protectionDone(ok); });
  });
}

void Power::removeProtection(const QString &current) {
  if (m_protection == "none") { Q_EMIT protectionDone(true); return; }
  pam({"auth", lockproto::authService()}, {current.toUtf8()}, [this](int code) {
    if (code != lockproto::Success) { m_protectionMessage = pamMessage(code, m_protectionMessage, "pinWrongCurrent"); Q_EMIT protectionDone(false); return; }
    setMethod("none", [this](bool ok) { m_protectionMessage = ok ? "protectionOff" : "pinCheckFailed"; Q_EMIT changed(); Q_EMIT protectionDone(ok); });
  });
}

// ---------------------------------------------------------------- the lock screen's look
namespace {
GSettings *desktopSettings(const char *schema) {
  auto *source = g_settings_schema_source_get_default();
  if (!source) return nullptr;
  auto *found = g_settings_schema_source_lookup(source, schema, TRUE);
  if (!found) return nullptr;
  auto *settings = g_settings_new_full(found, nullptr, nullptr);
  g_settings_schema_unref(found);
  return settings;
}
bool hasKey(GSettings *settings, const char *key) {
  GSettingsSchema *schema = nullptr;
  g_object_get(settings, "settings-schema", &schema, nullptr);
  const bool has = schema && g_settings_schema_has_key(schema, key);
  if (schema) g_settings_schema_unref(schema);
  return has;
}
QString stringOf(GSettings *settings, const char *key) {
  char *v = g_settings_get_string(settings, key);
  const QString out = QString::fromUtf8(v ? v : "");
  g_free(v);
  return out;
}
const char *const LookSchemas[3] = {"org.gnome.desktop.interface", "org.gnome.desktop.notifications", "org.gnome.desktop.screensaver"};
}

QVariantMap Power::lockLook() const {
  QVariantMap look{{"available", false}, {"clock24", true}, {"showDate", true}, {"showWeekday", true}, {"notifications", true}, {"picture", ""}};
  if (auto *s = static_cast<GSettings *>(m_lookWatch[0])) {
    look["available"] = true;
    if (hasKey(s, "clock-format")) look["clock24"] = stringOf(s, "clock-format") != "12h";
    if (hasKey(s, "clock-show-date")) look["showDate"] = bool(g_settings_get_boolean(s, "clock-show-date"));
    if (hasKey(s, "clock-show-weekday")) look["showWeekday"] = bool(g_settings_get_boolean(s, "clock-show-weekday"));
  }
  if (auto *s = static_cast<GSettings *>(m_lookWatch[1]); s && hasKey(s, "show-in-lock-screen"))
    look["notifications"] = bool(g_settings_get_boolean(s, "show-in-lock-screen"));
  if (auto *s = static_cast<GSettings *>(m_lookWatch[2]); s && hasKey(s, "picture-uri")) {
    auto *set = g_settings_get_user_value(s, "picture-uri");
    if (set) g_variant_unref(set);
    look["picture"] = lockproto::ownLockPicture(stringOf(s, "picture-uri"), set != nullptr);
  }
  return look;
}

// the three settings watched: a change from anywhere (gsettings, another desktop's panel) shows
void Power::watchLockLook() {
  for (int i = 0; i < 3; ++i) {
    if (m_lookWatch[i]) continue;
    auto *s = desktopSettings(LookSchemas[i]);
    if (!s) continue;
    m_lookWatch[i] = s;
    g_signal_connect(s, "changed", G_CALLBACK(+[](GSettings *, const char *, gpointer self) { Q_EMIT static_cast<Power *>(self)->changed(); }), this);
  }
}
void Power::unwatchLockLook() {
  for (auto &s : m_lookWatch) {
    if (!s) continue;
    g_signal_handlers_disconnect_by_data(static_cast<GSettings *>(s), this);
    g_object_unref(static_cast<GSettings *>(s));
    s = nullptr;
  }
}

void Power::setLockLook(const QString &key, const QVariant &value) {
  watchLockLook();
  auto *interface = static_cast<GSettings *>(m_lookWatch[0]);
  auto *notifications = static_cast<GSettings *>(m_lookWatch[1]);
  auto *screensaver = static_cast<GSettings *>(m_lookWatch[2]);
  if (key == "clock24" && interface && hasKey(interface, "clock-format"))
    g_settings_set_string(interface, "clock-format", value.toBool() ? "24h" : "12h");
  else if (key == "showDate" && interface && hasKey(interface, "clock-show-date"))
    g_settings_set_boolean(interface, "clock-show-date", value.toBool());
  else if (key == "showWeekday" && interface && hasKey(interface, "clock-show-weekday"))
    g_settings_set_boolean(interface, "clock-show-weekday", value.toBool());
  else if (key == "notifications" && notifications && hasKey(notifications, "show-in-lock-screen"))
    g_settings_set_boolean(notifications, "show-in-lock-screen", value.toBool());
  else if (key == "picture" && screensaver && hasKey(screensaver, "picture-uri")) {
    // a picture of one's own (a file that is there), or "" for the look's own wallpaper
    const QString path = value.toString();
    const QFileInfo file(path);
    if (path.isEmpty()) g_settings_reset(screensaver, "picture-uri");
    else {
      const auto uri = QUrl::fromLocalFile(file.absoluteFilePath()).toString();
      if (!file.isAbsolute() || !file.isReadable() || lockproto::ownLockPicture(uri, true).isEmpty()) return;
      g_settings_set_string(screensaver, "picture-uri", uri.toUtf8().constData());
    }
  } else return;
  g_settings_sync();
  Q_EMIT changed();
}
