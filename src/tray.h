#pragma once
#include <QDBusContext>
#include <QDBusObjectPath>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

// The system tray, as the freedesktop StatusNotifierItem protocol (KDE's) defines it: Telegram,
// Nextcloud, KDE Connect and the others put their icon here. The panel process is the host; it
// is also the watcher (org.kde.StatusNotifierWatcher) when nobody else is. A tap activates an
// item; its menu (com.canonical.dbusmenu) is read by trayMenu() and shown by the shell.
class TrayWatcher : public QObject, protected QDBusContext {
  Q_OBJECT
  Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierWatcher")
  Q_PROPERTY(QStringList RegisteredStatusNotifierItems READ items)
  Q_PROPERTY(bool IsStatusNotifierHostRegistered READ hostRegistered)
  Q_PROPERTY(int ProtocolVersion READ protocolVersion)
public:
  explicit TrayWatcher(QObject *parent = nullptr);
  QStringList items() const { return m_items; }
  bool hostRegistered() const { return true; }
  int protocolVersion() const { return 0; }
public Q_SLOTS:
  void RegisterStatusNotifierItem(const QString &service);
  void RegisterStatusNotifierHost(const QString &service);
Q_SIGNALS:
  void StatusNotifierItemRegistered(const QString &item);
  void StatusNotifierItemUnregistered(const QString &item);
  void StatusNotifierHostRegistered();
private:
  QStringList m_items;
};

class Tray : public QObject {
  Q_OBJECT
  // [{key, title, status (Active | Passive | NeedsAttention), icon (a file URL or "")}]
  Q_PROPERTY(QVariantList items READ items NOTIFY changed)
public:
  explicit Tray(QObject *parent = nullptr);
  bool start();   // registers the host (and the watcher when free); false without a session bus
  QVariantList items() const { return m_rows; }
  Q_INVOKABLE void activate(const QString &key);
  Q_INVOKABLE void secondary(const QString &key);
  // the item's menu, flattened one level: [{id, label, enabled, separator, toggle, checked, depth}]
  static QVariantList menu(const QString &key);
  static void menuEvent(const QString &key, int id);
  // "service/path" for an item registered as a bus name, a path or "service/path"
  static QString keyFor(const QString &sender, const QString &registered);
Q_SIGNALS:
  void changed();
private Q_SLOTS:
  void registered(const QString &item);
  void unregistered(const QString &item);
  void itemChanged();
private:
  void refresh();
  QVariantMap read(const QString &key) const;
  TrayWatcher *m_watcher = nullptr;
  QStringList m_keys;
  QVariantList m_rows;
  QTimer m_debounce;
};
