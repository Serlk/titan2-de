// Field / Signal Settings: a program of its own (its window, its place in the recents; its crash
// is not the shell's). The pages are the shell's own QML; the "Shell" they read is the running
// shell's, over Qt Remote Objects (FIELD_SIGNAL_REMOTE, which the shell gives the programs it
// starts): its devices, looks, panel, power and the rest stay single, in the shell.
//
//   field-signal-settings [section[/tab] | search:text]
#include "chrome.h"
#include "phone/modem.h"
#include "icontheme.h"
#include "qmlcache.h"
#include <QCommandLineParser>
#include <QDir>
#include <QQuickWindow>
#include <functional>
#include <memory>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QRemoteObjectDynamicReplica>
#include <QRemoteObjectNode>
#include <QMetaProperty>
#include <QSet>
#include <QTimer>
#include <cstdio>

// The SIM lines in the settings program: the shell gives each as its own remote object
// ("line:<slot>", the slots in Shell.modem.lineSlots); here they are acquired and listed in slot
// order, as Shell.modem.lines is in the shell (Theme.simLines reads either).
class RemoteLines : public QObject {
  Q_OBJECT
  Q_PROPERTY(QVariantList lines READ lines NOTIFY changed)
public:
  RemoteLines(QRemoteObjectNode *node, QObject *modem, QObject *parent) : QObject(parent), m_node(node), m_modem(modem) {
    if (!m_modem) return;
    const auto meta = m_modem->metaObject();
    const int index = meta->indexOfProperty("lineSlots");
    if (index >= 0 && meta->property(index).hasNotifySignal())
      QMetaObject::connect(m_modem, meta->property(index).notifySignalIndex(), this, metaObject()->indexOfSlot("refresh()"));
    refresh();
  }
  QVariantList lines() const {
    QVariantList out;
    for (auto *line : m_lines)
      if (line->isInitialized()) out << QVariant::fromValue(static_cast<QObject *>(line));
    return out;
  }
Q_SIGNALS:
  void changed();
private Q_SLOTS:
  void refresh() {
    QSet<int> wanted;
    for (const auto &v : m_modem->property("lineSlots").toList()) wanted.insert(v.toInt());
    for (auto it = m_lines.begin(); it != m_lines.end();) {
      if (wanted.contains(it.key())) { ++it; continue; }
      it.value()->deleteLater();
      it = m_lines.erase(it);
    }
    for (int slot : wanted) {
      if (m_lines.contains(slot)) continue;
      auto *line = m_node->acquireDynamic("line:" + QString::number(slot));
      line->setParent(this);
      m_lines.insert(slot, line);
      connect(line, &QRemoteObjectReplica::initialized, this, &RemoteLines::changed);
    }
    Q_EMIT changed();
  }
private:
  QRemoteObjectNode *m_node;
  QObject *m_modem;
  QMap<int, QRemoteObjectDynamicReplica *> m_lines;
};

// FIELD_SIGNAL_SETTINGS_TOUR=<dir> (tests, a smoke check on a device): every section in turn,
// each captured to <dir>/<section>.png, then out — exit 3 when the pages logged a QML problem.
static int qmlProblems = 0;
static bool counting = false;
static void messages(QtMsgType type, const QMessageLogContext &context, const QString &message) {
  // the remote copy's constant properties (Shell.devices, Shell.deviceSession …) have no change
  // signal: QML says so for every binding that reads one. They never change: nothing to hear.
  // (the properties follow as messages of their own, indented)
  static bool listing = false;
  if (message.contains("depends on non-bindable properties")) { listing = true; return; }
  if (listing && message.startsWith("    ")) return;
  listing = false;
  if (counting && type != QtDebugMsg && type != QtInfoMsg
      && (message.contains("qrc:/qml/") || QByteArray(context.category ? context.category : "").startsWith("qt.qml")))
    ++qmlProblems;
  fprintf(stderr, "%s\n", qPrintable(qFormatLogMessage(type, context, message)));
}
static void tour(QQmlApplicationEngine &engine, const QString &dir) {
  auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().value(0));
  auto *settings = window ? window->findChild<QObject *>("settingsRoot") : nullptr;
  if (!settings) { QCoreApplication::exit(4); return; }
  QDir().mkpath(dir);
  QStringList sections;
  for (const auto &c : settings->property("categories").toList()) sections << c.toMap().value("id").toString();
  sections << "search:wifi";
  auto step = std::make_shared<std::function<void(int)>>();
  *step = [=](int i) {
    if (i >= sections.size()) {
      QMetaObject::invokeMethod(settings, "back");
      QTimer::singleShot(300, qApp, [] { QCoreApplication::exit(qmlProblems ? 3 : 0); });
      return;
    }
    const auto section = sections[i];
    if (section.startsWith("search:")) QMetaObject::invokeMethod(settings, "search", Q_ARG(QVariant, section.mid(7)));
    else QMetaObject::invokeMethod(settings, "navigate", Q_ARG(QVariant, section));
    QTimer::singleShot(700, qApp, [=] {
      window->grabWindow().save(dir + "/" + QString(section).replace(':', '-') + ".png");
      (*step)(i + 1);
    });
  };
  QTimer::singleShot(800, qApp, [step] { (*step)(0); });
}

