#include "monitor.h"
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QStorageInfo>
#include <algorithm>

SystemMonitor::SystemMonitor(QObject *parent, const QString &root) : QObject(parent), m_root(root) {
  m_timer.setInterval(2000);
  connect(&m_timer, &QTimer::timeout, this, &SystemMonitor::sample);
}

void SystemMonitor::setActive(bool on) {
  if (on == active()) return;
  if (on) {
    sample();
    m_timer.start();
  } else
    m_timer.stop();
  Q_EMIT activeChanged();
}

QByteArray SystemMonitor::read(const QString &path) const {
  QFile f(m_root + path);
  return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QPair<qint64, qint64> SystemMonitor::cpuTimes(const QByteArray &stat) {
  const auto fields = stat.left(stat.indexOf('\n')).simplified().split(' ');
  if (fields.size() < 5 || fields[0] != "cpu") return {0, 0};
  qint64 total = 0;
  for (int i = 1; i < fields.size(); ++i) total += fields[i].toLongLong();
  const qint64 idle = fields[4].toLongLong() + (fields.size() > 5 ? fields[5].toLongLong() : 0);   // idle + iowait
  return {total - idle, total};
}

QMap<QString, qint64> SystemMonitor::meminfo(const QByteArray &text) {
  QMap<QString, qint64> out;
  for (const auto &line : text.split('\n')) {
    const auto colon = line.indexOf(':');
    if (colon > 0) out.insert(QString::fromLatin1(line.left(colon)), line.mid(colon + 1).simplified().split(' ').value(0).toLongLong());
  }
  return out;
}

void SystemMonitor::sample() {
  QVariantMap s;
  // CPU: busy share since the previous sample
  const auto cpu = cpuTimes(read("/proc/stat"));
  if (m_lastCpu.second && cpu.second > m_lastCpu.second)
    s["cpu"] = qRound(100.0 * (cpu.first - m_lastCpu.first) / (cpu.second - m_lastCpu.second));
  else if (m_state.contains("cpu"))
    s["cpu"] = m_state["cpu"];
  m_lastCpu = cpu;
  s["cores"] = QString::fromLatin1(read("/proc/stat")).count(QRegularExpression("^cpu\\d", QRegularExpression::MultilineOption));
  const auto load = QString::fromLatin1(read("/proc/loadavg")).split(' ');
  if (load.size() >= 3) s["load"] = load.mid(0, 3).join(' ');
  // memory, kB
  const auto mem = meminfo(read("/proc/meminfo"));
  if (mem.value("MemTotal")) {
    s["ramTotal"] = mem["MemTotal"] * 1024.;
    s["ramUsed"] = (mem["MemTotal"] - mem.value("MemAvailable", mem.value("MemFree"))) * 1024.;
  }
  if (mem.value("SwapTotal")) {
    s["swapTotal"] = mem["SwapTotal"] * 1024.;
    s["swapUsed"] = (mem["SwapTotal"] - mem.value("SwapFree")) * 1024.;
  }
  // temperatures: the hottest few thermal zones, by type
  QVariantList temps;
  const QDir zones(m_root + "/sys/class/thermal");
  for (const auto &zone : zones.entryList({"thermal_zone*"}, QDir::Dirs | QDir::System)) {
    bool ok = false;
    const double milli = read("/sys/class/thermal/" + zone + "/temp").trimmed().toDouble(&ok);
    if (!ok || milli <= 0 || milli > 150000) continue;
    temps << QVariantMap{{"name", QString::fromUtf8(read("/sys/class/thermal/" + zone + "/type").trimmed())}, {"celsius", milli / 1000.}};
  }
  std::sort(temps.begin(), temps.end(), [](const QVariant &a, const QVariant &b) {
    return a.toMap()["celsius"].toDouble() > b.toMap()["celsius"].toDouble();
  });
  s["temps"] = temps.mid(0, 4);
  // battery
  const QDir supplies(m_root + "/sys/class/power_supply");
  for (const auto &name : supplies.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::System)) {
    const auto base = "/sys/class/power_supply/" + name + '/';
    if (read(base + "type").trimmed() != "Battery") continue;
    QVariantMap battery{{"capacity", read(base + "capacity").trimmed().toInt()},
                        {"status", QString::fromLatin1(read(base + "status").trimmed())},
                        {"health", QString::fromLatin1(read(base + "health").trimmed())}};
    if (const auto t = read(base + "temp").trimmed(); !t.isEmpty()) battery["celsius"] = t.toDouble() / 10.;
    if (const auto v = read(base + "voltage_now").trimmed(); !v.isEmpty()) battery["volts"] = v.toDouble() / 1e6;
    if (const auto c = read(base + "current_now").trimmed(); !c.isEmpty()) battery["amps"] = c.toDouble() / 1e6;
    s["battery"] = battery;
    break;
  }
  // storage of the root file system, uptime
  if (m_root.isEmpty()) {
    const QStorageInfo root("/");
    if (root.isValid()) { s["diskTotal"] = double(root.bytesTotal()); s["diskUsed"] = double(root.bytesTotal() - root.bytesAvailable()); }
  }
  s["uptime"] = qint64(QString::fromLatin1(read("/proc/uptime")).split(' ').value(0).toDouble());
  if (s == m_state) return;
  m_state = s;
  Q_EMIT changed();
}
