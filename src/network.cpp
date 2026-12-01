#include "network.h"
#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <gio/gio.h>
#include <memory>

namespace {
const QString NM = "org.freedesktop.NetworkManager";
const QString NMPath = "/org/freedesktop/NetworkManager";
const QString Props = "org.freedesktop.DBus.Properties";
using Interfaces = QMap<QString, QVariantMap>;

bool clean(const QString &s, int limit = 256) {
  return s.size() <= limit && !s.contains(QChar(0)) && !s.contains('\n') && !s.contains('\r');
}
bool uuidValid(const QString &s) { return !QUuid(s).isNull(); }
bool ip(const QString &s, int family) {
  const QHostAddress a(s);
  return family == 4 ? a.protocol() == QAbstractSocket::IPv4Protocol : a.protocol() == QAbstractSocket::IPv6Protocol;
}
bool ipPrefix(const QString &s, int family) {
  const auto parts = s.split('/');
  bool ok = false;
  const int prefix = parts.value(1).toInt(&ok);
  return parts.size() == 2 && ip(parts[0], family) && ok && prefix >= 0 && prefix <= (family == 4 ? 32 : 128);
}
bool domain(const QString &s) { return QRegularExpression("^(?=.{1,253}$)[A-Za-z0-9_]([A-Za-z0-9_-]{0,62})(\\.[A-Za-z0-9_-]{1,63})*\\.?$").match(s).hasMatch(); }
bool mac(const QString &s) { return QRegularExpression("^([0-9A-Fa-f]{2}:){5}[0-9A-Fa-f]{2}$").match(s).hasMatch(); }
bool wgKey(const QString &s) { return QRegularExpression("^[A-Za-z0-9+/]{42}[AEIMQUYcgkosw480]=$").match(s).hasMatch(); }
bool host(const QString &s) { return ip(s, 4) || ip(s, 6) || domain(s); }
QStringList items(const QString &s) { return s.split(QRegularExpression("[,\\s]+"), Qt::SkipEmptyParts); }
QString yesNo(const QVariant &v) {
  if (v.typeId() == QMetaType::Bool) return v.toBool() ? "yes" : "no";
  const auto s = v.toString();
  return s == "yes" || s == "true" ? "yes" : s == "no" || s == "false" ? "no" : QString();
}
QString unescape(const QString &s) {
  QString out;
  bool escaped = false;
  for (QChar c : s) {
    if (escaped) { out += c; escaped = false; }
    else if (c == '\\') escaped = true;
    else out += c;
  }
  return out;
}
QString errorKey(const QString &error) {
  if (error.contains("Not authorized", Qt::CaseInsensitive) || error.contains("NotAuthorized") || error.contains("AccessDenied") || error.contains("PermissionDenied")
      || error.contains("insufficient privileges", Qt::CaseInsensitive)) return "settingsPermission";
  if (error.contains("Secrets were required", Qt::CaseInsensitive) || error.contains("no secrets", Qt::CaseInsensitive)) return "networkWrongPassword";
  return "settingsActionFailed";
}
QString uuidIn(const QByteArray &output) {
  const auto m = QRegularExpression("\\(([0-9a-fA-F-]{36})\\)").match(QString::fromUtf8(output));
  return m.hasMatch() ? m.captured(1) : QString();
}
}

Network::Network(QObject *parent, const QString &toolDirectory)
    : QObject(parent), m_toolDirectory(toolDirectory),
      m_bus(qEnvironmentVariable("FIELD_SIGNAL_NM_BUS") == "session" ? QDBusConnection::sessionBus() : QDBusConnection::systemBus()) {
  if (m_toolDirectory.isEmpty())
    m_bus.connect(NM, NMPath, Props, "PropertiesChanged", this, SLOT(refresh()));
  loadProxy();     // the programs the shell starts get it from the first one
}
Network::~Network() {
  for (auto *process : std::as_const(m_jobs)) {
    disconnect(process, nullptr, this, nullptr);
    process->kill();
    process->waitForFinished(100);
  }
}

QString Network::tool() const {
  if (!m_toolDirectory.isEmpty()) {
    const auto candidate = m_toolDirectory + "/nmcli";
    return QFileInfo(candidate).isExecutable() ? candidate : QString();
  }
  return QStandardPaths::findExecutable("nmcli");
}

