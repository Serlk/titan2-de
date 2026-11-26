#include "appwatch.h"
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSet>

QStringList AppWatch::defaultRoots() {
  QStringList roots;
  const auto home = QDir::homePath();
  const auto dataHome = qEnvironmentVariable("XDG_DATA_HOME", home + "/.local/share");
  roots << dataHome + "/applications";
  auto dirs = qEnvironmentVariable("XDG_DATA_DIRS", "/usr/local/share:/usr/share").split(':', Qt::SkipEmptyParts);
  // Flatpak's exports, also when the session's XDG_DATA_DIRS lacks them
  dirs << dataHome + "/flatpak/exports/share" << "/var/lib/flatpak/exports/share";
  for (const auto &dir : std::as_const(dirs)) roots << QDir::cleanPath(dir) + "/applications";
  roots.removeDuplicates();
  return roots;
}

AppWatch::AppWatch(QObject *parent, const QStringList &roots) : QObject(parent), m_roots(roots) {
  m_first.setSingleShot(true);
  m_first.setInterval(700);
  m_again.setSingleShot(true);
  m_again.setInterval(5000);
  connect(&m_first, &QTimer::timeout, this, [this] { m_again.start(); Q_EMIT changed(); });
  connect(&m_again, &QTimer::timeout, this, &AppWatch::changed);
  connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &AppWatch::touched);
  rewatch();
}

void AppWatch::touched(const QString &dir) {
  const bool parent = m_parents.contains(dir);
  const bool grew = rewatch();          // a new subdirectory, or a missing root that now exists
  // a parent stands in for a missing root only: its other changes (~/.local/share is busy) are not ours
  if (parent && !grew) return;
  m_first.start();
}

bool AppWatch::rewatch() {
  QSet<QString> want, parents;
  for (const auto &root : std::as_const(m_roots)) {
    if (QFileInfo(root).isDir()) {
      want.insert(root);
      QDirIterator it(root, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
      while (it.hasNext()) want.insert(it.next());
      continue;
    }
    // not there yet: watch the nearest parent that is (its creation changes that parent)
    QString up = QFileInfo(root).absolutePath();
    while (!up.isEmpty() && up != "/" && !QFileInfo(up).isDir()) up = QFileInfo(up).absolutePath();
    if (!up.isEmpty() && up != "/") parents.insert(up);
  }
  const bool grew = !(want - QSet<QString>(m_dirs.cbegin(), m_dirs.cend())).isEmpty();
  m_dirs = QStringList(want.cbegin(), want.cend());
  m_parents = parents;
  const auto all = want | parents;
  const auto have = m_watcher.directories();
  for (const auto &dir : have)
    if (!all.contains(dir)) m_watcher.removePath(dir);
  QStringList add;
  for (const auto &dir : all)
    if (!have.contains(dir)) add << dir;
  if (!add.isEmpty()) m_watcher.addPaths(add);
  return grew;
}
