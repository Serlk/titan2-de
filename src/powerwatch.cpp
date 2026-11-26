#include "powerwatch.h"
#include <QSocketNotifier>
#ifdef FIELD_SIGNAL_UDEV
#include <libudev.h>
#endif

PowerWatch::PowerWatch(QObject *parent) : QObject(parent) {
  m_settle.setSingleShot(true);
  m_settle.setInterval(150);
  connect(&m_settle, &QTimer::timeout, this, &PowerWatch::changed);
#ifdef FIELD_SIGNAL_UDEV
  if (qEnvironmentVariableIsSet("FIELD_SIGNAL_POWER_SUPPLY")) return;   // tests: a fake sysfs, no events
  m_udev = udev_new();
  if (!m_udev) return;
  m_monitor = udev_monitor_new_from_netlink(m_udev, "udev");
  if (!m_monitor || udev_monitor_filter_add_match_subsystem_devtype(m_monitor, "power_supply", nullptr) < 0
      || udev_monitor_enable_receiving(m_monitor) < 0) {
    if (m_monitor) udev_monitor_unref(m_monitor);
    m_monitor = nullptr;
    return;
  }
  m_notifier = new QSocketNotifier(udev_monitor_get_fd(m_monitor), QSocketNotifier::Read, this);
  connect(m_notifier, &QSocketNotifier::activated, this, &PowerWatch::read);
#endif
}

PowerWatch::~PowerWatch() {
#ifdef FIELD_SIGNAL_UDEV
  delete m_notifier;
  if (m_monitor) udev_monitor_unref(m_monitor);
  if (m_udev) udev_unref(m_udev);
#endif
}

void PowerWatch::read() {
#ifdef FIELD_SIGNAL_UDEV
  // drain the socket (the fuel gauge talks often): one reading for the whole burst
  bool any = false;
  while (auto *device = udev_monitor_receive_device(m_monitor)) {
    udev_device_unref(device);
    any = true;
  }
  if (any && !m_settle.isActive()) m_settle.start();
#endif
}