void Network::run(const QStringList &args, Done done, const QByteArray &input, int timeout) {
  const auto program = tool();
  if (program.isEmpty()) { done({false, {}, "settingsToolMissing"}); return; }
  auto *process = new QProcess(this);
  m_jobs.insert(process);
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("LC_ALL", "C");
  environment.insert("LANG", "C");
  process->setProcessEnvironment(environment);
  auto *timer = new QTimer(process);
  timer->setSingleShot(true);
  connect(timer, &QTimer::timeout, process, [process] { process->kill(); });
  auto settled = std::make_shared<bool>(false);
  auto complete = [this, process, done, settled](bool ok, const QString &reason = {}) {
    if (*settled) return;
    *settled = true;
    const auto out = process->readAllStandardOutput();
    const auto err = QString::fromUtf8(process->readAllStandardError().left(2048));
    m_jobs.remove(process);
    process->deleteLater();
    done({ok, out.left(2 * 1024 * 1024), reason.isEmpty() ? err : reason});
  };
  connect(process, &QProcess::finished, this, [complete](int code, QProcess::ExitStatus status) { complete(code == 0 && status == QProcess::NormalExit); });
  connect(process, &QProcess::errorOccurred, this, [complete](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) complete(false, "settingsToolMissing"); });
  connect(process, &QProcess::started, this, [process, secret = QByteArray(input)]() mutable {
    if (!secret.isEmpty()) process->write(secret);
    secret.fill('\0');
    process->closeWriteChannel();
  });
  timer->start(timeout);
  process->start(program, args);
}

void Network::begin() { m_busy = true; m_message.clear(); Q_EMIT changed(); }
// a press while another change runs: said so, not swallowed
bool Network::refuseBusy() {
  if (!m_busy) return false;
  m_message = "settingsBusyItem";
  Q_EMIT changed();
  return true;
}
void Network::finish(bool ok, const QString &message) {
  m_busy = false;
  m_message = message.isEmpty() ? (ok ? QString() : "settingsActionFailed") : message;
  Q_EMIT changed();
}
void Network::clearMessage() {
  if (m_message.isEmpty()) return;
  m_message.clear();
  Q_EMIT changed();
}

QVariantMap Network::parseShow(const QByteArray &text) {
  QVariantMap out;
  for (const auto &line : QString::fromUtf8(text).split('\n', Qt::SkipEmptyParts)) {
    const int colon = line.indexOf(':');
    if (colon <= 0) continue;
    auto key = line.left(colon);
    const auto value = unescape(line.mid(colon + 1));
    // "IP4.ADDRESS[1]", "IP4.DNS[2]": the values of one key, in order
    if (const auto m = QRegularExpression("^(.*)\\[\\d+\\]$").match(key); m.hasMatch()) {
      auto list = out.value(m.captured(1)).toStringList();
      list << value;
      out[m.captured(1)] = list;
      continue;
    }
    out[key] = value == "--" ? QString() : value;
  }
  return out;
}

void Network::refresh() {
  run({"networking"}, [this](Result r) {
    if (r.ok) m_state["networking"] = QString::fromUtf8(r.output).trimmed() == "enabled";
    m_state["available"] = r.ok;
    Q_EMIT changed();
  });
  readChecks();
  loadProxy();
}

void Network::readChecks() {
  if (!m_toolDirectory.isEmpty()) return;
  auto call = QDBusMessage::createMethodCall(NM, NMPath, Props, "GetAll");
  call << NM;
  auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(call, 5000), this);
  connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
    const QDBusMessage reply = w->reply();
    w->deleteLater();
    if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) return;
    const auto all = qdbus_cast<QVariantMap>(reply.arguments().first());
    static const QStringList levels{"unknown", "none", "portal", "limited", "full"};
    m_state["connectivity"] = levels.value(all.value("Connectivity").toInt(), "unknown");
    m_state["checkAvailable"] = all.value("ConnectivityCheckAvailable").toBool();
    m_state["checkEnabled"] = all.value("ConnectivityCheckEnabled").toBool();
    m_state["portalUrl"] = all.value("ConnectivityCheckUri").toString();
    Q_EMIT changed();
  });
}

void Network::setNetworking(bool on) {
  if (refuseBusy()) return;
  begin();
  run({"networking", on ? "on" : "off"}, [this](Result r) { finish(r.ok, r.ok ? QString() : errorKey(r.error)); refresh(); });
}

