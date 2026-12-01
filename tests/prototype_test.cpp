#include <QQmlComponent>
#include "chrome.h"
#include "keyboard.h"
#include "phone/history.h"
#include "phone/contacts.h"
#include "shell.h"
#include "tomlfile.h"
#include <QLocalSocket>
#include <QDir>
#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QPointer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QProcess>
#include <QFileInfo>
#include <QTest>

static QQuickItem *findVisual(QQuickItem *item, const QString &name) {
  if (item->objectName() == name)
    return item;
  for (auto *child : item->childItems())
    if (auto *found = findVisual(child, name))
      return found;
  return nullptr;
}
// A popup sits in the middle of the window (the overlay is scaled with the viewport: a popup
// anchored to the overlay itself ended up off to the right and below)
static bool centeredPopup(QQuickWindow *w, QObject *popup) {
  auto *item = popup->property("background").value<QQuickItem *>();
  if (!item) return false;
  const auto centre = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
  return std::abs(centre.x() - w->width() / 2.0) < 12;
}

// The panel process's link to the shell, as PanelBar.qml sees it (src/panel.cpp): a state and send()
class FakePanel : public QObject {
  Q_OBJECT
  Q_PROPERTY(QVariantMap state MEMBER state NOTIFY stateChanged)
  Q_PROPERTY(bool online MEMBER online NOTIFY stateChanged)
  Q_PROPERTY(bool failed MEMBER failed NOTIFY stateChanged)
  Q_PROPERTY(bool ready MEMBER ready NOTIFY stateChanged)
  Q_PROPERTY(QVariantMap theme READ theme NOTIFY stateChanged)
  Q_PROPERTY(QString style READ style NOTIFY stateChanged)
  Q_PROPERTY(QString language READ language NOTIFY stateChanged)
  Q_PROPERTY(qreal textScale READ textScale NOTIFY stateChanged)
  Q_PROPERTY(bool motion MEMBER motion NOTIFY stateChanged)
  Q_PROPERTY(QString intensity READ intensity NOTIFY stateChanged)
  Q_PROPERTY(bool texture MEMBER texture NOTIFY stateChanged)
  Q_PROPERTY(QVariantMap strings READ strings NOTIFY stateChanged)
public:
  QVariantMap state;
  bool online = true, failed = false, ready = true, motion = false, texture = false;
  QStringList sent;
  QVariantMap theme() const { return state.value("theme").toMap(); }
  QString style() const { return "hardline"; }
  QString language() const { return state.value("language", "en").toString(); }
  qreal textScale() const { return 1; }
  QString intensity() const { return "standard"; }
  QVariantMap strings() const { return state.value("labels").toMap(); }
  Q_INVOKABLE void send(const QString &command) { sent << command; }
  void set(const QVariantMap &s) { state = s; Q_EMIT stateChanged(); }
Q_SIGNALS:
  void stateChanged();
};

class PrototypeTest : public QObject {
  Q_OBJECT
private Q_SLOTS:
  void init() {
    QSettings().remove("favorites");
    QTest::failOnWarning();
  }
  void preferencesAndNotes() {
    QString note = "A local note\nРусский текст";
    {
      Shell s;
      s.setStyle("raster");
      s.setPalette("red");
      s.setLanguage("ru");
      s.setStyle("invalid");
      s.setPalette("invalid");
      s.setLanguage("invalid");
      QCOMPARE(s.style(), "raster");
      QCOMPARE(s.palette(), "red");
      QCOMPARE(s.language(), "ru");
      QVERIFY(s.trKey("settings").contains("Настройки"));
      s.setNote(note);
      s.flushNote();
      QCOMPARE(s.noteStatus(), "saved");
      s.closeTask("notes");
      QVERIFY(!s.tasks().contains("notes"));
      s.openTask("notes");
      QCOMPARE(s.page(), "notes");
      QCOMPARE(s.note(), note);
    }
    Shell restored;
    QCOMPARE(restored.style(), "raster");
    QCOMPARE(restored.palette(), "red");
    QCOMPARE(restored.language(), "ru");
    QCOMPARE(restored.note(), note);
    restored.setLanguage("en");
    restored.setStyle("hardline");
    restored.setPalette("phosphor");
  }
  void realDirectoryNavigation() {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir(tmp.path()).mkdir("child");
    QFile f(tmp.filePath("hello.txt"));
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write("hello");
    f.close();
    Shell s;
    s.browse(tmp.path());
    QTRY_VERIFY(!s.filesLoading());
    QCOMPARE(s.files().size(), 2);
    QCOMPARE(s.files()[0].toMap()["name"].toString(), "child");
    s.openFile(0);
    QTRY_VERIFY(!s.filesLoading());
    QCOMPARE(s.filePath(), tmp.filePath("child"));
    s.parentFolder();
    QTRY_VERIFY(!s.filesLoading());
    QCOMPARE(s.filePath(), tmp.path());
    s.browse(tmp.filePath("missing"));
    QCOMPARE(s.filePath(), tmp.path());
    QVERIFY(!s.message().isEmpty());
    // A superseded async listing must never overwrite the newly selected
    // folder.
    s.browse(tmp.path());
    s.browse(tmp.filePath("child"));
    QTRY_VERIFY(!s.filesLoading());
    QCOMPARE(s.files().size(), 0);
    QCOMPARE(s.filePath(), tmp.filePath("child"));
  }
  // A shortcut added (or a program installed) shows up without restarting the shell; removed, it goes
  void appListFollowsDesktopFiles() {
    Shell s;
    QTRY_VERIFY(!s.appsLoading());
    const auto file = qEnvironmentVariable("XDG_DATA_HOME") + "/applications/field-signal-added.desktop";
    const auto listed = [&s] {
      s.setQuery("Added shortcut");
      for (const auto &row : s.results())
        if (row.toMap()["id"].toString() == "desktop:field-signal-added.desktop") return true;
      return false;
    };
    QVERIFY(!listed());
    {
      QFile f(file + ".tmp");      // as package managers do: written, then renamed into place
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("[Desktop Entry]\nType=Application\nName=Added shortcut\nExec=true\n");
    }
    QVERIFY(QFile::rename(file + ".tmp", file));
    QTRY_VERIFY_WITH_TIMEOUT(listed(), 8000);
    QVERIFY(!s.appsLoading());     // the reload is quiet: no "loading" while the list is shown
    QVERIFY(QFile::remove(file));
    QTRY_VERIFY_WITH_TIMEOUT(!listed(), 8000);
    s.setQuery("");
  }
  // titan-gestured owns the key light: the shell tells it the screen, the light, the settings
  void keyLightEvents() {
    const auto socket = QDir::temp().filePath(QString("fs-titan-%1.sock").arg(QCoreApplication::applicationPid()));
    Shell s;
    QVERIFY(s.titan()->listen(socket));
    QByteArray got;            // before the socket: its last readyRead may come while it goes
    QLocalSocket client;
    connect(&client, &QLocalSocket::readyRead, &client, [&] { got += client.readAll(); });
    client.connectToServer(socket);
    QVERIFY(client.waitForConnected(2000));
    QTRY_VERIFY(got.contains(R"("event":"screen")"));     // a new client learns the screen at once
    s.keyLight()->setSwipe(!s.keyLight()->swipe());
    QTRY_VERIFY(got.contains(R"({"event":"kbdlight"})"));
    s.keyLight()->setSwipe(!s.keyLight()->swipe());
    client.disconnect();
    client.abort();
    QFile::remove(socket);
  }
  void appWatchSeesNewDirectories() {
    QTemporaryDir tmp;
    const auto root = tmp.filePath("share/applications");
    AppWatch watch(nullptr, {root});
    watch.setDelays(50, 100);
    QSignalSpy spy(&watch, &AppWatch::changed);
    QVERIFY(watch.watched().isEmpty());
    // the parent's other changes are not an application change
    QVERIFY(QDir().mkpath(tmp.filePath("share/other")));
    QTest::qWait(300);
    QCOMPARE(spy.count(), 0);
    QVERIFY(QDir().mkpath(root + "/vendor"));
    QTRY_VERIFY(spy.count() >= 1);
    QTRY_VERIFY(watch.watched().contains(root + "/vendor"));
    spy.clear();
    QFile f(root + "/vendor/app.desktop");
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.close();
    QTRY_VERIFY(spy.count() >= 1);
  }
  void favoritesPersistAndSwap() {
    QSettings().remove("favorites");
    const QString fixtureId = "desktop:field-signal-test.desktop";
    {
      Shell s;
      QTRY_VERIFY(!s.appsLoading());
      QCOMPARE(s.favorites().size(), 6);
      QVERIFY(s.assignFavorite(0, "notes"));
      QCOMPARE(s.favorites()[0].toMap()["id"].toString(), "notes");
      QCOMPARE(s.favorites()[2].toMap()["id"].toString(), "terminal");
      const auto previous = s.favorites();
      QVERIFY(!s.assignFavorite(6, "notes"));
      QVERIFY(!s.assignFavorite(-1, "notes"));
      QVERIFY(!s.assignFavorite(0, "desktop:missing-app.desktop"));
      QCOMPARE(s.favorites(), previous);
      QVERIFY(s.assignFavorite(3, fixtureId));
      s.launchFavorite(3);
      QCOMPARE(s.message(), s.trKey("openedExternal"));
      QTRY_VERIFY(QFile::exists(qEnvironmentVariable("XDG_DATA_HOME") +
                                "/launched marker"));
      s.setLanguage("ru");
      QTRY_VERIFY(!s.appsLoading());
      QCOMPARE(s.favorites()[3].toMap()["name"].toString(),
               QString("Тестовое приложение"));
    }
    {
      Shell restored;
      QTRY_VERIFY(!restored.appsLoading());
      QCOMPARE(restored.favorites()[0].toMap()["id"].toString(), "notes");
      QCOMPARE(restored.favorites()[3].toMap()["id"].toString(), fixtureId);
      QVERIFY(restored.favorites()[3].toMap()["available"].toBool());
      restored.resetFavorite(0);
      QCOMPARE(restored.favorites()[0].toMap()["id"].toString(), "terminal");
      QCOMPARE(restored.favorites()[2].toMap()["id"].toString(), "notes");
    }
    // An uninstalled favorite retains its identity and never launches an
    // arbitrary path.
    QSettings().setValue("favorites",
                         QStringList{"desktop:missing-app.desktop", "files",
                                     "notes", "apps", "system", "settings"});
    {
      Shell missing;
      QTRY_VERIFY(!missing.appsLoading());
      QVERIFY(!missing.favorites()[0].toMap()["available"].toBool());
      missing.launchFavorite(0);
      QCOMPARE(missing.message(), missing.trKey("appUnavailable"));
      QCOMPARE(missing.page(), "home");
    }
    QSettings().remove("favorites");
  }

