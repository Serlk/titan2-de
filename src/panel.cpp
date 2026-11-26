// The system panel: its own process (it outlives a shell crash and is restarted by
// panel-supervise), drawn with the shell's QML components (PanelBar.qml and friends) on
// layer-shell surfaces (LayerShellQt). State and actions go over the shell's control socket:
// a watch-panel stream in, {"command": "panel", "argument": ACTION} out.
//
// For the shared components (Theme, PanelFrame, Glitch, Decode …) the panel provides a "Shell"
// of its own, made from the streamed state: theme, style, language, textScale, motion,
// intensity, texture and the few strings the panel shows.
#include "qmlcache.h"
#ifdef FIELD_SIGNAL_LAYER_SHELL
#include <LayerShellQt/window.h>
#endif
#include "chrome.h"
#include "tray.h"
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <cstring>
#include <memory>

class PanelLink : public QObject {
  Q_OBJECT
  Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
  Q_PROPERTY(bool online READ online NOTIFY stateChanged)
  Q_PROPERTY(bool failed READ failed NOTIFY stateChanged)        // an action was refused: brief feedback
  Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)          // the layer surfaces are configured
  // the "Shell" the shared components read
  Q_PROPERTY(QVariantMap theme READ theme NOTIFY stateChanged)
  Q_PROPERTY(QString style READ style NOTIFY stateChanged)
  Q_PROPERTY(QString language READ language NOTIFY stateChanged)
  Q_PROPERTY(qreal textScale READ textScale NOTIFY stateChanged)
  Q_PROPERTY(bool motion READ motion NOTIFY stateChanged)
  Q_PROPERTY(QString intensity READ intensity NOTIFY stateChanged)
  Q_PROPERTY(bool texture READ texture NOTIFY stateChanged)
  Q_PROPERTY(QVariantMap strings READ strings NOTIFY stateChanged)
  Q_PROPERTY(QVariantMap heading READ heading NOTIFY stateChanged)
  Q_PROPERTY(QString vocabulary READ vocabulary NOTIFY stateChanged)
  Q_PROPERTY(bool infoEffects READ infoEffects NOTIFY stateChanged)
