#include "chrome.h"
#include "shell.h"
#include <QFontDatabase>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlProperty>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRenderNode>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <atomic>

// Counts actual subtree draws, not updatePaintNode calls (which only count synchronization).
// With the null RHI the same render passes run, but no GPU pixels are produced.
class DrawProbe : public QQuickItem {
public:
  struct Node : QSGRenderNode {
    std::shared_ptr<std::atomic<int>> draws;
    explicit Node(std::shared_ptr<std::atomic<int>> count) : draws(std::move(count)) {}
    void render(const RenderState *) override { ++*draws; }
    RenderingFlags flags() const override { return BoundedRectRendering | NoExternalRendering; }
    QRectF rect() const override { return {0, 0, 1, 1}; }
  };
  std::shared_ptr<std::atomic<int>> draws = std::make_shared<std::atomic<int>>(0);
  explicit DrawProbe(QQuickItem *parent) : QQuickItem(parent) {
    setSize({1, 1});
    setFlag(ItemHasContents);
  }
  QSGNode *updatePaintNode(QSGNode *node, UpdatePaintNodeData *) override {
    return node ? node : new Node(draws);
  }
};

class RenderTest : public QObject {
  Q_OBJECT
private Q_SLOTS:
  void contentCache_data() {
    QTest::addColumn<int>("pixels");
    QTest::addColumn<int>("logical");
    QTest::newRow("native") << 720 << 720;
    QTest::newRow("double") << 1440 << 720;
    QTest::newRow("fractional") << 720 << 480;
  }
  void contentCache() {
    QFETCH(int, pixels);
    QFETCH(int, logical);
    Shell shell;
    shell.setTexture(true);
    shell.setMotion(true);
    shell.setIntensity("standard");   // a fresh profile starts calm (Everyday): no flicker there
    shell.setLogicalSize(logical);
    shell.setPage("home");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &shell);
    engine.load(QUrl("qrc:/qml/Main.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(window);
    window->resize(pixels, pixels);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    shell.setActive(false); // keep a wall-clock minute boundary out of this draw-count test
    auto *content = window->findChild<QQuickItem *>("shellContent");
    QVERIFY(content);
    auto *statusBar = window->findChild<QQuickItem *>("shellStatusBar");
    QVERIFY(statusBar);
    auto *probe = new DrawProbe(statusBar);
    QSignalSpy frames(window, &QQuickWindow::frameSwapped);
    QTRY_VERIFY(probe->draws->load() > 0);
    QTest::qWait(1200); // entrance effects / asynchronous app loading have settled
    const int initialDraws = probe->draws->load();
    const int initialFrames = frames.count();
    shell.setFlicker("always");
    QTest::qWait(500);
    QVERIFY(frames.count() > initialFrames + 2); // the background's flicker still animates (~8 Hz)
    QCOMPARE(probe->draws->load(), initialDraws); // but the content is not drawn again
    // "after touch" at rest: no frames at all (the GPU may suspend)
    shell.setFlicker("touch");
    shell.rest();
    QTest::qWait(300);
    const int restFrames = frames.count();
    QTest::qWait(500);
    QCOMPARE(frames.count(), restFrames);
    shell.setFlicker("always");
    const qreal scale = qreal(pixels) / logical * window->devicePixelRatio();
    const auto texture = QQmlProperty(content, "layer.textureSize").read().toSize();
    QCOMPARE(texture, QSize(qCeil(content->width() * scale), qCeil(content->height() * scale)));

    // A live content change invalidates the cache, then it becomes idle again.
    shell.setPalette(shell.palette() == "amber" ? "phosphor" : "amber");
    QTRY_VERIFY(probe->draws->load() > initialDraws);
    QTest::qWait(100);
    const int changedDraws = probe->draws->load();
    QTest::qWait(150);
    QCOMPARE(probe->draws->load(), changedDraws);

    // High-resolution exports bypass the native-sized cache, then restore it.
    window->setProperty("captureInProgress", true);
    QVERIFY(!QQmlProperty(content, "layer.enabled").read().toBool());
    window->setProperty("captureInProgress", false);
    QVERIFY(QQmlProperty(content, "layer.enabled").read().toBool());

    // Cached input still navigates, and changing the page updates its texture.
    QTest::keyClick(window, Qt::Key_F3);
    QTRY_COMPARE(shell.page(), QString("settings"));
    QTRY_VERIFY(probe->draws->load() > changedDraws);
    shell.setMotion(false);
    QVERIFY(!QQmlProperty(content, "layer.enabled").read().toBool());
    window->close();
  }
  void shadeCache() {
    Shell shell;
    shell.setTexture(true);
    shell.setMotion(true);
    shell.setIntensity("standard");
    shell.setShadeAvailable(true);
    shell.setActive(false);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Shell", &shell);
    engine.load(QUrl("qrc:/qml/Shade.qml"));
    QVERIFY(!engine.rootObjects().isEmpty());
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    QVERIFY(window);
    window->resize(720, 720);
    shell.setShadeOpen(true);
    QVERIFY(QTest::qWaitForWindowExposed(window));
    auto *content = window->findChild<QQuickItem *>("shadeContent");
    QVERIFY(content);
    auto *probe = new DrawProbe(content);
    QSignalSpy frames(window, &QQuickWindow::frameSwapped);
    QTRY_VERIFY(probe->draws->load() > 0);
    QTest::qWait(1400);
    const int initialDraws = probe->draws->load();
    const int initialFrames = frames.count();
    QTest::qWait(250);
    QVERIFY(frames.count() > initialFrames + 2);
    QCOMPARE(probe->draws->load(), initialDraws);
    auto *notes = qobject_cast<Notifications *>(shell.notifications());
    notes->Notify("Test", 0, {}, "Cache update", "New content must appear", {}, {}, 0);
    QTRY_VERIFY(probe->draws->load() > initialDraws);
    shell.setShadeOpen(false);
    QTRY_VERIFY(!window->isVisible());
  }
};

int main(int argc, char **argv) {
  QTemporaryDir home;
  qputenv("XDG_CONFIG_HOME", home.filePath("config").toUtf8());
  qputenv("XDG_DATA_HOME", home.filePath("data").toUtf8());
  QGuiApplication app(argc, argv);
  app.setOrganizationName("FieldSignalTests");
  app.setApplicationName("Render");
  QQuickStyle::setStyle("Basic");
  Q_INIT_RESOURCE(assets);
  Q_INIT_RESOURCE(effects);
  QFontDatabase::addApplicationFont(":/assets/fonts/Oxanium.ttf");
  qmlRegisterType<Chrome>("FieldSignal", 1, 0, "Chrome");
  RenderTest test;
  return QTest::qExec(&test, argc, argv);
}
#include "render_test.moc"
