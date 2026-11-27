#include "deviceprofile.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QDir>
#include <QThread>
#include <cstdio>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>

// `power` from the compositor's key binding: was the power key held? niri binds see
// only the press, so look at the key state (EVIOCGKEY, read-only, no grab) for 0.5 s.
static bool powerHeld() {
  QList<int> devices;
  for (const auto &name : QDir("/dev/input").entryList({"event*"}, QDir::System)) {
    const int fd = open(("/dev/input/" + name).toLocal8Bit().constData(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) continue;
    unsigned long bits[KEY_MAX / (8 * sizeof(long)) + 1] = {};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits) >= 0 && (bits[KEY_POWER / (8 * sizeof(long))] >> (KEY_POWER % (8 * sizeof(long))) & 1))
      devices << fd;
    else
      close(fd);
  }
  bool held = !devices.isEmpty();
  for (int step = 0; held && step < 10; ++step) {
    QThread::msleep(50);
    held = false;
    for (const int fd : devices) {
      unsigned long state[KEY_MAX / (8 * sizeof(long)) + 1] = {};
      if (ioctl(fd, EVIOCGKEY(sizeof state), state) >= 0 && (state[KEY_POWER / (8 * sizeof(long))] >> (KEY_POWER % (8 * sizeof(long))) & 1))
        held = true;
    }
  }
  for (const int fd : devices) close(fd);
  return held;
}

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  const auto args = app.arguments();
  // the session asks before it starts anything: no shell needed for these
  if (args.value(1) == "has-keyboard") return deviceprofile::physicalKeyboard() || deviceprofile::detect().value("keyboard").toMap().value("physical").toBool() ? 0 : 1;
  if (args.value(1) == "device") {
    std::printf("%s\n", QJsonDocument(QJsonObject::fromVariantMap(deviceprofile::detect())).toJson(QJsonDocument::Compact).constData());
    return 0;
  }
  if (args.size() < 2 || args.size() > 3 || args.contains("--help")) {
    std::fprintf(stderr,
                 "Usage: field-signal-ctl "
                 "home|back|appselect|search|intensity calm|standard|overdrive|nightops|alarm snooze|dismiss|test|media playpause|next|previous|call answer|hangup|speaker|silence|emergency|power [short|long|wake]|volume up|down|tasks|settings|favorites|next|previous|status|controls|notifications|panel ACTION|launch "
                 "APP_ID|favorite 1..6|focus "
                 "ID|close ID\nRequires FIELD_SIGNAL_CONTROL socket path.\n");
    return args.contains("--help") ? 0 : 2;
  }
  const auto path = qEnvironmentVariable("FIELD_SIGNAL_CONTROL");
  if (path.isEmpty()) {
    std::fprintf(stderr, "FIELD_SIGNAL_CONTROL is not set\n");
    return 2;
  }
  QLocalSocket socket;
  socket.connectToServer(path);
  if (!socket.waitForConnected(1500)) {
    std::fprintf(stderr, "Shell unavailable: %s\n",
                 qPrintable(socket.errorString()));
    return 1;
  }
  auto argument = args.value(2);
  if (args[1] == "power" && argument.isEmpty())
    argument = powerHeld() ? "long" : "short";
  const QJsonObject request{{"command", args[1]}, {"argument", argument}};
  socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
  if (!socket.waitForBytesWritten(1500))
    return 1;
  QByteArray bytes;
  QElapsedTimer elapsed;
  elapsed.start();
  while (!bytes.contains('\n') && elapsed.elapsed() < 2500 &&
         bytes.size() < 1024 * 1024) {
    bytes += socket.readAll();
    if (bytes.contains('\n'))
      break;
    if (!socket.waitForReadyRead(qMax(1, 2500 - int(elapsed.elapsed()))))
      break;
  }
  bytes += socket.readAll();
  if (!bytes.contains('\n')) {
    std::fprintf(stderr, "Shell did not reply\n");
    return 1;
  }
  bytes = bytes.left(bytes.indexOf('\n'));
  std::printf("%s\n", bytes.constData());
  return QJsonDocument::fromJson(bytes).object()["ok"].toBool() ? 0 : 1;
}