  void taskCyclingAndFavoriteEditor() {
    Shell s;
    s.setLanguage("en");
    s.setMotion(false);
    s.setTexture(false);
    s.setLogicalSize(720);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w);
    QVERIFY(QTest::qWaitForWindowExposed(w));
    // the recents: the most recently used first
    s.openTask("system");
    s.openTask("files");
    s.openTask("notes");
    QCOMPARE(s.tasks(), QStringList({"notes", "files", "system"}));
    s.setNote("Keep this draft through task cycling");
    // the quick switch: Ctrl+Tab → the one used before; again within a moment → the one before it
    QTest::keyClick(w, Qt::Key_Tab, Qt::ControlModifier);
    QCOMPARE(s.page(), "files");
    QCOMPARE(s.noteStatus(), "saved");
    QVERIFY(s.taskSwitch()["active"].toBool());
    QCOMPARE(s.taskSwitch()["index"].toInt(), 1);
    QCOMPARE(s.tasks(), QStringList({"notes", "files", "system"}));   // the order holds while switching
    QTest::keyClick(w, Qt::Key_Tab, Qt::ControlModifier);
    QCOMPARE(s.page(), "system");
    QTest::keyClick(w, Qt::Key_Tab, Qt::ControlModifier);           // the end holds: no wrapping round
    QCOMPARE(s.page(), "system");
    QTest::keyClick(w, Qt::Key_Tab, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(s.page(), "files");
    // it settles: files is the most recent now, and the next switch goes back to notes
    QTRY_VERIFY_WITH_TIMEOUT(!s.taskSwitch()["active"].toBool(), 3000);
    QCOMPARE(s.tasks(), QStringList({"files", "notes", "system"}));
    QTest::keyClick(w, Qt::Key_Tab, Qt::ControlModifier);
    QCOMPARE(s.page(), "notes");
    QTRY_VERIFY_WITH_TIMEOUT(!s.taskSwitch()["active"].toBool(), 3000);
    QCOMPARE(s.tasks(), QStringList({"notes", "files", "system"}));
    // the grid: the program just left is selected, arrows move
    QTest::keyClick(w, Qt::Key_F2);
    QCOMPARE(s.overviewIndex(), 0);
    QTest::keyClick(w, Qt::Key_Right);
    QCOMPARE(s.overviewIndex(), 1);
    QTest::keyClick(w, Qt::Key_Down);          // two across: below notes is system
    QCOMPARE(s.overviewIndex(), 2);
    QTest::keyClick(w, Qt::Key_Up);
    QCOMPARE(s.overviewIndex(), 0);
    QTest::keyClick(w, Qt::Key_Right);
    s.setNote("Selection stays stable during a save");
    s.flushNote();
    QCOMPARE(s.overviewIndex(), 1);
    QTest::keyClick(w, Qt::Key_F1);
    QTest::keyClick(w, Qt::Key_F2);
    auto *cards = w->findChild<QObject *>("taskCards");
    QVERIFY(cards);
    QCOMPARE(cards->property("currentIndex").toInt(), 1);
    QTest::keyClick(w, Qt::Key_Return);
    QCOMPARE(s.page(), "files");
    QCOMPARE(s.tasks().first(), "files");
    QTest::keyClick(w, Qt::Key_F2);
    QTest::keyClick(w, Qt::Key_Right);
    QTest::keyClick(w, Qt::Key_Escape);
    QCOMPARE(s.page(), "files");
    QTest::keyClick(w, Qt::Key_F2);
    QTest::keyClick(w, Qt::Key_Menu);
    auto *menu = w->findChild<QObject *>("taskMenu");
    QVERIFY(menu);
    QTRY_VERIFY(menu->property("opened").toBool());
    QTest::keyClick(w, Qt::Key_3, Qt::ControlModifier);
    QTest::keyClick(w, Qt::Key_Tab, Qt::ControlModifier);
    QCOMPARE(s.page(), "tasks");
    QTest::keyClick(w, Qt::Key_Escape);
    QTRY_VERIFY(!menu->property("opened").toBool());
    s.closeTask("files");
    cards = w->findChild<QObject *>("taskCards");
    QTRY_COMPARE(cards->property("currentIndex").toInt(), s.overviewIndex());
    QCOMPARE(s.tasks()[s.overviewIndex()], "notes");
    // D closes the selected card; "Close all" takes the rest
    s.openTask("files");
    QTest::keyClick(w, Qt::Key_F2);
    QCOMPARE(s.tasks()[s.overviewIndex()], "files");
    if (const auto capture = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR"); !capture.isEmpty()) {
      QDir().mkpath(capture); QTest::qWait(300); QVERIFY(w->grabWindow().save(capture + "/recents.png"));
    }
    QTest::keyClick(w, Qt::Key_D);
    QVERIFY(!s.tasks().contains("files"));
    QVERIFY(findVisual(w->contentItem(), "closeAllTasks"));
    // closed tasks are skipped by the quick switch
    s.openTask("system");
    QTest::keyClick(w, Qt::Key_Tab, Qt::ControlModifier);
    QCOMPARE(s.page(), "notes");
    QTest::keyClick(w, Qt::Key_P, Qt::ControlModifier | Qt::ShiftModifier);
    QCOMPARE(s.page(), "favorites");
    auto *search = w->findChild<QQuickItem *>("favoriteSearch");
    QVERIFY(search);
    QTRY_VERIFY(search->hasActiveFocus());
    QTest::keyClick(w, Qt::Key_6, Qt::ControlModifier);
    QCOMPARE(s.favoriteSlot(), 5);
    QCOMPARE(s.page(), "favorites");
    for (char ch : QByteArray("notes"))
      QTest::keyClick(w, ch);
    QCOMPARE(s.query(), "notes");
    QTest::keyClick(w, Qt::Key_Return);
    QCOMPARE(s.favorites()[5].toMap()["id"].toString(), "notes");
    QCOMPARE(s.favorites()[2].toMap()["id"].toString(), "settings");
    for (int size : {480, 576, 720}) {
      s.setLogicalSize(size);
      s.setLanguage("ru");
      QCoreApplication::processEvents();
      QVERIFY(w->findChild<QQuickItem *>("favoriteCatalog")->height() > 90);
    }
    QTest::keyClick(w, Qt::Key_Escape);
    QCOMPARE(s.page(), "home");
    QVERIFY(s.query().isEmpty());
    // Holding a Home favorite opens the editor without launching it.
    auto *favorite = findVisual(w->contentItem(), "favorite-1");
    QVERIFY(favorite);
    const QPoint target =
        favorite->mapToScene(favorite->boundingRect().center()).toPoint();
    QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, target);
    QTRY_COMPARE_WITH_TIMEOUT(s.page(), "favorites", 1800);
    QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, target);
    QCOMPARE(s.favoriteSlot(), 1);
    QTest::keyClick(w, Qt::Key_Escape);
    QTest::keyClick(w, Qt::Key_6, Qt::ControlModifier);
    QCOMPARE(s.page(), "notes");
    QCOMPARE(s.note(), "Selection stays stable during a save");
    // Help can scroll on the smallest layout and owns shortcuts while open.
    s.setLogicalSize(480);
    s.setTextScale(1.2);
    QTest::keyClick(w, Qt::Key_F10);
    auto *help = w->findChild<QObject *>("helpPopup");
    QVERIFY(help);
    QTRY_VERIFY(help->property("opened").toBool());
    QTest::keyClick(w, Qt::Key_2, Qt::ControlModifier);
    QCOMPARE(s.page(), "notes");
    QTest::keyClick(w, Qt::Key_Escape);
    QTRY_VERIFY(!help->property("opened").toBool());
    s.closeTask("notes");
    s.closeTask("system");
    QCOMPARE(s.overviewIndex(), -1);
    QTest::keyClick(w, Qt::Key_Tab, Qt::ControlModifier);
    QCOMPARE(s.page(), "tasks");
    s.openTask("files");
    QCOMPARE(s.overviewIndex(), 0);
    w->close();
    QSettings().remove("favorites");
  }

  void windowNavigationAndEditing() {
    Shell s;
    s.setTexture(false);
    s.setMotion(false);
    s.setLanguage("en");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w);
    QVERIFY(QTest::qWaitForWindowExposed(w));
    s.openTask("files");
    s.openTask("notes");
    QTest::keyClick(w, Qt::Key_F2);
    QCOMPARE(s.page(), "tasks");
    QTest::keyClick(w, Qt::Key_Right);     // the recents: notes (just left), then files
    QTest::keyClick(w, Qt::Key_Return);
    QCOMPARE(s.page(), "files");
    QTest::keyClick(w, Qt::Key_F3);
    QCOMPARE(s.page(), "settings");
    auto *settingsRoot = findVisual(w->contentItem(), "settingsRoot");
    QVERIFY(settingsRoot);
    QVERIFY(QMetaObject::invokeMethod(settingsRoot, "navigate", Q_ARG(QVariant, "appearance/tune")));
    QTRY_VERIFY(findVisual(w->contentItem(), "style-relay"));
    auto *relay = findVisual(w->contentItem(), "style-relay");
    QVERIFY(relay);
    QSignalSpy layoutFrame(w, &QQuickWindow::frameSwapped);
    w->update();
    QVERIFY(layoutFrame.wait(1000));
    QTest::mouseClick(
        w, Qt::LeftButton, Qt::NoModifier,
        relay->mapToScene(relay->boundingRect().center()).toPoint());
    QCOMPARE(s.style(), "relay");
    auto *label = qvariant_cast<QObject *>(relay->property("contentItem"));
    QVERIFY(label);
    // Dark Relay selection needs its light semantic foreground, also on live
    // changes.
    for (const auto &palette : {"red", "amber", "phosphor"}) {
      s.setPalette(palette);
      QTRY_COMPARE(label->property("color").value<QColor>(),
                   QColor(s.theme().value("onSelected").toString()));
    }
    for (int size : {480, 576, 720}) {
      s.setLogicalSize(size);
      QTRY_COMPARE(w->findChild<QQuickItem *>("viewport")->width(),
                   qreal(size));
    }
    QTest::keyClick(w, Qt::Key_F1);
    QCOMPARE(s.page(), "home");
    for (char ch : QByteArray("notes"))
      QTest::keyClick(w, ch);
    QCOMPARE(s.query(), "notes");
    QTRY_VERIFY(!s.appsLoading());
    QVERIFY(!s.results().isEmpty());
    QTest::keyClick(w, Qt::Key_Return);
    QCOMPARE(s.page(), "notes");
    QObject *editor = w->findChild<QObject *>("noteEditor");
    QVERIFY(editor);
    editor->setProperty("text", "Prototype UI edit\nПроверка сохранения");
    QTRY_COMPARE(s.note(), QString("Prototype UI edit\nПроверка сохранения"));
    s.flushNote();
    QCOMPARE(s.noteStatus(), "saved");
    // Changing themes/language while editing must preserve text and the active
    // task.
    for (const auto &style : QStringList{"hardline", "raster", "relay"})
      for (const auto &color : QStringList{"amber", "phosphor", "red"}) {
        s.setStyle(style);
        s.setPalette(color);
        QCoreApplication::processEvents();
        QCOMPARE(s.page(), "notes");
        QVERIFY(editor->property("text").toString().contains("Проверка"));
      }
    s.setLanguage("ru");
    QCoreApplication::processEvents();
    QCOMPARE(s.page(), "notes");
    s.setPage("settings");
    QCoreApplication::processEvents();
    settingsRoot = findVisual(w->contentItem(), "settingsRoot");
    QVERIFY(QMetaObject::invokeMethod(settingsRoot, "navigate", Q_ARG(QVariant, "appearance/tune")));
    QTRY_VERIFY(w->findChild<QObject *>("language-ru"));
    w->close();
  }

  // Settings as a program of its own: the shell's objects over Qt Remote Objects; every section
  // shown in the separate process without a QML problem (a remote method's result, a missing
  // object), and a capture of each
  void settingsProgram() {
#ifdef FIELD_SIGNAL_SETTINGS_BIN
    QTemporaryDir run;
    qputenv("FIELD_SIGNAL_REMOTE", ("local:" + run.filePath("remote")).toUtf8());
    Shell s;
    s.setTexture(false); s.setMotion(false); s.setLogicalSize(480); s.setLanguage("ru");
    s.startRemote();
    QVERIFY(s.separateSettings() || !QFileInfo(FIELD_SIGNAL_SETTINGS_BIN).exists());
    const auto tour = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR", run.filePath("tour"));
    QProcess app;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("FIELD_SIGNAL_SETTINGS_TOUR", tour);
    env.insert("QT_QPA_PLATFORM", "offscreen");
    app.setProcessEnvironment(env);
    app.setProcessChannelMode(QProcess::MergedChannels);
    app.start(FIELD_SIGNAL_SETTINGS_BIN, {"network"});
    QVERIFY(app.waitForStarted());
    QTRY_VERIFY_WITH_TIMEOUT(app.state() == QProcess::NotRunning, 90000);   // the shell's loop runs meanwhile
    const auto output = QString::fromUtf8(app.readAll());
    if (QFile log(tour + "/settings.log"); QDir().mkpath(tour) && log.open(QIODevice::WriteOnly)) log.write(output.toUtf8());
    QVERIFY2(app.exitStatus() == QProcess::NormalExit && app.exitCode() == 0,
             qPrintable(QString("exit %1/%2: %3").arg(int(app.exitStatus())).arg(app.exitCode()).arg(output.right(4000))));
    for (const auto *section : {"network", "bluetooth", "location", "appearance", "notifications", "power", "search-wifi"})
      QVERIFY2(QFile::exists(tour + "/" + section + ".png"), section);
    qunsetenv("FIELD_SIGNAL_REMOTE");
#else
    QSKIP("built without the settings program (Qt Remote Objects)");
#endif
  }

  void settingsSections() {
    Shell s;
    s.setTexture(false); s.setMotion(false); s.setLogicalSize(480);
    s.setLanguage("ru"); s.setTextScale(1.2); s.setPage("settings");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w);
    QVERIFY(QTest::qWaitForWindowExposed(w));
    auto *root = findVisual(w->contentItem(), "settingsRoot");
    QVERIFY(root);
    // both languages: an English string left untranslated or cut off shows on the English sheet
    for (const QString language : {"ru", "en"}) {
      s.setLanguage(language);
      for (const auto &section : {"network", "hotspot", "mobile", "vpn", "bluetooth", "location", "audio", "display", "appearance", "power", "locale", "notifications", "defaults", "storage", "session"}) {
        QVERIFY(QMetaObject::invokeMethod(root, "navigate", Q_ARG(QVariant, section)));
        QTest::qWait(80);
        if (const auto capture = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR"); !capture.isEmpty()) {
          QDir().mkpath(capture); QTest::qWait(200);
          QVERIFY(w->grabWindow().save(capture + "/settings-" + section + "-" + language + ".png"));
          // and the end of a long section
          auto *scroll = findVisual(w->contentItem(), "deviceScroll");
          if (!scroll || !scroll->isVisible()) scroll = findVisual(w->contentItem(), "locationScroll");
          if (scroll && scroll->isVisible()) {
            auto *flick = scroll->property("contentItem").value<QQuickItem *>();
            const auto bottom = flick ? flick->property("contentHeight").toReal() - flick->height() : 0;
            if (bottom > 0) {
              flick->setProperty("contentY", bottom);
              QTest::qWait(150);
              QVERIFY(w->grabWindow().save(capture + "/settings-" + section + "-" + language + "-end.png"));
              flick->setProperty("contentY", 0);
            }
          }
        }
        QCOMPARE(root->property("section").toString(), section);
        QTest::keyClick(w, Qt::Key_Escape);
        QCOMPARE(s.page(), "settings");
        QVERIFY(root->property("section").toString().isEmpty());
      }
    }
    s.setLanguage("ru");
    // Connected applications must have the full remaining window area after a
    // compositor-owned panel reserves the top edge; no duplicate header.
    s.attachPanel(); w->resize(720, 660);
    QCoreApplication::processEvents();
    auto *viewport = w->findChild<QQuickItem *>("viewport");
    QVERIFY(viewport);
    QCOMPARE(viewport->height(), 440.0);
    s.detachPanel();
    QCoreApplication::processEvents();
    QCOMPARE(viewport->height(), 480.0);
    w->close();
  }

  // a held program tile: its menu (open, a new window, one or many windows, close)
  void appMenu() {
    Shell s;
    s.setTexture(false); s.setMotion(false); s.setLogicalSize(480); s.setLanguage("ru"); s.setTextScale(1.2);
    s.setPage("home");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w && QTest::qWaitForWindowExposed(w));
    QObject *menu = nullptr;
    QTRY_VERIFY((menu = w->findChild<QObject *>("appMenu")));
    menu->setProperty("info", QVariantMap{{"name", "Firefox"}, {"count", 2}, {"windows", QStringList{}}, {"many", false}, {"external", true}});
    QVERIFY(QMetaObject::invokeMethod(menu, "open"));
    QTRY_VERIFY(menu->property("opened").toBool());
    QTRY_VERIFY(centeredPopup(w, menu));
    if (const auto capture = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR"); !capture.isEmpty()) {
      QDir().mkpath(capture); QTest::qWait(300); QVERIFY(w->grabWindow().save(capture + "/app-menu-ru.png"));
      s.setLanguage("en");
      menu->setProperty("info", QVariantMap{{"name", "foot"}, {"count", 0}, {"windows", QStringList{}}, {"many", true}, {"external", true}});
      QTest::qWait(300); QVERIFY(w->grabWindow().save(capture + "/app-menu-en.png"));
    }
    w->close();
  }

  void keyboardSection() {
    // The engine's data makes the section appear; edits land in its config.toml.
    QTemporaryDir data;
    QDir().mkpath(data.filePath("plektra/layouts"));
    for (const auto &[id, name] : {std::pair{"qwerty", "QWERTY"}, {"russian_standard", "Русская"}, {"ukrainian", "Українська"}}) {
      QFile f(data.filePath(QString("plektra/layouts/%1.json").arg(id)));
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write(QString(R"({"name": "%1", "mappings": {}})").arg(name).toUtf8());
    }
    qputenv("TITAN_KEYBOARD_DATA", data.path().toUtf8());
    QVERIFY(QDir().mkpath(data.filePath("leds/white:kbd_backlight")));   // the key light is there
    qputenv("FIELD_SIGNAL_LEDS", data.filePath("leds").toUtf8());
    QFile::remove(KeyLight::configPath());
    Shell s;
    qunsetenv("TITAN_KEYBOARD_DATA");
    qunsetenv("FIELD_SIGNAL_LEDS");
    auto *keyboard = qobject_cast<Keyboard *>(s.keyboard());
    QVERIFY(keyboard && keyboard->available());
    QFile::remove(keyboard->configPath());
    s.setStyle("hardline"); s.setPalette("phosphor"); s.setLanguage("ru");
    s.setLogicalSize(480); s.setTextScale(1.2); s.setTexture(false); s.setMotion(false); s.setPage("settings");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w); w->resize(960, 960); QVERIFY(QTest::qWaitForWindowExposed(w));
    auto *root = findVisual(w->contentItem(), "settingsRoot"); QVERIFY(root);
    QVERIFY(QMetaObject::invokeMethod(root, "navigate", Q_ARG(QVariant, "keyboard")));
    QTRY_VERIFY(findVisual(w->contentItem(), "layout-ukrainian"));
    QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "layout-ukrainian"), "clicked"));
    QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "option-autocorrect"), "clicked"));
    QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "longpress-variations"), "clicked"));
    QFile config(keyboard->configPath());
    QVERIFY(config.open(QIODevice::ReadOnly));
    const auto text = config.readAll();
    QVERIFY(text.contains(R"(layouts = ["qwerty", "russian_standard", "ukrainian"])"));
    QVERIFY(text.contains("autocorrect = false"));
    QVERIFY(text.contains(R"(long_press = "variations")"));
    QTRY_COMPARE(findVisual(w->contentItem(), "option-autocorrect")->property("selected").toBool(), false);
    // the key light: Android's defaults, edits in kbdlight.toml (titan-gestured applies them)
    auto *light = s.keyLight();
    QVERIFY(light->available());
    QCOMPARE(light->level(), 50); QCOMPARE(light->timeout(), 5); QVERIFY(!light->autoLevel()); QVERIFY(light->swipe());
    QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "keylight-timeout-15"), "clicked"));
    QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "keylight-auto"), "clicked"));
    QCOMPARE(light->timeout(), 15);
    QVERIFY(light->autoLevel());
    light->setLevel(3);                                   // never below the dimmest "on"
    QCOMPARE(light->level(), 8);
    light->toggle();                                      // the shade's tile: "never" ↔ the last one
    QCOMPARE(light->timeout(), 0); QVERIFY(!light->on());
    light->toggle();
    QCOMPARE(light->timeout(), 15);
    {
      QFile lightConfig(KeyLight::configPath());
      QVERIFY(lightConfig.open(QIODevice::ReadOnly));
      const auto t = lightConfig.readAll();
      QVERIFY(t.contains("timeout = 15")); QVERIFY(t.contains("auto = true")); QVERIFY(t.contains("level = 8"));
    }
    // titan-gestured's side key writes the file too: the settings follow
    tomlfile::write(KeyLight::configPath(), "timeout", "-1");
    QTRY_COMPARE(light->timeout(), -1);
    QTRY_VERIFY(findVisual(w->contentItem(), "keylight-timeout--1")->property("selected").toBool());
    if (const auto path = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR"); !path.isEmpty()) {
      QDir().mkpath(path); QTest::qWait(100);
      QVERIFY(w->grabWindow().save(path + "/settings-keyboard-480-ru.png"));
    }
    // Hardware ◁ without a compositor acts as Escape: leave the section, stay in settings.
    s.goBack();
    QTRY_VERIFY(root->property("section").toString().isEmpty());
    QCOMPARE(s.page(), "settings");
    // Language & input points at the engine instead of the compositor's layouts.
    QVERIFY(QMetaObject::invokeMethod(root, "navigate", Q_ARG(QVariant, "locale")));
    QTest::qWait(80);
    w->close();
  }

  void phoneAndMessages() {
    Shell s;
    s.setStyle("hardline"); s.setPalette("phosphor"); s.setLanguage("ru");
    s.setLogicalSize(480); s.setTextScale(1.2); s.setTexture(false); s.setMotion(false);
    auto *history = qobject_cast<phone::History *>(s.history()); QVERIFY(history);
    history->addSms("+70000000001", "in", "Привет, это проверка", "received", "test:1");
    history->addSms("+70000000001", "out", "Ответ", "sent", "test:2");
    const auto call = history->startCall("+70000000002", true);
    history->finishCall(call, false, 0);                    // never answered: missed
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w); w->resize(960, 960); QVERIFY(QTest::qWaitForWindowExposed(w));
    auto capture = [w](const QString &name) {
      const auto path = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR");
      if (path.isEmpty()) return;
      QDir().mkpath(path); QTest::qWait(100);
      QVERIFY(w->grabWindow().save(path + '/' + name + ".png"));
    };
    s.openTask("phone");
    QTRY_VERIFY(findVisual(w->contentItem(), "dialNumber"));
    QVERIFY(!findVisual(w->contentItem(), "dialCall")->property("enabled").toBool());   // no modem here
    capture("phone-dial-480-ru");
    QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "phone-tab-log"), "clicked"));
    QTRY_COMPARE(findVisual(w->contentItem(), "callLog")->property("count").toInt(), 1);
    QCOMPARE(history->missed(), 0);                          // the log tab marks them seen
    capture("phone-log-480-ru");
    // held, a call in the log: save its number as a contact, then edit, then delete it
    auto *contacts = qobject_cast<phone::Contacts *>(s.contacts()); QVERIFY(contacts);
    auto holdFirst = [&] {
      QQuickItem *row = nullptr;
      QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "callLog"), "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, 0)));
      QVERIFY(row);
      QVERIFY(QMetaObject::invokeMethod(row, "pressAndHold"));
    };
    holdFirst();
    auto *logMenu = w->findChild<QObject *>("callLogMenu"); QVERIFY(logMenu);
    QTRY_VERIFY(logMenu->property("opened").toBool());
    QTRY_VERIFY(centeredPopup(w, logMenu));
    QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "callLogSave"), "clicked"));
    auto *editor = w->findChild<QObject *>("contactEditor"); QVERIFY(editor);
    QTRY_VERIFY(editor->property("opened").toBool());
    QTRY_VERIFY(centeredPopup(w, editor));
    if (const auto capture = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR"); !capture.isEmpty()) {
      QDir().mkpath(capture); QTest::qWait(300); QVERIFY(w->grabWindow().save(capture + "/contact-editor.png"));
    }
    QCOMPARE(findVisual(w->contentItem(), "contactNumber")->property("text").toString(), "+70000000002");
    findVisual(w->contentItem(), "contactName")->setProperty("text", "Анна");
    QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "contactSave"), "clicked"));
    QTRY_VERIFY(!editor->property("opened").toBool());
    QTRY_COMPARE(contacts->nameFor("+70000000002"), "Анна");
    holdFirst();
    QTRY_VERIFY(logMenu->property("opened").toBool());
    s.goBack();                                             // ◁ closes the menu, stays in the phone
    QTRY_VERIFY(!logMenu->property("opened").toBool());
    QCOMPARE(s.page(), "phone");
    holdFirst();
    QTRY_VERIFY(logMenu->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "callLogSave"), "clicked"));   // now "edit"
    QTRY_VERIFY(editor->property("opened").toBool());
    QCOMPARE(findVisual(w->contentItem(), "contactName")->property("text").toString(), "Анна");
    auto *remove = findVisual(w->contentItem(), "contactDelete");
    QVERIFY(QMetaObject::invokeMethod(remove, "clicked"));  // the first press only asks
    QVERIFY(editor->property("opened").toBool());
    QVERIFY(QMetaObject::invokeMethod(remove, "clicked"));
    QTRY_VERIFY(!editor->property("opened").toBool());
    QTRY_COMPARE(contacts->nameFor("+70000000002"), "+70000000002");
    s.openTask("messages");
    QTRY_COMPARE(findVisual(w->contentItem(), "threads")->property("count").toInt(), 1);
    capture("messages-threads-480-ru");
    history->openThread("+70000000001");
    QTRY_COMPARE(findVisual(w->contentItem(), "conversation")->property("count").toInt(), 2);
    QCOMPARE(history->unread(), 0);
    capture("messages-thread-480-ru");
    s.goBack();                                             // ◁: back to the list, still in Messages
    QTRY_VERIFY(history->thread().isEmpty());
    QCOMPARE(s.page(), QString("messages"));
    w->close();
  }

  void shade() {
    Shell s;
    s.setTexture(false); s.setMotion(true);              // the animated path
    s.setShadeAvailable(true);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Shade.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w);
    QVERIFY(!w->isVisible());
    auto *notes = qobject_cast<Notifications *>(s.notifications());
    notes->clear();
    const uint noteId = notes->Notify("Test app", 0, {}, "Summary", "A body long enough to fold", {"default", "Open", "reply", "Reply"}, {}, 0);
    QVERIFY(s.activatePanel("shade"));                    // the bell / a swipe down on the panel
    QTRY_VERIFY(w->isVisible());
    w->resize(720, 720);
    auto *dnd = findVisual(w->contentItem(), "shade-dnd");
    QTRY_VERIFY(dnd);
    QTest::qWait(450);                                    // the drop and the tear settle
    const bool quiet = qobject_cast<Notifications *>(s.notifications())->quiet();
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, dnd->mapToScene(dnd->boundingRect().center()).toPoint());
    QTRY_COMPARE(qobject_cast<Notifications *>(s.notifications())->quiet(), !quiet);
    qobject_cast<Notifications *>(s.notifications())->setQuiet(quiet);
    auto *card = findVisual(w->contentItem(), "shadeNote-0");
    QVERIFY(card);
    QVERIFY(card->isVisible());
    QVERIFY(card->height() > 30);
    QVERIFY(card->mapToScene(QPointF(0, 0)).y() > dnd->mapToScene(QPointF(0, dnd->height())).y());   // laid out below the tiles
    if (const auto path = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR"); !path.isEmpty()) {
      QDir().mkpath(path); QTest::qWait(500);
      QVERIFY(w->grabWindow().save(path + "/shade-720.png"));
    }
    // a second note of the same app folds under the newest; "+1" unfolds it
    const uint second = notes->Notify("Test app", 0, {}, "Second", "", {}, {}, 0);
    QTRY_VERIFY(findVisual(w->contentItem(), "shadeGroup-0") && findVisual(w->contentItem(), "shadeGroup-0")->isVisible());
    QTRY_VERIFY(!findVisual(w->contentItem(), "shadeNote-1")->isVisible());
    QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "shadeGroup-0"), "clicked"));
    QTRY_VERIFY(findVisual(w->contentItem(), "shadeNote-1")->isVisible());
    notes->dismiss(second);
    notes->dismiss(noteId);
    s.goBack();                                           // ◁ closes the shade before anything else
    QVERIFY(!s.shadeOpen());
    QTRY_VERIFY(!w->isVisible());

    // second stage: the chevron opens every tile and the volume; a short swipe up folds it
    // back, a long one puts the shade away
    QVERIFY(s.activatePanel("shade"));
    QTRY_VERIFY(w->isVisible());
    QTest::qWait(450);
    auto *volume = findVisual(w->contentItem(), "shadeQuick");   // a part of the expanded shade only
    QVERIFY(volume);
    QVERIFY(!volume->isVisible());
    auto *expand = findVisual(w->contentItem(), "shadeExpand");
    QVERIFY(expand);
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, expand->mapToScene(expand->boundingRect().center()).toPoint());
    QTRY_VERIFY(volume->isVisible());
    QTRY_VERIFY(findVisual(w->contentItem(), "shade-power")->isVisible());
    // the new tiles are there, and say whether the hardware is (no torch on a test machine: dimmed)
    for (const char *tile : {"shade-torch", "shade-rotate", "shade-hotspot", "shade-location", "shade-saver", "shade-record"})
      QVERIFY2(findVisual(w->contentItem(), tile) && findVisual(w->contentItem(), tile)->isVisible(), tile);
    QVERIFY(findVisual(w->contentItem(), "shadeBrightness"));
    QVERIFY(findVisual(w->contentItem(), "shadeVolume"));
    auto swipeUp = [&](int distance) {
      auto *grip = findVisual(w->contentItem(), "shadeGrip");
      QVERIFY(grip);
      QPoint at = grip->mapToScene(grip->boundingRect().center()).toPoint();
      QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, at);
      for (int i = 1; i <= 10; ++i) { QTest::mouseMove(w, at - QPoint(0, distance * i / 10)); QTest::qWait(10); }
      QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, at - QPoint(0, distance));
    };
    swipeUp(120);
    QTRY_VERIFY(!volume->isVisible());
    QVERIFY(s.shadeOpen());
    QTest::qWait(300);
    swipeUp(160);
    QTRY_VERIFY(!s.shadeOpen());
    QTRY_VERIFY(!w->isVisible());

    // a finger, from the middle of the sheet: over the tiles, and over a long, scrolling list
    static QPointingDevice *finger = QTest::createTouchDevice();
    auto touchSwipe = [&](QPoint from, int distance) {
      QTest::touchEvent(w, finger).press(0, from);
      for (int i = 1; i <= 20; ++i) { QTest::touchEvent(w, finger).move(0, from - QPoint(0, distance * i / 20)); QTest::qWait(8); }
      QTest::touchEvent(w, finger).release(0, from - QPoint(0, distance));
    };
    for (int many : {0, 12}) {
      for (int i = 0; i < many; ++i) notes->Notify("Test app", 0, {}, QString("Note %1").arg(i), "body", {}, {}, 0);
      QVERIFY(s.activatePanel("shade"));
      QTRY_VERIFY(w->isVisible());
      QTest::qWait(500);
      auto *tile = findVisual(w->contentItem(), "shade-airplane");
      // a swipe down unfolds the shade, from the tiles and from a list that scrolls
      touchSwipe(tile->mapToScene(tile->boundingRect().center()).toPoint(), -110);
      QTRY_VERIFY2(volume->isVisible(), many ? "expand, long list" : "expand, tiles");
      QTest::qWait(400);
      touchSwipe(tile->mapToScene(tile->boundingRect().center()).toPoint(), 110);   // and up folds it
      QTRY_VERIFY(!volume->isVisible());
      QVERIFY(s.shadeOpen());
      QTest::qWait(400);
      touchSwipe(tile->mapToScene(tile->boundingRect().center()).toPoint() + QPoint(0, many ? 200 : 0), many ? 700 : 150);
      QTRY_VERIFY2(!s.shadeOpen(), many ? "long list" : "tiles");
      QTRY_VERIFY(!w->isVisible());
      notes->clear();
    }

    // the editor, as on Android: hold a tile; drag one onto another to move it there; − takes
    // a tile out (it goes to the hidden ones after the active set)
    QSettings().remove("shade");
    QVERIFY(s.activatePanel("shade"));
    QTRY_VERIFY(w->isVisible());
    QTest::qWait(500);
    auto *held = findVisual(w->contentItem(), "shade-dnd");
    const QPoint heldAt = held->mapToScene(held->boundingRect().center()).toPoint();
    QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, heldAt);
    QTest::qWait(1000);
    QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, heldAt);
    auto *done = findVisual(w->contentItem(), "shadeDone");
    QVERIFY(done);
    QTRY_VERIFY(done->isVisible());
    QTest::qWait(400);
    auto centre = [&](const char *name) {
      auto *item = findVisual(w->contentItem(), name);
      return item ? item->mapToScene(item->boundingRect().center()).toPoint() : QPoint();
    };
    const QPoint from = centre("shade-lock"), to = centre("shade-wifi");
    QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, from);
    for (int i = 1; i <= 15; ++i) { QTest::mouseMove(w, from + (to - from) * i / 15); QTest::qWait(10); }
    QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, to);
    QTRY_VERIFY(QSettings().value("shade/tiles").toString().startsWith("lock,wifi,"));
    QTest::qWait(300);
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, centre("shade-capture"));
    QTRY_VERIFY(!QSettings().value("shade/tiles").toString().contains("capture"));
    QTest::qWait(300);
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, centre("shade-capture"));   // + puts it back, last
    QTRY_VERIFY(QSettings().value("shade/tiles").toString().endsWith(",capture"));
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, centre("shadeDone"));
    QTRY_VERIFY(!done->isVisible());
    QSettings().remove("shade");
    s.goBack();
    QTRY_VERIFY(!w->isVisible());
  }

  // The input layer's face: titan-gestured's state over titan-shell.sock → mouse badge, key map,
  // radial menu, HUD; nothing on it — no window at all
  // The intensity: night ops brings its own palette and do not disturb, and gives both back;
  // calm softens the accent; unknown values are refused
  void intensityModes() {
    Shell s;
    auto *notes = qobject_cast<Notifications *>(s.notifications());
    notes->setQuiet(false);
    s.setIntensity("standard");
    const auto accent = s.theme()["accent"].toString();
    s.setIntensity("calm");
    QVERIFY(s.theme()["accent"].toString() != accent);
    s.setIntensity("nightops");
    QCOMPARE(s.intensity(), QString("nightops"));
    QCOMPARE(s.theme()["bg"].toString(), QString("#040000"));
    QVERIFY(notes->quiet());
    s.setIntensity("overdrive");
    QVERIFY(!notes->quiet());                                 // as it was before night ops
    QCOMPARE(s.theme()["accent"].toString(), accent);
    s.setIntensity("loud");
    QCOMPARE(s.intensity(), QString("overdrive"));
    s.setIntensity("standard");
  }

  void hud() {
    Shell s;
    s.setTexture(false); s.setMotion(false);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Osd.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w);
    QVERIFY(!w->isVisible());
    const auto until = QString::number(QDateTime::currentSecsSinceEpoch() + 30);
    s.titan()->receive(R"({"mouse": true, "app": "главный экран", "whichkey": {"labels": {"F": "клик", "G": "правая", "C": "копир.", "BACK": "выход"}, "until": )" + until.toUtf8() + "}}");
    QTRY_VERIFY(w->isVisible());
    auto *map = findVisual(w->contentItem(), "hudKeyMap");
    QVERIFY(map);
    QTRY_VERIFY(map->isVisible());
    const auto capture = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR");
    if (!capture.isEmpty()) { QDir().mkpath(capture); QTest::qWait(300); QVERIFY(w->grabWindow().save(capture + "/hud-keymap.png")); }
    s.titan()->receive(R"({"whichkey": null, "radial": {"items": ["Терминал", "Файлы", "Заметки", "Задачи", "Настройки", "Закрыть"], "sel": 2}, "hud": ["Громкость", 65, 1]})");
    auto *radial = findVisual(w->contentItem(), "hudRadial");
    QVERIFY(radial);
    QTRY_VERIFY(radial->isVisible());
    QTRY_VERIFY(!map->isVisible());
    if (!capture.isEmpty()) { QTest::qWait(300); QVERIFY(w->grabWindow().save(capture + "/hud-radial.png")); }
    s.titan()->receive(R"({"radial": null, "mouse": false})");
    QTRY_VERIFY_WITH_TIMEOUT(!w->isVisible(), 4000);      // the strip and the ribbon go after a moment
  }

  // Clock: a new alarm through the editor (the time typed as 730), the test ring brings the
  // alarm screen over everything, snooze puts it away
  // The notification banner: a screenshot's picture comes with it; a sideways swipe dismisses
  // the notification, a swipe up only puts the banner away (the shade keeps it)
  // The panel bar (its own process, the shell's components): the items from the layout, the
  // unread count, both SIMs; a tap sends its action, the shell's own state drives it all
  void panelBar() {
    Shell shell;
    FakePanel panel;
    auto state = shell.panelStatus();
    state["unread"] = 3;
    state["signal"] = QVariantMap{{"technology", "4G"}, {"sim", true}, {"bars", 3},
                                  {"slots", QVariantList{QVariantMap{{"slot", 1}, {"primary", true}, {"bars", 3}},
                                                         QVariantMap{{"slot", 2}, {"primary", false}, {"bars", -1}}}}};
    state["media"] = QVariantMap{{"title", "Neon Rain"}, {"artist", "Synth"}, {"playing", true}};
    state["power"] = "75%";
    panel.set(state);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Panel", &panel);
    engine.rootContext()->setContextProperty("Shell", &panel);
    engine.load(QUrl("qrc:/qml/PanelBar.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w); w->resize(720, 34);
    QVERIFY(QTest::qWaitForWindowExposed(w));
    QCOMPARE(w->height(), 34);                               // compact: 32 + the accent line
    // Clock/media/battery updates must preserve the layout and the SIM delegates.
    QPointer<QQuickItem> clockItem = findVisual(w->contentItem(), "panelItem-clock");
    QPointer<QQuickItem> signalItem = findVisual(w->contentItem(), "panelSignal-1");
    QVERIFY(clockItem && signalItem);
    state["clock"] = "12:34";
    state["power"] = "74%";
    panel.set(state);
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(clockItem && signalItem);
    QCOMPARE(findVisual(w->contentItem(), "panelItem-clock"), clockItem.data());
    QCOMPARE(findVisual(w->contentItem(), "panelSignal-1"), signalItem.data());
    // now playing: a long title (elided at 40 %), paused, then gone — no binding loop on the
    // way (the panel's warnings fail this test)
    state["media"] = QVariantMap{{"title", QString("A very long track title ").repeated(6)}, {"artist", "Someone"}, {"playing", true}};
    panel.set(state);
    QTest::qWait(50);
    state["media"] = QVariantMap{{"title", "Short"}, {"playing", false}};
    panel.set(state);
    QTest::qWait(50);
    state["media"] = QVariantMap{};
    panel.set(state);
    QTest::qWait(50);
    // A real signal update must still reach the existing panel's signal component.
    auto signal = state["signal"].toMap();
    signal["airplane"] = true;
    state["signal"] = signal;
    panel.set(state);
    QTRY_VERIFY(!findVisual(w->contentItem(), "panelSignal-1"));
    signal["airplane"] = false;
    state["signal"] = signal;
    panel.set(state);
    QTRY_VERIFY(findVisual(w->contentItem(), "panelSignal-1"));
    // Wi-Fi beside the SIMs while connected; gone when it is not
    QVERIFY(!findVisual(w->contentItem(), "panelWifi")->isVisible());
    state["wifi"] = QVariantMap{{"connected", true}, {"signal", 85}, {"ssid", "Base"}, {"limited", false}};
    panel.set(state);
    QTRY_VERIFY(findVisual(w->contentItem(), "panelWifi")->isVisible());
    QVERIFY(findVisual(w->contentItem(), "panelWifi")->width() > 10);
    // the hotspot: its mark while it serves (the VPN mode beside it)
    QVERIFY(!findVisual(w->contentItem(), "panelHotspot")->isVisible());
    state["hotspot"] = QVariantMap{{"state", "on"}, {"vpn", true}, {"clients", 2}};
    panel.set(state);
    QTRY_VERIFY(findVisual(w->contentItem(), "panelHotspot")->isVisible());
    state["hotspot"] = QVariantMap{{"state", "off"}, {"vpn", true}, {"clients", -1}};
    panel.set(state);
    QTRY_VERIFY(!findVisual(w->contentItem(), "panelHotspot")->isVisible());
    state["hotspot"] = QVariantMap{{"state", "on"}, {"vpn", true}, {"clients", 2}};
    panel.set(state);
    // Bluetooth while a device is connected, a battery for each that reports one; privacy marks
    QVERIFY(!findVisual(w->contentItem(), "panelBluetooth")->isVisible());
    QVERIFY(!findVisual(w->contentItem(), "panelPrivacy")->isVisible());
    state["bluetooth"] = QVariantList{QVariantMap{{"name", "Buds"}, {"battery", 70}, {"kind", "audio"}},
                                      QVariantMap{{"name", "Watch"}, {"battery", 12}, {"kind", "other"}}};
    state["privacy"] = QVariantMap{{"camera", true}, {"gnss", true}};
    panel.set(state);
    QTRY_VERIFY(findVisual(w->contentItem(), "panelBluetooth")->isVisible());
    QVERIFY(findVisual(w->contentItem(), "panelCamera")->isVisible());
    QVERIFY(findVisual(w->contentItem(), "panelGnss")->isVisible());
    const auto capture = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR");
    if (!capture.isEmpty()) { QDir().mkpath(capture); QTest::qWait(200); QVERIFY(w->grabWindow().save(capture + "/panel-bar.png")); }
    // the bell (next to the battery on the right): a tap → the shade
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, QPoint(w->width() - 60, 16));
    QTRY_COMPARE(panel.sent.value(0), QString("shade"));
    panel.sent.clear();
    QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, QPoint(w->width() - 20, 16));   // the battery / deck
    QTRY_COMPARE(panel.sent.value(0), QString("controls"));
    w->close();
  }

  // Settings search reaches single settings: typing on the sections list searches, ↵ opens
  // the first match ("night" → Appearance, where the modes are)
  // The command line end to end: "timer 1" is an action at the top of the results, ↵ starts it
  void commandLine() {
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", home.filePath("config").toUtf8());
    qputenv("XDG_STATE_HOME", home.filePath("state").toUtf8());
    Shell s;
    s.setLanguage("en");
    s.setQuery("timer 1");
    QVERIFY(!s.results().isEmpty());
    const auto first = s.results().first().toMap();
    QCOMPARE(first["kind"].toString(), QString("command"));
    QCOMPARE(first["name"].toString(), QString("Timer for 1:00"));
    s.launchResult(0);
    QVERIFY(s.alarmClock()->timerEnds() > 0);
    QVERIFY(s.query().isEmpty());                         // done: the search line goes
    s.alarmClock()->cancelTimer();
    s.setQuery("2+2*3");
    QCOMPARE(s.results().first().toMap()["name"].toString(), QString("= 8"));
    const auto capture = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR");
    if (!capture.isEmpty()) {
      s.setLanguage("ru"); s.setTexture(false); s.setMotion(false);
      QQmlApplicationEngine engine;
      engine.rootContext()->setContextProperty("Shell", &s);
      engine.load(QUrl("qrc:/qml/Main.qml"));
      auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
      w->resize(720, 720); QVERIFY(QTest::qWaitForWindowExposed(w));
      s.setQuery("таймер 5м");
      QTest::qWait(300);
      QDir().mkpath(capture);
      QVERIFY(w->grabWindow().save(capture + "/command-line.png"));
      w->close();
    }
    s.setQuery("");
  }

  void settingsSearch() {
    Shell s;
    s.setTexture(false); s.setMotion(false); s.setLanguage("en"); s.setPage("settings");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w); QVERIFY(QTest::qWaitForWindowExposed(w));
    auto *root = w->findChild<QObject *>("settingsRoot");
    QTRY_VERIFY(root);
    for (auto key : {Qt::Key_N, Qt::Key_I, Qt::Key_G, Qt::Key_H, Qt::Key_T}) QTest::keyClick(w, key);
    auto *search = findVisual(w->contentItem(), "settingsSearch");
    QVERIFY(search);
    QTRY_COMPARE(search->property("text").toString(), QString("night"));
    QTest::keyClick(w, Qt::Key_Return);
    QTRY_COMPARE(root->property("section").toString(), QString("appearance"));
    w->close();
  }

  void banner() {
    Shell s;
    s.setTexture(false); s.setMotion(false);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Banner.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w); w->resize(704, 104);
    auto *notes = qobject_cast<Notifications *>(s.notifications());
    notes->clear(); notes->setQuiet(false);
    QTemporaryDir dir;
    QImage shot(64, 64, QImage::Format_RGB32); shot.fill(Qt::red);
    QVERIFY(shot.save(dir.filePath("shot.png")));
    const uint shotId = notes->Notify("niri", 0, dir.filePath("shot.png"), "Screenshot captured", "You can paste the image", {}, {}, 0);
    QTRY_VERIFY(w->isVisible());
    QVERIFY(QTest::qWaitForWindowExposed(w));
    w->resize(704, 104);
    QTest::qWait(100);
    QCOMPARE(notes->bannerItem()["image"].toString(), QUrl::fromLocalFile(dir.filePath("shot.png")).toString());
    auto *card = findVisual(w->contentItem(), "bannerCard");
    QVERIFY(card);
    auto drag = [&](QPoint by) {
      const QPoint from = card->mapToScene(card->boundingRect().center()).toPoint();
      QTest::mousePress(w, Qt::LeftButton, Qt::NoModifier, from);
      for (int i = 1; i <= 10; ++i) { QTest::mouseMove(w, from + by * i / 10); QTest::qWait(10); }
      QTest::mouseRelease(w, Qt::LeftButton, Qt::NoModifier, from + by);
    };
    drag(QPoint(300, 0));                                    // sideways: dismissed
    QTRY_VERIFY(!w->isVisible());
    QVERIFY(std::none_of(notes->history().begin(), notes->history().end(),
                         [&](const QVariant &v) { return v.toMap()["id"].toUInt() == shotId && v.toMap()["active"].toBool(); }));
    const uint keep = notes->Notify("Test app", 0, {}, "Keep me", "body", {}, {}, 0);
    QTRY_VERIFY(w->isVisible());
    QVERIFY(QTest::qWaitForWindowExposed(w));
    QTest::qWait(100);
    drag(QPoint(0, -60));                                    // up: put away, still in the shade
    QTRY_VERIFY(!w->isVisible());
    QVERIFY(notes->bannerItem().isEmpty());
    QCOMPARE(notes->history().first().toMap()["id"].toUInt(), keep);
    notes->clear();
  }

  void clockPage() {
    QTemporaryDir home;
    qputenv("XDG_CONFIG_HOME", home.filePath("config").toUtf8());
    qputenv("XDG_STATE_HOME", home.filePath("state").toUtf8());
    Shell s;
    s.setTexture(false); s.setMotion(false); s.setLogicalSize(720); s.setLanguage("ru");
    s.alarmClock()->start(false);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w); w->resize(720, 720); QVERIFY(QTest::qWaitForWindowExposed(w));
    auto capture = [w](const QString &name) {
      const auto path = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR");
      if (path.isEmpty()) return;
      QDir().mkpath(path); QTest::qWait(150);
      QVERIFY(w->grabWindow().save(path + '/' + name + ".png"));
    };
    auto click = [w](QQuickItem *item) {
      QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier, item->mapToScene(item->boundingRect().center()).toPoint());
    };
    s.openTask("clock");
    QTRY_COMPARE(s.page(), QString("clock"));
    auto *clockPage = findVisual(w->contentItem(), "clockPage");
    QVERIFY(clockPage);
    // A stopped stopwatch / paused timer has no display polling. Running readouts
    // still refresh and catch up from real time after hiding the window.
    clockPage->setProperty("section", 2);
    const auto stopped = clockPage->property("now").toDouble();
    QTest::qWait(300);
    QCOMPARE(clockPage->property("now").toDouble(), stopped);
    auto *stopwatch = findVisual(w->contentItem(), "stopwatch");
    QVERIFY(stopwatch);
    const double started = QDateTime::currentMSecsSinceEpoch() - 2000;
    stopwatch->setProperty("started", started);
    QTRY_VERIFY(stopwatch->property("elapsed").toDouble() >= 2000);
    w->hide();
    QTest::qWait(50);
    const auto hidden = clockPage->property("now").toDouble();
    QTest::qWait(300);
    QCOMPARE(clockPage->property("now").toDouble(), hidden);
    w->show();
    QVERIFY(QTest::qWaitForWindowExposed(w));
    QTRY_VERIFY(clockPage->property("now").toDouble() >= hidden + 300);
    QCOMPARE(stopwatch->property("started").toDouble(), started);
    stopwatch->setProperty("started", 0);
    clockPage->setProperty("section", 1);
    s.alarmClock()->startTimer(60);
    const auto counting = clockPage->property("now").toDouble();
    QTRY_VERIFY(clockPage->property("now").toDouble() > counting);
    s.alarmClock()->pauseTimer();
    const auto paused = clockPage->property("now").toDouble();
    QTest::qWait(300);
    QCOMPARE(clockPage->property("now").toDouble(), paused);
    s.alarmClock()->cancelTimer();
    clockPage->setProperty("section", 0);
    auto *add = findVisual(w->contentItem(), "addAlarm");
    QTRY_VERIFY(add);
    click(add);
    auto *time = findVisual(w->contentItem(), "alarmTime");
    QTRY_VERIFY(time && time->hasActiveFocus());
    for (auto key : {Qt::Key_7, Qt::Key_3, Qt::Key_0}) QTest::keyClick(w, key);
    QTest::keyClick(w, Qt::Key_Return);
    QTRY_COMPARE(s.alarmClock()->alarms().size(), 1);
    QCOMPARE(s.alarmClock()->alarms()[0].toMap()["time"].toString(), QString("07:30"));
    QTRY_VERIFY(findVisual(w->contentItem(), "alarmToggle-0"));
    capture("clock-720-ru");
    s.alarmClock()->test();
    auto *screen = w->findChild<QObject *>("alarmScreen");
    QVERIFY(screen);
    QTRY_VERIFY(screen->property("opened").toBool());
    capture("alarm-720-ru");
    auto *snooze = findVisual(w->contentItem(), "alarmSnooze");
    QVERIFY(snooze);
    click(snooze);
    QTRY_VERIFY(!screen->property("opened").toBool());
    QVERIFY(s.alarmClock()->ringing().isEmpty());
    s.alarmClock()->cancelTimer();
    w->close();
  }

  void powerMenu() {
    Shell s;
    s.setTexture(false); s.setMotion(false); s.setLogicalSize(480);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w); QVERIFY(QTest::qWaitForWindowExposed(w));
    QVERIFY(QMetaObject::invokeMethod(s.powerManager(), "openMenu"));
    auto *menu = w->findChild<QObject *>("powerMenu"); QVERIFY(menu);
    QTRY_VERIFY(menu->property("opened").toBool());
    QVERIFY(s.navigationBlocked());
    // not the phone session: lock and screen off only, no restart or power off
    QTRY_VERIFY(findVisual(w->contentItem(), "power-lock"));
    QVERIFY(!findVisual(w->contentItem(), "power-reboot")->isVisible());
    s.goBack();                                         // ◁ closes it, like Escape
    QTRY_VERIFY(!menu->property("opened").toBool());
    w->close();
  }

  // Lock & fingerprint: the methods, the PIN form's checks, the fingerprint part without a sensor
  void securitySection() {
    QTemporaryDir pam;
    qputenv("FIELD_SIGNAL_PAM_DIR", pam.path().toUtf8());       // no PAM at all: nothing real is touched
    Shell s;
    s.setLanguage("ru"); s.setPage("settings");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w); w->resize(720, 720); QVERIFY(QTest::qWaitForWindowExposed(w));
    auto *root = findVisual(w->contentItem(), "settingsRoot"); QVERIFY(root);
    QVERIFY(QMetaObject::invokeMethod(root, "navigate", Q_ARG(QVariant, "security")));
    QTRY_VERIFY(findVisual(w->contentItem(), "lock-pin"));
    QVERIFY(findVisual(w->contentItem(), "lock-none")->isVisible());
    // no sensor here: no add button, the reason instead
    QVERIFY(!findVisual(w->contentItem(), "fpAdd") || !findVisual(w->contentItem(), "fpAdd")->isVisible());
    // PIN with no lock yet: switched on with the PIN the account has (no new PIN asked)
    QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "lock-pin"), "clicked"));
    QTRY_VERIFY(findVisual(w->contentItem(), "pinCurrent"));
    QVERIFY(!findVisual(w->contentItem(), "pinNew")->isVisible());
    QVERIFY(QMetaObject::invokeMethod(root, "back"));
    QTRY_VERIFY(findVisual(w->contentItem(), "pinChangeButton"));
    // a new PIN is its own button
    QVERIFY(QMetaObject::invokeMethod(findVisual(w->contentItem(), "pinChangeButton"), "clicked"));
    QTRY_VERIFY(findVisual(w->contentItem(), "pinNew") && findVisual(w->contentItem(), "pinNew")->isVisible());
    auto *fresh = findVisual(w->contentItem(), "pinNew");
    auto *again = findVisual(w->contentItem(), "pinAgain");
    auto *apply = findVisual(w->contentItem(), "pinApply");
    // Titan letters type digits; two different PINs cannot be applied
    fresh->setProperty("text", "wer");
    QVERIFY(QMetaObject::invokeMethod(fresh, "textEdited"));
    QCOMPARE(fresh->property("text").toString(), QString("123"));
    fresh->setProperty("text", "1234"); again->setProperty("text", "1235");
    QVERIFY(!apply->property("enabled").toBool());
    again->setProperty("text", "1234");
    QVERIFY(!apply->property("enabled").toBool());                 // no passwd service: cannot change
    QVERIFY(QMetaObject::invokeMethod(root, "back"));
    QTRY_VERIFY(findVisual(w->contentItem(), "lock-pin"));
    // the print as the enrollment fills it, in two looks (captures on request only)
    if (const auto path = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR"); !path.isEmpty()) {
      QDir().mkpath(path);
      QTest::qWait(300);
      QVERIFY(w->grabWindow().save(path + "/security-ru.png"));
      QQmlComponent art(&engine, QUrl("qrc:/qml/FingerprintArt.qml"));
      for (const auto &look : {"everyday", "terminal", "sun"}) {
        s.applyLook(look);
        for (const auto &[progress, mode] : {std::pair{0.0, "waiting"}, {0.45, "waiting"}, {1.0, "done"}}) {
          QQuickWindow frame;
          frame.resize(240, 260);
          frame.setColor(QColor(s.theme()["bg"].toString()));
          auto *item = qobject_cast<QQuickItem *>(art.create(engine.rootContext()));
          QVERIFY2(item, qPrintable(art.errorString()));
          item->setParentItem(frame.contentItem());
          item->setProperty("width", 220); item->setProperty("height", 240);
          item->setProperty("x", 10); item->setProperty("y", 10);
          item->setProperty("progress", progress);
          item->setProperty("mode", mode);
          frame.show();
          QVERIFY(QTest::qWaitForWindowExposed(&frame));
          QTest::qWait(150);
          QVERIFY(frame.grabWindow().save(path + QString("/fp-%1-%2.png").arg(look).arg(int(progress * 100))));
          delete item;
        }
      }
    }
    w->close();
    qunsetenv("FIELD_SIGNAL_PAM_DIR");
  }

  void panelSection() {
    Shell s;
    s.resetPanel();
    s.setStyle("hardline"); s.setPalette("phosphor"); s.setLanguage("ru");
    s.setLogicalSize(480); s.setTextScale(1.2); s.setTexture(false); s.setMotion(false); s.setPage("settings");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w); w->resize(960, 960); QVERIFY(QTest::qWaitForWindowExposed(w));
    // holding the panel opens this section
    QVERIFY(s.activatePanel("configure"));
    auto *root = findVisual(w->contentItem(), "settingsRoot"); QVERIFY(root);
    QTRY_COMPARE(root->property("section").toString(), QString("panel"));
    auto click = [w](const char *name) {
      auto *item = findVisual(w->contentItem(), name);
      QVERIFY2(item, name);
      QVERIFY(QMetaObject::invokeMethod(item, "clicked"));
    };
    QTRY_VERIFY(findVisual(w->contentItem(), "panel-signal-hidden"));
    QVERIFY(!findVisual(w->contentItem(), "panel-home-hidden"));   // navigation is not on the panel
    click("panel-signal-hidden");
    click("panel-clock-right");
    click("panel-height-normal");
    click("panel-date");
    s.setPanelItem("settings", "left");               // not a panel item: ignored
    auto layout = s.panelLayout();
    QCOMPARE(layout["left"].toStringList(), QStringList({"media"}));
    QCOMPARE(layout["right"].toStringList(), QStringList({"tray", "notifications", "battery", "clock"}));   // the tray leads by default
    QCOMPARE(layout["hidden"].toStringList(), QStringList({"signal"}));
    QCOMPARE(layout["height"].toString(), QString("normal"));
    QVERIFY(layout["date"].toBool());
    // the edges are switched on their own (Settings → Gestures & shade)
    s.setPanelOption("edgeBack", false);
    QVERIFY(!s.panelLayout()["edgeBack"].toBool());
    QVERIFY(s.panelLayout()["edgeHome"].toBool());
    QVERIFY(s.panelLayout()["gestures"].toBool());
    s.setPanelOption("edgeBack", true);
    s.movePanelItem("clock", -1);
    QCOMPARE(s.panelLayout()["right"].toStringList().indexOf("clock"), 2);
    QCOMPARE(s.panelStatus()["layout"].toMap()["hidden"].toStringList(), QStringList({"signal"}));
    QVERIFY(!s.panelStatus()["date"].toString().isEmpty());
    // titan-keyboard's strip up: the panel learns it (the bottom edge steps aside for it)
    QVERIFY(!s.panelStatus()["keyboardBar"].toBool());
    s.titan()->receive(R"({"kbd": {"shift": "off", "sym": 0, "field": true, "bar": true}})");
    QVERIFY(s.panelStatus()["keyboardBar"].toBool());
    s.titan()->receive(R"({"kbd": {"shift": "off", "sym": 0, "field": false, "bar": false}})");
    QVERIFY(!s.panelStatus()["keyboardBar"].toBool());
    if (const auto path = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR"); !path.isEmpty()) {
      QDir().mkpath(path); QTest::qWait(100);
      QVERIFY(w->grabWindow().save(path + "/settings-panel-480-ru.png"));
    }
    {
      Shell reloaded;                                  // persisted
      QCOMPARE(reloaded.panelLayout()["hidden"].toStringList(), QStringList({"signal"}));
    }
    click("panel-reset");
    QCOMPARE(s.panelLayout()["left"].toStringList(), QStringList({"clock", "media"}));
    QCOMPARE(s.panelLayout()["height"].toString(), QString("compact"));
    w->close();
  }

  // Network as other desktops have it: a saved network's own page (live details, a change
  // applied, its password), 802.1X with its own form, the proxy, WireGuard by hand
  void networkPage() {
    QTemporaryDir tools;
    for (const auto &name : {"nmcli", "pactl", "niri"}) {
      QVERIFY(QFile::copy(QStringLiteral(SETTINGS_FIXTURE), tools.filePath(name)));
      QVERIFY(QFile::setPermissions(tools.filePath(name), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    }
    Shell s(nullptr, tools.path());
    s.setLanguage("ru"); s.setLogicalSize(480); s.setTexture(false); s.setMotion(false); s.setPage("settings");
    auto *devices = qobject_cast<Devices *>(s.devices());
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    QVERIFY(w); w->resize(720, 960); QVERIFY(QTest::qWaitForWindowExposed(w));
    auto capture = [w](const QString &name) {
      const auto path = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR");
      if (path.isEmpty()) return;
      QDir().mkpath(path); QTest::qWait(150);
      QVERIFY(w->grabWindow().save(path + "/network-" + name + ".png"));
    };
    auto requests = [&tools]() {
      QFile log(tools.filePath("requests.jsonl"));
      return log.open(QIODevice::ReadOnly) ? QString::fromUtf8(log.readAll()) : QString();
    };
    auto click = [](QObject *button) { QVERIFY(button); QVERIFY(QMetaObject::invokeMethod(button, "clicked")); };
    auto *root = findVisual(w->contentItem(), "settingsRoot"); QVERIFY(root);
    QVERIFY(QMetaObject::invokeMethod(root, "navigate", Q_ARG(QVariant, "network")));
    QTRY_VERIFY(!devices->data()["network"].toMap()["loading"].toBool());
    // the list: the connected network, a saved mark once its SSID is known, the company network
    QTRY_VERIFY(findVisual(w->contentItem(), "wifi-Lab:deck"));
    QTRY_VERIFY(findVisual(w->contentItem(), "wifi-Campus"));
    QTRY_VERIFY(devices->data()["network"].toMap()["networks"].toList().value(0).toMap()["saved"].toString().startsWith("3333"));
    capture("list");
    // 802.1X: its own form, not the editor of NetworkManager
    click(findVisual(w->contentItem(), "wifi-Campus"));
    QTRY_VERIFY(findVisual(w->contentItem(), "enterprise-ssid"));
    QCOMPARE(findVisual(w->contentItem(), "enterprise-ssid")->property("text").toString(), QString("Campus"));
    capture("enterprise");
    QVERIFY(QMetaObject::invokeMethod(root, "back"));
    // a saved network in full
    QTRY_VERIFY(findVisual(w->contentItem(), "profile-33333333-3333-4333-8333-333333333333"));
    click(findVisual(w->contentItem(), "profile-33333333-3333-4333-8333-333333333333"));
    QTRY_VERIFY(findVisual(w->contentItem(), "networkLive"));
    QTRY_VERIFY(findVisual(w->contentItem(), "networkLive")->property("text").toString().contains("192.168.1.20/24"));
    QTRY_VERIFY(findVisual(w->contentItem(), "networkLive")->property("text").toString().contains("AA:BB:CC:00:11:22"));
    capture("details");
    click(findVisual(w->contentItem(), "networkReveal"));
    QTRY_COMPARE(findVisual(w->contentItem(), "networkSecret")->property("text").toString(), QString("deck-password"));
    // a change: typed, saved, applied to the live link
    auto *dns = findVisual(w->contentItem(), "field-ipv4.dns"); QVERIFY(dns);
    dns->setProperty("text", "1.1.1.1");
    QVERIFY(QMetaObject::invokeMethod(dns, "textEdited"));
    click(findVisual(w->contentItem(), "neverDefault"));
    click(findVisual(w->contentItem(), "profileSave"));
    QTRY_VERIFY(requests().contains("\"ipv4.dns\", \"1.1.1.1\""));
    QVERIFY(requests().contains("\"ipv4.never-default\", \"yes\""));
    QTRY_VERIFY(requests().contains("\"reapply\", \"wlan0\""));
    QVERIFY(QMetaObject::invokeMethod(root, "back"));
    // the proxy page
    click(findVisual(w->contentItem(), "proxyOpen"));
    QTRY_VERIFY(findVisual(w->contentItem(), "proxy-manual"));
    click(findVisual(w->contentItem(), "proxy-manual"));
    QTRY_VERIFY(findVisual(w->contentItem(), "proxy-host-http"));
    capture("proxy");
    QVERIFY(QMetaObject::invokeMethod(root, "back"));
    // VPN: WireGuard by hand
    QVERIFY(QMetaObject::invokeMethod(root, "navigate", Q_ARG(QVariant, "vpn")));
    QTRY_VERIFY(findVisual(w->contentItem(), "wireguardAdd"));
    click(findVisual(w->contentItem(), "wireguardAdd"));
    QTRY_VERIFY(findVisual(w->contentItem(), "wireguardSave"));
    capture("wireguard");
    w->close();
  }

  // The call screen opens full size without a QML problem; the answer slider answers to the
  // left and declines to the right past 60 %, and springs back short of it
  void callScreen() {
    Shell s;
    s.setLanguage("ru"); s.setLogicalSize(480); s.setTexture(false); s.setMotion(false);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
    QVERIFY(w); w->resize(720, 720); QVERIFY(QTest::qWaitForWindowExposed(w));
    auto *screen = w->findChild<QObject *>("callScreen");
    QVERIFY(screen);
    QVERIFY(QMetaObject::invokeMethod(screen, "open"));
    QTRY_VERIFY(screen->property("opened").toBool());
    auto *hangup = findVisual(w->contentItem(), "callHangup");
    QVERIFY(hangup);
    auto *viewport = findVisual(w->contentItem(), "callName");
    QVERIFY(viewport);
    // full size: the popup covers the shell's view
    QVERIFY(screen->property("width").toReal() > 400 && screen->property("height").toReal() > 400);
    screen->setProperty("sheet", "keypad");
    QTRY_VERIFY(findVisual(w->contentItem(), "dtmf-5") && findVisual(w->contentItem(), "dtmf-5")->isVisible());
    if (const auto path = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR"); !path.isEmpty()) {
      QDir().mkpath(path); QTest::qWait(200);
      QVERIFY(w->grabWindow().save(path + "/call-talking.png"));
    }
    QVERIFY(QMetaObject::invokeMethod(screen, "close"));
    // the slider on its own
    QQmlComponent component(&engine);
    component.setData("import QtQuick\nItem { width: 400; height: 100; property int answers: 0; property int declines: 0;"
                      " SwipeAnswer { objectName: 's'; width: 400; onAnswered: parent.answers++; onDeclined: parent.declines++ } }",
                      QUrl("qrc:/qml/SwipeTest.qml"));
    std::unique_ptr<QObject> holder(component.create());
    QVERIFY2(holder, qPrintable(component.errorString()));
    auto *swipe = holder->findChild<QObject *>("s");
    QVERIFY(swipe);
    const qreal reach = swipe->property("reach").toReal();
    QVERIFY(reach > 50);
    swipe->setProperty("offset", -reach * 0.4);          // short of it: back, nothing done
    QVERIFY(QMetaObject::invokeMethod(swipe, "release"));
    QCOMPARE(holder->property("answers").toInt() + holder->property("declines").toInt(), 0);
    swipe->setProperty("offset", -reach * 0.7);          // left: answered
    QVERIFY(QMetaObject::invokeMethod(swipe, "release"));
    QCOMPARE(holder->property("answers").toInt(), 1);
    swipe->setProperty("offset", reach * 0.9);           // right: declined
    QVERIFY(QMetaObject::invokeMethod(swipe, "release"));
    QCOMPARE(holder->property("declines").toInt(), 1);
    w->close();
  }

  void settingsFormsWithFixtures() {
    QTemporaryDir tools;
    for (const auto &name : {"nmcli", "pactl", "niri"}) {
      QVERIFY(QFile::copy(QStringLiteral(SETTINGS_FIXTURE), tools.filePath(name)));
      QVERIFY(QFile::setPermissions(tools.filePath(name), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    }
    Shell s(nullptr, tools.path());
    s.setStyle("hardline"); s.setPalette("phosphor"); s.setLanguage("ru");
    s.setLogicalSize(480); s.setTextScale(1.2); s.setTexture(false); s.setMotion(false); s.setPage("settings");
    auto *devices = qobject_cast<Devices *>(s.devices());
    QVERIFY(devices);
    devices->refresh("network");
    QTRY_VERIFY(!devices->data()["network"].toMap()["loading"].toBool());
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w); w->resize(960, 960); QVERIFY(QTest::qWaitForWindowExposed(w));
    auto capture = [w](const QString &name) {
      auto path = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_CAPTURE_DIR");
      if (path.isEmpty()) return;
      QDir().mkpath(path); QTest::qWait(100);
      QVERIFY(w->grabWindow().save(path + '/' + name + ".png"));
    };
    auto *root = findVisual(w->contentItem(), "settingsRoot"); QVERIFY(root);
    capture("settings-480-ru");
    // Network and Bluetooth both expose a devices list with different schemas.
    // Switching pages must never feed the previous section's rows to the new one.
    for (const auto &section : {"network", "bluetooth", "network", "vpn", "audio"}) {
      QVERIFY(QMetaObject::invokeMethod(root, "navigate", Q_ARG(QVariant, section)));
      QTest::qWait(100);
      capture(QString(section) + "-fixture-480-ru");
    }
    // a playing program and its output: as the system, or bound to a device (kept in the data)
    QTRY_VERIFY(findVisual(w->contentItem(), "appOutput-mpv"));
    devices->setAudioRoute("mpv", "test-device");
    QTRY_COMPARE(devices->data()["audio"].toMap()["routes"].toList().value(0).toMap()["sink"].toString(), "test-device");
    QTRY_COMPARE(findVisual(w->contentItem(), "appOutput-mpv")->property("currentIndex").toInt(), 1);
    if (auto *scroll = findVisual(w->contentItem(), "deviceScroll")) {
      auto *flick = scroll->property("contentItem").value<QQuickItem *>();
      flick->setProperty("contentY", flick->property("contentHeight").toReal() - flick->height());
    }
    capture("audio-route-fixture-480-ru");
    devices->setAudioRoute("mpv", "");
    QTRY_VERIFY(devices->data()["audio"].toMap()["routes"].toList().isEmpty());
    QVERIFY(QMetaObject::invokeMethod(root, "navigate", Q_ARG(QVariant, "network")));
    const QVariantList fields{
      QVariantMap{{"key", "ssid"}, {"label", "SSID"}, {"value", "Lab:deck"}},
      QVariantMap{{"key", "security"}, {"label", s.trKey("security")}, {"kind", "choice"}, {"value", "wpa-psk"},
                  {"choices", QVariantList{QVariantMap{{"label", "WPA2"}, {"value", "wpa-psk"}}, QVariantMap{{"label", "WPA3"}, {"value", "sae"}}}}},
      QVariantMap{{"key", "password"}, {"label", s.trKey("password")}, {"secret", true}},
      QVariantMap{{"key", "remember"}, {"label", s.trKey("rememberNetwork")}, {"kind", "toggle"}, {"value", true}}};
    const QVariantMap wifiArguments{{"device", "wlan0"}};
    QVERIFY(QMetaObject::invokeMethod(root, "ask", Q_ARG(QVariant, "wifiConnect"), Q_ARG(QVariant, wifiArguments),
      Q_ARG(QVariant, "connectWifi"), Q_ARG(QVariant, "wifiPasswordHint"), Q_ARG(QVariant, fields), Q_ARG(QVariant, false)));
    auto *editor = w->findChild<QObject *>("settingsEditor"); QVERIFY(editor);
    QTRY_VERIFY(editor->property("opened").toBool());
    QVERIFY(s.navigationBlocked());
    auto *password = findVisual(w->contentItem(), "setting-input-password"); QVERIFY(password);
    QCOMPARE(password->property("echoMode").toInt(), 2); // TextInput.Password
    // a physical keyboard types at once: the first empty field has the focus, ↵ submits from it
    QTRY_VERIFY(password->property("activeFocus").toBool());
    QTest::keyClick(w, Qt::Key_A); QTest::keyClick(w, Qt::Key_B);
    QCOMPARE(editor->property("values").toMap()["password"].toString(), "ab");
    QTest::keyClick(w, Qt::Key_Return);
    QCOMPARE(devices->message(), "settingsInvalidInput");   // too short for WPA: refused before any call
    devices->clearMessage();
    password->setProperty("text", "");
    QVERIFY(QMetaObject::invokeMethod(editor, "change", Q_ARG(QVariant, "password"), Q_ARG(QVariant, "")));
    // Invalid input stays in the form with a readable error and no host action.
    auto *submit = findVisual(w->contentItem(), "settingsSubmit"); QVERIFY(submit);
    QVERIFY(QMetaObject::invokeMethod(submit, "clicked"));
    QCOMPARE(devices->message(), "settingsInvalidInput");
    QVERIFY(editor->property("opened").toBool());
    devices->clearMessage();
    capture("wifi-form-480-ru");
    for (int size : {480, 576, 720}) {
      s.setLogicalSize(size); QTest::qWait(20);
      auto *apply = findVisual(w->contentItem(), "settingsSubmit"); QVERIFY(apply);
      QVERIFY(QRectF(0, 0, w->width(), w->height()).contains(apply->mapRectToScene(apply->boundingRect())));
    }
    QTest::keyClick(w, Qt::Key_F1); QCOMPARE(s.page(), "settings");
    QTest::keyClick(w, Qt::Key_Escape);
    QTRY_VERIFY(!editor->property("opened").toBool());
    QVERIFY(editor->property("values").toMap().isEmpty());
    QCOMPARE(root->property("section").toString(), "network");
    QTest::keyClick(w, Qt::Key_Escape);
    QVERIFY(root->property("section").toString().isEmpty());

    s.setLogicalSize(480);
    const QVariantMap profile{{"id", "33333333-3333-4333-8333-333333333333"}};
    QVERIFY(QMetaObject::invokeMethod(root, "confirm", Q_ARG(QVariant, "connectionDelete"),
      Q_ARG(QVariant, profile), Q_ARG(QVariant, "forget"), Q_ARG(QVariant, "forgetConnectionHint")));
    auto *confirmation = w->findChild<QObject *>("settingsConfirmation"); QVERIFY(confirmation);
    QTRY_VERIFY(confirmation->property("opened").toBool());
    QVERIFY(s.navigationBlocked());
    capture("forget-confirmation-480-ru");
    QTest::keyClick(w, Qt::Key_Escape);
    QTRY_VERIFY(!confirmation->property("opened").toBool());
    QFile log(tools.filePath("requests.jsonl")); QVERIFY(log.open(QIODevice::ReadOnly));
    QVERIFY(!log.readAll().contains("\"delete\""));

    devices->setCompositor("fixture-socket");
    QVERIFY(QMetaObject::invokeMethod(root, "navigate", Q_ARG(QVariant, "display")));
    QTRY_VERIFY(!devices->data()["display"].toMap()["loading"].toBool());
    capture("display-fixture-480-ru");
    devices->perform("outputChange", {{"id", "winit"}, {"setting", "transform"}, {"value", "90"}});
    auto *display = w->findChild<QObject *>("displayConfirmation"); QVERIFY(display);
    QTRY_VERIFY(display->property("opened").toBool());
    QVERIFY(s.navigationBlocked());
    capture("display-confirmation-480-ru");
    QTest::keyClick(w, Qt::Key_F1); QCOMPARE(s.page(), "settings");
    QTest::keyClick(w, Qt::Key_Escape);
    QTRY_VERIFY(devices->displayTrial().isEmpty() && !devices->busy());
    QTRY_VERIFY(!display->property("opened").toBool());
    QVERIFY(!s.navigationBlocked());
    QCOMPARE(root->property("section").toString(), "display");
    w->close();
  }

  void persistentPanelActions() {
    Shell s;
    s.setTexture(false); s.setMotion(false); s.setLanguage("ru");
    s.setPage("notes");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w); QVERIFY(QTest::qWaitForWindowExposed(w));
    auto *header = findVisual(w->contentItem(), "shellStatusBar"); QVERIFY(header);
    QVERIFY(header->isVisible());
    s.attachPanel(); s.attachPanel();
    QTRY_VERIFY(!header->isVisible());
    s.detachPanel(); QVERIFY(!header->isVisible());
    s.detachPanel(); QTRY_VERIFY(header->isVisible());
    s.attachPanel();

    QSignalSpy raised(&s, &Shell::raiseRequested);
    QVERIFY(!s.activatePanel("PowerOff")); // Only navigation actions belong here.
    QCOMPARE(raised.size(), 0);
    QVERIFY(s.activatePanel("controls"));
    auto *controls = w->findChild<QObject *>("fieldControls"); QVERIFY(controls);
    QTRY_VERIFY(controls->property("opened").toBool());
    QVERIFY(s.navigationBlocked());
    const int before = raised.size();
    for (const auto &action : {"home", "tasks", "settings", "notifications", "controls"}) {
      QVERIFY(s.activatePanel(action));
      QCOMPARE(s.page(), "notes");
      QVERIFY(controls->property("opened").toBool());
    }
    QCOMPARE(raised.size(), before + 5);
    QTest::keyClick(w, Qt::Key_Escape);
    QTRY_VERIFY(!s.navigationBlocked());
    QVERIFY(s.activatePanel("notifications"));
    QTRY_COMPARE(s.page(), "settings");
    auto *settings = findVisual(w->contentItem(), "settingsRoot"); QVERIFY(settings);
    QTRY_COMPARE(settings->property("section").toString(), "notifications");
    QVERIFY(s.activatePanel("tasks")); QCOMPARE(s.page(), "tasks");
    QVERIFY(s.activatePanel("home")); QCOMPARE(s.page(), "home");
    s.detachPanel(); QTRY_VERIFY(header->isVisible());
    w->close();
  }

  void mobileControlsAndLayout() {
    Shell s;
    s.setLanguage("ru");
    s.setStyle("hardline");
    s.setPalette("phosphor");
    s.setMotion(false);
    s.setTexture(false);
    s.setTextScale(1.2);
    s.setLogicalSize(480);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &s);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(w);
    w->resize(960, 960);
    QVERIFY(QTest::qWaitForWindowExposed(w));
    auto click = [w](QQuickItem *item) {
      // Loader items can have widths before ColumnLayout finishes positioning.
      // Wait for the rendered layout before mapping a physical tap.
      QSignalSpy frame(w, &QQuickWindow::frameSwapped);
      w->update();
      QVERIFY(frame.wait(1000));
      QTest::mouseClick(w, Qt::LeftButton, Qt::NoModifier,
                       item->mapToScene(item->boundingRect().center()).toPoint());
    };
    auto capture = [w](const QString &name) {
      const auto path = qEnvironmentVariable("FIELD_SIGNAL_CAPTURE_DIR");
      if (!path.isEmpty()) {
        QDir().mkpath(path);
        QTest::qWait(100);
        QVERIFY(w->grabWindow().save(path + '/' + name + ".png"));
      }
    };

    for (int size : {480, 576, 720}) {
      s.setLogicalSize(size);
      QCoreApplication::processEvents();
      auto *grid = w->findChild<QQuickItem *>("favoriteGrid");
      QVERIFY(grid);
      QCOMPARE(grid->property("columns").toInt(), 6);          // the dock: one row at every size
      for (int slot = 0; slot < 6; ++slot) {
        auto *favorite = findVisual(w->contentItem(), "favorite-" + QString::number(slot));
        QVERIFY(favorite);
        QVERIFY(favorite->width() >= 44);
        QVERIFY(favorite->height() >= 44);
        QVERIFY(favorite->y() + favorite->height() <= grid->height() + 1);
      }
      for (const auto &name : {"nav-home", "nav-tasks", "nav-settings", "openFieldControls"}) {
        auto *button = findVisual(w->contentItem(), name);
        QVERIFY(button);
        QVERIFY(button->width() >= 44);
        QVERIFY(button->height() >= 44);
      }
      QTest::keyClick(w, Qt::Key_F4);
      auto *panel = w->findChild<QObject *>("fieldControls");
      QVERIFY(panel);
      QTRY_VERIFY(panel->property("opened").toBool());
      auto *close = findVisual(w->contentItem(), "closeFieldControls");
      QVERIFY(close);
      const auto bounds = close->mapRectToScene(close->boundingRect());
      const auto *nav = findVisual(w->contentItem(), "nav-home");
      QVERIFY(qAbs(bounds.width() - nav->mapRectToScene(nav->boundingRect()).width()) < 0.01);
      QVERIFY(QRectF(0, 0, w->width(), w->height()).contains(bounds));
      QTest::keyClick(w, Qt::Key_Escape);
      QTRY_VERIFY(!panel->property("opened").toBool());
    }
    s.setLogicalSize(480);
    QCoreApplication::processEvents();
    capture("home-480-ru");
    // Arrows switch the home channels (main, system, programs, log); typing searches.
    auto *channels = findVisual(w->contentItem(), "channels"); QVERIFY(channels);
    QTest::keyClick(w, Qt::Key_Right);
    QTRY_COMPARE(channels->property("currentIndex").toInt(), 1);
    QTest::keyClick(w, Qt::Key_Right);
    QTRY_COMPARE(channels->property("currentIndex").toInt(), 2);
    QTRY_VERIFY(findVisual(w->contentItem(), "programs"));
    capture("home-programs-480-ru");
    QTest::keyClick(w, Qt::Key_Left);
    QTest::keyClick(w, Qt::Key_Left);
    QTRY_COMPARE(channels->property("currentIndex").toInt(), 0);
    s.openTask("notes");
    s.setNote("Draft stays in place");
    auto *editor = w->findChild<QQuickItem *>("noteEditor");
    QVERIFY(editor);
    editor->forceActiveFocus();
    QTest::keyClick(w, Qt::Key_F4);
    auto *panel = w->findChild<QObject *>("fieldControls");
    QVERIFY(panel);
    QTRY_VERIFY(panel->property("opened").toBool());
    QVERIFY(s.navigationBlocked());
    QTest::keyClick(w, Qt::Key_F1);
    QTest::keyClick(w, Qt::Key_Tab, Qt::ControlModifier);
    QTest::keyClick(w, Qt::Key_2, Qt::ControlModifier);
    QCOMPARE(s.page(), "notes");
    auto *signal = findVisual(w->contentItem(), "signalMode");
    QVERIFY(signal);
    click(signal);
    QVERIFY(s.motion());
    QVERIFY(s.texture());
    auto *texture = findVisual(w->contentItem(), "quickTexture");
    QVERIFY(texture);
    click(texture);
    QVERIFY(!s.texture());
    QVERIFY(!panel->property("everyday").toBool());
    QVERIFY(!panel->property("signal").toBool());
    auto *everyday = findVisual(w->contentItem(), "everydayMode");
    QVERIFY(everyday);
    click(everyday);
    QVERIFY(!s.motion());
    QVERIFY(!s.texture());
    QCOMPARE(s.note(), "Draft stays in place");
    QCOMPARE(s.style(), "hardline");
    QCOMPARE(s.palette(), "phosphor");
    capture("field-controls-480-ru");
    QTest::keyClick(w, Qt::Key_Escape);
    QTRY_VERIFY(!panel->property("opened").toBool());
    QVERIFY(!s.navigationBlocked());
    QTRY_VERIFY(editor->hasActiveFocus());
    QTest::keyClick(w, Qt::Key_End, Qt::ControlModifier);
    QTest::keyClick(w, Qt::Key_Exclam);
    QCOMPARE(s.note(), "Draft stays in place!");

    QTest::keyClick(w, Qt::Key_F1);
    // Search the visible tree: Loader may retain the previous Home QObject
    // until deferred deletion even after detaching it from the scene.
    // No search line until one types: the first letter brings it up, focused
    QTRY_VERIFY(findVisual(w->contentItem(), "channels"));
    QTest::keyClick(w, Qt::Key_A);
    QCOMPARE(s.query(), "a");
    auto *search = findVisual(w->contentItem(), "homeSearch");
    QVERIFY(search);
    QTRY_VERIFY(search->isVisible() && search->width() > 44);
    QVERIFY(search->hasActiveFocus());
    auto *clear = findVisual(w->contentItem(), "clearHomeSearch");
    QVERIFY(clear);
    click(clear);
    QVERIFY(s.query().isEmpty());
    QTRY_VERIFY(!search->isVisible());
    QVERIFY(!search->hasActiveFocus());                   // a hidden line keeps no input method on
    // the keyboard composes words (preedit): that is typing too — the line shows and searches;
    // ◁ clears it and takes the focus away, and the next letter brings the search back
    QTest::keyClick(w, Qt::Key_N);
    QTRY_VERIFY(search->isVisible() && search->hasActiveFocus());
    {
      QInputMethodEvent compose("ote", {});
      QCoreApplication::sendEvent(search, &compose);
    }
    QCOMPARE(s.query(), "note");
    {
      // the keyboard takes the typed letters back into its word (re-composition): for a moment
      // the field is empty — the line must stay, focused, or the input method stays on a hidden field
      QInputMethodEvent recompose(QString(), {});
      recompose.setCommitString(QString(), -1, 1);           // delete the "n" before the cursor
      QCoreApplication::sendEvent(search, &recompose);
      QVERIFY(search->isVisible());
      QVERIFY(search->hasActiveFocus());
      QInputMethodEvent compose("note", {});
      QCoreApplication::sendEvent(search, &compose);
      QCOMPARE(s.query(), "note");
    }
    s.goBack();
    QTRY_VERIFY(!search->isVisible());
    QVERIFY(s.query().isEmpty());
    QVERIFY(!search->hasActiveFocus());
    QCOMPARE(s.page(), "home");
    QTest::keyClick(w, Qt::Key_F);
    QTRY_VERIFY(search->isVisible() && search->hasActiveFocus());
    QCOMPARE(s.query(), "f");
    s.goBack();
    QTRY_VERIFY(!search->isVisible());
    QTest::keyClick(w, Qt::Key_Escape);
    QCOMPARE(s.page(), "home");
    s.setLogicalSize(720);
    s.setTextScale(1);
    s.setLanguage("en");
    capture("home-720-en");
    s.setStyle("relay");
    s.setPalette("amber");
    s.setLogicalSize(576);
    QTest::keyClick(w, Qt::Key_F4);
    QTRY_VERIFY(panel->property("opened").toBool());
    capture("field-controls-relay-576-en");
    auto *settings = findVisual(w->contentItem(), "fieldAllSettings");
    QVERIFY(settings);
    click(settings);
    QCOMPARE(s.page(), "settings");
    QTRY_VERIFY(!panel->property("opened").toBool());
    {
      Shell restored;
      QVERIFY(!restored.motion());
      QVERIFY(!restored.texture());
    }
    w->close();
  }
};

