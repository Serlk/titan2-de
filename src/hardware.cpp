#include "hardware.h"
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <csignal>

namespace {
const QString Sensors = "net.hadess.SensorProxy", SensorsPath = "/net/hadess/SensorProxy";
constexpr int SampleMs = 10 * 60 * 1000;
constexpr qint64 KeepSecs = 3 * 24 * 3600;
QString readLine(const QString &path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
}
}  // namespace

Hardware::Hardware(QObject *parent, const QString &sysfs) : QObject(parent), m_sysfs(sysfs) {
  // the torch: an LED named for it (mainline: "white:flash", "torch", "flashlight" …)
  for (const auto &name : QDir(m_sysfs + "/leds").entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System, QDir::Name)) {
    const auto lower = name.toLower();
    if (lower.contains("flash") || lower.contains("torch")) {
      m_torch = name;
      m_torchMax = std::max(1, readLine(m_sysfs + "/leds/" + name + "/max_brightness").toInt());
      m_torchOn = readLine(m_sysfs + "/leds/" + name + "/brightness").toInt() > 0;
      break;
    }
  }
  for (const auto &name : QDir(m_sysfs + "/power_supply").entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System, QDir::Name))
    if (readLine(m_sysfs + "/power_supply/" + name + "/type") == "Battery" &&
        QFileInfo::exists(m_sysfs + "/power_supply/" + name + "/charge_control_end_threshold")) {
      m_threshold = m_sysfs + "/power_supply/" + name + "/charge_control_end_threshold";
      break;
    }
  m_historyFile = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/battery-history.csv";
  loadHistory();
  m_sample.setInterval(SampleMs);
  connect(&m_sample, &QTimer::timeout, this, [this] {
    if (!battery) return;
    const auto [level, charging] = battery();
    if (level >= 0) sampleBattery(level, charging);
  });
  connect(&m_recorder, &QProcess::finished, this, [this] {
    Q_EMIT changed();
    if (QFileInfo::exists(m_lastRecording)) Q_EMIT recordingFinished(m_lastRecording);
  });
}

Hardware::~Hardware() {
  if (recording()) { ::kill(pid_t(m_recorder.processId()), SIGINT); m_recorder.waitForFinished(2000); }
  if (m_claimed) QDBusInterface(Sensors, SensorsPath, Sensors, QDBusConnection::systemBus()).call("ReleaseAccelerometer");
}

void Hardware::start(bool device) {
  m_device = device;
  if (!device) return;
  m_sample.start();
  if (battery) {
    const auto [level, charging] = battery();
    if (level >= 0) sampleBattery(level, charging);
  }
  auto bus = QDBusConnection::systemBus();
  m_watcher.setConnection(bus);
  m_watcher.addWatchedService(Sensors);
  auto probe = [this] {
    QDBusInterface proxy(Sensors, SensorsPath, Sensors, QDBusConnection::systemBus());
    m_accelerometer = proxy.isValid() && proxy.property("HasAccelerometer").toBool();
    m_claimed = false;
    if (m_autoRotate) setAutoRotate(true);
    Q_EMIT changed();
  };
  connect(&m_watcher, &QDBusServiceWatcher::serviceRegistered, this, probe);
  connect(&m_watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] { m_accelerometer = false; m_claimed = false; Q_EMIT changed(); });
  bus.connect(Sensors, SensorsPath, "org.freedesktop.DBus.Properties", "PropertiesChanged", this, SLOT(sensorChanged()));
  if (bus.interface() && bus.interface()->isServiceRegistered(Sensors).value()) probe();
}

// ---------------------------------------------------------------- torch
void Hardware::setTorch(bool on) {
  if (m_torch.isEmpty()) return;
  const int value = on ? m_torchMax : 0;
  const auto path = m_sysfs + "/leds/" + m_torch + "/brightness";
  bool done = false;
  if (QFileInfo(path).isWritable()) {
    QFile f(path);
    done = f.open(QIODevice::WriteOnly) && f.write(QByteArray::number(value)) > 0;
  }
  if (!done) {
    // logind (and elogind) let the session's user set a LED or backlight without file rights
    auto call = QDBusMessage::createMethodCall("org.freedesktop.login1", "/org/freedesktop/login1/session/auto",
                                               "org.freedesktop.login1.Session", "SetBrightness");
    call << QString("leds") << m_torch << uint(value);
    done = QDBusConnection::systemBus().call(call, QDBus::Block, 3000).type() != QDBusMessage::ErrorMessage;
  }
  if (!done) done = QProcess::execute("brightnessctl", {"-q", "-d", m_torch, "set", QString::number(value)}) == 0;
  if (done) { m_torchOn = on; Q_EMIT changed(); }
}