public:
  explicit PanelLink(const QString &path) : m_path(path) {
    m_retry.setSingleShot(true);
    m_handshake.setSingleShot(true);
    m_feedback.setSingleShot(true);
    connect(&m_feedback, &QTimer::timeout, this, &PanelLink::stateChanged);
    connect(&m_retry, &QTimer::timeout, this, [this] { m_buffer.clear(); m_stream.connectToServer(m_path); });
    connect(&m_stream, &QLocalSocket::connected, this, [this] {
      m_handshake.start(3000);
      m_stream.write("{\"command\":\"watch-panel\"}\n");
    });
    connect(&m_handshake, &QTimer::timeout, this, &PanelLink::lost);
    connect(&m_stream, &QLocalSocket::disconnected, this, &PanelLink::lost);
    connect(&m_stream, &QLocalSocket::errorOccurred, this, [this](auto) { lost(); });
    connect(&m_stream, &QLocalSocket::readyRead, this, [this] {
      m_buffer += m_stream.readAll();
      if (m_buffer.size() > 256 * 1024) { lost(); return; }
      while (m_buffer.contains('\n')) {
        const auto end = m_buffer.indexOf('\n');
        const auto message = QJsonDocument::fromJson(m_buffer.left(end));
        m_buffer.remove(0, end + 1);
        // a state, or the stream is not the shell's: drop it and reconnect
        if (!message.isObject() || !message.object()["theme"].isObject() || !message.object()["clock"].isString()) { lost(); return; }
        m_handshake.stop(); m_retryDelay = 200;
        const auto state = message.object().toVariantMap();
        const bool changed = !m_online || state != m_state;
        m_online = true;
        if (changed) { m_state = state; Q_EMIT stateChanged(); }
      }
    });
  }
  void start() { m_retry.start(0); }
  QVariantMap state() const { return m_state; }
  bool online() const { return m_online; }
  bool failed() const { return m_feedback.isActive(); }
  bool ready() const { return m_ready; }
  void setReady() { m_ready = true; Q_EMIT readyChanged(); }
  QVariantMap theme() const { return m_state.value("theme").toMap(); }
  QString style() const { return m_state.value("style", "hardline").toString(); }
  QString language() const { return m_state.value("language", "en").toString(); }
  qreal textScale() const { return qBound(.85, m_state.value("textScale", 1.).toDouble(), 2.0); }
  QVariantMap heading() const { return m_state.value("heading").toMap(); }
  QString vocabulary() const { return m_state.value("vocabulary", "field").toString(); }
  bool infoEffects() const { return m_state.value("infoEffects", true).toBool(); }
  bool motion() const { return m_state.value("motion", true).toBool(); }
  QString intensity() const { return m_state.value("intensity", "standard").toString(); }
  bool texture() const { return m_state.value("texture", true).toBool(); }
  QVariantMap strings() const { return m_state.value("labels").toMap(); }

  // An action for the shell; a refusal or no answer in 3 s gives brief feedback
  Q_INVOKABLE void send(const QString &command) {
    if (!m_online) return;
    auto *socket = new QLocalSocket(this);
    auto response = std::make_shared<QByteArray>();
    auto finished = std::make_shared<bool>(false);
    auto complete = [this, socket, finished](bool ok) {
      if (*finished) return;
      *finished = true;
      if (!ok) { m_feedback.start(3500); Q_EMIT stateChanged(); }
      socket->abort(); socket->deleteLater();
    };
    auto *deadline = new QTimer(socket);
    deadline->setSingleShot(true);
    connect(deadline, &QTimer::timeout, this, [complete] { complete(false); });
    connect(socket, &QLocalSocket::connected, this, [socket, command] {
      socket->write(QJsonDocument(QJsonObject{{"command", "panel"}, {"argument", command}}).toJson(QJsonDocument::Compact) + '\n');
    });
    auto consume = [socket, response, complete] {
      *response += socket->readAll();
      if (response->size() > 1024 * 1024) { complete(false); return; }
      if (response->contains('\n')) complete(QJsonDocument::fromJson(response->left(response->indexOf('\n'))).object()["ok"].toBool());
    };
    connect(socket, &QLocalSocket::readyRead, this, consume);
    connect(socket, &QLocalSocket::disconnected, this, [consume, complete] { consume(); complete(false); });
    connect(socket, &QLocalSocket::errorOccurred, this, [complete](auto) { complete(false); });
    deadline->start(3000);
    socket->connectToServer(m_path);
  }
Q_SIGNALS:
  void stateChanged();
  void readyChanged();
private:
  void lost() {
    if (m_retry.isActive()) return;
    m_handshake.stop();
    const bool was = m_online;
    m_online = false;
    if (was) Q_EMIT stateChanged();
    m_retry.start(m_retryDelay);
    m_retryDelay = qMin(8000, m_retryDelay * 2);
    m_stream.abort();
  }
  QString m_path;
  QLocalSocket m_stream;
  QTimer m_retry, m_handshake, m_feedback;
  QByteArray m_buffer;
  QVariantMap m_state;
  int m_retryDelay = 200;
  bool m_online = false, m_ready = false;
};