void Network::setConnectivityCheck(bool on) {
  if (refuseBusy() || !m_toolDirectory.isEmpty()) return;
  begin();
  auto call = QDBusMessage::createMethodCall(NM, NMPath, Props, "Set");
  call << NM << "ConnectivityCheckEnabled" << QVariant::fromValue(QDBusVariant(on));
  auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(call, 30000), this);
  connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher *w) {
    const QDBusMessage reply = w->reply();
    w->deleteLater();
    const bool ok = reply.type() != QDBusMessage::ErrorMessage;
    finish(ok, ok ? QString() : errorKey(reply.errorName()));
    readChecks();
  });
}

void Network::open(const QString &uuid) {
  if (!uuidValid(uuid)) return;
  if (uuid != m_openUuid) { m_secret.clear(); m_profile.clear(); }
  m_openUuid = uuid;
  run({"--terse", "--escape", "yes", "connection", "show", "uuid", uuid}, [this, uuid](Result r) {
    if (uuid != m_openUuid) return;
    if (!r.ok) { m_profile = {{"uuid", uuid}, {"available", false}}; Q_EMIT changed(); return; }
    const auto settings = parseShow(r.output);
    const auto device = settings.value("GENERAL.DEVICES").toString();
    m_profile = {{"uuid", uuid}, {"available", true}, {"settings", settings}, {"device", QVariantMap{}},
                 {"active", !device.isEmpty()}};
    Q_EMIT changed();
    if (device.isEmpty()) return;
    run({"--terse", "--escape", "yes", "device", "show", device}, [this, uuid](Result d) {
      if (uuid != m_openUuid || !d.ok) return;
      m_profile["device"] = parseShow(d.output);
      Q_EMIT changed();
    });
  });
}

void Network::close() {
  m_openUuid.clear();
  m_profile.clear();
  m_secret.clear();
  Q_EMIT changed();
}

