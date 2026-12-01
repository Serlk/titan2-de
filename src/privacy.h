#pragma once
#include <QHash>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <memory>

// What the panel's privacy marks show: a camera in use, and the satellite receiver on.
//
// Camera — two signs, either is enough:
//  - PipeWire: a camera's node (media.class Video/Source, of a device: libcamera, v4l2) in state
//    "running"; the programs are the nodes linked to it (their application.name, or their
//    client's). Events only, no polling. A node merely open is not a camera in use: WirePlumber
//    keeps every /dev/video* open for the whole session to list the cameras.
//  - The kernel: a sensor's runtime PM status "active" (programs going to libcamera directly,
//    past PipeWire, are caught too — without a name). sysfs has no events: read every 1.5 s, and
//    only while the screen is on. The sensors are the device profile's (camera.sensors: i2c
//    device names); without them, every i2c device with a v4l-subdev.
//
// GNSS: the device's GNSS service when there is one (Titan 2: org.titan2.Gnss1, by its signals —
// see Gnss — fed in with setReceiver). Else the device profile's NMEA socket of the receiver
// daemon: its connected clients in /proc/net/unix. Else GeoClue's Manager.InUse (some program
// asks for the location).
class Privacy : public QObject {
  Q_OBJECT
public:
  // Paths are injectable for tests; live false: no PipeWire or GeoClue (tests)
  explicit Privacy(QObject *parent = nullptr, const QString &sys = "/sys", const QString &proc = "/proc", bool live = true);
  ~Privacy() override;
  bool camera() const { return m_camera; }
  QStringList cameraApps() const { return m_cameraApps; }
  bool gnss() const { return m_gnss; }
  QStringList gnssApps() const { return m_gnssApps; }
  void setGnssSocket(const QString &path);
  // the GNSS service answers: its state decides (no polling, no GeoClue); false: back to those
  void setGnssService(bool present);
  void setReceiver(bool on, const QStringList &apps);
  // the i2c device names of the camera sensors (Titan 2: imx766, s5kgd1sp, hi847)
  void setCameraSensors(const QStringList &names);
  // the screen is off: no polling (PipeWire's events still count)
  void setActive(bool active);
  // the shell's own GeoClue client (the weather) is not "a program using the location"
  void setOwnLocation(bool on) { m_ownLocation = on; }
  // connected sockets bound to path in a /proc/net/unix text (a server's accepted connections)
  static int unixClients(const QByteArray &procNetUnix, const QString &path);
  // The PipeWire graph's answer. nodes: id → {mediaClass, device (bool), state, app, client};
  // links: (output node, input node); clients: id → application name. Returns whether a camera
  // node runs, and the names of the programs taking its picture.
  struct Graph {
    struct Node { QString mediaClass; bool device = false; QString state; QString app; uint client = 0; };
    QHash<uint, Node> nodes;
    QList<QPair<uint, uint>> links;
    QHash<uint, QString> clients;
  };
  static QPair<bool, QStringList> cameraInUse(const Graph &graph);
  // the runtime_status files of the sensors under sys (names given, or every i2c v4l-subdev's)
  static QStringList sensorFiles(const QString &sys, const QStringList &names);
Q_SIGNALS:
  void changed();
private Q_SLOTS:
  void geoclueChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);
private:
  friend struct PipeWireWatch;
  void pollGnss();
  void pollSensors();
  void graphChanged(const Graph &graph);
  void update();
  void set(bool camera, const QStringList &apps, bool gnss);
  QString m_sys, m_proc, m_gnssSocket;
  QStringList m_sensorFiles;
  QTimer m_poll, m_sensorPoll;
  bool m_camera = false, m_gnss = false, m_geoclueInUse = false, m_ownLocation = false, m_active = true;
  bool m_pwRunning = false, m_sensorActive = false, m_gnssService = false, m_receiverOn = false;
  QStringList m_cameraApps, m_pwApps, m_gnssApps;
  std::unique_ptr<struct PipeWireWatch> m_pipewire;
};
