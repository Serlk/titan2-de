// Settings as a program of its own (field-signal-settings): the shell's side — its objects
// over Qt Remote Objects, the calls with an answer, and opening the program at a target.
#include "shell.h"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMetaMethod>
#ifdef FIELD_SIGNAL_REMOTE
#include <QLocalServer>
#include <QRemoteObjectHost>
#endif

namespace {
QString settingsProgram() { return QCoreApplication::applicationDirPath() + "/field-signal-settings"; }
const QString SettingsAppId = "org.fieldsignal.Settings";
}

void Shell::stopRemote() {
#ifdef FIELD_SIGNAL_REMOTE
  delete m_remote;
  m_remote = nullptr;
  m_remoteLines.clear();
#endif
}

void Shell::startRemote() {
#ifdef FIELD_SIGNAL_REMOTE
  if (m_remote) return;
  // beside the control socket (the session's private directory), else the runtime directory
  auto address = qEnvironmentVariable("FIELD_SIGNAL_REMOTE");
  if (address.isEmpty()) {
    const auto control = qEnvironmentVariable("FIELD_SIGNAL_CONTROL");
    const auto dir = !control.isEmpty() ? QFileInfo(control).absolutePath()
                                        : qEnvironmentVariable("XDG_RUNTIME_DIR", QDir::tempPath());
    address = "local:" + dir + "/field-signal-remote-" + QString::number(QCoreApplication::applicationPid());
  }
  QLocalServer::removeServer(address.mid(6));
  qRegisterMetaType<phone::Line *>();   // Shell.modem.lines: saved as slots (see modem.h)
  QRemoteObjectHost::setLocalServerOptions(QLocalServer::UserAccessOption);   // this user only
  m_remote = new QRemoteObjectHost(this);
  if (!m_remote->setHostUrl(QUrl(address)) || !m_remote->enableRemoting(this, "Shell")) {
    qWarning("Settings: no remote objects at %s", qPrintable(address));
    delete m_remote;
    m_remote = nullptr;
    return;
  }
  qputenv("FIELD_SIGNAL_REMOTE", address.toUtf8());     // for the settings program the shell starts
  // the SIM lines, each its own object (a list of objects does not travel): "line:<slot>"
  auto lines = [this] {
    if (!m_remote || !m_modem) return;
    for (auto *line : m_modem->lines()) {
      if (m_remoteLines.contains(line)) continue;
      m_remoteLines.insert(line);
      connect(line, &QObject::destroyed, this, [this, line] { m_remoteLines.remove(line); });
      m_remote->enableRemoting(line, "line:" + QString::number(line->slot()));
    }
  };
  if (m_modem) connect(m_modem.get(), &phone::Modems::linesChanged, this, lines);
  lines();
#endif
}

bool Shell::separateSettings() const {
#ifdef FIELD_SIGNAL_REMOTE
  return m_remote && QFileInfo(settingsProgram()).isExecutable();
#else
  return false;
#endif
}

void Shell::openSettings(const QString &target) {
  if (!separateSettings()) {
    // the shell's own page (no settings program here)
    presentPage("settings");
    if (target.startsWith("search:")) {
      const auto text = target.mid(7);
      QTimer::singleShot(0, this, [this, text] { Q_EMIT settingsSearchRequested(text); });
    } else if (!target.isEmpty()) Q_EMIT settingsSectionRequested(target);
    return;
  }
  // one Settings, as on Android: its window brought forward and told where to go
  if (const auto windows = windowsForApp(SettingsAppId, {}); !windows.isEmpty()) {
    openTask(windows.first());
    Q_EMIT settingsRequested(target);
    return;
  }
  // starting already (no window yet): told, not started twice
  if (m_settingsStarted.isValid() && m_settingsStarted.elapsed() < 4000) {
    Q_EMIT settingsRequested(target);
    return;
  }
  m_settingsStarted.start();
  QStringList args;
  if (!target.isEmpty()) args << target;
  if (!QProcess::startDetached(settingsProgram(), args)) {
    qWarning("Settings: cannot start %s", qPrintable(settingsProgram()));
    m_settingsStarted.invalidate();
  }
}

void Shell::request(const QString &target, const QString &method, const QVariantList &args, const QString &token) {
  static const QStringList objects{"looks", "hotspot", "hardware", "fingerprint", "network"};
  QObject *object = this;
  if (!target.isEmpty()) {
    object = objects.contains(target) ? property(target.toUtf8()).value<QObject *>() : nullptr;
    if (!object) { Q_EMIT replied(token, {}); return; }
  }
  // the invokable of that name taking these many arguments
  const auto *meta = object->metaObject();
  QMetaMethod found;
  for (int i = meta->methodOffset(); i < meta->methodCount() && !found.isValid(); ++i) {
    const auto m = meta->method(i);
    if (m.name() == method.toUtf8() && m.parameterCount() == args.size() && m.access() == QMetaMethod::Public
        && (m.methodType() == QMetaMethod::Method || m.methodType() == QMetaMethod::Slot))
      found = m;
  }
  if (!found.isValid() || args.size() > 9) { Q_EMIT replied(token, {}); return; }
  QVariantList converted;
  for (int i = 0; i < args.size(); ++i) {
    QVariant v = args[i];
    const QMetaType type(found.parameterType(i));
    if (type.id() != QMetaType::QVariant && !v.convert(type)) { Q_EMIT replied(token, {}); return; }
    converted << v;
  }
  QVariant result;
  void *argv[10] = {};
  if (found.returnType() != QMetaType::Void) {
    result = QVariant(QMetaType(found.returnType()));
    argv[0] = result.data();
  }
  for (int i = 0; i < converted.size(); ++i)
    argv[i + 1] = found.parameterType(i) == QMetaType::QVariant ? static_cast<void *>(&converted[i]) : converted[i].data();
  QMetaObject::metacall(object, QMetaObject::InvokeMetaMethod, found.methodIndex(), argv);
  Q_EMIT replied(token, result);
}
