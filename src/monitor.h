#pragma once
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

// The phone's state for the System channel: CPU, memory, temperatures, battery, storage,
// uptime. Sampled from /proc and /sys every 2 s, only while someone looks (setActive).
class SystemMonitor : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::SystemMonitor")
  Q_PROPERTY(QVariantMap state READ state NOTIFY changed)
  Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
public:
  // root: "" for the real system; tests pass a directory with proc/ and sys/ fixtures
  explicit SystemMonitor(QObject *parent = nullptr, const QString &root = {});
  QVariantMap state() const { return m_state; }
  bool active() const { return m_timer.isActive(); }
  void setActive(bool on);
  Q_INVOKABLE void sample();
  // /proc/stat first line → (busy, total) jiffies
  static QPair<qint64, qint64> cpuTimes(const QByteArray &stat);
  // /proc/meminfo → kB values by key
  static QMap<QString, qint64> meminfo(const QByteArray &text);
Q_SIGNALS:
  void changed();
  void activeChanged();

private:
  QByteArray read(const QString &path) const;
  QString m_root;
  QTimer m_timer;
  QVariantMap m_state;
  QPair<qint64, qint64> m_lastCpu{0, 0};
};
