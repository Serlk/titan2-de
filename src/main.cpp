#include "qmlcache.h"
#include "chrome.h"
#include "control.h"
#include "shell.h"
#ifdef FIELD_SIGNAL_INPUT_GUARD
#include "inputguard.h"
#endif
#ifdef FIELD_SIGNAL_LAYER_SHELL
#include <LayerShellQt/window.h>
#endif
#include <QIcon>
#include <gio/gio.h>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QFile>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QTimer>
#include <QInputMethod>
#include <QLoggingCategory>
#include <sys/resource.h>

static double cpuSeconds() {
  rusage r{};
  getrusage(RUSAGE_SELF, &r);
  return r.ru_utime.tv_sec + r.ru_stime.tv_sec +
         (r.ru_utime.tv_usec + r.ru_stime.tv_usec) / 1e6;
}

static QJsonObject memoryStats() {
  QJsonObject stats;
  QFile status("/proc/self/status");
  if (status.open(QIODevice::ReadOnly)) {
    for (const auto &line : status.readAll().split('\n')) {
      const auto parts = line.simplified().split(' ');
      if (parts.size() < 2)
        continue;
      if (parts[0] == "VmRSS:")
        stats["rss_kib"] = parts[1].toDouble();
      if (parts[0] == "VmHWM:")
        stats["peak_rss_kib"] = parts[1].toDouble();
    }
  }
  QFile rollup("/proc/self/smaps_rollup");
  if (rollup.open(QIODevice::ReadOnly)) {
    for (const auto &line : rollup.readAll().split('\n')) {
      const auto parts = line.simplified().split(' ');
      if (parts.size() > 1 && parts[0] == "Pss:")
        stats["pss_kib"] = parts[1].toDouble();
    }
  }
  return stats;
}

// Which item holds the keyboard focus and the input method, per window: off by default,
// on with "fieldsignal.focus.debug=true" in ~/.config/QtProject/qtlogging.ini
Q_LOGGING_CATEGORY(lcFocus, "fieldsignal.focus", QtInfoMsg)
static void traceFocus(QQuickWindow *window) {
  QObject::connect(window, &QQuickWindow::activeFocusItemChanged, window, [window] {
    auto *item = window->activeFocusItem();
    qCDebug(lcFocus) << window->objectName() << "focus →" << item << (item ? item->objectName() : QString())
                     << "visible" << (item && item->isVisible()) << "im" << (item && (item->flags() & QQuickItem::ItemAcceptsInputMethod));
  });
}

