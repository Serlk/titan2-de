#include "privacy.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

// The panel's privacy marks: a camera in use (a running PipeWire camera node, a powered sensor),
// the GNSS receiver's clients.
class PrivacyTest : public QObject {
  Q_OBJECT
  static void write(const QString &path, const QByteArray &text) {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(text);
  }
private Q_SLOTS:
  void sensors() {
    // a fake /sys: a camera sensor and its lens motor (both with a v4l-subdev), and an EEPROM
    QTemporaryDir sys, proc;
    auto device = [&](const QString &id, const QByteArray &name, bool v4l) {
      const auto path = "bus/i2c/devices/" + id;
      QDir(sys.path()).mkpath(path + "/power");
      if (v4l) QDir(sys.path()).mkpath(path + "/video4linux");
      write(sys.filePath(path + "/name"), name + "\n");
      write(sys.filePath(path + "/power/runtime_status"), "suspended\n");
    };
    device("8-001a", "imx766", true);
    device("8-000c", "dw9800", true);
    device("1-0050", "eeprom", false);
    QCOMPARE(Privacy::sensorFiles(sys.path(), {}).size(), 2);
    QCOMPARE(Privacy::sensorFiles(sys.path(), {"imx766"}), QStringList{sys.filePath("bus/i2c/devices/8-001a/power/runtime_status")});
    Privacy privacy(nullptr, sys.path(), proc.path(), false);
    privacy.setCameraSensors({"imx766"});
    QVERIFY(!privacy.camera());
    // the sensor powered: a camera in use (a program going to libcamera directly), no name
    write(sys.filePath("bus/i2c/devices/8-001a/power/runtime_status"), "active\n");
    QTRY_VERIFY_WITH_TIMEOUT(privacy.camera(), 4000);
    QVERIFY(privacy.cameraApps().isEmpty());
    write(sys.filePath("bus/i2c/devices/8-001a/power/runtime_status"), "suspended\n");
    QTRY_VERIFY_WITH_TIMEOUT(!privacy.camera(), 4000);
    // the screen off: not read
    privacy.setActive(false);
    write(sys.filePath("bus/i2c/devices/8-001a/power/runtime_status"), "active\n");
    QTest::qWait(2000);
    QVERIFY(!privacy.camera());
    privacy.setActive(true);                  // on again: read at once
    QVERIFY(privacy.camera());
  }
  void pipewireGraph() {
    Privacy::Graph graph;
    graph.nodes[69] = {"Video/Source", true, "suspended", {}, 35};    // the camera (WirePlumber's)
    graph.nodes[80] = {"Stream/Input/Video", false, "running", "Snapshot", 90};
    graph.nodes[81] = {"Stream/Input/Video", false, "running", {}, 91};
    graph.nodes[82] = {"Video/Source", false, "running", "niri", 92};  // a screencast: not a camera
    graph.clients = {{90, "snapshot"}, {91, "cheese"}, {92, "niri"}};
    graph.links = {{69, 80}, {69, 81}, {82, 81}};
    // listed, open, not running: no mark (WirePlumber keeps every /dev/video* open)
    QCOMPARE(Privacy::cameraInUse(graph).first, false);
    graph.nodes[69].state = "idle";
    QCOMPARE(Privacy::cameraInUse(graph).first, false);
    graph.nodes[69].state = "running";
    const auto [running, apps] = Privacy::cameraInUse(graph);
    QVERIFY(running);
    QCOMPARE(apps, (QStringList{"Snapshot", "cheese"}));     // the node's name, else its client's
    graph.nodes[69].state = "suspended";
    QCOMPARE(Privacy::cameraInUse(graph).first, false);       // the screencast alone is not a camera
  }
  void gnssClients() {
    const QByteArray table = "Num       RefCount Protocol Flags    Type St Inode Path\n"
                            "0000000000000000: 00000002 00000000 00010000 0001 01 21714 /run/t2-gnss/nmea.sock\n"
                            "0000000000000000: 00000003 00000000 00000000 0001 03 88011 /run/t2-gnss/nmea.sock\n"
                            "0000000000000000: 00000003 00000000 00000000 0001 03 88010\n"
                            "0000000000000000: 00000003 00000000 00000000 0001 03 40001 /run/dbus/system_bus_socket\n";
    QCOMPARE(Privacy::unixClients(table, "/run/t2-gnss/nmea.sock"), 1);   // the listener (01) is not a client
    QCOMPARE(Privacy::unixClients(table, "/run/other.sock"), 0);
    // on a fake /proc and socket: the receiver mark follows the clients
    QTemporaryDir proc, run;
    QDir(proc.path()).mkpath("net");
    const auto socket = run.filePath("nmea.sock");
    QFile marker(socket);
    QVERIFY(marker.open(QIODevice::WriteOnly));
    marker.close();
    auto write = [&](const QByteArray &text) {
      QFile f(proc.filePath("net/unix"));
      QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
      f.write(text);
    };
    write("Num RefCount Protocol Flags Type St Inode Path\n0: 2 0 10000 1 01 1 " + socket.toUtf8() + "\n");
    Privacy privacy(nullptr, proc.filePath("nosys"), proc.path(), false);
    privacy.setGnssSocket(socket);
    QVERIFY(!privacy.gnss());
    write("Num RefCount Protocol Flags Type St Inode Path\n0: 2 0 10000 1 01 1 " + socket.toUtf8() + "\n0: 3 0 0 1 03 2 " + socket.toUtf8() + "\n");
    QTRY_VERIFY_WITH_TIMEOUT(privacy.gnss(), 6000);
    privacy.setActive(false);                 // the screen is off: no polling
    write("Num RefCount Protocol Flags Type St Inode Path\n");
    QTest::qWait(4500);
    QVERIFY(privacy.gnss());
    privacy.setActive(true);
    QVERIFY(!privacy.gnss());
  }
};

QTEST_GUILESS_MAIN(PrivacyTest)
#include "privacy_test.moc"
