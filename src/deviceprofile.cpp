#include "deviceprofile.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

namespace deviceprofile {
namespace {
QVariantMap read(const QString &path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly) || f.size() > 64 * 1024) return {};
  const auto map = QJsonDocument::fromJson(f.readAll()).object().toVariantMap();
  return map.value("version").toInt() == 1 && !map.value("id").toString().isEmpty() ? map : QVariantMap();
}
QString firstLine(const QString &path) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) return {};
  return QString::fromUtf8(f.readLine()).remove(QChar(0)).trimmed();
}
}  // namespace

QList<QVariantMap> all() {
  QList<QVariantMap> out;
  QStringList ids;
  // later directories win: a person's own profile over the system's over the built-in
  QStringList dirs{":/devices"};
  auto data = QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation);
  std::reverse(data.begin(), data.end());
  for (const auto &d : data) dirs << d + "/field-signal/devices";
  for (const auto &dir : dirs)
    for (const auto &file : QDir(dir).entryList({"*.json"}, QDir::Files, QDir::Name)) {
      const auto p = read(dir + '/' + file);
      if (p.isEmpty()) continue;
      const auto id = p["id"].toString();
      if (const int i = ids.indexOf(id); i >= 0) out[i] = p;
      else { ids << id; out << p; }
    }
  return out;
}

QVariantMap byId(const QString &id) {
  for (const auto &p : all())
    if (p["id"] == id) return p;
  return {};
}

QString modelName() {
  auto model = firstLine("/proc/device-tree/model");
  if (model.isEmpty()) model = (firstLine("/sys/class/dmi/id/sys_vendor") + ' ' + firstLine("/sys/class/dmi/id/product_name")).trimmed();
  return model;
}

QVariantMap match(const QString &model, const QList<QVariantMap> &profiles) {
  const auto lower = model.toLower();
  if (lower.isEmpty()) return {};
  for (const auto &p : profiles)
    for (const auto &word : p.value("match").toStringList())
      if (!word.isEmpty() && lower.contains(word.toLower())) return p;
  return {};
}

bool physicalKeyboard(const QString &inputDevices) {
  QFile f(inputDevices);
  if (!f.open(QIODevice::ReadOnly)) return false;
  // a device block: "B: EV=…" and "B: KEY=…"; letters Q…P are KEY 16…25 (the lowest word)
  bool repeat = false, letters = false, virtualDevice = false;
  for (const auto &raw : f.readAll().split('\n')) {
    const auto line = QString::fromUtf8(raw).trimmed();
    if (line.isEmpty()) {
      if (repeat && letters && !virtualDevice) return true;
      repeat = letters = virtualDevice = false;
      continue;
    }
    if (line.startsWith("N: Name=") && (line.contains("virtual", Qt::CaseInsensitive) || line.contains("uinput", Qt::CaseInsensitive)))
      virtualDevice = true;
    if (line.startsWith("B: EV=")) {
      bool ok = false;
      const auto ev = line.mid(6).toULongLong(&ok, 16);
      repeat = ok && (ev & (1ull << 0x14)) && (ev & (1ull << 0x01));
    }
    if (line.startsWith("B: KEY=")) {
      const auto words = line.mid(7).split(' ', Qt::SkipEmptyParts);
      if (!words.isEmpty()) {
        bool ok = false;
        const auto low = words.last().toULongLong(&ok, 16);
        letters = ok && ((low >> 16) & 0x3ff) == 0x3ff;
      }
    }
  }
  return repeat && letters && !virtualDevice;
}

QVariantMap detect() {
  const auto profiles = all();
  QVariantMap p;
  if (const auto forced = qEnvironmentVariable("FIELD_SIGNAL_DEVICE"); !forced.isEmpty()) p = byId(forced);
  const auto model = modelName();
  if (p.isEmpty()) p = match(model, profiles);
  if (p.isEmpty()) {
    p = byId("generic");
    auto keyboard = p.value("keyboard").toMap();
    keyboard["physical"] = physicalKeyboard();
    p["keyboard"] = keyboard;
    p["name"] = model;
  }
  p["model"] = model;
  return p;
}

}  // namespace deviceprofile
