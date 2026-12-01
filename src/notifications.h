#pragma once
#include <QFileSystemWatcher>
#include <QObject>
#include <QSettings>
#include <QTimer>
#include <QVariantList>
#include <QtDBus>
#include "haptics.h"

class Notifications : public QObject, protected QDBusContext {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Notifications")
  Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")
  Q_PROPERTY(bool available READ available NOTIFY changed)
  Q_PROPERTY(bool quiet READ quiet WRITE setQuiet NOTIFY changed)
  Q_PROPERTY(QVariantList history READ history NOTIFY changed)
  Q_PROPERTY(QStringList blocked READ blocked NOTIFY changed)
  Q_PROPERTY(int unread READ unread NOTIFY changed)
  // shared with Titan's notifyd: ~/.config/titan/notifications.toml
  Q_PROPERTY(bool banners READ banners NOTIFY changed)
  Q_PROPERTY(bool sound READ sound NOTIFY changed)
  Q_PROPERTY(QString ringer READ ringer NOTIFY changed)          // sound | vibrate | silent
  Q_PROPERTY(QVariantMap bannerItem READ bannerItem NOTIFY changed)
public:
  explicit Notifications(QObject *parent = nullptr);
  ~Notifications() override;
  void start();
  bool available() const { return m_registered; }
  bool quiet() const { return m_quiet; }
  void setQuiet(bool value);
  QVariantList history() const;
  QStringList blocked() const { return m_blocked; }
  int unread() const;
  QString banner() const;
  QVariantMap bannerItem() const;
  bool banners() const { return pref("banners", "true") != "false"; }
  bool sound() const { return pref("sound", "true") != "false"; }
  QString ringer() const;
  Q_INVOKABLE void setPreference(const QString &key, const QVariant &value);
  Haptics &haptics() { return m_haptics; }
  Q_INVOKABLE void setBlocked(const QString &app, bool blocked);
  Q_INVOKABLE void dismiss(uint id);
  Q_INVOKABLE void hideBanner();      // swiped up: the banner goes, the notification stays in the shade
  Q_INVOKABLE void clear();
  Q_INVOKABLE void markRead();
  Q_INVOKABLE void invoke(uint id, const QString &action);
  QVariantMap entry(uint id) const;   // the notification as it is kept ({} once gone)
  // the inline reply (KDE's extension of the spec): the text goes back to the application
  Q_INVOKABLE void reply(uint id, const QString &text);
  // the history survives a restart of the shell (AppDataLocation/notifications.json): restored
  // entries keep their text, lose their actions (the sender may be gone)
  void setStore(const QString &path);
public Q_SLOTS:
  QStringList GetCapabilities() const;
  QString GetServerInformation(QString &vendor, QString &version, QString &specVersion) const;
  uint Notify(const QString &appName, uint replacesId, const QString &appIcon, const QString &summary,
              const QString &body, const QStringList &actions, const QVariantMap &hints, int expireTimeout);
  void CloseNotification(uint id);
Q_SIGNALS:
  void changed();
  void NotificationClosed(uint id, uint reason);
  void ActionInvoked(uint id, const QString &action);
  void NotificationReplied(uint id, const QString &text);
private:
  void close(uint id, uint reason);
  QString pref(const QString &key, const QString &fallback) const;
  void alert(const QVariantMap &hints);
  QVariantList m_history;
  QMap<uint, QTimer *> m_timers;
  QMap<uint, QString> m_owners;
  QSettings m_settings;
  QStringList m_blocked;
  bool m_quiet = false, m_registered = false;
  QFileSystemWatcher m_prefsWatcher;   // the shared file: the gestures and buttons change it too
  uint m_bannerId = 0;
  bool m_bannerCritical = false;
  QTimer m_bannerTimer;
  Haptics m_haptics;
  uint m_nextId = 1;
  QString m_store;
  QTimer m_saveTimer;
  void save();
  void load();
};
