#include "autolight.h"
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusVariant>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QVariantMap>
#include <algorithm>
#include <cmath>

namespace {
constexpr const char *Service = "net.hadess.SensorProxy", *Path = "/net/hadess/SensorProxy";
// (lux, %): dark 5 %, a room (150–400 lx) 50–60 %, overcast outside 80 %, sun 100 % (the kernel's
// backlight levels are already perceptual: no gamma here)
constexpr double Curve[][2] = {{0, 5}, {5, 12}, {20, 24}, {60, 36}, {150, 50}, {400, 60}, {1000, 72}, {3000, 87}, {10000, 100}};
constexpr double OffsetLimit = 25;
constexpr int MinPercent = 5;
constexpr double Up = 0.10, Down = 0.20, MinDeltaLux = 3.0;
constexpr qint64 DebounceUpMs = 1000, DebounceDownMs = 4000;
constexpr int StepMs = 100, BrightnessctlMs = 300;
constexpr double RateUp = 40.0, RateDown = 12.0;   // % per second
constexpr double UserDelta = 3;                     // further from what we set: the user moved it
                                                    // (at least one backlight step: Titan 2 has 16)
}

double AutoLight::curve(double lux) {
  const double x = std::log10(1 + std::max(0.0, lux));
  constexpr int n = sizeof Curve / sizeof Curve[0];
  for (int i = 0; i + 1 < n; ++i) {
    const double x0 = std::log10(1 + Curve[i][0]), x1 = std::log10(1 + Curve[i + 1][0]);
    if (x <= x1) return x1 > x0 ? Curve[i][1] + (Curve[i + 1][1] - Curve[i][1]) * (x - x0) / (x1 - x0) : Curve[i + 1][1];
  }
  return Curve[n - 1][1];
}
int AutoLight::target(double lux, int offset) { return int(std::lround(std::clamp(curve(lux) + offset, double(MinPercent), 100.0))); }
int AutoLight::clampOffset(double v) { return int(std::lround(std::clamp(v, -OffsetLimit, OffsetLimit))); }
bool AutoLight::offsetStuck(int offset) { return std::abs(offset) >= OffsetLimit; }
double AutoLight::step(double current, double want, double seconds) {
  if (want > current) return std::min(want, current + std::max(1.0, RateUp * seconds));
  if (want < current) return std::max(want, current - std::max(1.0, RateDown * seconds));
  return current;
}

bool AutoLight::Hysteresis::feed(double lux, qint64 nowMs) {
  if (!ref) { ref = lux; pending = 0; return true; }
  const bool up = lux >= *ref * (1 + Up) && lux - *ref >= MinDeltaLux;
  const bool down = lux <= *ref * (1 - Down) && *ref - lux >= MinDeltaLux;
  if (!up && !down) { pending = 0; return false; }
  const int direction = up ? 1 : -1;
  if (pending != direction) { pending = direction; since = nowMs; }
  if (nowMs - since >= (up ? DebounceUpMs : DebounceDownMs)) { ref = lux; pending = 0; return true; }
  return false;
}

AutoLight::AutoLight(QObject *parent, const QString &backlightRoot) : QObject(parent) {
  const auto devices = QDir(backlightRoot).entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System, QDir::Name);
  if (!devices.isEmpty()) {
    m_device = backlightRoot + '/' + devices.first();
    QFile max(m_device + "/max_brightness");
    if (max.open(QIODevice::ReadOnly)) m_backlightMax = max.readAll().trimmed().toInt();
    m_direct = QFileInfo(m_device + "/brightness").isWritable();
  }
  m_clock.start();
  m_ramp.setInterval(m_direct ? StepMs : BrightnessctlMs);
  connect(&m_ramp, &QTimer::timeout, this, &AutoLight::ramp);
  m_save.setSingleShot(true);
  m_save.setInterval(2000);
  connect(&m_save, &QTimer::timeout, this, [this] { if (saveOffset) saveOffset(m_offset); });
}

void AutoLight::start() {
  auto bus = QDBusConnection::systemBus();
  m_watcher.setConnection(bus);
  m_watcher.addWatchedService(Service);
  connect(&m_watcher, &QDBusServiceWatcher::serviceRegistered, this, [this] { m_sensor = true; m_claimed = false; update(); });
  connect(&m_watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] { m_sensor = false; m_claimed = false; m_ramp.stop(); });
  bus.connect(Service, Path, "org.freedesktop.DBus.Properties", "PropertiesChanged", this,
              SLOT(read()));
  m_sensor = bus.interface() && bus.interface()->isServiceRegistered(Service).value();
  update();
}

void AutoLight::setEnabled(bool on) { if (m_enabled != on) { m_enabled = on; update(); } }
void AutoLight::setPaused(bool paused) { if (m_paused != paused) { m_paused = paused; update(); } }

