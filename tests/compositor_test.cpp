#include "control.h"
#include "notifications.h"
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
  // An Android program (ATL): its dialog is a window of its own with the program's pid, part of
  // the program's card; ◁ in a program goes to titan-gestured, which sends the program's back key.
  void androidDialogAndBack() {
    QTemporaryDir directory;
    FakeNiri fake(directory.filePath("niri.sock"));
    Shell shell;
    QVERIFY(shell.titan()->listen(directory.filePath("titan.sock")));
    shell.connectCompositor(fake.server.fullServerName());
    QTRY_COMPARE(fake.streams, 1);
    auto app = FakeNiri::window(3, "F-Droid", false, false);
    app["app_id"] = "org.fdroid.fdroid";
    app["pid"] = 77;
    auto dialog = FakeNiri::window(4, "android-translation-layer", false, true);
    dialog["app_id"] = "android-translation-layer";
    dialog["pid"] = 77;
    auto lone = FakeNiri::window(5, "android-translation-layer");   // no window of its program
    lone["app_id"] = "android-translation-layer";
    lone["pid"] = 78;
    fake.send({{"WindowsChanged", QJsonObject{{"windows", QJsonArray{FakeNiri::window(9, "Shell", true), app, dialog, lone}}}}});
    QTRY_COMPARE(shell.compositorState(), "connected");
    QCOMPARE(shell.windowTasks().size(), 2);
    const auto program = shell.windowTasks()[0].toMap();
    QCOMPARE(program["appId"].toString(), "org.fdroid.fdroid");
    QVERIFY(program["focused"].toBool());                          // the dialog's focus is the program's
    QCOMPARE(shell.sessionStatus()["focusedTask"].toString(), program["id"].toString());
    // ◁ without titan-gestured: back to the shell
    shell.goBack();
    QTRY_VERIFY(!fake.actions.isEmpty());
    QCOMPARE(fake.actions.last()["Action"].toObject()["FocusWindow"].toObject()["id"].toInt(), 9);
    fake.actions.clear();
    // with it: the back goes to the program, through titan-gestured's keys
    QByteArray got;
    QLocalSocket gestured;
    connect(&gestured, &QLocalSocket::readyRead, &gestured, [&] { got += gestured.readAll(); });
    gestured.connectToServer(directory.filePath("titan.sock"));
    QVERIFY(gestured.waitForConnected(2000));
    gestured.write("{\"appBack\":true}\n");
    QTRY_VERIFY(shell.titan()->state().value("appBack").toBool());
    shell.goBack();
    QTRY_VERIFY(got.contains(R"({"event":"back"})"));
    QTest::qWait(50);
    QVERIFY(fake.actions.isEmpty());                               // the shell does not take the focus
    gestured.disconnect();
    gestured.abort();
  }

  // A tap on a notification raises its program's window (the shell does: the program has no
  // activation token), sends the default action and nothing else.
  void notificationRaisesItsWindow() {
    QTemporaryDir directory;
    FakeNiri fake(directory.filePath("niri.sock"));
    Shell shell;
    shell.connectCompositor(fake.server.fullServerName());
    QTRY_COMPARE(fake.streams, 1);
    auto chat = FakeNiri::window(6, "Telegram");
    chat["app_id"] = "org.telegram.desktop";
    fake.send({{"WindowsChanged", QJsonObject{{"windows", QJsonArray{FakeNiri::window(9, "Shell", true, true), chat}}}}});
    QTRY_COMPARE(shell.windowTasks().size(), 1);
    auto *n = qobject_cast<Notifications *>(shell.notifications());
    QSignalSpy invoked(n, &Notifications::ActionInvoked);
    const uint id = n->Notify("Telegram", 0, {}, "Ann", "hi", {"default", "Open", "read", "Mark read"},
                              {{"desktop-entry", "org.telegram.desktop"}}, 0);
    QVERIFY(shell.activateNotification(id));
    QCOMPARE(invoked.count(), 1);
    QCOMPARE(invoked[0][1].toString(), "default");
    QTRY_VERIFY(!fake.actions.isEmpty());
    QCOMPARE(fake.actions.last()["Action"].toObject()["FocusWindow"].toObject()["id"].toInt(), 6);
    // no action, no window, no desktop file: nothing to open (the banner shows the shade)
    const uint other = n->Notify("Nobody", 0, {}, "x", "y", {"read", "Mark read"}, {}, 0);
    QVERIFY(!shell.activateNotification(other));
    QCOMPARE(invoked.count(), 1);
  }

  // Programs as on Android: a tap on an open program brings its window back (a single-instance
  // program asked again over D-Bus could not raise itself); terminals open a new window each time.
  void programsAsOnAndroid() {
    QTemporaryDir directory;
    FakeNiri fake(directory.filePath("niri.sock"));
    Shell shell;
    shell.connectCompositor(fake.server.fullServerName());
    QTRY_COMPARE(fake.streams, 1);
    const QString editor = "desktop:fs-editor.desktop", terminal = "desktop:fs-term.desktop";
    QTRY_VERIFY(shell.appWindows(editor)["external"].toBool());
    QVERIFY(shell.appWindows(terminal)["external"].toBool());
    auto edit = FakeNiri::window(6, "notes.txt"), term = FakeNiri::window(7, "~");
    edit["app_id"] = "fs-editor";
    term["app_id"] = "fs-term";
    fake.send({{"WindowsChanged", QJsonObject{{"windows", QJsonArray{FakeNiri::window(9, "Shell", true, true), edit, term}}}}});
    QTRY_COMPARE(shell.windowTasks().size(), 2);
    QVERIFY(!shell.appManyWindows(editor));
    QVERIFY(shell.appManyWindows(terminal));                     // Categories=TerminalEmulator
    QCOMPARE(shell.appWindows(editor)["count"].toInt(), 1);
    const auto focused = [&fake] {
      QList<int> ids;
      for (const auto &a : fake.actions)
        if (a["Action"].toObject().contains("FocusWindow")) ids << a["Action"].toObject()["FocusWindow"].toObject()["id"].toInt();
      return ids;
    };
    fake.actions.clear();
    shell.launchApp(editor);
    QTRY_COMPARE(focused(), QList<int>{6});
    fake.actions.clear();
    shell.launchApp(terminal);                                   // a new window, not the old one
    QTest::qWait(300);
    QVERIFY(focused().isEmpty());
    // the person's choice, per program; the default again is no setting at all
    shell.setAppManyWindows(terminal, false);
    QVERIFY(!shell.appManyWindows(terminal));
    shell.launchApp(terminal);
    QTRY_COMPARE(focused(), QList<int>{7});
    shell.setAppManyWindows(terminal, true);
    QVERIFY(shell.appManyWindows(terminal));
    shell.setAppManyWindows(editor, true);
    QVERIFY(shell.appManyWindows(editor) && shell.appWindows(editor)["many"].toBool());
    shell.setAppManyWindows(editor, false);
    QVERIFY(!shell.appManyWindows(editor));
  }

  // □: a press opens the recents, a second one goes back to the program; held (niri repeats the
  // bind: the press, then after 600 ms one every 40 ms) it goes home.
  void appSelectKey() {
    Shell shell;
    shell.setPage("notes");
    shell.appSelectKey();
    QCOMPARE(shell.page(), "tasks");
    QTest::qWait(200);
    shell.appSelectKey();                                          // a quick second press
    QVERIFY(shell.page() != "tasks");
    QTest::qWait(Shell::AppSelectNewPressMs + 100);
    shell.appSelectKey();
    QCOMPARE(shell.page(), "tasks");
    QTest::qWait(600);
    shell.appSelectKey();                                          // the first repeat: not yet decided
    QCOMPARE(shell.page(), "tasks");
    QTest::qWait(40);
    shell.appSelectKey();
    QCOMPARE(shell.page(), "home");
    for (int i = 0; i < 5; ++i) { QTest::qWait(40); shell.appSelectKey(); }
    QCOMPARE(shell.page(), "home");
    // a second press 600 ms after the first is a press, a moment later
    QTest::qWait(Shell::AppSelectNewPressMs + 100);
    shell.appSelectKey();
    QCOMPARE(shell.page(), "tasks");
    QTest::qWait(600);
    shell.appSelectKey();
    QCOMPARE(shell.page(), "tasks");
    QTRY_VERIFY(shell.page() != "tasks");                          // leaveOverview, not a hold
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
  // two programs of our own (Exec: true), and none of the machine's
  QDir().mkpath(isolated.filePath("data/applications"));
  QDir().mkpath(isolated.filePath("none"));
  qputenv("XDG_DATA_DIRS", isolated.filePath("none").toUtf8());
  for (const auto &[file, extra] : {std::pair{"fs-editor", ""}, {"fs-term", "Categories=System;TerminalEmulator;\n"}}) {
    QFile f(isolated.filePath(QString("data/applications/%1.desktop").arg(file)));
    if (f.open(QIODevice::WriteOnly))
      f.write(QString("[Desktop Entry]\nType=Application\nName=%1\nExec=true\n%2").arg(file, extra).toUtf8());
  }
  QCoreApplication app(argc, argv);
  app.setOrganizationName("FieldSignalTests");
  app.setApplicationName("Compositor");
  Q_INIT_RESOURCE(assets);
  CompositorTest test;
  return QTest::qExec(&test, argc, argv);
}
#include "compositor_test.moc"