QString Network::checked(const QString &key, const QVariant &value) {
  const QString v = value.toString().trimmed();
  const QString empty = " ";
  static const QStringList flags{"connection.autoconnect", "802-11-wireless.hidden", "ipv4.ignore-auto-dns", "ipv4.ignore-auto-routes",
                                 "ipv4.never-default", "ipv6.ignore-auto-dns", "ipv6.ignore-auto-routes", "ipv6.never-default",
                                 "802-1x.system-ca-certs"};
  if (flags.contains(key)) return yesNo(value);
  auto oneOf = [&](const QStringList &allowed) { return allowed.contains(v) ? (v.isEmpty() ? empty : v) : QString(); };
  auto list = [&](const std::function<bool(const QString &)> &good) {
    const auto parts = items(v);
    for (const auto &p : parts) if (!good(p)) return QString();
    return parts.isEmpty() ? empty : parts.join(',');
  };
  if (key == "connection.id") return !v.isEmpty() && clean(v, 64) ? v : QString();
  if (key == "connection.autoconnect-priority") {
    bool ok = false;
    const int n = v.toInt(&ok);
    return ok && n >= -999 && n <= 999 ? QString::number(n) : QString();
  }
  if (key == "connection.metered") return oneOf({"yes", "no", "unknown"});
  if (key == "connection.dns-over-tls") return oneOf({"default", "no", "opportunistic", "yes"});
  // shown to every user, or to this one only
  if (key == "connection.permissions") {
    if (v == "all" || v.isEmpty()) return empty;
    const auto user = qEnvironmentVariable("USER");
    return v == "me" && QRegularExpression("^[a-z_][a-z0-9_-]{0,31}$").match(user).hasMatch() ? "user:" + user : QString();
  }
  if (key == "connection.secondaries") return list(uuidValid);
  if (key == "802-11-wireless.cloned-mac-address" || key == "802-3-ethernet.cloned-mac-address")
    return v.isEmpty() || QStringList{"preserve", "permanent", "random", "stable"}.contains(v) || mac(v) ? (v.isEmpty() ? empty : v) : QString();
  if (key == "802-11-wireless.band") return oneOf({"", "a", "bg"});
  if (key == "802-11-wireless.bssid") return v.isEmpty() || mac(v) ? (v.isEmpty() ? empty : v.toUpper()) : QString();
  if (key == "802-3-ethernet.mtu") {
    bool ok = false;
    const int n = v.isEmpty() || v == "auto" ? 0 : v.toInt(&ok);
    return (v.isEmpty() || v == "auto" || ok) && (n == 0 || (n >= 576 && n <= 9000)) ? QString::number(n) : QString();
  }
  if (key == "ipv4.method") return oneOf({"auto", "manual", "link-local", "shared", "disabled"});
  if (key == "ipv6.method") return oneOf({"auto", "dhcp", "manual", "link-local", "ignore", "disabled", "shared"});
  if (key == "ipv4.addresses") return list([](const QString &a) { return ipPrefix(a, 4); });
  if (key == "ipv6.addresses") return list([](const QString &a) { return ipPrefix(a, 6); });
  if (key == "ipv4.gateway") return v.isEmpty() ? empty : ip(v, 4) ? v : QString();
  if (key == "ipv6.gateway") return v.isEmpty() ? empty : ip(v, 6) ? v : QString();
  if (key == "ipv4.dns") return list([](const QString &a) { return ip(a, 4); });
  if (key == "ipv6.dns") return list([](const QString &a) { return ip(a, 6); });
  if (key == "ipv4.dns-search" || key == "ipv6.dns-search") return list(domain);
  if (key == "ipv4.routes" || key == "ipv6.routes") {
    // "10.0.0.0/8 192.168.1.1 100, 172.16.0.0/12": destination, next hop, metric
    const int family = key.startsWith("ipv4") ? 4 : 6;
    QStringList routes;
    for (const auto &route : v.split(',', Qt::SkipEmptyParts)) {
      const auto parts = route.simplified().split(' ');
      if (parts.isEmpty() || parts.size() > 3 || !ipPrefix(parts[0], family)) return QString();
      if (parts.size() > 1 && !ip(parts[1], family)) return QString();
      bool ok = true;
      if (parts.size() > 2 && (parts[2].toUInt(&ok) > 4294967294u || !ok)) return QString();
      routes << parts.join(' ');
    }
    return routes.isEmpty() ? empty : routes.join(',');
  }
  if (key == "ipv6.ip6-privacy") return oneOf({"-1", "0", "1", "2"});
  if (key == "802-1x.eap") return oneOf({"peap", "ttls", "tls", "pwd"});
  if (key == "802-1x.phase2-auth") return oneOf({"", "mschapv2", "pap", "gtc", "mschap", "chap", "md5"});
  if (key == "802-1x.identity" || key == "802-1x.anonymous-identity") return v.isEmpty() ? empty : clean(v) ? v : QString();
  if (key == "802-1x.domain-suffix-match") return v.isEmpty() ? empty : domain(v) ? v : QString();
  if (key == "802-1x.ca-cert" || key == "802-1x.client-cert" || key == "802-1x.private-key") {
    if (v.isEmpty()) return empty;
    const QFileInfo file(v.startsWith("file://") ? QUrl(v).toLocalFile() : v);
    return file.isAbsolute() && file.isFile() && file.isReadable() && clean(file.absoluteFilePath(), 1024) ? file.absoluteFilePath() : QString();
  }
  return {};
}

void Network::set(const QString &uuid, const QVariantMap &values) {
  if (refuseBusy() || !uuidValid(uuid) || values.isEmpty()) return;
  QStringList args{"connection", "modify", "uuid", uuid};
  for (auto it = values.begin(); it != values.end(); ++it) {
    const auto value = checked(it.key(), it.value());
    if (value.isEmpty()) { m_message = "networkInvalid:" + it.key(); Q_EMIT changed(); return; }
    args << it.key() << (value == " " ? QString() : value);
  }
  begin();
  run(args, [this, uuid](Result r) {
    if (!r.ok) { finish(false, errorKey(r.error)); return; }
    // connected: the change now (reapply keeps the link; a change it cannot take reconnects)
    const auto device = uuid == m_openUuid ? m_profile.value("settings").toMap().value("GENERAL.DEVICES").toString() : QString();
    if (device.isEmpty()) { finish(true, "networkSaved"); open(uuid); return; }
    run({"device", "reapply", device}, [this, uuid](Result a) {
      if (a.ok) { finish(true, "networkSaved"); open(uuid); return; }
      run({"--wait", "30", "connection", "up", "uuid", uuid}, [this, uuid](Result u) {
        finish(u.ok, u.ok ? "networkSaved" : errorKey(u.error));
        open(uuid);
      }, {}, 40000);
    });
  });
}

