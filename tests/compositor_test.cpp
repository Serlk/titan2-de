#include "control.h"
#include "shell.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalServer>
#include <QLocalSocket>
#include <QPointer>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

class FakeNiri : public QObject {
public:
  QLocalServer server;
  QPointer<QLocalSocket> stream;
  QList<QJsonObject> actions;
  int streams = 0;
  bool reject = false;
  explicit FakeNiri(const QString &path) {
    if (!server.listen(path))
      qFatal("Fake IPC socket failed");
    connect(&server, &QLocalServer::newConnection, this, [this] {
      while (auto *socket = server.nextPendingConnection()) {
        connect(socket, &QLocalSocket::disconnected, socket,
                &QObject::deleteLater);
        connect(socket, &QLocalSocket::readyRead, this, [this, socket] {
          while (socket->canReadLine()) {
            const auto line = socket->readLine().trimmed();
            if (line == "\"EventStream\"") {
              stream = socket;
              ++streams;
              socket->write("{\"Ok\":\"Handled\"}\n");
            } else {
              actions.append(QJsonDocument::fromJson(line).object());
              socket->write(reject ? "{\"Err\":\"Test rejection\"}\n"
                                   : "{\"Ok\":\"Handled\"}\n");
            }
          }
        });
      }
    });
  }
  void send(const QJsonObject &event) {
    const auto data =
        QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n';
    // Real sockets can split JSON anywhere, including in UTF-8 strings.
    stream->write(data.left(5));
    const auto target = stream;
    QTimer::singleShot(5, this, [target, data] {
      if (target)
        target->write(data.mid(5));
    });
  }
  static QJsonObject window(int id, const QString &title, bool self = false,
                            bool focused = false) {
    return {{"id", id},
            {"title", title},
            {"app_id", self ? "org.fieldsignal.Shell" : "test.app"},
            {"pid", self ? QCoreApplication::applicationPid() : 42},
            {"is_focused", focused}};
  }
};
class CompositorTest : public QObject {
  Q_OBJECT
private Q_SLOTS:
  void lifecycleAndExactActions() {
    QTemporaryDir directory;
    FakeNiri fake(directory.filePath("niri.sock"));
    Shell shell;
    QVERIFY(!shell.sessionMode());
    shell.connectCompositor(fake.server.fullServerName());
    QTRY_COMPARE(fake.streams, 1);
    fake.send({{"WindowsChanged",
                QJsonObject{{"windows",
                             QJsonArray{FakeNiri::window(9, "Our shell", true),
                                        FakeNiri::window(0, "Zero ID"),
                                        FakeNiri::window(2, "Редактор", false,
                                                         true)}}}}});
    QTRY_COMPARE(shell.compositorState(), "connected");
    QCOMPARE(shell.windowTasks().size(), 2);
    QCOMPARE(shell.tasks().size(), 2);      // the recents: windows only until a section is opened
    const auto zero = shell.windowTasks()[0].toMap()["id"].toString();
    const auto editor = shell.windowTasks()[1].toMap()["id"].toString();
    QCOMPARE(shell.taskName(editor), QString("Редактор"));
    QSignalSpy tasks(&shell, &Shell::tasksChanged);
    fake.send(QJsonObject{
        {"WindowOpenedOrChanged",
         QJsonObject{
             {"window", FakeNiri::window(2, "Renamed", false, true)}}}});
    QTRY_COMPARE(shell.taskName(editor), "Renamed");
    QCOMPARE(tasks.size(),
             0); // Metadata changes do not reset the carousel model.
    shell.presentPage("tasks");
    QTRY_COMPARE(fake.actions.size(), 1);
    QCOMPARE(fake.actions.last()["Action"]
                 .toObject()["FocusWindow"]
                 .toObject()["id"]
                 .toInt(),
             9);
    fake.send({{"WindowFocusChanged", QJsonObject{{"id", 9}}}});
    QTRY_VERIFY(shell.sessionStatus()["focusedTask"].toString().isEmpty());
    shell.leaveOverview();
    QTRY_COMPARE(fake.actions.size(), 2);
    QCOMPARE(fake.actions.last()["Action"]
                 .toObject()["FocusWindow"]
                 .toObject()["id"]
                 .toInt(),
             2);
    fake.reject = true;
    shell.closeTask(zero);
    QTRY_COMPARE(fake.actions.size(), 3);
    QCOMPARE(fake.actions.last()["Action"]
                 .toObject()["CloseWindow"]
                 .toObject()["id"]
                 .toInt(),
             0);
    QTRY_VERIFY(shell.message().contains("Test rejection"));
    QVERIFY(shell.tasks().contains(zero));
    fake.send({{"WindowClosed", QJsonObject{{"id", 0}}}});
    QTRY_VERIFY(!shell.tasks().contains(zero));
    shell.closeTask(zero);
    QCOMPARE(fake.actions.size(), 3);
    fake.reject = false;
    fake.stream->disconnectFromServer();
    QTRY_COMPARE(shell.compositorState(), "disconnected");
    QCOMPARE(shell.windowTasks().size(), 0);
    QCOMPARE(shell.tasks().size(), 0);
    QTRY_COMPARE(fake.streams, 2);
    fake.send({{"WindowsChanged",
                QJsonObject{{"windows",
                             QJsonArray{FakeNiri::window(9, "Shell", true),
                                        FakeNiri::window(2, "Reused ID")}}}}});
    QTRY_COMPARE(shell.windowTasks().size(), 1);
    const auto replacement = shell.windowTasks()[0].toMap()["id"].toString();
    QVERIFY(replacement !=
            editor); // Old UI references cannot act on reused compositor IDs.
    shell.closeTask(editor);
    shell.openTask(editor);
    QCOMPARE(fake.actions.size(), 3);
    shell.openTask(replacement);
    QTRY_COMPARE(fake.actions.size(), 4);
    QCOMPARE(fake.actions.last()["Action"]
                 .toObject()["FocusWindow"]
                 .toObject()["id"]
                 .toInt(),
             2);
    fake.send(
        {{"WindowUrgencyChanged", QJsonObject{{"id", 2}, {"urgent", true}}}});
    QTRY_VERIFY(shell.windowInfo(replacement)["urgent"].toBool());
    fake.stream->write("broken-json\n");
    QTRY_COMPARE(shell.compositorState(), "disconnected");
    QVERIFY(shell.windowTasks().isEmpty());
  }
  void panelSubscription() {
    QTemporaryDir directory;
    Shell shell;
    Control server(&shell);
    QVERIFY(server.listen(directory.filePath("control.sock")));
    QLocalSocket panel;
    panel.connectToServer(directory.filePath("control.sock"));
    QVERIFY(panel.waitForConnected(500));
    panel.write("{\"command\":\"watch-panel\"}\n");
    QTRY_VERIFY(panel.canReadLine());
    auto state = QJsonDocument::fromJson(panel.readLine()).object();
    QVERIFY(shell.panelActive()); QVERIFY(state["theme"].isObject());
    shell.setLanguage("ru");
    shell.setNavigationBlocked(true);
    QTRY_VERIFY(panel.canReadLine());
    do { state = QJsonDocument::fromJson(panel.readLine()).object(); } while (panel.canReadLine());
    QTRY_VERIFY_WITH_TIMEOUT([&] {
      while (panel.canReadLine()) state = QJsonDocument::fromJson(panel.readLine()).object();
      return state["modal"].toBool() && state["language"] == "ru";
    }(), 1000);
    QCOMPARE(state["labels"].toObject()["home"].toString(), shell.trKey("home"));
    // Several internal notifications of the same state do not send duplicate snapshots.
    QTest::qWait(50);
    panel.readAll();
    shell.statusChanged();
    shell.statusChanged();
    QTest::qWait(50);
    QVERIFY(!panel.canReadLine());
    shell.setNavigationBlocked(false);
    QTRY_VERIFY(panel.canReadLine());
    state = QJsonDocument::fromJson(panel.readLine()).object();
    QCOMPARE(state["modal"].toBool(), false);
    panel.disconnectFromServer();
    QTRY_VERIFY(!shell.panelActive());
  }

