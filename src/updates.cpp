#include "updates.h"
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QRegularExpression>
#include <QStandardPaths>
#include <gio/gdesktopappinfo.h>

namespace {
const QString Kit = "org.freedesktop.PackageKit";
bool hasService(const QString &name) {
  auto *bus = QDBusConnection::systemBus().interface();
  return bus && (bus->isServiceRegistered(name).value() || bus->activatableServiceNames().value().contains(name));
}
bool hasDesktop(const char *id) {
  auto *info = g_desktop_app_info_new(id);
  if (!info) return false;
  g_object_unref(info);
  return true;
}
}  // namespace

Updates::Updates(QObject *parent) : QObject(parent) {}

QString Updates::backend() const {
  if (hasService(Kit)) return "packagekit";
  if (!QStandardPaths::findExecutable("apk").isEmpty()) return "apk";
  return "none";
}
bool Updates::flatpak() const { return !QStandardPaths::findExecutable("flatpak").isEmpty(); }
QString Updates::softwareCenter() const {
  for (const char *id : {"org.gnome.Software.desktop", "org.kde.discover.desktop"})
    if (hasDesktop(id)) return id;
  return {};
}
QString Updates::manualCommand() const {
  if (backend() == "apk") return "doas apk upgrade -a";
  if (!QStandardPaths::findExecutable("pacman").isEmpty()) return "sudo pacman -Syu";
  if (!QStandardPaths::findExecutable("apt").isEmpty()) return "sudo apt update && sudo apt upgrade";
  if (!QStandardPaths::findExecutable("dnf").isEmpty()) return "sudo dnf upgrade";
  return {};
}

QVariantList Updates::parseFlatpak(const QByteArray &text) {
  QVariantList out;
  for (const auto &raw : text.split('\n')) {
    const auto cols = QString::fromUtf8(raw).split('\t');
    if (cols.size() < 2 || cols[0].trimmed().isEmpty()) continue;
    out << QVariantMap{{"name", cols[0].trimmed()}, {"version", cols.value(1).trimmed()}, {"source", "flatpak"}, {"id", cols[0].trimmed()}};
  }
  return out;
}

QVariantList Updates::parseApk(const QByteArray &text) {
  // "musl-1.2.5-r1 aarch64 {musl} (MIT) [upgradable from: musl-1.2.4-r2]"
  static const QRegularExpression line("^(\\S+)-(\\d[^-\\s]*-r\\d+)\\s.*\\[upgradable from: \\S+\\]");
  QVariantList out;
  for (const auto &raw : text.split('\n')) {
    const auto m = line.match(QString::fromUtf8(raw).trimmed());
    if (m.hasMatch()) out << QVariantMap{{"name", m.captured(1)}, {"version", m.captured(2)}, {"source", "apk"}, {"id", m.captured(1)}};
  }
  return out;
}

QString Updates::transaction() {
  QDBusInterface kit(Kit, "/org/freedesktop/PackageKit", Kit, QDBusConnection::systemBus());
  QDBusReply<QDBusObjectPath> path = kit.call("CreateTransaction");
  if (!path.isValid()) return {};
  const auto p = path.value().path();
  auto bus = QDBusConnection::systemBus();
  bus.connect(Kit, p, Kit + ".Transaction", "Package", this, SLOT(packageFound(uint, QString, QString)));
  bus.connect(Kit, p, Kit + ".Transaction", "Finished", this, SLOT(transactionFinished(uint, uint)));
  bus.connect(Kit, p, Kit + ".Transaction", "ErrorCode", this, SLOT(transactionError(uint, QString)));
  return p;
}