void Network::revealSecret(const QString &uuid) {
  if (!uuidValid(uuid) || uuid != m_openUuid) return;
  const auto settings = m_profile.value("settings").toMap();
  const auto type = settings.value("connection.type").toString();
  QString key;
  if (type == "802-11-wireless")
    key = settings.value("802-11-wireless-security.key-mgmt") == "wpa-eap" ? "802-1x.password" : "802-11-wireless-security.psk";
  else if (type == "802-3-ethernet" && !settings.value("802-1x.eap").toString().isEmpty()) key = "802-1x.password";
  else if (type == "gsm") key = "gsm.password";
  if (key.isEmpty()) return;
  run({"--show-secrets", "--get-values", key, "connection", "show", "uuid", uuid}, [this, uuid](Result r) {
    if (uuid != m_openUuid) return;
    m_secret = r.ok ? QString::fromUtf8(r.output).trimmed() : QString();
    if (!r.ok) m_message = errorKey(r.error);
    Q_EMIT changed();
  });
}

void Network::changeSecret(const QString &uuid, const QString &value) {
  if (refuseBusy() || !uuidValid(uuid) || uuid != m_openUuid || !m_toolDirectory.isEmpty()) return;
  const auto settings = m_profile.value("settings").toMap();
  const auto mgmt = settings.value("802-11-wireless-security.key-mgmt").toString();
  QString setting, key;
  if (mgmt == "wpa-psk" || mgmt == "sae") { setting = "802-11-wireless-security"; key = "psk"; }
  else if (mgmt == "wpa-eap" || !settings.value("802-1x.eap").toString().isEmpty()) { setting = "802-1x"; key = "password"; }
  if (setting.isEmpty() || !clean(value, 256) || value.isEmpty()
      || (mgmt == "wpa-psk" && !((value.toUtf8().size() >= 8 && value.toUtf8().size() <= 63) || QRegularExpression("^[A-Fa-f0-9]{64}$").match(value).hasMatch()))
      || (mgmt == "sae" && value.toUtf8().size() > 63)) {
    m_message = "settingsInvalidInput";
    Q_EMIT changed();
    return;
  }
  begin();
  qDBusRegisterMetaType<Interfaces>();
  // the saved password over D-Bus (never on a command line): the settings with their secrets,
  // this one changed, written back
  auto path = QDBusMessage::createMethodCall(NM, NMPath + "/Settings", NM + ".Settings", "GetConnectionByUuid");
  path << uuid;
  auto *w = new QDBusPendingCallWatcher(m_bus.asyncCall(path, 10000), this);
  connect(w, &QDBusPendingCallWatcher::finished, this, [this, uuid, setting, key, value](QDBusPendingCallWatcher *w) {
    const QDBusMessage reply = w->reply();
    w->deleteLater();
    if (reply.type() == QDBusMessage::ErrorMessage) { finish(false, errorKey(reply.errorName())); return; }
    const auto connection = qdbus_cast<QDBusObjectPath>(reply.arguments().value(0)).path();
    auto get = QDBusMessage::createMethodCall(NM, connection, NM + ".Settings.Connection", "GetSettings");
    auto *g = new QDBusPendingCallWatcher(m_bus.asyncCall(get, 10000), this);
    connect(g, &QDBusPendingCallWatcher::finished, this, [this, uuid, connection, setting, key, value](QDBusPendingCallWatcher *g) {
      const QDBusMessage got = g->reply();
      g->deleteLater();
      if (got.type() == QDBusMessage::ErrorMessage) { finish(false, errorKey(got.errorName())); return; }
      auto all = qdbus_cast<Interfaces>(got.arguments().value(0));
      all[setting][key] = value;
      all[setting][key + "-flags"] = uint(0);       // kept by the system, as before
      auto update = QDBusMessage::createMethodCall(NM, connection, NM + ".Settings.Connection", "Update");
      update << QVariant::fromValue(all);
      auto *u = new QDBusPendingCallWatcher(m_bus.asyncCall(update, 30000), this);
      connect(u, &QDBusPendingCallWatcher::finished, this, [this, uuid](QDBusPendingCallWatcher *u) {
        const QDBusMessage done = u->reply();
        u->deleteLater();
        const bool ok = done.type() != QDBusMessage::ErrorMessage;
        m_secret.clear();
        finish(ok, ok ? "networkSaved" : errorKey(done.errorName()));
        open(uuid);
      });
    });
  });
}

