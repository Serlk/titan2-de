#pragma once
#include <QObject>
#include <QProcess>
#include <QVariantList>

// System and application updates through what the distribution provides:
//   PackageKit (org.freedesktop.PackageKit) — list and install, authorised by polkit;
//   Flatpak — the user's and the system's applications (flatpak CLI);
//   otherwise the distribution's software center (GNOME Software, Discover) when installed, or
//   the command to run (apk on postmarketOS without PackageKit needs root).
class Updates : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Updates")
  Q_PROPERTY(QVariantList items READ items NOTIFY changed)     // [{name, version, source, id}]
  Q_PROPERTY(bool busy READ busy NOTIFY changed)
  Q_PROPERTY(QString status READ status NOTIFY changed)        // a string key of the shell
  Q_PROPERTY(QString backend READ backend NOTIFY changed)      // packagekit | apk | none
  Q_PROPERTY(bool flatpak READ flatpak CONSTANT)
  Q_PROPERTY(QString softwareCenter READ softwareCenter CONSTANT)   // a desktop id, or ""
  Q_PROPERTY(QString manualCommand READ manualCommand CONSTANT)
  Q_PROPERTY(QString lastChecked READ lastChecked NOTIFY changed)
public:
  explicit Updates(QObject *parent = nullptr);
  QVariantList items() const { return m_items; }
  bool busy() const { return m_busy; }
  QString status() const { return m_status; }
  QString backend() const;
  bool flatpak() const;
  QString softwareCenter() const;
  QString manualCommand() const;
  QString lastChecked() const { return m_lastChecked; }
  Q_INVOKABLE void check();
  Q_INVOKABLE void install();
  // flatpak's "remote-ls --updates" columns, and apk's "list --upgradable" lines
  static QVariantList parseFlatpak(const QByteArray &text);
  static QVariantList parseApk(const QByteArray &text);
Q_SIGNALS:
  void changed();
private Q_SLOTS:
  void packageFound(uint info, const QString &id, const QString &summary);
  void transactionFinished(uint exit, uint runtime);
  void transactionError(uint code, const QString &details);
private:
  QString transaction();
  void finishCheck();
  void installDone(bool ok);
  void runFlatpak(bool update);
  QVariantList m_items, m_system;
  bool m_busy = false, m_installing = false;
  int m_pending = 0;
  QString m_status = "updatesIdle", m_path, m_lastChecked;
  QProcess m_process;
};