int main(int argc, char **argv) {
  if (argc == 3 && QByteArray(argv[1]) == "--launcher-probe") {
    QFile marker(QString::fromLocal8Bit(argv[2]));
    return marker.open(QIODevice::WriteOnly) && marker.write("launched") == 8
               ? 0
               : 1;
  }
  QTemporaryDir isolated;
  qputenv("XDG_CONFIG_HOME", isolated.filePath("config").toUtf8());
  qputenv("XDG_DATA_HOME", isolated.filePath("data").toUtf8());
  QGuiApplication app(argc, argv);
  QDir().mkpath(isolated.filePath("data/applications"));
  QFile fixture(
      isolated.filePath("data/applications/field-signal-test.desktop"));
  if (!fixture.open(QIODevice::WriteOnly))
    return 1;
  fixture.write(QString("[Desktop Entry]\nType=Application\nName=Field Signal "
                        "Test Fixture\nName[ru]=Тестовое "
                        "приложение\nExec=\"%1\" --launcher-probe \"%2\"\n")
                    .arg(QCoreApplication::applicationFilePath(),
                         isolated.filePath("data/launched marker"))
                    .toUtf8());
  fixture.close();
  app.setOrganizationName("FieldSignalTests");
  app.setApplicationName("Prototype");
  QQuickStyle::setStyle("Basic");
  Q_INIT_RESOURCE(assets);
  Q_INIT_RESOURCE(effects);
  QFontDatabase::addApplicationFont(":/assets/fonts/Oxanium.ttf");
  qmlRegisterType<Chrome>("FieldSignal", 1, 0, "Chrome");
  PrototypeTest test;
  return QTest::qExec(&test, argc, argv);
}
#include "prototype_test.moc"
