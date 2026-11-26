// Power supplies through udev: a charger plugged in or out, the battery's status changing.
// The kernel announces each such change (a uevent of the power_supply subsystem) and udev passes
// it on after its rules; the shell reads /sys/class/power_supply again right away instead of on
// the next minute of its clock. Without libudev (a build without it) nothing is announced and
// the clock's minute stays the only reading.
#pragma once
#include <QObject>
#include <QTimer>

class QSocketNotifier;
struct udev;
struct udev_monitor;

class PowerWatch : public QObject {
  Q_OBJECT
public:
  explicit PowerWatch(QObject *parent = nullptr);
  ~PowerWatch() override;
  bool active() const { return m_monitor != nullptr; }
Q_SIGNALS:
  void changed();     // a burst of events gives one, 150 ms after the first
private:
  void read();
  udev *m_udev = nullptr;
  udev_monitor *m_monitor = nullptr;
  QSocketNotifier *m_notifier = nullptr;
  QTimer m_settle;
};
