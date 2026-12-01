#pragma once
#include <QDBusServiceWatcher>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantList>
#include <functional>

// The small hardware a phone's quick settings reach, each through its standard interface:
//   torch          — the LED class (/sys/class/leds/*flash*|*torch*), written through logind's
//                    Session.SetBrightness (elogind too), else directly when writable;
//   auto-rotation  — iio-sensor-proxy's accelerometer (AccelerometerOrientation) turned into
//                    the compositor's output transform (niri msg output … transform);
//   charge limit   — power_supply's charge_control_end_threshold (a udev rule may grant it);
//   battery log    — the level every ten minutes, three days back, for the settings chart;
//   screen record  — wf-recorder (wlr-screencopy) into the videos folder;
// Missing hardware or tools: the matching "available" is false and the UI says so.
class Hardware : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Hardware")
  Q_PROPERTY(bool torchAvailable READ torchAvailable CONSTANT)
  Q_PROPERTY(bool torch READ torch NOTIFY changed)
  Q_PROPERTY(bool rotationAvailable READ rotationAvailable NOTIFY changed)
  Q_PROPERTY(bool autoRotate READ autoRotate NOTIFY changed)
  Q_PROPERTY(QString orientation READ orientation NOTIFY changed)
  Q_PROPERTY(int chargeLimit READ chargeLimit NOTIFY changed)              // %, 0 unknown
  Q_PROPERTY(bool chargeLimitAvailable READ chargeLimitAvailable CONSTANT)
  Q_PROPERTY(bool chargeLimitWritable READ chargeLimitWritable NOTIFY changed)
  Q_PROPERTY(QVariantList batteryHistory READ batteryHistory NOTIFY historyChanged)
  Q_PROPERTY(bool recorderAvailable READ recorderAvailable CONSTANT)
  Q_PROPERTY(bool recording READ recording NOTIFY changed)
  Q_PROPERTY(QString lastRecording READ lastRecording NOTIFY changed)
public:
  explicit Hardware(QObject *parent = nullptr, const QString &sysfs = "/sys/class");
  ~Hardware() override;
  void start(bool device);   // the phone session: sensors, history sampling
  bool torchAvailable() const { return !m_torch.isEmpty(); }
  bool torch() const { return m_torchOn; }
  Q_INVOKABLE void setTorch(bool on);
  bool rotationAvailable() const { return m_accelerometer; }
  bool autoRotate() const { return m_autoRotate; }
  QString orientation() const { return m_orientation; }
  Q_INVOKABLE void setAutoRotate(bool on);
  int chargeLimit() const;
  bool chargeLimitAvailable() const { return !m_threshold.isEmpty(); }
  bool chargeLimitWritable() const;
  Q_INVOKABLE bool setChargeLimit(int percent);
  QVariantList batteryHistory() const { return m_history; }
  void sampleBattery(int level, bool charging, qint64 when = 0);   // tests feed it directly
  bool recorderAvailable() const;
  bool recording() const { return m_recorder.state() != QProcess::NotRunning; }
  QString lastRecording() const { return m_lastRecording; }
  Q_INVOKABLE bool setRecording(bool on);
  // how a sensor orientation becomes an output transform (the device profile may override)
  static QString transformFor(const QString &orientation, const QVariantMap &mapping = {});
  std::function<void(const QString &transform)> rotate;   // the shell applies it to the output
  std::function<std::pair<int, bool>()> battery;              // the level (−1 none) and charging
Q_SIGNALS:
  void changed();
  void historyChanged();
  void recordingFinished(const QString &path);
private Q_SLOTS:
  void sensorChanged();
private:
  void loadHistory();
  void saveHistory();
  QString m_sysfs, m_torch, m_threshold, m_historyFile, m_orientation, m_lastRecording;
  int m_torchMax = 1;
  bool m_torchOn = false, m_accelerometer = false, m_autoRotate = false, m_claimed = false, m_device = false;
  QVariantList m_history;
  QTimer m_sample;
  QProcess m_recorder;
  QDBusServiceWatcher m_watcher;
};