void AutoLight::setWanted(bool on) { if (m_wanted != on) { m_wanted = on; update(); } }
void AutoLight::update() { claim(((m_enabled && available()) || m_wanted) && !m_paused && !m_dark); }

void AutoLight::setDark(bool dark) {
  if (m_dark == dark || !available()) return;
  m_dark = dark;
  if (dark) {
    m_beforeDark = brightness();
    m_ramp.stop();
    update();
    writeRaw(0);
    return;
  }
  if (m_beforeDark >= 0) setBrightness(m_beforeDark);
  m_beforeDark = -1;
  m_current.reset();          // the regulator starts again from what is on the screen
  update();
}
bool AutoLight::writeRaw(int raw) {
  if (m_direct) {
    QFile f(m_device + "/brightness");
    if (f.open(QIODevice::WriteOnly) && f.write(QByteArray::number(raw)) > 0) return true;
  }
  return QProcess::startDetached("brightnessctl", {"-q", "-c", "backlight", "set", QString::number(raw)});
}

void AutoLight::claim(bool on) {
  if (!on) m_ramp.stop();
  if (!m_sensor || m_claimed == on) return;
  QDBusInterface proxy(Service, Path, Service, QDBusConnection::systemBus());
  const auto reply = proxy.call(on ? "ClaimLight" : "ReleaseLight");
  if (reply.type() == QDBusMessage::ErrorMessage) { log("autolight: " + reply.errorMessage()); return; }
  m_claimed = on;
  m_hysteresis.reset();
  m_current.reset();            // after a pause: start from what is on the screen
  if (on) read();
}

void AutoLight::read() {
  if (!m_claimed) return;
  QDBusInterface proxy(Service, Path, Service, QDBusConnection::systemBus());
  const auto level = proxy.property("LightLevel");
  if (level.isValid()) sample(level.toDouble(), m_clock.elapsed());
}

double AutoLight::brightness() const {
  if (!m_backlightMax) return -1;
  QFile f(m_device + "/brightness");
  if (!f.open(QIODevice::ReadOnly)) return -1;
  return f.readAll().trimmed().toDouble() * 100.0 / m_backlightMax;
}
bool AutoLight::setBrightness(double percent) {
  if (!m_backlightMax) return false;
  const int raw = std::max(1, int(std::lround(m_backlightMax * std::clamp(percent, double(MinPercent), 100.0) / 100.0)));
  if (m_direct) {
    QFile f(m_device + "/brightness");
    if (f.open(QIODevice::WriteOnly) && f.write(QByteArray::number(raw)) > 0) return true;
    m_direct = false;
    m_ramp.setInterval(BrightnessctlMs);
  }
  return QProcess::startDetached("brightnessctl", {"-q", "-c", "backlight", "set", QString::number(raw)});
}

// Only the person's own choice (the brightness slider) moves the offset. Anything else that
// changes the backlight — the dimming before the screen goes off, the lock screen, another
// program — is not a choice: the regulator just takes the level as it is now and ramps on.
void AutoLight::userSet(double percent) {
  const double lux = m_lux ? *m_lux : 150;
  m_offset = clampOffset(percent - curve(lux));
  m_current = m_want = percent;
  m_hysteresis.ref = lux;
  log(QString("autolight: brightness chosen by hand (%1 %), offset %2").arg(qRound(percent)).arg(m_offset));
  m_save.start();
}

bool AutoLight::resync() {
  if (!m_current) return false;
  const double actual = brightness();
  if (actual < 0 || std::abs(actual - *m_current) <= std::max(UserDelta, 100.0 / m_backlightMax)) return false;
  m_current = actual;
  return true;
}

void AutoLight::sample(double lux, qint64 nowMs) {
  Q_EMIT lightLevel(lux);
  if (m_claimed && !m_enabled) return;      // claimed for the adaptive look only: no regulation
  if (!m_current) {
    const double now = brightness();
    if (now >= 0) m_current = now;
  } else if (!m_ramp.isActive() && resync()) {
    // someone else moved it: from there back to the curve (no learning)
    m_lux = lux;
    m_want = target(lux, m_offset);
    if (std::abs(*m_want - *m_current) >= 1) { m_lastStep.start(); m_ramp.start(); }
    return;
  }
  if (!m_hysteresis.feed(lux, nowMs)) return;
  m_lux = lux;
  m_want = target(lux, m_offset);
  if (!m_current || std::abs(*m_want - *m_current) < 1) return;
  if (!m_ramp.isActive()) { m_lastStep.start(); m_ramp.start(); }
}

void AutoLight::ramp() {
  if (!m_want || !m_current) { m_ramp.stop(); return; }
  const double next = step(*m_current, *m_want, m_lastStep.restart() / 1000.0);
  if (setBrightness(next)) m_current = next;
  if (std::abs(*m_current - *m_want) < 0.5) { m_ramp.stop(); Q_EMIT rampFinished(); }
}