void Updates::check() {
  if (m_busy) return;
  m_busy = true;
  m_installing = false;
  m_items.clear();
  m_system.clear();
  m_status = "updatesChecking";
  m_pending = 0;
  Q_EMIT changed();
  const auto kind = backend();
  if (kind == "packagekit") {
    m_path = transaction();
    if (!m_path.isEmpty()) {
      ++m_pending;
      QDBusInterface t(Kit, m_path, Kit + ".Transaction", QDBusConnection::systemBus());
      t.call("GetUpdates", quint64(0));
    }
  } else if (kind == "apk") {
    // in the background: apk may take seconds, the shell does not wait for it
    auto *apk = new QProcess(this);
    ++m_pending;
    connect(apk, &QProcess::finished, this, [this, apk](int code) {
      if (code == 0) m_system = parseApk(apk->readAllStandardOutput());
      apk->deleteLater();
      if (--m_pending <= 0) finishCheck();
    });
    connect(apk, &QProcess::errorOccurred, this, [this, apk](QProcess::ProcessError e) {
      if (e != QProcess::FailedToStart) return;
      apk->deleteLater();
      if (--m_pending <= 0) finishCheck();
    });
    apk->start("apk", {"list", "--upgradable"});
  }
  if (flatpak()) { ++m_pending; runFlatpak(false); }
  if (!m_pending) finishCheck();
}

void Updates::runFlatpak(bool update) {
  m_process.disconnect(this);
  connect(&m_process, &QProcess::finished, this, [this, update](int code) {
    // installing: its own end (a check's end would add the system's list a second time)
    if (update) { installDone(code == 0); return; }
    if (code == 0) m_items += parseFlatpak(m_process.readAllStandardOutput());
    if (--m_pending <= 0) finishCheck();
  });
  if (update) m_process.start("flatpak", {"update", "-y", "--noninteractive"});
  else m_process.start("flatpak", {"remote-ls", "--updates", "--columns=application,version"});
}

void Updates::packageFound(uint info, const QString &id, const QString &summary) {
  Q_UNUSED(info);
  if (m_installing) return;
  // "name;version;arch;repo"
  const auto parts = id.split(';');
  m_system << QVariantMap{{"name", parts.value(0)}, {"version", parts.value(1)}, {"source", "system"}, {"id", id}, {"summary", summary}};
}

void Updates::transactionError(uint, const QString &details) {
  m_status = details.contains("auth", Qt::CaseInsensitive) ? "updatesDenied" : "updatesFailed";
}

void Updates::transactionFinished(uint exit, uint) {
  if (m_installing) {
    m_installing = false;
    installDone(exit == 1);
    return;
  }
  if (--m_pending <= 0) finishCheck();
}

void Updates::finishCheck() {
  m_items = m_system + m_items;
  m_busy = false;
  if (m_status == "updatesChecking" || m_status == "updatesInstalling") m_status = m_items.isEmpty() ? "updatesNone" : "updatesFound";
  m_lastChecked = QDateTime::currentDateTime().toString("HH:mm");
  Q_EMIT changed();
}

// one installer ended (PackageKit, Flatpak); when all have: installed (the list is done with) or
// failed (the list stays, the failure is said — a Flatpak one too)
void Updates::installDone(bool ok) {
  if (!ok && m_status != "updatesDenied") m_status = "updatesFailed";
  if (--m_pending > 0) return;
  m_busy = false;
  if (m_status == "updatesInstalling") {
    m_status = "updatesInstalled";
    m_items.clear();
    m_system.clear();
  }
  Q_EMIT changed();
}

void Updates::install() {
  if (m_busy || m_items.isEmpty()) return;
  m_busy = true;
  m_status = "updatesInstalling";
  m_pending = 0;
  Q_EMIT changed();
  QStringList ids;
  for (const auto &v : m_items)
    if (v.toMap()["source"] == "system") ids << v.toMap()["id"].toString();
  if (!ids.isEmpty() && backend() == "packagekit") {
    m_path = transaction();
    if (!m_path.isEmpty()) {
      ++m_pending;
      m_installing = true;
      QDBusInterface t(Kit, m_path, Kit + ".Transaction", QDBusConnection::systemBus());
      t.call("UpdatePackages", quint64(1) /* only trusted */, ids);
    }
  }
  if (flatpak() && std::any_of(m_items.begin(), m_items.end(), [](const QVariant &v) { return v.toMap()["source"] == "flatpak"; })) {
    ++m_pending;
    runFlatpak(true);
  }
  if (!m_pending) { m_busy = false; m_status = "updatesManual"; Q_EMIT changed(); }
}