int main(int argc, char **argv) {
  qputenv("QT_QPA_PLATFORMTHEME", "generic");    // the shell's styling, not a host desktop's
  QGuiApplication app(argc, argv);
  counting = qEnvironmentVariableIsSet("FIELD_SIGNAL_SETTINGS_TOUR");
  qInstallMessageHandler(messages);
  useBuildQmlCache("settings");
  useDesktopIconTheme();
  QQuickStyle::setStyle("Basic");
  // the shell's organisation and name: the same settings files (the pages' QtCore.Settings too)
  app.setOrganizationName("FieldSignal");
  app.setApplicationName("Prototype");
  app.setApplicationDisplayName("Field / Signal");
  app.setDesktopFileName("org.fieldsignal.Settings");
  Q_INIT_RESOURCE(assets);
  Q_INIT_RESOURCE(effects);
  QFontDatabase::addApplicationFont(":/assets/fonts/Oxanium.ttf");
  qmlRegisterType<Chrome>("FieldSignal", 1, 0, "Chrome");
  qRegisterMetaType<phone::Line *>();   // Shell.modem.lines arrives as slots (see modem.h)

  QCommandLineParser parser;
  parser.addHelpOption();
  parser.addPositionalArgument("target", "a section (network, appearance/personal), or search:text");
  parser.process(app);
  const auto target = parser.positionalArguments().value(0);

  const auto address = qEnvironmentVariable("FIELD_SIGNAL_REMOTE");
  if (address.isEmpty()) {
    fprintf(stderr, "field-signal-settings: no FIELD_SIGNAL_REMOTE (start it from the shell)\n");
    return 2;
  }
  QRemoteObjectNode node;
  if (!node.connectToNode(QUrl(address))) {
    fprintf(stderr, "field-signal-settings: cannot reach the shell at %s\n", qPrintable(address));
    return 1;
  }
  // gone in this order at the end: the pages, the lines, the shell's copy — then the node
  auto *shell = node.acquireDynamic("Shell");
  auto *engine = new QQmlApplicationEngine;
  RemoteLines *lines = nullptr;
  engine->rootContext()->setContextProperty("settingsTarget", target);
  QObject::connect(shell, &QRemoteObjectReplica::initialized, &app, [&] {
    lines = new RemoteLines(&node, shell->property("modem").value<QObject *>(), nullptr);
    engine->rootContext()->setContextProperty("Shell", shell);
    engine->rootContext()->setContextProperty("SettingsLines", lines);
    engine->load(QUrl("qrc:/qml/SettingsApp.qml"));
    if (engine->rootObjects().isEmpty()) { QCoreApplication::exit(1); return; }
    if (const auto dir = qEnvironmentVariable("FIELD_SIGNAL_SETTINGS_TOUR"); !dir.isEmpty()) tour(*engine, dir);
  });
  // the shell gone (restarted: a new address): this window has nothing to show any more
  QObject::connect(shell, &QRemoteObjectReplica::stateChanged, &app, [](QRemoteObjectReplica::State state) {
    if (state == QRemoteObjectReplica::Suspect) QTimer::singleShot(1500, qApp, &QCoreApplication::quit);
  });
  QTimer::singleShot(8000, &app, [shell] {
    if (shell->isInitialized()) return;
    fprintf(stderr, "field-signal-settings: the shell does not answer\n");
    QCoreApplication::exit(1);
  });
  const int code = app.exec();
  delete engine;
  delete lines;
  delete shell;
  return code;
}

#include "settingsapp.moc"
