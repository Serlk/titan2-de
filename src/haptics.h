// Vibration through the force-feedback motor (mainline: regulator-haptic, gpio/pwm
// vibrators), with the patterns and settings of Titan's titan_device.haptics:
// $XDG_CONFIG_HOME/titan/haptics.toml (enabled, strength low|medium|high,
// notifications, calls). No motor or no access (input group): silently nothing.
#pragma once
#include "tomlfile.h"
#include <QDir>
#include <QFile>
#include <algorithm>
#include <QTimer>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

class Haptics : public QObject {
public:
  explicit Haptics(QObject *parent = nullptr) : QObject(parent) {
    m_step.setSingleShot(true);
    connect(&m_step, &QTimer::timeout, this, [this] { next(); });
  }
  ~Haptics() override { stop(); if (m_fd >= 0) close(m_fd); }
  // notify: two short pulses; ring: repeats until stop(); the fingerprint as Android's SystemUI
  // (LOCK-AUTH-spec §9.3): fp-ok one 30 ms pulse, fp-fail 40 ms, 60 ms pause, 40 ms
  void buzz(const QString &kind) {
    const auto cfg = tomlfile::read(tomlfile::titanConfig("haptics"));
    const QString category = kind == "ring" ? "calls" : kind.startsWith("fp-") ? "fingerprint" : "notifications";
    if (cfg.value("enabled", "true") == "false" || cfg.value(category, "true") == "false" || !open()) return;
    const auto strength = tomlfile::unquote(cfg.value("strength", "\"medium\""));
    m_magnitude = quint16(0xffff * (strength == "low" ? .45 : strength == "high" ? 1. : .75));
    m_pattern = kind == "ring" ? QList<QPair<int, int>>{{500, 700}}
              : kind == "fp-ok" ? QList<QPair<int, int>>{{30, 0}}
              : kind == "fp-fail" ? QList<QPair<int, int>>{{40, 60}, {40, 0}}
                                  : QList<QPair<int, int>>{{70, 90}, {70, 0}};
    m_repeat = kind == "ring";
    m_index = 0;
    next();
  }
  void stop() {
    m_step.stop();
    m_pattern.clear();
    play(0, false);
  }

private:
  bool open() {
    if (m_fd >= 0) return true;
    // the motor by its name first (Titan 2: "regulator-haptic", the event number is not fixed),
    // then any device that rumbles
    auto names = QDir("/dev/input").entryList({"event*"}, QDir::System);
    std::stable_sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
      auto motor = [](const QString &n) {
        QFile f("/sys/class/input/" + n + "/device/name");
        return f.open(QIODevice::ReadOnly) && f.readAll().trimmed() == "regulator-haptic";
      };
      return motor(a) && !motor(b);
    });
    for (const auto &name : names) {
      const int fd = ::open(("/dev/input/" + name).toLocal8Bit().constData(), O_RDWR | O_CLOEXEC);
      if (fd < 0) continue;
      unsigned long bits[FF_MAX / (8 * sizeof(long)) + 1] = {};
      if (ioctl(fd, EVIOCGBIT(EV_FF, sizeof bits), bits) >= 0 && (bits[FF_RUMBLE / (8 * sizeof(long))] >> (FF_RUMBLE % (8 * sizeof(long))) & 1)) {
        m_fd = fd;
        return true;
      }
      ::close(fd);
    }
    return false;
  }
  void play(int ms, bool on) {
    if (m_fd < 0) return;
    if (on) {
      ff_effect effect{};
      effect.type = FF_RUMBLE;
      effect.id = m_effect;
      effect.u.rumble.strong_magnitude = m_magnitude;
      effect.u.rumble.weak_magnitude = m_magnitude;
      effect.replay.length = quint16(ms);
      if (ioctl(m_fd, EVIOCSFF, &effect) < 0) return;
      m_effect = effect.id;
    }
    if (m_effect < 0) return;
    input_event ev{};
    ev.type = EV_FF; ev.code = quint16(m_effect); ev.value = on ? 1 : 0;
    (void)!write(m_fd, &ev, sizeof ev);
  }
  void next() {
    if (m_index >= m_pattern.size()) {
      if (!m_repeat || m_pattern.isEmpty()) return;
      m_index = 0;
    }
    const auto [on, off] = m_pattern[m_index++];
    play(on, true);
    m_step.start(on + off);
  }
  int m_fd = -1, m_index = 0;
  short m_effect = -1;
  quint16 m_magnitude = 0xc000;
  bool m_repeat = false;
  QList<QPair<int, int>> m_pattern;
  QTimer m_step;
};