// One layer surface from a QML file: its layer, anchors and size are set before it maps.
// Without LayerShellQt (a development build) it is a plain window.
enum Anchor { Top = 1, Bottom = 2, Left = 4, Right = 8 };
static QQuickWindow *layerWindow(QQmlEngine &engine, const char *file, const QVariantMap &properties, int anchors,
                                 const char *scope) {
  QQmlComponent component(&engine, QUrl(QString("qrc:/qml/") + file));
  auto *window = qobject_cast<QQuickWindow *>(component.createWithInitialProperties(properties));
  if (!window) { qCritical() << file << component.errorString(); return nullptr; }
#ifdef FIELD_SIGNAL_LAYER_SHELL
  using A = LayerShellQt::Window;
  A::Anchors a;
  if (anchors & Top) a |= A::AnchorTop;
  if (anchors & Bottom) a |= A::AnchorBottom;
  if (anchors & Left) a |= A::AnchorLeft;
  if (anchors & Right) a |= A::AnchorRight;
  auto *layer = A::get(window);
  layer->setLayer(A::LayerOverlay);
  layer->setAnchors(a);
  layer->setExclusiveZone(0);
  layer->setKeyboardInteractivity(A::KeyboardInteractivityNone);
  layer->setScope(scope);
#else
  Q_UNUSED(anchors); Q_UNUSED(scope);
#endif
  return window;
}
static void setExclusive(QQuickWindow *window, int zone) {
#ifdef FIELD_SIGNAL_LAYER_SHELL
  LayerShellQt::Window::get(window)->setExclusiveZone(zone);
#else
  Q_UNUSED(window); Q_UNUSED(zone);
#endif
}
static void setTopMargin(QQuickWindow *window, int top) {
#ifdef FIELD_SIGNAL_LAYER_SHELL
  LayerShellQt::Window::get(window)->setMargins({8, top, 8, 0});
#else
  Q_UNUSED(window); Q_UNUSED(top);
#endif
}

int main(int argc, char **argv) {
  QGuiApplication app(argc, argv);
  useBuildQmlCache("panel");   // a new build never runs the old QML
  if (qEnvironmentVariable("FIELD_SIGNAL_CONTROL").isEmpty() ||
      (qEnvironmentVariable("FIELD_SIGNAL_NESTED") != "1" && qEnvironmentVariable("FIELD_SIGNAL_SESSION") != "device")) {
    qCritical("Panel requires the explicit Field Signal session environment");
    return 2;
  }
  if (!QGuiApplication::platformName().startsWith("wayland")) { qCritical("Panel requires Wayland (layer-shell)"); return 1; }
  QQuickStyle::setStyle("Basic");
  QFontDatabase::addApplicationFont(":/assets/fonts/Oxanium.ttf");
  PanelLink link(qEnvironmentVariable("FIELD_SIGNAL_CONTROL"));
  // PanelFrame (shared with the shell) draws through the shell's Chrome item: import FieldSignal
  qmlRegisterType<Chrome>("FieldSignal", 1, 0, "Chrome");
  QQmlEngine engine;
  engine.rootContext()->setContextProperty("Panel", &link);
  engine.rootContext()->setContextProperty("Shell", &link);
  // the system tray (StatusNotifierItem): the panel hosts it, and watches when nobody else does
  Tray tray;
  tray.start();
  engine.rootContext()->setContextProperty("Tray", &tray);
  // the bar: the top edge, its height reserved for the windows below
  auto *bar = layerWindow(engine, "PanelBar.qml", {}, Top | Left | Right, "field-signal-panel");
  if (!bar) return 1;
  auto reserve = [bar] { setExclusive(bar, bar->height()); };
  reserve();
  QObject::connect(bar, &QWindow::heightChanged, bar, reserve);
  // the panel's own messages (reconnecting, a refused action, a waiting dialog), under it
  if (auto *notice = layerWindow(engine, "PanelNotice.qml", {}, Top | Left | Right, "field-signal-notice")) {
    auto place = [notice, bar] { setTopMargin(notice, bar->height() + 4); };
    place();
    QObject::connect(bar, &QWindow::heightChanged, notice, place);
  }
  // edge swipes: thin strips at the sides (inward: back) and the bottom (up: home, up and hold: tasks)
  for (const char *side : {"left", "right", "bottom"}) {
    const int anchors = !strcmp(side, "bottom") ? Bottom | Left | Right : Top | Bottom | (!strcmp(side, "left") ? Left : Right);
    auto *edge = layerWindow(engine, "PanelEdge.qml", {{"side", side}}, anchors, "field-signal-edge");
    // the bottom strip keeps to the screen's edge: with zone 0 the compositor would lift it above
    // another bottom surface's zone (the keyboard's strip) — onto the buttons of the program
    if (edge && !strcmp(side, "bottom")) setExclusive(edge, -1);
  }
  link.setReady();      // the windows map now, configured
  link.start();
  return app.exec();
}

#include "panel.moc"