int main(int argc, char **argv) {
  // This standalone shell owns its styling; do not load a host DE's QPA theme
  // stack.
  qputenv("QT_QPA_PLATFORMTHEME", "generic");
  QGuiApplication app(argc, argv);
  useBuildQmlCache("shell");   // a new build never runs the old QML
  // Program icons come from the icon theme; without a platform theme Qt knows none.
  // Use the desktop's (GNOME's setting, as GTK programs do), else Adwaita, then hicolor.
  if (QIcon::themeName().isEmpty() || QIcon::themeName() == "hicolor") {
    QString theme = "Adwaita";
    if (auto *source = g_settings_schema_source_get_default())
      if (auto *schema = g_settings_schema_source_lookup(source, "org.gnome.desktop.interface", TRUE)) {
        auto *settings = g_settings_new_full(schema, nullptr, nullptr);
        char *name = g_settings_get_string(settings, "icon-theme");
        if (name && *name) theme = QString::fromUtf8(name);
        g_free(name);
        g_object_unref(settings);
        g_settings_schema_unref(schema);
      }
    QIcon::setThemeName(theme);
  }
  QIcon::setFallbackThemeName("hicolor");
  QQuickStyle::setStyle("Basic");
  app.setOrganizationName("FieldSignal");
  app.setApplicationName("Prototype");
  app.setApplicationDisplayName("Field / Signal");
  app.setDesktopFileName("org.fieldsignal.Shell");
  Q_INIT_RESOURCE(assets);
  Q_INIT_RESOURCE(effects);
  QFontDatabase::addApplicationFont(":/assets/fonts/Oxanium.ttf");
  qmlRegisterType<Chrome>("FieldSignal", 1, 0, "Chrome");
  QCommandLineParser parser;
  parser.addHelpOption();
  for (const auto &key :
       QStringList{"theme", "palette", "language", "page", "size", "screenshot",
                   "exit-after", "measure-idle", "effects", "animations",
                   "logical-size", "compositor", "look"})
    parser.addOption(QCommandLineOption(key, key, "value"));
  parser.process(app);
  const auto compositor = parser.value("compositor");
  if (!compositor.isEmpty() && compositor != "none" && compositor != "niri") {
    qCritical("Unsupported compositor; use none or niri");
    return 2;
  }
  if (compositor == "niri" && qEnvironmentVariable("NIRI_SOCKET").isEmpty()) {
    qCritical("--compositor niri requires NIRI_SOCKET");
    return 2;
  }
  Shell shell;
  app.installEventFilter(&shell);   // input keeps the idle texture alive (Shell::lively)
  Control control(&shell);
  if (compositor == "niri") {
    shell.connectCompositor(qEnvironmentVariable("NIRI_SOCKET"));
    const auto socket = qEnvironmentVariable("FIELD_SIGNAL_CONTROL");
    if (socket.isEmpty() || !control.listen(socket)) {
      qCritical("Cannot open private FIELD_SIGNAL_CONTROL socket");
      return 2;
    }
  }
  if (parser.isSet("look") && !shell.applyLook(parser.value("look")))
    qWarning("Unknown look: %s", qPrintable(parser.value("look")));
  if (parser.isSet("theme"))
    shell.setStyle(parser.value("theme"));
  if (parser.isSet("palette"))
    shell.setPalette(parser.value("palette"));
  if (parser.isSet("language"))
    shell.setLanguage(parser.value("language"));
  if (parser.isSet("page")) {
    // "settings:mobile" opens a settings section (captures, smoke runs) once the page is up
    const auto page = parser.value("page").section(':', 0, 0), section = parser.value("page").section(':', 1);
    shell.setPage(page);
    if (page == "settings" && !section.isEmpty())
      QTimer::singleShot(300, &shell, [&shell, section] { shell.openSettingsSection(section); });
  }
  if (parser.isSet("effects"))
    shell.setTexture(parser.value("effects") != "off");
  if (parser.isSet("animations"))
    shell.setMotion(parser.value("animations") != "off");
  if (parser.isSet("logical-size"))
    shell.setLogicalSize(parser.value("logical-size").toInt());
  QQmlApplicationEngine engine;
  engine.addImageProvider("windowSnapshots", shell.snapshotProvider());
  if (compositor == "niri" && Shell::ownSession()) {
    const auto runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    const auto display = qEnvironmentVariable("WAYLAND_DISPLAY");
    if (!display.contains('/') && !runtime.isEmpty()) {
      shell.enableNestedSnapshots(runtime + '/' + display);
      // screen timeout, brightness and power only in the phone session, never on a host
      shell.powerControl()->start(runtime + '/' + display, qEnvironmentVariable("FIELD_SIGNAL_SESSION") == "device");
      shell.alarmClock()->start(qEnvironmentVariable("FIELD_SIGNAL_SESSION") == "device");
    }
  }
  engine.rootContext()->setContextProperty("Shell", &shell);
  engine.load(QUrl("qrc:/qml/Main.qml"));
  if (engine.rootObjects().isEmpty())
    return 1;
  auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
  if (!window)
    return 2;
#ifdef FIELD_SIGNAL_LAYER_SHELL
  // The shade: an overlay over everything, the whole screen, keyboard only when it asks
  if (compositor == "niri" && Shell::ownSession()) {
    engine.load(QUrl("qrc:/qml/Shade.qml"));
    if (auto *shade = qobject_cast<QQuickWindow *>(engine.rootObjects().last()); shade && shade != window) {
      auto *layer = LayerShellQt::Window::get(shade);
      layer->setLayer(LayerShellQt::Window::LayerOverlay);
      layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop | LayerShellQt::Window::AnchorBottom |
                                                      LayerShellQt::Window::AnchorLeft | LayerShellQt::Window::AnchorRight));
      layer->setExclusiveZone(-1);
      layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityOnDemand);
      layer->setScope("field-signal-shade");
      shell.setShadeAvailable(true);
    }
    // notification banners: under the panel, the shell's own (swipe to dismiss, a screenshot's
    // thumbnail); the panel keeps its GTK banner for its own messages only
    engine.load(QUrl("qrc:/qml/Banner.qml"));
    if (auto *banner = qobject_cast<QQuickWindow *>(engine.rootObjects().last()); banner && banner != window) {
      auto *layer = LayerShellQt::Window::get(banner);
      layer->setLayer(LayerShellQt::Window::LayerOverlay);
      layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop | LayerShellQt::Window::AnchorLeft |
                                                      LayerShellQt::Window::AnchorRight));
      const int panel = shell.panelLayout().value("height", 36).toInt();
      layer->setMargins({8, panel + 4, 8, 0});
      layer->setExclusiveZone(0);
      layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
      layer->setScope("field-signal-banner");
      shell.setOwnBanner(true);
    }
    // titan-gestured and titan-keyboard talk to the shell they know: titan-shell.sock
    shell.titan()->listen(qEnvironmentVariable("XDG_RUNTIME_DIR") + "/titan-shell.sock");
    // the input layer's face (volume, gestures' HUD, key map, radial menu): the whole
    // screen, transparent for input, shown only while something is on it
    engine.load(QUrl("qrc:/qml/Osd.qml"));
    if (auto *osd = qobject_cast<QQuickWindow *>(engine.rootObjects().last()); osd && osd != window) {
      auto *layer = LayerShellQt::Window::get(osd);
      layer->setLayer(LayerShellQt::Window::LayerOverlay);
      layer->setAnchors(LayerShellQt::Window::Anchors(LayerShellQt::Window::AnchorTop | LayerShellQt::Window::AnchorBottom |
                                                      LayerShellQt::Window::AnchorLeft | LayerShellQt::Window::AnchorRight));
      layer->setExclusiveZone(-1);
      layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
      layer->setScope("field-signal-osd");
    }
  }
