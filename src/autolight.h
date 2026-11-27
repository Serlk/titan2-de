#pragma once
#include <QDBusServiceWatcher>
#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <functional>
#include <optional>

// Automatic brightness, as Titan's autolight.py (same display.toml keys, same behaviour):
// - the light sensor (iio-sensor-proxy ClaimLight) is claimed only while the screen is on,
//   not dimmed and auto_brightness is on;
// - a curve over log(lux), plus the user's offset (auto_brightness_offset, −50…50 %): when
//   someone else moves the brightness (the settings slider), offset = chosen − curve;
// - hysteresis: brighter after +10 % held 1 s, darker after −20 % held 4 s; a smooth ramp;
// - written straight to /sys/class/backlight/*/brightness (group video), else brightnessctl.
class AutoLight : public QObject {
  Q_OBJECT
public:
  static double curve(double lux);
  static int target(double lux, int offset);
  static int clampOffset(double v);        // ±25 %
  static bool offsetStuck(int offset);     // at the limit: reset to 0 when loaded
  static double step(double current, double want, double seconds);
  struct Hysteresis {
    std::optional<double> ref;
    int pending = 0;            // +1 brighter, −1 darker, 0 none
    qint64 since = 0;
    bool feed(double lux, qint64 nowMs);   // true: lux accepted as the new reference
    void reset() { ref.reset(); pending = 0; }
  };

  explicit AutoLight(QObject *parent = nullptr, const QString &backlightRoot = "/sys/class/backlight");
  void start();                         // watch iio-sensor-proxy on the system bus
  void setEnabled(bool on);             // display.toml auto_brightness
  void setPaused(bool paused);          // the screen is off or dimmed
  void setWanted(bool on);              // someone else reads the light (the adaptive look)
  // a call held to the ear (the proximity sensor): the backlight off, the level kept to come back to
  void setDark(bool dark);
  bool dark() const { return m_dark; }
  void setOffset(int offset) { m_offset = clampOffset(offset); }
  int offset() const { return m_offset; }
  bool available() const { return m_backlightMax > 0; }
  // the regulator itself (tests drive it directly)
  void sample(double lux, qint64 nowMs);
  double brightness() const;            // %, or −1
  bool setBrightness(double percent);
  // the person moved the brightness slider to percent: the only thing that teaches the offset
  void userSet(double percent);
  std::function<void(int offset)> saveOffset;
  std::function<void(const QString &)> log = [](const QString &) {};
Q_SIGNALS:
  void rampFinished();
  void lightLevel(double lux);          // every reading while the sensor is claimed
private Q_SLOTS:
  void read();
private:
  void update();
  void claim(bool on);
  bool resync();   // the level changed under us (not a choice): take it as it is
  void ramp();
  QString m_device;
  int m_backlightMax = 0;
  bool m_direct = false;
  bool m_enabled = false, m_paused = true, m_claimed = false, m_sensor = false, m_wanted = false, m_dark = false;
  double m_beforeDark = -1;
  bool writeRaw(int raw);
  int m_offset = 0;
  Hysteresis m_hysteresis;
  std::optional<double> m_lux, m_want, m_current;
  QTimer m_ramp, m_save;
  QElapsedTimer m_clock, m_lastStep;
  QDBusServiceWatcher m_watcher;
};
