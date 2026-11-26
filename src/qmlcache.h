// The QML disk cache, one per build. The QML is plain resources (qt_add_resources): Qt compiles
// it at the first start and keeps the result in ~/.cache, trusting a resource's timestamp to tell
// when it changed — and on the phone it did not: the panel ran a week-old PanelBar after an
// update (2026-11-26). The program file changes with every build (the QML is linked in), so its
// time and size name the cache; caches of earlier builds of the same program are removed.
#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

inline void useBuildQmlCache(const QString &program) {
  if (qEnvironmentVariableIsSet("QML_DISK_CACHE_PATH") || qEnvironmentVariableIsSet("QML_DISABLE_DISK_CACHE")) return;
  const QFileInfo exe(QCoreApplication::applicationFilePath());
  if (!exe.exists()) return;
  const QString root = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/field-signal-qml";
  const QString name = program + '-' + QString::number(exe.lastModified().toSecsSinceEpoch(), 16) + '-'
                       + QString::number(exe.size(), 16);
  QDir dir(root);
  for (const auto &old : dir.entryList({program + "-*"}, QDir::Dirs | QDir::NoDotAndDotDot))
    if (old != name) QDir(dir.filePath(old)).removeRecursively();
  if (!dir.mkpath(name)) return;
  qputenv("QML_DISK_CACHE_PATH", dir.filePath(name).toUtf8());
}
