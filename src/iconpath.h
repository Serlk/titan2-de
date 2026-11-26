// The file of an application's icon, by the freedesktop icon theme rules, simplified: the
// desktop's theme (GNOME's icon-theme), the themes it inherits, hicolor and Adwaita; scalable
// first, then the large bitmaps; /usr/share/pixmaps last. Resolved once, when the catalog loads.
#pragma once
#include <QDir>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#include <QStringList>

namespace iconpath {
inline QStringList bases() {
  QStringList out{QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/icons"};
  for (const auto &dir : QStandardPaths::standardLocations(QStandardPaths::GenericDataLocation)) out << dir + "/icons";
  out.removeDuplicates();
  return out;
}

// The theme and what it inherits (index.theme), then hicolor and Adwaita
inline QStringList themes(const QString &theme) {
  QStringList out;
  QStringList pending{theme};
  while (!pending.isEmpty() && out.size() < 8) {
    const auto name = pending.takeFirst();
    if (name.isEmpty() || out.contains(name)) continue;
    out << name;
    for (const auto &base : bases())
      if (QFile::exists(base + '/' + name + "/index.theme")) {
        const QSettings index(base + '/' + name + "/index.theme", QSettings::IniFormat);
        pending << index.value("Icon Theme/Inherits").toStringList();
        break;
      }
  }
  for (const auto *fallback : {"hicolor", "Adwaita"})
    if (!out.contains(fallback)) out << fallback;
  return out;
}

inline QString find(const QString &name, const QStringList &themeOrder) {
  if (name.isEmpty()) return {};
  if (name.startsWith('/')) return QFile::exists(name) ? name : QString();
  static const QStringList dirs{"scalable/apps", "256x256/apps", "128x128/apps", "96x96/apps", "64x64/apps",
                                "48x48/apps", "apps/scalable", "apps/64", "apps/48", "symbolic/apps"};
  for (const auto &theme : themeOrder)
    for (const auto &base : bases())
      for (const auto &dir : dirs)
        for (const auto *ext : {".svg", ".png"})
          if (const auto path = base + '/' + theme + '/' + dir + '/' + name + ext; QFile::exists(path)) return path;
  for (const auto *ext : {".svg", ".png", ".xpm"})
    if (const auto path = "/usr/share/pixmaps/" + name + ext; QFile::exists(path)) return path;
  return {};
}
} // namespace iconpath