void Network::connectEnterprise(const QVariantMap &a) {
  if (refuseBusy()) return;
  const auto ssid = a.value("ssid").toString(), device = a.value("device").toString();
  const auto eap = a.value("eap").toString(), phase2 = a.value("phase2").toString();
  const auto identity = a.value("identity").toString(), anonymous = a.value("anonymous").toString();
  const auto password = a.value("password").toString(), keyPassword = a.value("keyPassword").toString();
  const bool tls = eap == "tls";
  auto invalid = [this] { m_message = "settingsInvalidInput"; Q_EMIT changed(); };
  if (ssid.toUtf8().isEmpty() || ssid.toUtf8().size() > 32 || !clean(ssid, 32) || !QRegularExpression("^[A-Za-z0-9_.-]{1,15}$").match(device).hasMatch()
      || checked("802-1x.eap", eap).isEmpty() || identity.isEmpty() || !clean(identity) || !clean(anonymous)
      || !clean(password) || !clean(keyPassword) || (!tls && password.isEmpty())) { invalid(); return; }
  QStringList args{"connection", "add", "type", "wifi", "ifname", device, "con-name", ssid, "ssid", ssid,
                   "wifi-sec.key-mgmt", "wpa-eap", "802-1x.eap", eap, "802-1x.identity", identity};
  if (!anonymous.isEmpty()) args << "802-1x.anonymous-identity" << anonymous;
  if (!tls && eap != "pwd") {
    const auto p2 = phase2.isEmpty() ? QString(eap == "ttls" ? "pap" : "mschapv2") : phase2;
    if (checked("802-1x.phase2-auth", p2).isEmpty()) { invalid(); return; }
    args << "802-1x.phase2-auth" << p2;
  }
  for (const auto &[field, nmKey] : {std::pair{"caCert", "802-1x.ca-cert"}, std::pair{"domain", "802-1x.domain-suffix-match"},
                                     std::pair{"clientCert", "802-1x.client-cert"}, std::pair{"privateKey", "802-1x.private-key"}}) {
    const auto value = a.value(field).toString();
    if (value.isEmpty()) continue;
    const auto normal = checked(nmKey, value);
    if (normal.isEmpty() || normal == " ") { invalid(); return; }
    args << nmKey << normal;
  }
  if (tls && (a.value("clientCert").toString().isEmpty() || a.value("privateKey").toString().isEmpty())) { invalid(); return; }
  // no CA given: the system's certificates (an unchecked server is not offered)
  if (a.value("caCert").toString().isEmpty()) args << "802-1x.system-ca-certs" << "yes";
  if (a.value("hidden").toBool()) args << "802-11-wireless.hidden" << "yes";
  args << (tls ? "802-1x.private-key-password-flags" : "802-1x.password-flags") << "0";
  begin();
  const QByteArray secret = tls ? "802-1x.private-key-password:" + keyPassword.toUtf8() + "\n" : "802-1x.password:" + password.toUtf8() + "\n";
  run(args, [this, secret](Result r) {
    const auto uuid = uuidIn(r.output);
    if (!r.ok || uuid.isEmpty()) { finish(false, errorKey(r.error)); return; }
    run({"--wait", "60", "connection", "up", "uuid", uuid, "passwd-file", "/dev/stdin"}, [this, uuid](Result u) {
      // not taken (a wrong password, a refused account): not kept — the next tap opens this form
      // again instead of retrying the saved mistake
      if (!u.ok) run({"connection", "delete", "uuid", uuid}, [](Result) {});
      finish(u.ok, u.ok ? "networkConnected" : errorKey(u.error));
    }, secret, 70000);
  });
}