  void appearanceSubscriptionAndBack() {
    QTemporaryDir directory;
    const auto path = directory.filePath("control.sock");
    Shell shell;
    Control server(&shell);
    QVERIFY(server.listen(path));
    QLocalSocket keyboard;
    keyboard.connectToServer(path);
    QVERIFY(keyboard.waitForConnected(500));
    keyboard.write("{\"command\":\"watch-appearance\"}\n");
    QTRY_VERIFY(keyboard.canReadLine());
    auto state = QJsonDocument::fromJson(keyboard.readLine()).object();
    QVERIFY(state["theme"].toObject().contains("accent"));
    QVERIFY(!shell.panelActive());                 // not a panel: the shell keeps its header
    shell.setStyle("raster");
    QTRY_VERIFY_WITH_TIMEOUT([&] {
      while (keyboard.canReadLine()) state = QJsonDocument::fromJson(keyboard.readLine()).object();
      return state["style"] == "raster";
    }(), 1000);
    QTest::qWait(2700);                             // outlives the request deadline
    QCOMPARE(keyboard.state(), QLocalSocket::ConnectedState);
    // ◁ without a compositor connection, even behind a modal dialog: Escape in the shell
    QSignalSpy back(&shell, &Shell::backRequested);
    shell.setNavigationBlocked(true);
    QLocalSocket key;
    key.connectToServer(path);
    QVERIFY(key.waitForConnected(500));
    key.write("{\"command\":\"back\"}\n");
    QTRY_COMPARE(back.count(), 1);
    QTRY_VERIFY(key.canReadLine());
    QVERIFY(QJsonDocument::fromJson(key.readLine()).object()["ok"].toBool());
    // the lock screen's call channel: no modem here, so no call and nothing to answer
    QLocalSocket lock;
    lock.connectToServer(path);
    QVERIFY(lock.waitForConnected(500));
    lock.write("{\"command\":\"watch-call\"}\n");
    QTRY_VERIFY(lock.canReadLine());
    QVERIFY(QJsonDocument::fromJson(lock.readLine()).object()["call"].toObject().isEmpty());
    QLocalSocket answer;
    answer.connectToServer(path);
    QVERIFY(answer.waitForConnected(500));
    answer.write("{\"command\":\"call\",\"argument\":\"answer\"}\n");
    QTRY_VERIFY(answer.canReadLine());
    QVERIFY(!QJsonDocument::fromJson(answer.readLine()).object()["ok"].toBool());
  }