// ---------------------------------------------------------------- rotation
QString Hardware::transformFor(const QString &orientation, const QVariantMap &mapping) {
  if (mapping.contains(orientation)) return mapping.value(orientation).toString();
  if (orientation == "left-up") return "90";
  if (orientation == "bottom-up") return "180";
  if (orientation == "right-up") return "270";
  return "normal";
}

void Hardware::setAutoRotate(bool on) {
  m_autoRotate = on;
  QDBusInterface proxy(Sensors, SensorsPath, Sensors, QDBusConnection::systemBus());
  if (on && m_accelerometer && !m_claimed && proxy.call("ClaimAccelerometer").type() != QDBusMessage::ErrorMessage) {
    m_claimed = true;
    sensorChanged();
  } else if (!on && m_claimed) {
    proxy.call("ReleaseAccelerometer");
    m_claimed = false;
    if (rotate) rotate("normal");     // locked: back upright
  }
  Q_EMIT changed();
}

void Hardware::sensorChanged() {
  if (!m_claimed) return;
  QDBusInterface proxy(Sensors, SensorsPath, Sensors, QDBusConnection::systemBus());
  const auto orientation = proxy.property("AccelerometerOrientation").toString();
  if (orientation.isEmpty() || orientation == "undefined" || orientation == m_orientation) return;
  m_orientation = orientation;
  if (rotate) rotate(transformFor(orientation));
  Q_EMIT changed();
}

// ---------------------------------------------------------------- charge limit
int Hardware::chargeLimit() const { return m_threshold.isEmpty() ? 0 : readLine(m_threshold).toInt(); }
bool Hardware::chargeLimitWritable() const { return !m_threshold.isEmpty() && QFileInfo(m_threshold).isWritable(); }
bool Hardware::setChargeLimit(int percent) {
  if (!chargeLimitWritable() || percent < 50 || percent > 100) return false;
  // unbuffered and closed before telling: sysfs takes (or refuses, EINVAL) the value on the
  // write itself — the shown limit is then read back as the kernel has it
  QFile f(m_threshold);
  bool ok = f.open(QIODevice::WriteOnly | QIODevice::Unbuffered) && f.write(QByteArray::number(percent)) > 0;
  f.close();
  ok = ok && f.error() == QFileDevice::NoError;
  Q_EMIT changed();
  return ok;
}

// ---------------------------------------------------------------- battery history
void Hardware::loadHistory() {
  QFile f(m_historyFile);
  if (!f.open(QIODevice::ReadOnly)) return;
  const auto now = QDateTime::currentSecsSinceEpoch();
  for (const auto &line : f.readAll().split('\n')) {
    const auto parts = line.split(',');
    if (parts.size() != 3) continue;
    const auto t = parts[0].toLongLong();
    if (now - t > KeepSecs) continue;
    m_history << QVariantMap{{"t", t}, {"level", parts[1].toInt()}, {"charging", parts[2] == "1"}};
  }
}

void Hardware::saveHistory() {
  QDir().mkpath(QFileInfo(m_historyFile).absolutePath());
  QSaveFile f(m_historyFile);
  if (!f.open(QIODevice::WriteOnly)) return;
  for (const auto &v : m_history) {
    const auto row = v.toMap();
    f.write(QByteArray::number(row["t"].toLongLong()) + ',' + QByteArray::number(row["level"].toInt()) + ',' +
            (row["charging"].toBool() ? "1" : "0") + '\n');
  }
  f.commit();
}

void Hardware::sampleBattery(int level, bool charging, qint64 when) {
  const auto now = QDateTime::currentSecsSinceEpoch();
  if (when <= 0) when = now;
  if (now - when > KeepSecs) return;                 // older than the chart shows
  m_history.removeIf([now](const QVariant &v) { return now - v.toMap()["t"].toLongLong() > KeepSecs; });
  m_history << QVariantMap{{"t", when}, {"level", std::clamp(level, 0, 100)}, {"charging", charging}};
  saveHistory();
  Q_EMIT historyChanged();
}

// ---------------------------------------------------------------- screen recording
bool Hardware::recorderAvailable() const { return !QStandardPaths::findExecutable("wf-recorder").isEmpty(); }

bool Hardware::setRecording(bool on) {
  if (on == recording()) return true;
  if (!on) {
    ::kill(pid_t(m_recorder.processId()), SIGINT);   // wf-recorder finishes the file on SIGINT
    return true;
  }
  if (!recorderAvailable()) return false;
  auto dir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
  if (dir.isEmpty()) dir = QDir::homePath() + "/Videos";
  QDir().mkpath(dir);
  m_lastRecording = dir + "/screen-" + QDateTime::currentDateTime().toString("yyyy-MM-dd-HHmmss") + ".mp4";
  m_recorder.start("wf-recorder", {"-f", m_lastRecording});
  const bool ok = m_recorder.waitForStarted(2000);
  Q_EMIT changed();
  return ok;
}