QString Network::wireGuardConfig(const QVariantMap &a) {
  const auto privateKey = a.value("privateKey").toString().trimmed(), publicKey = a.value("publicKey").toString().trimmed();
  const auto preshared = a.value("presharedKey").toString().trimmed(), endpoint = a.value("endpoint").toString().trimmed();
  const auto addresses = items(a.value("addresses").toString()), dns = items(a.value("dns").toString());
  auto allowed = items(a.value("allowedIps").toString());
  if (allowed.isEmpty()) allowed = {"0.0.0.0/0", "::/0"};
  bool keepOk = true;
  const int keepalive = a.value("keepalive").toString().isEmpty() ? 0 : a.value("keepalive").toString().toInt(&keepOk);
  if (!wgKey(privateKey) || !wgKey(publicKey) || (!preshared.isEmpty() && !wgKey(preshared)) || addresses.isEmpty() || !keepOk
      || keepalive < 0 || keepalive > 65535) return {};
  for (const auto &address : addresses) if (!ipPrefix(address, 4) && !ipPrefix(address, 6)) return {};
  for (const auto &server : dns) if (!ip(server, 4) && !ip(server, 6)) return {};
  for (const auto &net : allowed) if (!ipPrefix(net, 4) && !ipPrefix(net, 6)) return {};
  // host:port, [v6]:port
  const auto m = QRegularExpression("^(\\[([0-9A-Fa-f:.]+)\\]|([^:\\s\\[\\]]+)):(\\d{1,5})$").match(endpoint);
  if (!m.hasMatch() || m.captured(4).toInt() < 1 || m.captured(4).toInt() > 65535
      || !(m.captured(2).isEmpty() ? host(m.captured(3)) : ip(m.captured(2), 6))) return {};
  QString conf = "[Interface]\nPrivateKey = " + privateKey + "\nAddress = " + addresses.join(", ") + "\n";
  if (!dns.isEmpty()) conf += "DNS = " + dns.join(", ") + "\n";
  conf += "\n[Peer]\nPublicKey = " + publicKey + "\n";
  if (!preshared.isEmpty()) conf += "PresharedKey = " + preshared + "\n";
  conf += "Endpoint = " + endpoint + "\nAllowedIPs = " + allowed.join(", ") + "\n";
  if (keepalive > 0) conf += "PersistentKeepalive = " + QString::number(keepalive) + "\n";
  return conf;
}

void Network::addWireGuard(const QVariantMap &a) {
  if (refuseBusy()) return;
  const auto name = a.value("name").toString().trimmed();
  const auto conf = wireGuardConfig(a);
  if (conf.isEmpty() || name.isEmpty() || !clean(name, 64)) { m_message = "settingsInvalidInput"; Q_EMIT changed(); return; }
  // the interface is named after the file: wg-<letters of the name>, at most 15 characters
  QString interface = "wg-" + QString(name).toLower().remove(QRegularExpression("[^a-z0-9]")).left(12);
  if (interface == "wg-") interface = "wg-vpn";
  auto dir = std::make_shared<QTemporaryDir>();
  const auto path = dir->filePath(interface + ".conf");
  QFile file(path);
  if (!dir->isValid() || !file.open(QIODevice::WriteOnly)) { finish(false); return; }
  file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);   // the private key
  file.write(conf.toUtf8());
  file.close();
  begin();
  run({"connection", "import", "type", "wireguard", "file", path}, [this, dir, name](Result r) {
    dir->remove();
    const auto uuid = uuidIn(r.output);
    if (!r.ok || uuid.isEmpty()) { finish(false, errorKey(r.error)); return; }
    run({"connection", "modify", "uuid", uuid, "connection.id", name, "connection.autoconnect", "no"},
        [this](Result m) { finish(true, m.ok ? "networkVpnAdded" : "networkVpnAdded"); });
  });
}

// ---------------------------------------------------------------- proxy (GNOME's settings)
namespace {
GSettings *proxySettings() {
  auto *source = g_settings_schema_source_get_default();
  if (!source) return nullptr;
  auto *schema = g_settings_schema_source_lookup(source, "org.gnome.system.proxy", TRUE);
  if (!schema) return nullptr;
  auto *settings = g_settings_new_full(schema, nullptr, nullptr);
  g_settings_schema_unref(schema);
  return settings;
}
QString text(GSettings *s, const char *key) {
  char *v = g_settings_get_string(s, key);
  QString out = QString::fromUtf8(v ? v : "");
  g_free(v);
  return out;
}
}

static bool proxyAllowed(const QString &toolDirectory) {
  // tests: only with the memory backend (never the person's own settings)
  return toolDirectory.isEmpty() || qEnvironmentVariable("GSETTINGS_BACKEND") == "memory";
}

