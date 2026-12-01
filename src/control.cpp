#include <QJsonArray>
#include "control.h"
#include "shell.h"
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTimer>
#include <unistd.h>

Control::Control(Shell *shell, QObject *parent)
    : QObject(parent), m_shell(shell) {
  m_server.setSocketOptions(QLocalServer::UserAccessOption);
  m_server.setMaxPendingConnections(16);
  connect(&m_server, &QLocalServer::newConnection, this, [this] {
    while (auto *socket = m_server.nextPendingConnection()) {
      auto *deadline = new QTimer(socket);
      deadline->setSingleShot(true);
      connect(deadline, &QTimer::timeout, socket, [socket] {
        socket->abort();
        socket->deleteLater();
      });
      deadline->start(2500);
      connect(socket, &QLocalSocket::disconnected, socket,
              &QObject::deleteLater);
      auto buffer = std::make_shared<QByteArray>();
      auto handled = std::make_shared<bool>(false);
      connect(socket, &QLocalSocket::readyRead, this,
              [this, socket, deadline, buffer, handled] {
                if (*handled) {
                  if (socket->bytesAvailable()) socket->abort();
                  return;
                }
                *buffer += socket->readAll();
                if (buffer->size() > 16384) {
                  socket->abort();
                  return;
                }
                if (!buffer->contains('\n'))
                  return;
                *handled = true;
                const auto request =
                    QJsonDocument::fromJson(buffer->left(buffer->indexOf('\n')))
                        .object();
                const auto command = request["command"].toString();
                const auto argument = request["argument"].toString();
                if (command == "watch-appearance") {
                  // Session services that draw their own surfaces (the keyboard's
                  // bars) follow the shell's theme; unlike watch-panel this does
                  // not stand in for the panel.
                  deadline->stop();
                  auto send = [this, socket] {
                    if (socket->state() != QLocalSocket::ConnectedState) return;
                    if (socket->bytesToWrite() > 128 * 1024) { socket->abort(); return; }
                    // the look's treated photo for the lock screen (when it asks for it there)
                    const auto wp = m_shell->wallpaper();
                    const QVariantMap appearance{{"theme", m_shell->theme()}, {"style", m_shell->style()},
                                                 {"language", m_shell->language()},
                                                 {"wallpaper", wp.value("lock", true).toBool() ? wp.value("file").toString() : QString()},
                                                 // the lock screen's charge line
                                                 {"battery", QVariantMap{{"level", m_shell->batteryLevel()}, {"charging", m_shell->charging()}}},
                                                 // the unlock swipe's glitch follows the shell's motion and intensity
                                                 {"motion", m_shell->motion()}, {"intensity", m_shell->intensity()}};
                    socket->write(QJsonDocument(QJsonObject::fromVariantMap(appearance)).toJson(QJsonDocument::Compact) + '\n');
                  };
                  connect(m_shell, &Shell::appearanceChanged, socket, send);
                  connect(m_shell, &Shell::languageChanged, socket, send);
                  connect(m_shell, &Shell::wallpaperChanged, socket, send);
                  connect(m_shell, &Shell::batteryChanged, socket, send);
                  send();
                  return;
                }
                if (command == "watch-call") {
                  // The lock screen shows the call over the locked session (ext-session-lock
                  // hides everything else); {} while there is none.
                  deadline->stop();
                  auto send = [this, socket] {
                    if (socket->state() != QLocalSocket::ConnectedState) return;
                    if (socket->bytesToWrite() > 128 * 1024) { socket->abort(); return; }
                    // and a ringing alarm (the clock): {} while none; the latest notifications and
                    // what plays — the lock screen shows them as its settings allow (lock.toml)
                    socket->write(QJsonDocument(QJsonObject{{"call", QJsonObject::fromVariantMap(m_shell->callStatus())},
                                                            {"alarm", QJsonObject::fromVariantMap(m_shell->alarmClock()->ringing())},
                                                            {"notifications", QJsonArray::fromVariantList(m_shell->lockNotifications())},
                                                            {"media", QJsonObject::fromVariantMap(m_shell->media())},
                                                            // the panel on or off: the lock's fingerprint scans only while on
                                                            {"screen", m_shell->powerControl()->screenOn() ? "on" : "off"}})
                                      .toJson(QJsonDocument::Compact) + '\n');
                  };
                  connect(m_shell->alarmClock(), &Clock::changed, socket, send);
                  connect(m_shell->powerControl(), &Power::screenChanged, socket, send);
                  connect(qobject_cast<Notifications *>(m_shell->notifications()), &Notifications::changed, socket, send);
                  connect(m_shell, &Shell::statusChanged, socket, send);
                  connect(qobject_cast<phone::Modems *>(m_shell->modem()), &phone::Modems::changed, socket, send);
                  connect(m_shell->telephonyControl(), &phone::Telephony::changed, socket, send);
                  send();
                  return;
                }
                if (command == "watch-panel") {
                  deadline->stop();
                  m_shell->attachPanel();
                  auto previous = std::make_shared<QByteArray>();
                  auto send = [this, socket, previous] {
                    if (socket->state() != QLocalSocket::ConnectedState) return;
                    const auto state = QJsonDocument(QJsonObject::fromVariantMap(m_shell->panelStatus())).toJson(QJsonDocument::Compact) + '\n';
                    if (state == *previous) return;
                    if (socket->bytesToWrite() > 128 * 1024) { socket->abort(); return; }
                    *previous = state;
                    socket->write(state);
                  };
                  connect(m_shell, &Shell::statusChanged, socket, send);
                  connect(m_shell, &Shell::appearanceChanged, socket, send);
                  connect(m_shell, &Shell::languageChanged, socket, send);
                  connect(m_shell, &Shell::pageChanged, socket, send);
                  connect(m_shell, &Shell::windowTasksChanged, socket, send);
                  connect(m_shell, &Shell::panelLayoutChanged, socket, send);
                  connect(m_shell->titan(), &TitanLink::stateChanged, socket, send);   // the keyboard's strip
                  connect(socket, &QLocalSocket::disconnected, m_shell, &Shell::detachPanel);
                  send();
                  return;
                }
                bool ok = true;
                if (command == "panel")
                  ok = m_shell->activatePanel(argument);
                else if (command == "volume" && (argument == "up" || argument == "down")) {
                  if (!m_shell->callAction("silence"))   // a ringing call: the key silences it
                    m_shell->stepVolume(argument == "up" ? 1 : -1);
                }
                else if (command == "alarm" && (argument == "snooze" || argument == "dismiss" || argument == "test")) {
                  if (argument == "test") m_shell->alarmClock()->test();
                  else ok = argument == "snooze" ? m_shell->alarmClock()->snooze() : m_shell->alarmClock()->dismiss();
                } else if (command == "intensity" && Shell::intensities.contains(argument))
                  m_shell->setIntensity(argument);      // calm | standard | overdrive | nightops (profiles, the side keys)
                else if (command == "media" && (argument == "playpause" || argument == "next" || argument == "previous"))
                  ok = m_shell->mediaAction(argument);   // the lock screen's media card
                else if (command == "call" && argument == "emergency")
                  ok = m_shell->emergencyCall();         // from the lock screen: 112, nothing else
                else if (command == "search")
                  m_shell->requestSearch();
                else if (command == "back")
                  m_shell->goBack();     // also closes modal dialogs, like Escape
                else if (command == "call")
                  ok = m_shell->callAction(argument);   // from the lock screen too
                else if (command == "power" && (argument == "short" || argument == "long")) {
                  // a ringing call: the first press only silences it (Android); the screen stays
                  if (argument == "long" || !m_shell->callAction("silence"))
                    m_shell->powerControl()->key(argument == "long");
                } else if (command == "power" && argument == "wake")
                  m_shell->powerControl()->wake();    // the panel is dark (titan-gestured reads DRM)
                else if (m_shell->navigationBlocked() && command != "status")
                  ok = false;
                else if (command == "settings")
                  m_shell->openSettings();
                else if (command == "home" || command == "tasks" || command == "favorites")
                  m_shell->presentPage(command);
                else if (command == "appselect")
                  m_shell->appSelectKey();              // □: press — the recents, hold — home
                else if (command == "notifications")
                  m_shell->showNotifications();
                else if (command == "controls")
                  m_shell->showFieldControls();
                else if (command == "next" || command == "previous")
                  m_shell->cycleTask(command == "next" ? 1 : -1);
                else if (command == "favorite") {
                  bool number;
                  const int slot = argument.toInt(&number);
                  ok = number && slot >= 1 && slot <= 6;
                  if (ok)
                    m_shell->triggerFavorite(slot - 1);
                } else if (command == "launch") {
                  ok = m_shell->canLaunch(argument);
                  if (ok)
                    m_shell->launchApp(argument);
                } else if (command == "focus" || command == "close") {
                  // focus also opens a section of the shell that is not among the recents yet
                  ok = m_shell->tasks().contains(argument) ||
                       (command == "focus" && QStringList{"notes", "files", "system", "clock"}.contains(argument));
                  if (ok) {
                    if (command == "focus")
                      m_shell->openTask(argument);
                    else
                      m_shell->closeTask(argument);
                  }
                } else if (command != "status")
                  ok = false;
                const QJsonObject reply =
                    ok ? QJsonObject{{"ok", true},
                                     {"state", QJsonObject::fromVariantMap(
                                                   m_shell->sessionStatus())}}
                       : QJsonObject{{"ok", false},
                                     {"error", "Unknown command or target"}};
                socket->write(
                    QJsonDocument(reply).toJson(QJsonDocument::Compact) + '\n');
                socket->disconnectFromServer();
              });
    }
  });
}
bool Control::listen(const QString &path) {
  const QFileInfo parent(QFileInfo(path).absolutePath());
  const auto shared = QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup |
                      QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
  if (!QFileInfo(path).isAbsolute() || parent.ownerId() != uint(getuid()) ||
      (parent.permissions() & shared))
    return false;
  // A socket left by a shell that exited (the phone session restarts it in the same
  // runtime directory) is removed; a live one belongs to another shell and is kept.
  if (QFileInfo::exists(path)) {
    QLocalSocket probe;
    probe.connectToServer(path);
    if (probe.waitForConnected(300))
      return false;
    QLocalServer::removeServer(path);
  }
  return m_server.listen(path);
}