#endif
  for (auto *object : engine.rootObjects())
    if (auto *w = qobject_cast<QQuickWindow *>(object)) traceFocus(w);
#ifdef FIELD_SIGNAL_INPUT_GUARD
  installInputGuard();
#endif
  QObject::connect(QGuiApplication::inputMethod(), &QInputMethod::visibleChanged, [] {
    qCDebug(lcFocus) << "input method visible" << QGuiApplication::inputMethod()->isVisible();
  });
  QObject::connect(&shell, &Shell::raiseRequested, window, [window, &shell] {
    window->show();
    if (!shell.sessionMode())
      window->requestActivate();
  });
  if (parser.isSet("size")) {
    // "720" — a square window; "360x780" — any other shape (a portrait phone, a monitor)
    const auto value = parser.value("size");
    const int w = qBound(320, value.section('x', 0, 0).toInt(), 2560);
    const int h = value.contains('x') ? qBound(320, value.section('x', 1, 1).toInt(), 2560) : w;
    window->setMinimumSize(QSize(w, h));
    window->setMaximumSize(QSize(w, h));
    window->resize(w, h);
  }
  QObject::connect(
      window, &QQuickWindow::sceneGraphInitialized, &shell,
      [&shell, window] {
        const auto api = window->rendererInterface()->graphicsApi();
        const QString name = api == QSGRendererInterface::OpenGL   ? "OpenGL"
                             : api == QSGRendererInterface::Vulkan ? "Vulkan"
                             : api == QSGRendererInterface::Software
                                 ? "Software"
                                 : "Other";
        QMetaObject::invokeMethod(
            &shell,
            [&shell, name] {
              shell.setRenderer(name);
              shell.refreshSystem();
            },
            Qt::QueuedConnection);
      },
      Qt::DirectConnection);
  if (parser.isSet("screenshot"))
    QTimer::singleShot(1600, window, [window, &parser] {
      auto *viewport = window->findChild<QQuickItem *>("viewport");
      if (!viewport) {
        qWarning("Screenshot viewport missing");
        return;
      }
      // Render the export at its requested resolution, rather than enlarging the
      // on-screen content cache (which deliberately matches the window's pixels).
      window->setProperty("captureInProgress", true);
      // 1440 pixels on the long side, in the viewport's own proportions (square or not)
      const qreal aspect = viewport->height() > 0 ? viewport->width() / viewport->height() : 1;
      auto capture = viewport->grabToImage(aspect >= 1 ? QSize(1440, qRound(1440 / aspect)) : QSize(qRound(1440 * aspect), 1440));
      if (!capture) {
        window->setProperty("captureInProgress", false);
        qWarning("Screenshot could not be started");
        return;
      }
      QObject::connect(
          capture.data(), &QQuickItemGrabResult::ready, window,
          [capture, &parser, window] {
            window->setProperty("captureInProgress", false);
            if (!capture->saveToFile(parser.value("screenshot")))
              qWarning("Screenshot could not be saved");
          },
          Qt::SingleShotConnection);
    });
  if (parser.isSet("exit-after"))
    QTimer::singleShot(qMax(100, parser.value("exit-after").toInt()), &app,
                       &QCoreApplication::quit);
  if (parser.isSet("measure-idle")) {
    const int seconds = qBound(2, parser.value("measure-idle").toInt(), 120);
    QTimer::singleShot(2500, &app, [window, seconds, &app, &shell] {
      auto frames = std::make_shared<int>(0);
      const auto c = QObject::connect(window, &QQuickWindow::frameSwapped,
                                      window, [frames] { ++*frames; });
      const double start = cpuSeconds();
      QElapsedTimer elapsed;
      elapsed.start();
      QTimer::singleShot(
          seconds * 1000, Qt::PreciseTimer, &app,
          [start, elapsed, frames, c, window, &app, &shell] {
            QObject::disconnect(c);
            const double cpu = cpuSeconds() - start;
            const double seconds = elapsed.nsecsElapsed() / 1e9;
            QJsonObject result{{"seconds", seconds},
                               {"frames", *frames},
                               {"cpu_seconds", cpu},
                               {"cpu_percent_one_core", cpu / seconds * 100.},
                               {"frames_per_second", *frames / seconds},
                               {"window_width", window->width()},
                               {"window_height", window->height()},
                               {"effects", shell.texture()},
                               {"animations", shell.motion()},
                               {"logical_size", shell.logicalSize()}};
            const auto memory = memoryStats();
            for (auto it = memory.begin(); it != memory.end(); ++it)
              result[it.key()] = it.value();
            qInfo().noquote()
                << QJsonDocument(result).toJson(QJsonDocument::Compact);
            app.quit();
          });
    });
  }
  QObject::connect(&app, &QGuiApplication::aboutToQuit, &shell,
                   &Shell::flushNote);
  return app.exec();
}
