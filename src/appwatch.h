// The application list follows the system without a restart: a package installed or removed,
// a shortcut (.desktop file) added in ~/.local/share/applications, a Flatpak exported. It watches
// the XDG application directories (and their subdirectories, which are part of desktop IDs), and
// for a directory that does not exist yet the nearest parent, so that its creation is seen too.
// Package managers write files and rename them, which changes the directory. A burst of changes
// gives one reload, and a second one a few seconds later: GLib's own desktop-file cache (what
// g_app_info_get_all reads) notices a new directory only on its next poll.
#pragma once
#include <QFileSystemWatcher>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>

class AppWatch : public QObject {
  Q_OBJECT
public:
  explicit AppWatch(QObject *parent = nullptr, const QStringList &roots = defaultRoots());
  // $XDG_DATA_HOME/applications, each $XDG_DATA_DIRS/applications, Flatpak's exports
  static QStringList defaultRoots();
  QStringList watched() const { return m_dirs; }   // the application directories themselves
  void setDelays(int first, int again) { m_first.setInterval(first); m_again.setInterval(again); }
Q_SIGNALS:
  void changed();
private:
  bool rewatch();     // true: an application directory was added
  void touched(const QString &dir);
  QStringList m_roots, m_dirs;
  QSet<QString> m_parents;
  QFileSystemWatcher m_watcher;
  QTimer m_first, m_again;
};