  void staleControlSocket() {
    QTemporaryDir directory;
    const auto path = directory.filePath("control.sock");
    Shell shell;
    {
      Control previous(&shell);
      QVERIFY(previous.listen(path));
      Control another(&shell);
      QVERIFY(!another.listen(path));             // a live shell keeps its socket
    }
    // the previous shell is gone: a socket file without a listener is left behind
    QVERIFY(!QFileInfo::exists(path));
    QCOMPARE(QProcess::execute("python3", {"-c", "import socket, sys; socket.socket(socket.AF_UNIX).bind(sys.argv[1])", path}), 0);
    QVERIFY(QFileInfo::exists(path));
    Control restarted(&shell);
    QVERIFY(restarted.listen(path));
  }

  void privateControlProtocol() {
    QTemporaryDir directory;
    Shell shell;
    Control server(&shell);
    QVERIFY(server.listen(directory.filePath("control.sock")));
    auto request = [&](const QByteArray &data) {
      QLocalSocket socket;
      socket.connectToServer(directory.filePath("control.sock"));
      if (!socket.waitForConnected(500))
        return QJsonObject();
      socket.write(data);
      QElapsedTimer elapsed;
      elapsed.start();
      QByteArray reply;
      while (!reply.contains('\n') && elapsed.elapsed() < 1000) {
        QCoreApplication::processEvents();
        reply += socket.readAll();
      }
      return QJsonDocument::fromJson(reply).object();
    };
    auto reply = request("{\"command\":\"tasks\"}\n");
    QVERIFY(reply["ok"].toBool());
    QCOMPARE(shell.page(), "tasks");
    QVERIFY(!request("{\"command\":\"favorite\",\"argument\":\"99\"}\n")["ok"]
                 .toBool());
    QVERIFY(
        !request(
             "{\"command\":\"close\",\"argument\":\"window:old:42\"}\n")["ok"]
             .toBool());
    QVERIFY(request("{\"command\":\"focus\",\"argument\":\"notes\"}\n")["ok"]
                .toBool());
    QCOMPARE(shell.page(), "notes");
    QVERIFY(request("{\"command\":\"favorites\"}\n")["ok"].toBool());
    QVERIFY(request("{\"command\":\"favorite\",\"argument\":\"6\"}\n")["ok"]
                .toBool());
    QCOMPARE(shell.favoriteSlot(), 5);
    QCOMPARE(shell.page(), "favorites");
    shell.setNavigationBlocked(true);
    QVERIFY(!request("{\"command\":\"home\"}\n")["ok"].toBool());
    QCOMPARE(shell.page(), "favorites");
    QSignalSpy raised(&shell, &Shell::raiseRequested);
    QVERIFY(request("{\"command\":\"panel\",\"argument\":\"home\"}\n")["ok"].toBool());
    QCOMPARE(shell.page(), "favorites");
    QCOMPARE(raised.size(), 1);
    QVERIFY(!request("{\"command\":\"panel\",\"argument\":\"PowerOff\"}\n")["ok"].toBool());
    QVERIFY(!request("garbage\n")["ok"].toBool());
  }
};
int main(int argc, char **argv) {
  QTemporaryDir isolated;
  qputenv("XDG_CONFIG_HOME", isolated.filePath("config").toUtf8());
  qputenv("XDG_DATA_HOME", isolated.filePath("data").toUtf8());
  QCoreApplication app(argc, argv);
  app.setOrganizationName("FieldSignalTests");
  app.setApplicationName("Compositor");
  Q_INIT_RESOURCE(assets);
  CompositorTest test;
  return QTest::qExec(&test, argc, argv);
}
#include "compositor_test.moc"