void Network::loadProxy() {
  if (!proxyAllowed(m_toolDirectory)) return;
  auto *settings = proxySettings();
  if (!settings) { m_proxy = {{"available", false}}; Q_EMIT changed(); return; }
  QVariantMap proxy{{"available", true}, {"mode", text(settings, "mode")}, {"url", text(settings, "autoconfig-url")}};
  QStringList ignore;
  if (auto **hosts = g_settings_get_strv(settings, "ignore-hosts")) {
    for (auto **h = hosts; *h; ++h) ignore << QString::fromUtf8(*h);
    g_strfreev(hosts);
  }
  proxy["ignore"] = ignore.join(", ");
  for (const char *kind : {"http", "https", "socks"}) {
    auto *child = g_settings_get_child(settings, kind);
    proxy[kind] = text(child, "host");
    proxy[QString(kind) + "Port"] = g_settings_get_int(child, "port");
    g_object_unref(child);
  }
  g_object_unref(settings);
  m_proxy = proxy;
  Q_EMIT changed();
}

void Network::setProxy(const QVariantMap &p) {
  if (!proxyAllowed(m_toolDirectory)) return;
  const auto mode = p.value("mode").toString(), url = p.value("url").toString().trimmed();
  auto invalid = [this] { m_message = "settingsInvalidInput"; Q_EMIT changed(); };
  if (!QStringList{"none", "manual", "auto"}.contains(mode)) { invalid(); return; }
  if (mode == "auto" && !QRegularExpression("^(https?|file)://[^\\s]{1,1000}$").match(url).hasMatch()) { invalid(); return; }
  for (const char *kind : {"http", "https", "socks"}) {
    const auto h = p.value(kind).toString().trimmed();
    bool ok = true;
    const int port = p.value(QString(kind) + "Port").toString().isEmpty() ? 0 : p.value(QString(kind) + "Port").toString().toInt(&ok);
    if ((!h.isEmpty() && !host(h)) || !ok || port < 0 || port > 65535 || (!h.isEmpty() && port == 0)) { invalid(); return; }
  }
  const auto ignore = items(p.value("ignore").toString());
  for (const auto &i : ignore) if (!QRegularExpression("^[A-Za-z0-9.*:/_\\[\\]-]{1,255}$").match(i).hasMatch()) { invalid(); return; }
  auto *settings = proxySettings();
  if (!settings) { finish(false); return; }
  g_settings_set_string(settings, "mode", mode.toUtf8().constData());
  g_settings_set_string(settings, "autoconfig-url", url.toUtf8().constData());
  QList<QByteArray> hosts;
  for (const auto &i : ignore) hosts << i.toUtf8();
  QList<const char *> strv;
  for (const auto &h : hosts) strv << h.constData();
  strv << nullptr;
  g_settings_set_strv(settings, "ignore-hosts", strv.data());
  for (const char *kind : {"http", "https", "socks"}) {
    auto *child = g_settings_get_child(settings, kind);
    g_settings_set_string(child, "host", p.value(kind).toString().trimmed().toUtf8().constData());
    g_settings_set_int(child, "port", p.value(QString(kind) + "Port").toInt());
    g_object_unref(child);
  }
  g_settings_sync();
  g_object_unref(settings);
  m_message = "networkSaved";
  loadProxy();
}

QMap<QString, QString> Network::proxyVariables(const QVariantMap &p) {
  QMap<QString, QString> env;
  if (p.value("mode") != "manual") return env;
  auto address = [&](const char *kind, const QString &scheme) {
    const auto h = p.value(kind).toString();
    const int port = p.value(QString(kind) + "Port").toInt();
    if (h.isEmpty() || port <= 0) return QString();
    return scheme + "://" + (h.contains(':') ? "[" + h + "]" : h) + ":" + QString::number(port) + "/";
  };
  const auto http = address("http", "http"), https = address("https", "http"), socks = address("socks", "socks5");
  if (!http.isEmpty()) env["http_proxy"] = http;
  if (!https.isEmpty()) env["https_proxy"] = https;
  else if (!http.isEmpty()) env["https_proxy"] = http;
  if (!socks.isEmpty()) env["all_proxy"] = socks;
  const auto ignore = items(p.value("ignore").toString());
  if (!ignore.isEmpty()) env["no_proxy"] = ignore.join(',');
  // the same in capitals: some programs read only those
  for (const auto &key : env.keys()) env[key.toUpper()] = env[key];
  return env;
}
QMap<QString, QString> Network::proxyEnvironment() const { return proxyVariables(m_proxy); }
