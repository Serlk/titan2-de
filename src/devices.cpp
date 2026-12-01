#include "devices.h"
#include "stableorder.h"
#include "tomlfile.h"
#include <csignal>
#include <sys/prctl.h>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QUuid>
#include <QFutureWatcher>
#include <QtConcurrent>
#include <gio/gdesktopappinfo.h>
#include <algorithm>
#include <cmath>

namespace {
const QString nm = "org.freedesktop.NetworkManager";
const QString mm = "org.freedesktop.ModemManager1";
const QString props = "org.freedesktop.DBus.Properties";
QVariantMap object(const QDBusMessage &reply) {
  if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) return {};
  return qdbus_cast<QVariantMap>(reply.arguments().first());
}
DBusObjects objects(const QDBusMessage &reply) {
  if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) return {};
  return qdbus_cast<DBusObjects>(reply.arguments().first());
}
QString pathOf(const QVariant &v) { return qdbus_cast<QDBusObjectPath>(v).path(); }
QStringList pathsOf(const QVariant &v) {
  QStringList result;
  for (const auto &p : qdbus_cast<QList<QDBusObjectPath>>(v)) result << p.path();
  return result;
}
bool uuidValid(const QString &s) { return !QUuid(s).isNull(); }
bool clean(const QString &s, int limit = 256) {
  return s.size() <= limit && !s.contains(QChar(0)) && !s.contains('\n') && !s.contains('\r');
}
QString read(const QString &path) {
  QFile f(path);
  return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
}
}

QString Devices::errorKey(const QString &error) {
  auto has = [&error](const char *text) { return error.contains(QLatin1String(text), Qt::CaseInsensitive); };
  if (has("NotAuthorized") || has("Not authorized") || has("AccessDenied") || has("Permission") || has("polkit") || has("insufficient privileges"))
    return "settingsPermission";
  // NetworkManager (nmcli, LC_ALL=C)
  if (has("Secrets were required") || has("no secrets") || has("psk: property is invalid")) return "networkWrongPassword";
  if (has("could not be found") || has("No network with SSID")) return "networkNotFound";
  if (has("IP configuration could not be reserved") || has("no available address")) return "networkNoAddress";
  if (has("No suitable device") || has("device not available") || has("is strictly unmanaged")) return "networkDeviceUnavailable";
  if (has("Timeout expired") || has("timed out") || has("Timeout was reached")) return "networkTimeout";
  return "settingsActionFailed";
}

QString Devices::actionKey(const QString &action, const QVariantMap &args) {
  const auto id = args.value("id").toString(), device = args.value("device").toString();
  return !id.isEmpty() ? id : !device.isEmpty() ? device : action;
}

Devices::Devices(QObject *parent, const QString &toolDirectory) : QObject(parent), m_toolDirectory(toolDirectory) {
  qDBusRegisterMetaType<DBusInterfaces>();
  qDBusRegisterMetaType<DBusObjects>();
  for (const auto &section : {"network", "mobile", "bluetooth", "audio", "display", "power", "locale", "storage", "session", "defaults"})
    m_data[section] = QVariantMap{{"available", false}, {"loading", false}, {"status", "settingsNotLoaded"}};
  if (m_toolDirectory.isEmpty()) {
    m_bluetooth = std::make_unique<Bluetooth>();
    // every change of BlueZ's (a device, its battery, the agent's question) is the section at once
    connect(m_bluetooth.get(), &Bluetooth::changed, this, [this] {
      if (m_loading.contains("bluetooth")) return;
      publish("bluetooth", m_bluetooth->data());
    });
    connect(m_bluetooth.get(), &Bluetooth::serviceRequested, this, &Devices::serviceRequested);
  }
  m_routes = QSettings().value("audio/routes").toMap();
  if (m_toolDirectory.isEmpty()) {
    auto connection = QDBusConnection::systemBus();
    auto *watcher = new QDBusServiceWatcher(mm, connection, QDBusServiceWatcher::WatchForUnregistration, this);
    connect(watcher, &QDBusServiceWatcher::serviceUnregistered, this, [this] { refresh("mobile"); });
    connection.connect(mm, QString(), props, "PropertiesChanged", this, SLOT(busEvent(QDBusMessage)));
    connection.connect(mm, QString(), "org.freedesktop.DBus.ObjectManager", "InterfacesAdded", this, SLOT(busEvent(QDBusMessage)));
    connection.connect(mm, QString(), "org.freedesktop.DBus.ObjectManager", "InterfacesRemoved", this, SLOT(busEvent(QDBusMessage)));
  }
  m_displayTimer.setInterval(1000);
  connect(&m_displayTimer, &QTimer::timeout, this, [this] {
    m_displayTrial["seconds"] = m_displayTrial.value("seconds").toInt() - 1;
    Q_EMIT changed();
    if (m_displayTrial.value("seconds").toInt() <= 0) confirmDisplay(false);
  });
}
void Devices::becomeDefaultAgent() {
  m_defaultAgent = true;
  if (m_bluetooth) m_bluetooth->becomeDefaultAgent();
}
QVariantMap Devices::serviceRequest() const { return m_bluetooth ? m_bluetooth->service() : QVariantMap(); }
void Devices::answerService(bool allow, bool always) {
  if (m_bluetooth) m_bluetooth->answerService(allow, always);
}
Devices::~Devices() {
  m_bluetooth.reset();       // first: its last signals still reach a whole Devices
  for (auto *process : std::as_const(m_jobs)) {
    disconnect(process, nullptr, this, nullptr);
    process->kill();
    process->waitForFinished(100);
  }
}
QString Devices::tool(const QString &name) const {
  if (!m_toolDirectory.isEmpty()) {
    const QString candidate = m_toolDirectory + '/' + name;
    return QFileInfo(candidate).isExecutable() ? candidate : QString();
  }
  return QStandardPaths::findExecutable(name);
}
// The shell's own lock screen, installed next to the shell
QString Devices::lockScreen() const {
  const auto path = QCoreApplication::applicationDirPath() + "/field-signal-lock";
  return m_toolDirectory.isEmpty() && QFileInfo(path).isExecutable() ? path : QString();
}
void Devices::clearMessage() { m_message.clear(); Q_EMIT changed(); }
void Devices::publish(const QString &section, QVariantMap values) {
  values["loading"] = false;
  if (!values.contains("status")) values["status"] = values.value("available").toBool() ? "settingsReady" : "settingsUnavailable";
  m_loading.remove(section);
  m_data[section] = values;
  Q_EMIT changed();
}
void Devices::run(const QString &program, const QStringList &args, Done done, QByteArray input, int timeout) {
  const auto executable = tool(program);
  if (executable.isEmpty()) { done({false, {}, "settingsToolMissing"}); return; }
  auto *process = new QProcess(this);
  m_jobs.insert(process);
  auto environment = QProcessEnvironment::systemEnvironment();
  environment.insert("LC_ALL", "C");
  environment.insert("LANG", "C");
  if (program == "niri") environment.insert("NIRI_SOCKET", m_compositor);
  process->setProcessEnvironment(environment);
  auto *timer = new QTimer(process);
  timer->setSingleShot(true);
  auto complete = std::make_shared<bool>(false);
  auto output = std::make_shared<QByteArray>();
  auto error = std::make_shared<QByteArray>();
  auto callback = [this, process, timer, complete, output, error, done](bool success, const QString &reason = {}) {
    if (*complete) return;
    *complete = true;
    timer->stop();
    *output += process->readAllStandardOutput();
    *error += process->readAllStandardError();
    m_jobs.remove(process);
    process->deleteLater();
    done({success, output->left(2 * 1024 * 1024), reason.isEmpty() ? QString::fromUtf8(error->left(2048)) : reason});
  };
  connect(process, &QProcess::readyReadStandardOutput, this, [process, output] {
    *output += process->readAllStandardOutput();
    if (output->size() > 2 * 1024 * 1024) process->kill();
  });
  connect(process, &QProcess::readyReadStandardError, this, [process, error] {
    *error += process->readAllStandardError();
    if (error->size() > 65536) process->kill();
  });
  connect(process, &QProcess::finished, this, [callback](int code, QProcess::ExitStatus status) { callback(code == 0 && status == QProcess::NormalExit); });
  connect(process, &QProcess::errorOccurred, this, [callback](QProcess::ProcessError error) {
    if (error == QProcess::FailedToStart) callback(false, "settingsToolMissing");
  });
  connect(timer, &QTimer::timeout, process, [process] { process->kill(); });
  connect(process, &QProcess::started, this, [process, input = std::move(input)]() mutable {
    if (!input.isEmpty()) process->write(input);
    input.fill('\0'); input.clear();
    process->closeWriteChannel();
  });
  timer->start(timeout);
  process->start(executable, args);
}
void Devices::bus(const QString &service, const QString &path, const QString &interface, const QString &method,
                  const QVariantList &args, BusDone done, int timeout) {
  auto request = QDBusMessage::createMethodCall(service, path, interface, method);
  request.setArguments(args);
  auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(request, timeout), this);
  connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, done] {
    QDBusMessage reply = watcher->reply();
    watcher->deleteLater();
    done(reply);
  });
}
void Devices::batch(const QString &section, const QString &program, const QList<QStringList> &commands,
                    std::function<QVariantMap(const QList<Result> &)> parse) {
  auto results = std::make_shared<QList<Result>>(commands.size());
  auto left = std::make_shared<int>(commands.size());
  for (int i = 0; i < commands.size(); ++i) run(program, commands[i], [this, section, results, left, parse, i](Result result) {
    (*results)[i] = result;
    if (--*left == 0) publish(section, parse(*results));
  });
}
bool Devices::known(const QString &section, const QString &list, const QString &key, const QString &value) const {
  if (value.isEmpty()) return false;
  for (const auto &row : m_data.value(section).toMap().value(list).toList())
    if (row.toMap().value(key).toString() == value) return true;
  return false;
}
void Devices::refresh(const QString &section) {
  if (!m_data.contains(section) || m_loading.contains(section)) return;
  m_loading.insert(section);
  auto state = m_data.value(section).toMap(); state["loading"] = true; m_data[section] = state;
  Q_EMIT changed();
  if (section == "network") refreshNetwork();
  else if (section == "mobile") refreshMobile();
  else if (section == "bluetooth") refreshBluetooth();
  else if (section == "audio") refreshAudio();
  else if (section == "display") refreshDisplay();
  else if (section == "power") refreshPower();
  else if (section == "locale") refreshLocale();
  else if (section == "storage") refreshStorage();
  else if (section == "defaults") refreshDefaults();
  else refreshSession();
}
void Devices::finish(bool ok, const QString &section, const QString &message, const QString &key) {
  const auto action = m_pending.take(key).toString();
  m_message = message.isEmpty() ? (ok ? "settingsApplied" : "settingsActionFailed") : message;
  if (!ok) m_failure = {{"action", action}, {"id", key}, {"message", m_message}};
  else if (m_failure.value("id") == key) m_failure.clear();
  Q_EMIT changed();
  Q_EMIT actionFinished(ok);
  // A read started before a mutation may still be pending. Wait until it settles.
  auto *retry = new QTimer(this);
  connect(retry, &QTimer::timeout, this, [this, section, retry] {
    if (m_loading.contains(section)) return;
    retry->stop(); retry->deleteLater(); refresh(section);
  });
  retry->start(100);
}
void Devices::execute(const QString &section, const QString &program, const QStringList &args, QByteArray input, const QString &key) {
  run(program, args, [this, section, key](Result r) { finish(r.ok, section, r.ok ? QString() : errorKey(r.error), key); }, std::move(input), 65000);
}
void Devices::executeBus(const QString &section, const QString &service, const QString &path,
                         const QString &interface, const QString &method, const QVariantList &args, const QString &key) {
  bus(service, path, interface, method, args, [this, section, key](const QDBusMessage &reply) {
    const bool ok = reply.type() != QDBusMessage::ErrorMessage;
    finish(ok, section, ok ? QString() : errorKey(reply.errorName() + " " + reply.errorMessage()), key);
  }, 60000);
}
QList<QStringList> Devices::parseRows(const QByteArray &text) {
  QList<QStringList> result;
  for (const auto &line : QString::fromUtf8(text).split('\n', Qt::SkipEmptyParts)) {
    QStringList fields; QString field; bool escaped = false;
    for (QChar c : line) {
      if (escaped) { field += c; escaped = false; }
      else if (c == '\\') escaped = true;
      else if (c == ':') { fields << field; field.clear(); }
      else field += c;
    }
    if (escaped) field += '\\';
    fields << field;
    result << fields;
  }
  return result;
}
bool Devices::validSecret(const QString &value) { return clean(value, 4096); }
void Devices::listen(const QString &section, const QString &program, const QStringList &args, const QString &ignore) {
  if (m_monitors.contains(section) || !m_toolDirectory.isEmpty() || tool(program).isEmpty()) return;
  auto *process = new QProcess(this);
  m_monitors[section] = process; m_jobs.insert(process);
  auto *debounce = new QTimer(process);
  debounce->setSingleShot(true); debounce->setInterval(400);
  connect(debounce, &QTimer::timeout, this, [this, section] { refresh(section); });
  connect(process, &QProcess::readyReadStandardOutput, this, [process, debounce, ignore] {
    const QRegularExpression skip(ignore);
    bool relevant = false;
    while (process->canReadLine()) {
      const auto line = QString::fromUtf8(process->readLine());
      if (ignore.isEmpty() || !skip.match(line).hasMatch()) relevant = true;
    }
    if (relevant) debounce->start();
  });
  connect(process, &QProcess::readyReadStandardError, this, [process] { process->readAllStandardError(); });
  auto cleanup = [this, process, section] { m_monitors.remove(section); m_jobs.remove(process); process->deleteLater(); };
  connect(process, &QProcess::finished, this, [cleanup](int, QProcess::ExitStatus) { cleanup(); });
  connect(process, &QProcess::errorOccurred, this, [cleanup](QProcess::ProcessError e) { if (e == QProcess::FailedToStart) cleanup(); });
  // a monitor lives as long as the shell: killed with it (SIGTERM from the session's supervisor
  // skips destructors), never left behind as an orphan of init
  process->setChildProcessModifier([] { ::prctl(PR_SET_PDEATHSIG, SIGTERM); });
  process->start(tool(program), args);
}

void Devices::refreshNetwork() {
  const QStringList prefix{"--terse", "--escape", "yes", "--fields"};
  batch("network", "nmcli", {
    prefix + QStringList{"STATE,CONNECTIVITY,WIFI-HW,WIFI,WWAN-HW,WWAN", "general", "status"},
    prefix + QStringList{"DEVICE,TYPE,STATE,CONNECTION", "device", "status"},
    prefix + QStringList{"IN-USE,SSID,BSSID,SIGNAL,SECURITY,DEVICE,FREQ,CHAN,RATE", "device", "wifi", "list", "--rescan", "no"},
    prefix + QStringList{"NAME,UUID,TYPE,DEVICE,AUTOCONNECT", "connection", "show"}
  }, [this](const QList<Result> &r) {
    if (!r[0].ok) return QVariantMap{{"available", false}, {"status", r[0].error == "settingsToolMissing" ? "settingsToolMissing" : "settingsUnavailable"}, {"service", "NetworkManager / nmcli"}};
    QVariantMap result{{"available", true}};
    const auto general = parseRows(r[0].output);
    if (!general.isEmpty() && general.first().size() >= 6) {
      auto v = general.first();
      result["state"] = v[0]; result["connectivity"] = v[1];
      result["wifiHardware"] = v[2] == "enabled"; result["wifiEnabled"] = v[3] == "enabled";
      result["mobileHardware"] = v[4] == "enabled"; result["mobileEnabled"] = v[5] == "enabled";
    }
    QVariantList devices, networks, profiles;
    for (const auto &v : parseRows(r[1].output)) if (v.size() == 4)
      devices << QVariantMap{{"id", v[0]}, {"type", v[1]}, {"state", v[2]}, {"connection", v[3]}};
    // Keep BSSID and interface as identity: identical SSIDs may have different security.
    for (const auto &v : parseRows(r[2].output)) if (v.size() == 9 && !v[1].isEmpty()) {
      const int mhz = v[6].split(' ').value(0).toInt();
      networks << QVariantMap{{"active", v[0] == "*"}, {"ssid", v[1]}, {"bssid", v[2]},
                            {"signal", v[3].toInt()}, {"security", v[4] == "--" ? QString() : v[4]}, {"device", v[5]},
                            {"frequency", mhz}, {"band", mhz >= 5925 ? "6" : mhz >= 4900 ? "5" : mhz > 0 ? "2.4" : ""},
                            {"channel", v[7].toInt()}, {"rate", v[8]}};
    }
    std::stable_sort(networks.begin(), networks.end(), [](const QVariant &a, const QVariant &b) {
      return a.toMap()["signal"].toInt() > b.toMap()["signal"].toInt();
    });
    // by signal once; then the rows stay where they are while the signal wavers (a tap must
    // land on the network it was aimed at); the connected one first. Afresh on "Search".
    networks = stableOrder(m_wifiOrder, networks,
                           [](const QVariantMap &n) { return n["device"].toString() + '/' + n["bssid"].toString(); },
                           [](const QVariantMap &n) { return n["active"].toBool() ? 0 : 1; });
    for (const auto &v : parseRows(r[3].output)) if (v.size() == 5)
      profiles << QVariantMap{{"name", v[0]}, {"uuid", v[1]}, {"type", v[2]}, {"device", v[3]},
                             {"active", !v[3].isEmpty() && v[3] != "--"}, {"autoconnect", v[4] == "yes"}};
    result["devices"] = devices; result["networks"] = savedNetworks(networks, profiles); result["profiles"] = profiles;
    // which Wi-Fi profile is which network: the SSID of each, read once per profile (a tap on a
    // saved network connects it, no password asked again)
    for (const auto &v : profiles) {
      const auto p = v.toMap();
      const auto uuid = p["uuid"].toString();
      if (p["type"] != "802-11-wireless" || m_wifiSsids.contains(uuid)) continue;
      m_wifiSsids[uuid] = QString();
      // unescaped: an SSID with ":" or "\\" in it must match the network's own name
      run("nmcli", {"--terse", "--escape", "no", "--get-values", "802-11-wireless.ssid", "connection", "show", "uuid", uuid}, [this, uuid](Result r) {
        m_wifiSsids[uuid] = r.ok ? QString::fromUtf8(r.output).trimmed() : QString();
        auto network = m_data.value("network").toMap();
        network["networks"] = savedNetworks(network.value("networks").toList(), network.value("profiles").toList());
        m_data["network"] = network;
        Q_EMIT changed();
      });
    }
    // which GSM profile is "mobile data": the sim-id of each, read once per profile
    QStringList unknown;
    for (const auto &v : profiles) {
      const auto p = v.toMap();
      if (p["type"] == "gsm" && !m_gsmSims.contains(p["uuid"].toString())) unknown << p["uuid"].toString();
    }
    for (const auto &uuid : unknown) {
      m_gsmSims[uuid] = QString();
      run("nmcli", {"--terse", "--get-values", "gsm.sim-id", "connection", "show", "uuid", uuid}, [this, uuid](Result r) {
        m_gsmSims[uuid] = r.ok ? QString::fromUtf8(r.output).trimmed() : QString();
        auto network = m_data.value("network").toMap();
        network["mobileData"] = dataProfile(network.value("profiles").toList(), m_gsmSims, m_dataSim);
        m_data["network"] = network;
        Q_EMIT changed();
      });
    }
    QVariantMap data = dataProfile(profiles, m_gsmSims, m_dataSim);
    for (const auto &v : devices) {
      const auto d = v.toMap();
      if (d["type"] == "gsm" && d["connection"] == data.value("name") && !data.isEmpty())
        data["deviceState"] = d["state"];
    }
    result["mobileData"] = data;
    result["scanAvailable"] = r[2].ok;
    result["profilesAvailable"] = r[3].ok;
    result["advancedAvailable"] = !tool("nm-connection-editor").isEmpty();
    listen("network", "nmcli", {"monitor"});
    return result;
  });
}

void Devices::setDataSim(const QString &iccid) {
  if (iccid == m_dataSim) return;
  m_dataSim = iccid;
  auto network = m_data.value("network").toMap();
  if (network.isEmpty()) return;
  network["mobileData"] = dataProfile(network.value("profiles").toList(), m_gsmSims, m_dataSim);
  m_data["network"] = network;
  Q_EMIT changed();
}
QVariantMap Devices::dataProfile(const QVariantList &profiles, const QMap<QString, QString> &simIds,
                                 const QString &dataSim) {
  QVariantMap bySim, active, automatic, first;
  for (const auto &v : profiles) {
    const auto p = v.toMap();
    if (p["type"] != "gsm") continue;
    const auto sim = simIds.value(p["uuid"].toString());
    if (bySim.isEmpty() && !dataSim.isEmpty() && sim == dataSim) bySim = p;
    if (active.isEmpty() && p["active"].toBool()) active = p;
    if (automatic.isEmpty() && p["autoconnect"].toBool()) automatic = p;
    if (first.isEmpty()) first = p;
  }
  auto chosen = !bySim.isEmpty() ? bySim : !active.isEmpty() ? active : !automatic.isEmpty() ? automatic : first;
  if (chosen.isEmpty()) return {};
  return {{"uuid", chosen["uuid"]}, {"name", chosen["name"]}, {"active", chosen["active"]},
          {"autoconnect", chosen["autoconnect"]}, {"simId", simIds.value(chosen["uuid"].toString())}};
}
void Devices::refreshMobile() {
  bus(mm, "/org/freedesktop/ModemManager1", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", {}, [this](const QDBusMessage &reply) {
    if (reply.type() == QDBusMessage::ErrorMessage) {
      m_simIds.clear();
      publish("mobile", {{"available", false}, {"service", "ModemManager"}}); return;
    }
    const auto state = decodeMobile(objects(reply));
    m_simIds.clear();
    for (const auto &row : state.value("sims").toList()) {
      const auto sim = row.toMap();
      if (sim.value("present").toBool()) m_simIds[sim.value("path").toString()] = sim.value("simId").toString();
    }
    publish("mobile", state);
  });
}
QVariantMap Devices::decodeMobile(const DBusObjects &tree) {
    QVariantList modems, sims;
    for (auto it = tree.begin(); it != tree.end(); ++it) {
      if (!it.value().contains("org.freedesktop.ModemManager1.Modem")) continue;
      const auto modem = it.value().value("org.freedesktop.ModemManager1.Modem");
      const auto cellular = it.value().value("org.freedesktop.ModemManager1.Modem.Modem3gpp");
      auto slots = pathsOf(modem.value("SimSlots"));
      const auto current = pathOf(modem.value("Sim"));
      if (slots.isEmpty() && current != "/" && !current.isEmpty()) slots << current;
      uint signal = 0; bool recent = false;
      if (modem.value("SignalQuality").metaType() == QMetaType::fromType<QDBusArgument>()) {
        const auto quality = qvariant_cast<QDBusArgument>(modem.value("SignalQuality"));
        if (quality.currentType() == QDBusArgument::StructureType) { quality.beginStructure(); quality >> signal >> recent; quality.endStructure(); }
      }
      const auto primary = modem.value("PrimarySimSlot", 1).toUInt();
      modems << QVariantMap{{"path", it.key().path()}, {"name", modem.value("Model")}, {"manufacturer", modem.value("Manufacturer")},
                          {"port", modem.value("PrimaryPort")}, {"state", modem.value("State")}, {"operator", cellular.value("OperatorName")},
                          {"registration", cellular.value("RegistrationState")}, {"signal", signal}, {"signalRecent", recent},
                          {"technology", modem.value("AccessTechnologies")}, {"unlock", modem.value("UnlockRequired")},
                          {"primarySlot", primary}, {"slotCount", slots.size()}};
      for (int i = 0; i < slots.size(); ++i) {
        const auto sim = tree.value(QDBusObjectPath(slots[i])).value("org.freedesktop.ModemManager1.Sim");
        const bool present = slots[i] != "/" && !slots[i].isEmpty();
        const auto id = sim.value("SimIdentifier").toString();
        sims << QVariantMap{{"simId", id}, {"modemLabel", modem.value("Model")}, {"path", slots[i]}, {"modem", it.key().path()}, {"slot", i + 1}, {"present", present},
                           {"active", present && current == slots[i]}, {"operator", sim.value("OperatorName")},
                           {"suffix", id.right(4)}, {"esim", sim.value("SimType").toInt() == 2},
                           {"canSwitch", slots.size() > 1 && present && primary != uint(i + 1)}};
      }
    }
    return {{"available", true}, {"modems", modems}, {"sims", sims}, {"status", modems.isEmpty() ? "settingsNoModem" : "settingsReady"}};
}

void Devices::refreshBluetooth() {
  // BluezQt keeps the state; publishing it is all a refresh does
  publish("bluetooth", m_bluetooth ? m_bluetooth->data() : QVariantMap{{"available", false}, {"service", "BlueZ"}});
}
QVariantList Devices::savedNetworks(const QVariantList &networks, const QVariantList &profiles) const {
  QMap<QString, QString> bySsid;     // SSID → the profile's uuid (the most recently listed wins)
  for (const auto &v : profiles) {
    const auto p = v.toMap();
    const auto ssid = m_wifiSsids.value(p["uuid"].toString());
    if (p["type"] == "802-11-wireless" && !ssid.isEmpty()) bySsid[ssid] = p["uuid"].toString();
  }
  QVariantList out;
  for (const auto &v : networks) {
    auto n = v.toMap();
    n["saved"] = bySsid.value(n["ssid"].toString());
    out << n;
  }
  return out;
}
QList<QPair<int, QString>> Devices::routeMoves(const QVariantList &streams, const QVariantList &sinks, const QVariantMap &routes) {
  QSet<QString> present;
  for (const auto &v : sinks) present.insert(v.toMap().value("name").toString());
  QList<QPair<int, QString>> moves;
  for (const auto &v : streams) {
    const auto stream = v.toMap();
    const auto target = routes.value(stream.value("name").toString()).toString();
    // the bound output is not there now (headphones off): the stream stays where it is, and
    // goes back when it returns
    if (target.isEmpty() || !present.contains(target) || stream.value("sink").toString() == target) continue;
    moves << qMakePair(stream.value("index").toInt(), target);
  }
  return moves;
}
void Devices::setAudioRoute(const QString &app, const QString &sink) {
  if (app.isEmpty() || !clean(app) || !clean(sink)) return;
  if (sink.isEmpty()) m_routes.remove(app);
  else m_routes[app] = sink;
  QSettings().setValue("audio/routes", m_routes);
  m_routeTried.clear();
  // following the default again: back to the default output now
  if (sink.isEmpty()) {
    QString fallback;
    for (const auto &v : m_data.value("audio").toMap().value("sinks").toList())
      if (v.toMap().value("default").toBool()) fallback = v.toMap().value("name").toString();
    for (const auto &v : m_data.value("audio").toMap().value("streams").toList())
      if (v.toMap().value("name") == app && !fallback.isEmpty() && v.toMap().value("sink") != fallback)
        run("pactl", {"move-sink-input", QString::number(v.toMap().value("index").toInt()), fallback}, [](Result) {});
  }
  refresh("audio");
}
QVariantList Devices::parseAudio(const QByteArray &text, const QString &defaultName) {
  QVariantList result;
  for (const auto &item : QJsonDocument::fromJson(text).array()) {
    const auto entry = item.toObject();
    // a sink's monitor (what the speaker plays) is not a microphone: out, unless it is the default
    if (entry.value("properties").toObject().value("device.class").toString() == "monitor" &&
        entry.value("name").toString() != defaultName)
      continue;
    const auto volumes = entry.value("volume").toObject();
    double volume = 0;
    for (auto it = volumes.begin(); it != volumes.end(); ++it) volume += it.value().toObject().value("value").toDouble() / 65536.0 * 100;
    if (!volumes.isEmpty()) volume /= volumes.size();
    QVariantList ports;
    for (const auto &p : entry.value("ports").toArray()) {
      const auto port = p.toObject();
      ports << QVariantMap{{"name", port.value("name").toString()}, {"description", port.value("description").toString()}};
    }
    result << QVariantMap{{"name", entry.value("name").toString()}, {"index", entry.value("index").toInt()},
                          {"description", entry.value("description").toString()}, {"mute", entry.value("mute").toBool()},
                          {"volume", qRound(volume)}, {"default", entry.value("name").toString() == defaultName},
                          {"ports", ports}, {"activePort", entry.value("active_port").toString()}};
  }
  return result;
}
void Devices::refreshAudio() {
  batch("audio", "pactl", {{"--format=json", "list", "sinks"}, {"--format=json", "list", "sources"},
                           {"get-default-sink"}, {"get-default-source"}, {"--format=json", "list", "sink-inputs"}},
        [this](const QList<Result> &r) {
    if (!r[0].ok) return QVariantMap{{"available", false}, {"service", "PipeWire / PulseAudio / pactl"}};
    const auto sinks = parseAudio(r[0].output, QString::fromUtf8(r[2].output).trimmed());
    QMap<int, QString> sinkByIndex;
    for (const auto &v : sinks) sinkByIndex[v.toMap().value("index").toInt()] = v.toMap().value("name").toString();
    QVariantList streams;
    for (const auto &v : QJsonDocument::fromJson(r[4].output).array()) {
      const auto stream = v.toObject(); auto p = stream.value("properties").toObject();
      streams << QVariantMap{{"index", stream.value("index").toInt()}, {"name", p.value("application.name").toString(stream.value("name").toString())},
                             {"mute", stream.value("mute").toBool()}, {"sink", sinkByIndex.value(stream.value("sink").toInt())},
                             {"icon", p.value("application.icon_name").toString()}};
    }
    // a Bluetooth output that appears (headphones switched on or connected) becomes the default
    // output, as on a phone: WirePlumber keeps the person's last choice, and until headphones
    // were chosen once the sound stayed on the speaker. Gone again, WirePlumber falls back.
    QStringList names;
    for (const auto &v : sinks) names << v.toMap().value("name").toString();
    if (m_sinksSeen && m_defaultAgent)          // the phone's own session only, never a desktop's
      for (const auto &name : names)
        if (name.startsWith("bluez_output.") && !m_sinkNames.contains(name)) {
          run("pactl", {"set-default-sink", name}, [this](Result) { refresh("audio"); });
          break;
        }
    if (names != m_sinkNames) m_routeTried.clear();   // an output came or went: every bound stream is looked at again
    m_sinkNames = names;
    m_sinksSeen = true;
    // the programs bound to an output go (back) there
    for (const auto &[index, sink] : routeMoves(streams, sinks, m_routes)) {
      const auto key = QString("%1>%2").arg(index).arg(sink);
      if (m_routeTried.contains(key)) continue;      // asked once: a stream that may not move is not chased
      m_routeTried.insert(key);
      run("pactl", {"move-sink-input", QString::number(index), sink}, [this](Result) { refresh("audio"); });
    }
    QVariantList routes;
    for (auto it = m_routes.begin(); it != m_routes.end(); ++it) routes << QVariantMap{{"app", it.key()}, {"sink", it.value()}};
    // every pactl (ours included) is a PulseAudio client: its "new"/"remove" on client events
    // would refresh again — a loop of 5 pactl every ~0.6 s keeping PipeWire busy. Only the
    // devices, streams and server matter here.
    listen("audio", "pactl", {"subscribe"}, " on (client|module) ");
    return QVariantMap{{"available", true}, {"sinks", sinks},
                       {"sources", parseAudio(r[1].output, QString::fromUtf8(r[3].output).trimmed())}, {"streams", streams},
                       {"routes", routes}};
  });
}
void Devices::refreshPower() {
  QVariantList batteries;
  const QDir supplies("/sys/class/power_supply");
  for (const auto &name : supplies.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    const auto base = supplies.filePath(name) + '/';
    if (read(base + "type") != "Battery") continue;
    batteries << QVariantMap{{"name", name}, {"capacity", read(base + "capacity")}, {"state", read(base + "status")},
                             {"health", read(base + "health")}, {"cycles", read(base + "cycle_count")}};
  }
  bus("org.freedesktop.UPower.PowerProfiles", "/org/freedesktop/UPower/PowerProfiles", props, "GetAll", {"org.freedesktop.UPower.PowerProfiles"}, [this, batteries](const QDBusMessage &reply) {
    auto complete = [this, batteries](const QDBusMessage &r) {
      const auto p = object(r); QVariantList profiles;
      const auto list = qdbus_cast<QList<QVariantMap>>(p.value("Profiles"));
      for (const auto &v : list) profiles << v.value("Profile");
      publish("power", {{"available", true}, {"batteries", batteries}, {"profiles", profiles}, {"activeProfile", p.value("ActiveProfile")},
                        {"profileService", r.service()}, {"profileAvailable", r.type() != QDBusMessage::ErrorMessage},
                        {"degraded", p.value("PerformanceDegraded")}});
    };
    if (reply.type() != QDBusMessage::ErrorMessage) complete(reply);
    else bus("net.hadess.PowerProfiles", "/net/hadess/PowerProfiles", props, "GetAll", {"net.hadess.PowerProfiles"}, complete);
  });
}
void Devices::refreshDisplay() {
  QVariantList backlights;
  QDir dir("/sys/class/backlight");
  for (const auto &name : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
    const auto base = dir.filePath(name) + '/';
    const int maximum = read(base + "max_brightness").toInt();
    if (maximum > 0) backlights << QVariantMap{{"name", name}, {"value", qRound(read(base + "brightness").toDouble() / maximum * 100)},
                                              {"controllable", !tool("brightnessctl").isEmpty()}};
  }
  // the keyboard's own light (a LED class device, e.g. white:kbd_backlight): shown only — titan-gestured
  // owns it (KEYBOARD-BACKLIGHT-spec: one writer), its settings are Shell.keyLight
  QVariantList keyboard;
  QDir leds("/sys/class/leds");
  for (const auto &name : leds.entryList({"*kbd_backlight*"}, QDir::Dirs | QDir::NoDotAndDotDot | QDir::System)) {
    const auto base = leds.filePath(name) + '/';
    const int maximum = read(base + "max_brightness").toInt();
    if (maximum > 0) keyboard << QVariantMap{{"name", name}, {"value", qRound(read(base + "brightness").toDouble() / maximum * 100)},
                                            {"controllable", !tool("brightnessctl").isEmpty()}};
  }
  if (m_compositor.isEmpty()) { publish("display", {{"available", true}, {"backlights", backlights}, {"keyboardLights", keyboard}, {"outputs", QVariantList{}}, {"compositorAvailable", false}}); return; }
  run("niri", {"msg", "--json", "outputs"}, [this, backlights, keyboard](Result r) {
    QVariantList outputs;
    const auto map = QJsonDocument::fromJson(r.output).object();
    for (auto it = map.begin(); it != map.end(); ++it) {
      const auto out = it.value().toObject();
      outputs << QVariantMap{{"name", it.key()}, {"model", out.value("model").toString()},
                             {"logical", out.value("logical").toObject().toVariantMap()}, {"modes", out.value("modes").toArray().toVariantList()},
                             {"currentMode", out.value("current_mode").toInt(-1)}};
    }
    publish("display", {{"available", true}, {"backlights", backlights}, {"keyboardLights", keyboard}, {"outputs", outputs}, {"compositorAvailable", r.ok}});
  });
}
void Devices::refreshLocale() {
  bus("org.freedesktop.timedate1", "/org/freedesktop/timedate1", props, "GetAll", {"org.freedesktop.timedate1"}, [this](const QDBusMessage &reply) {
    const auto p = object(reply);
    QVariantMap result{{"available", reply.type() != QDBusMessage::ErrorMessage}, {"timezone", p.value("Timezone")},
                       {"ntp", p.value("NTP")}, {"canNtp", p.value("CanNTP")}, {"synchronized", p.value("NTPSynchronized")}};
    if (m_compositor.isEmpty()) { publish("locale", result); return; }
    run("niri", {"msg", "--json", "keyboard-layouts"}, [this, result](Result r) mutable {
      result["keyboard"] = QJsonDocument::fromJson(r.output).object().toVariantMap();
      publish("locale", result);
    });
  });
}
QVariantList Devices::userVolumes(const QVariantList &mounts) {
  static const QStringList pseudo{"tmpfs", "devtmpfs", "ramfs", "squashfs", "efivarfs", "overlay", "fuse.portal",
                                  "fuse.gvfsd-fuse", "autofs", "proc", "sysfs", "cgroup2", "nsfs"};
  static const QStringList places{"/home", "/media", "/run/media", "/mnt"};
  QVariantList out;
  QString rootDevice;
  for (const auto &m : mounts)
    if (m.toMap().value("path") == "/") rootDevice = m.toMap().value("device").toString();
  QStringList seen{rootDevice};
  for (const auto &value : mounts) {
    auto m = value.toMap();
    const auto path = m.value("path").toString(), device = m.value("device").toString();
    if (path == "/") { m["internal"] = true; out.prepend(m); continue; }
    if (pseudo.contains(m.value("type").toString()) || m.value("total").toDouble() <= 0) continue;
    const bool place = std::any_of(places.begin(), places.end(), [&](const QString &p) { return path == p || path.startsWith(p + '/'); });
    if (!place || (!device.isEmpty() && seen.contains(device))) continue;
    seen << device;
    out << m;
  }
  return out;
}
void Devices::refreshStorage() {
  QVariantList mounts;
  for (const auto &s : QStorageInfo::mountedVolumes()) {
    if (!s.isValid() || !s.isReady() || s.bytesTotal() <= 0) continue;
    mounts << QVariantMap{{"path", s.rootPath()}, {"name", s.displayName()}, {"type", QString::fromUtf8(s.fileSystemType())},
                          {"device", QString::fromUtf8(s.device())}, {"total", double(s.bytesTotal())},
                          {"free", double(s.bytesAvailable())}, {"readOnly", s.isReadOnly()}};
  }
  publish("storage", {{"available", true}, {"disks", userVolumes(mounts)}});
}
void Devices::refreshSession() {
  auto state = std::make_shared<QVariantMap>(QVariantMap{{"available", true}, {"compositorAvailable", !m_compositor.isEmpty()},
      {"lockAvailable", !m_compositor.isEmpty() && (!lockScreen().isEmpty() || !tool("swaylock").isEmpty())}, {"user", qEnvironmentVariable("USER")}});
  auto remaining = std::make_shared<int>(3);
  for (const auto &action : {"Suspend", "Reboot", "PowerOff"}) {
    bus("org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", QString("Can") + action, {},
      [this, state, remaining, key = QString(action)](const QDBusMessage &reply) {
        (*state)[key] = reply.type() != QDBusMessage::ErrorMessage && !reply.arguments().isEmpty() ? reply.arguments().first().toString() : "na";
        if (--*remaining == 0) publish("session", *state);
      });
  }
}

void Devices::upConnection(const QString &uuid, const QString &secret, const QString &secretKey, const QString &key, bool fresh) {
  QStringList args{"--wait", "50", "connection", "up", "uuid", uuid};
  QByteArray input;
  if (!secret.isEmpty()) {
    args << "passwd-file" << "/dev/stdin";
    input = secretKey.toUtf8() + ':' + secret.toUtf8() + '\n';
  }
  run("nmcli", args, [this, uuid, key, fresh](Result r) {
    if (r.ok) { finish(true, "network", {}, key); return; }
    // a network joined for the first time that did not take it (a wrong password): not kept,
    // as on Android — the next tap asks again instead of failing with the saved mistake
    if (fresh) run("nmcli", {"connection", "delete", "uuid", uuid}, [](Result) {});
    finish(false, "network", errorKey(r.error), key);
  }, std::move(input), 65000);
}
void Devices::inspectProfile(const QString &uuid) {
  if (!uuidValid(uuid) || !known("network", "profiles", "uuid", uuid)) return;
  run("nmcli", {"--terse", "--escape", "yes", "--fields",
      "connection.id,connection.uuid,connection.type,connection.autoconnect,ipv4.method,ipv4.addresses,ipv4.gateway,ipv4.dns,ipv4.ignore-auto-dns,ipv6.method",
      "connection", "show", "uuid", uuid}, [this, uuid](Result r) {
    QVariantMap profile{{"uuid", uuid}, {"available", r.ok}};
    for (const auto &row : parseRows(r.output)) if (row.size() >= 2) profile[row[0]] = row[1] == "--" ? QString() : row[1];
    Q_EMIT profileLoaded(profile);
  });
}
void Devices::answerPairing(bool accept, const QString &value) {
  if (m_bluetooth) m_bluetooth->answer(accept, value);
}
void Devices::perform(const QString &action, const QVariantMap &args) {
  const auto key = actionKey(action, args);
  const bool wasBusy = m_pending.contains(key);
  performNow(action, args);
  Q_EMIT performed(key, wasBusy || !m_displayTrial.isEmpty() ? "busy" : m_pending.contains(key) ? "started"
                        : m_message == "settingsInvalidInput" ? "invalid" : "done");
}
void Devices::performNow(const QString &action, const QVariantMap &args) {
  // a display change waits for "keep" or its countdown: said so, not swallowed
  if (!m_displayTrial.isEmpty()) { m_message = "settingsBusyItem"; Q_EMIT changed(); return; }
  const QString key = actionKey(action, args);
  // the same target already at work (a connection taking its time): said so, not dropped
  if (m_pending.contains(key)) { m_message = "settingsBusyItem"; Q_EMIT changed(); return; }
  m_message.clear();
  auto invalid = [this] { m_message = "settingsInvalidInput"; Q_EMIT changed(); };
  auto begin = [this, key, action] { m_pending[key] = action; Q_EMIT changed(); };
  auto nmAction = [this, begin, key](const QStringList &command) { begin(); execute("network", "nmcli", QStringList{"--wait", "50"} + command, {}, key); };
  const auto id = args.value("id").toString();
  const auto device = args.value("device").toString();
  const bool enabled = args.value("enabled").toBool();
  if (action == "wifiPower" || action == "mobilePower") {
    nmAction({"radio", action == "wifiPower" ? "wifi" : "wwan", enabled ? "on" : "off"});
  } else if (action == "scanWifi") {
    m_wifiOrder.clear();             // the person asked: ranked by signal again, now
    refresh("network");
    nmAction({"device", "wifi", "rescan"});
    // the rescan returns when it is asked for; the networks found come in seconds later (and
    // nmcli monitor says nothing of them): read again then
    for (int ms : {3500, 8000}) QTimer::singleShot(ms, this, [this] { refresh("network"); });
  } else if (action == "deviceDisconnect" || action == "deviceConnect") {
    if (!known("network", "devices", "id", device)) { invalid(); return; }
    nmAction({"device", action == "deviceDisconnect" ? "disconnect" : "connect", device});
  } else if (action == "connectionUp" || action == "connectionDown" || action == "connectionDelete" || action == "autoconnect") {
    if (!uuidValid(id) || !known("network", "profiles", "uuid", id)) { invalid(); return; }
    if (action == "connectionUp") {
      const auto secret = args.value("password").toString();
      const auto secretKey = args.value("secretKey").toString();
      if (!validSecret(secret) || (!secret.isEmpty() && !QStringList{"802-11-wireless-security.psk", "802-1x.password", "gsm.password", "vpn.secrets.password"}.contains(secretKey))) { invalid(); return; }
      begin(); upConnection(id, secret, args.value("secretKey").toString(), key);
    } else if (action == "autoconnect") nmAction({"connection", "modify", "uuid", id, "connection.autoconnect", enabled ? "yes" : "no"});
    else nmAction({"connection", action == "connectionDown" ? "down" : "delete", "uuid", id});
  } else if (action == "mobileData") {
    // the switch is SIM 1's NetworkManager profile, by uuid (§7): never the WWAN radio, which
    // would disable the modems and their calls; never MM's Simple.Connect
    const auto data = m_data.value("network").toMap().value("mobileData").toMap();
    if (data.isEmpty()) { m_message = "settingsNoDataProfile"; Q_EMIT changed(); return; }
    tomlfile::write(tomlfile::titanConfig("phone"), "data", enabled ? "true" : "false");
    nmAction({"connection", enabled ? "up" : "down", "uuid", data["uuid"].toString()});
  } else if (action == "mobileUse") {
    QVariantMap selected; QStringList other;
    for (const auto &row : m_data.value("network").toMap().value("profiles").toList()) {
      const auto p = row.toMap();
      if (p["type"] != "gsm" && p["type"] != "cdma") continue;
      if (p["uuid"] == id) selected = p;
      else if (p["active"].toBool()) other << p["uuid"].toString();
    }
    if (selected.isEmpty()) { invalid(); return; }
    begin();
    run("nmcli", {"--wait", "50", "connection", "up", "uuid", id}, [this, other, key](Result result) {
      if (!result.ok) { finish(false, "network", errorKey(result.error), key); return; }
      if (other.isEmpty()) { finish(true, "network", {}, key); return; }
      auto remaining = std::make_shared<int>(other.size());
      auto success = std::make_shared<bool>(true);
      for (const auto &uuid : other) run("nmcli", {"--wait", "15", "connection", "down", "uuid", uuid}, [this, remaining, success, key](Result r) {
        *success = *success && r.ok;
        if (--*remaining == 0) finish(*success, "network", {}, key);
      }, {}, 18000);
    }, {}, 55000);
  } else if (action == "wifiConnect" || action == "wifiHotspot" || action == "mobileCreate") {
    DBusInterfaces settings;
    const auto uuid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const auto password = args.value("password").toString();
    if (!validSecret(password)) { invalid(); return; }
    const bool remember = args.value("remember", true).toBool();
    QString secretKey;
    if (action == "wifiConnect" || action == "wifiHotspot") {
      const auto ssid = args.value("ssid").toString();
      const auto security = args.value("security").toString();
      if (ssid.toUtf8().isEmpty() || ssid.toUtf8().size() > 32 || !clean(ssid, 32)
          || !QStringList{"open", "wpa-psk", "sae", "owe"}.contains(security)
          || !known("network", "devices", "id", device)) { invalid(); return; }
      if (security == "wpa-psk" && !((password.toUtf8().size() >= 8 && password.toUtf8().size() <= 63)
          || QRegularExpression("^[A-Fa-f0-9]{64}$").match(password).hasMatch())) { invalid(); return; }
      if (security == "sae" && (password.isEmpty() || password.toUtf8().size() > 63)) { invalid(); return; }
      settings["connection"] = {{"id", ssid}, {"uuid", uuid}, {"type", "802-11-wireless"}, {"interface-name", device}, {"autoconnect", action == "wifiHotspot" ? false : remember}};
      settings["802-11-wireless"] = {{"ssid", ssid.toUtf8()}, {"mode", action == "wifiHotspot" ? "ap" : "infrastructure"}, {"hidden", args.value("hidden", false).toBool()}};
      if (security == "owe") settings["802-11-wireless-security"] = {{"key-mgmt", "owe"}};
      else if (security != "open") {
        settings["802-11-wireless-security"] = {{"key-mgmt", security}, {"psk-flags", uint(remember ? 0 : 2)}};
        if (remember) settings["802-11-wireless-security"]["psk"] = password;
        secretKey = "802-11-wireless-security.psk";
      }
    } else {
      const auto name = args.value("name").toString().trimmed();
      const auto apn = args.value("apn").toString().trimmed();
      const auto sim = args.value("sim").toString();
      const auto username = args.value("username").toString();
      // the card by its SIM object, or by its ICCID (the SIM cards of the phone layer)
      const auto simId = m_simIds.contains(sim) ? m_simIds[sim]
                         : (!args.value("iccid").toString().isEmpty() && m_simIds.values().contains(args.value("iccid").toString()))
                             ? args.value("iccid").toString() : QString();
      if (name.isEmpty() || !clean(name) || !QRegularExpression("^[A-Za-z0-9][A-Za-z0-9.-]{0,99}$").match(apn).hasMatch()
          || simId.isEmpty() || !clean(username)) { invalid(); return; }
      settings["connection"] = {{"id", name}, {"uuid", uuid}, {"type", "gsm"}, {"autoconnect", args.value("autoconnect", false).toBool()}};
      settings["gsm"] = {{"apn", apn}, {"sim-id", simId}, {"home-only", !args.value("roaming").toBool()}};
      if (!username.isEmpty()) settings["gsm"]["username"] = username;
      if (!password.isEmpty()) settings["gsm"]["password"] = password;
    }
    // a network saved already (its SSID known): that profile with the password given, no second one
    if (action == "wifiConnect") {
      const auto ssid = args.value("ssid").toString();
      for (const auto &v : m_data.value("network").toMap().value("profiles").toList()) {
        const auto saved = v.toMap().value("uuid").toString();
        if (m_wifiSsids.value(saved) != ssid || ssid.isEmpty()) continue;
        begin();
        upConnection(saved, password, secretKey, key);
        return;
      }
    }
    settings["ipv4"] = {{"method", action == "wifiHotspot" ? "shared" : "auto"}};
    settings["ipv6"] = {{"method", "auto"}};
    begin();
    bus(nm, "/org/freedesktop/NetworkManager/Settings", "org.freedesktop.NetworkManager.Settings", "AddConnection2",
        {QVariant::fromValue(settings), uint(1), QVariantMap{}},
        [this, uuid, password, secretKey, remember, action, key](const QDBusMessage &reply) {
      if (reply.type() == QDBusMessage::ErrorMessage) { finish(false, "network", errorKey(reply.errorName() + " " + reply.errorMessage()), key); return; }
      if (action == "mobileCreate") finish(true, "network", "settingsProfileCreated", key);
      else upConnection(uuid, remember ? QString() : password, secretKey, key, action == "wifiConnect");
    });
  } else if (action == "vpnImport") {
    const auto type = args.value("type").toString();
    const QFileInfo file(args.value("file").toString());
    if (!QStringList{"wireguard", "openvpn"}.contains(type) || !file.isAbsolute() || !file.isFile() || !file.isReadable()) { invalid(); return; }
    nmAction({"connection", "import", "type", type, "file", file.absoluteFilePath()});
  } else if (action == "profileIp") {
    const auto method = args.value("method").toString();
    const auto address = args.value("address").toString().trimmed();
    const auto gateway = args.value("gateway").toString().trimmed();
    const auto dns = args.value("dns").toString().trimmed();
    auto validIp = [](const QString &ip) { return QHostAddress(ip).protocol() == QAbstractSocket::IPv4Protocol; };
    auto parts = address.split('/'); bool prefixOk = false; const int prefix = parts.value(1).toInt(&prefixOk);
    if (!uuidValid(id) || !known("network", "profiles", "uuid", id) || !QStringList{"auto", "manual"}.contains(method)
        || (method == "manual" && (parts.size() != 2 || !validIp(parts[0]) || !prefixOk || prefix < 0 || prefix > 32))
        || (!gateway.isEmpty() && !validIp(gateway))) { invalid(); return; }
    for (const auto &server : dns.split(QRegularExpression("[,\\s]+"), Qt::SkipEmptyParts)) if (!validIp(server)) { invalid(); return; }
    QString normalizedDns = dns; normalizedDns.replace(QRegularExpression("[,\\s]+"), ",");
    nmAction({"connection", "modify", "uuid", id, "ipv4.method", method, "ipv4.addresses", method == "auto" ? QString() : address,
              "ipv4.gateway", method == "auto" ? QString() : gateway, "ipv4.dns", normalizedDns, "ipv4.ignore-auto-dns", dns.isEmpty() ? "no" : "yes",
              "ipv6.method", args.value("ipv6", true).toBool() ? "auto" : "disabled"});
  } else if (action == "simSlot") {
    const int slot = args.value("slot").toInt();
    bool found = false;
    for (const auto &v : m_data.value("mobile").toMap().value("sims").toList()) {
      auto s = v.toMap(); if (s["modem"] == id && s["slot"].toInt() == slot && s["canSwitch"].toBool()) found = true;
    }
    if (!found) { invalid(); return; }
    begin(); executeBus("mobile", mm, id, "org.freedesktop.ModemManager1.Modem", "SetPrimarySimSlot", {uint(slot)}, key);
  } else if (action == "simPin" || action == "simPuk") {
    const auto pin = args.value("pin").toString(), puk = args.value("puk").toString();
    if (!m_simIds.contains(id) || !QRegularExpression("^[0-9]{4,8}$").match(pin).hasMatch()
        || (action == "simPuk" && !QRegularExpression("^[0-9]{8}$").match(puk).hasMatch())) { invalid(); return; }
    begin(); executeBus("mobile", mm, id, "org.freedesktop.ModemManager1.Sim", action == "simPin" ? "SendPin" : "SendPuk",
                       action == "simPin" ? QVariantList{pin} : QVariantList{puk, pin}, key);
  } else if (action == "bluetoothPower" || action == "bluetoothScan" || action == "bluetoothVisible") {
    if (!known("bluetooth", "adapters", "path", id) || !m_bluetooth) { invalid(); return; }
    begin();
    m_bluetooth->perform(action, id, enabled, [this, key](bool ok, const QString &error) { finish(ok, "bluetooth", error, key); });
  } else if (action.startsWith("bluetooth")) {
    if (!known("bluetooth", "devices", "path", id) || !m_bluetooth) { invalid(); return; }
    if (!QStringList{"bluetoothPair", "bluetoothConnect", "bluetoothDisconnect", "bluetoothForget", "bluetoothTrust"}.contains(action)) { invalid(); return; }
    begin();
    m_bluetooth->perform(action, id, enabled, [this, key](bool ok, const QString &error) { finish(ok, "bluetooth", error, key); });
  } else if (action == "audioVolume" || action == "audioMute" || action == "audioDefault" || action == "audioPort") {
    const bool input = args.value("input").toBool();
    if (!known("audio", input ? "sources" : "sinks", "name", id)) { invalid(); return; }
    const auto kind = input ? QString("source") : QString("sink");
    QStringList command;
    if (action == "audioVolume") {
      const int value = args.value("value", -1).toInt();
      if (value < 0 || value > 100) { invalid(); return; }
      command = {"set-" + kind + "-volume", id, QString::number(value) + '%'};
    } else if (action == "audioMute") command = {"set-" + kind + "-mute", id, enabled ? "1" : "0"};
    else if (action == "audioDefault") command = {"set-default-" + kind, id};
    else {
      bool found = false; const auto port = args.value("port").toString();
      for (const auto &v : m_data.value("audio").toMap().value(input ? "sources" : "sinks").toList()) if (v.toMap()["name"] == id)
        for (const auto &p : v.toMap()["ports"].toList()) if (p.toMap()["name"] == port) found = true;
      if (!found) { invalid(); return; }
      command = {"set-" + kind + "-port", id, port};
    }
    begin(); execute("audio", "pactl", command, {}, key);
  } else if (action == "streamMute") {
    if (!known("audio", "streams", "index", id)) { invalid(); return; }
    begin(); execute("audio", "pactl", {"set-sink-input-mute", id, enabled ? "1" : "0"}, {}, key);
  } else if (action == "brightness") {
    const int value = args.value("value", -1).toInt();
    if (!known("display", "backlights", "name", id) || value < 5 || value > 100) { invalid(); return; }
    begin(); execute("display", "brightnessctl", {"--device", id, "set", QString::number(value) + '%'}, {}, key);
    Q_EMIT brightnessChosen(value);
  } else if (action == "screenshot") {   // niri saves it and puts it on the clipboard
    if (m_compositor.isEmpty()) { invalid(); return; }
    begin(); execute("session", "niri", {"msg", "action", "screenshot-screen"}, {}, key);
  } else if (action == "outputChange") {
    const auto setting = args.value("setting").toString();
    const auto value = args.value("value").toString();
    QVariantMap output;
    for (const auto &row : m_data.value("display").toMap().value("outputs").toList())
      if (row.toMap()["name"] == id) output = row.toMap();
    if (output.isEmpty() || m_compositor.isEmpty()) { invalid(); return; }
    const auto logical = output.value("logical").toMap();
    QString previous;
    if (setting == "scale") {
      if (!QStringList{"1", "1.25", "1.5", "1.75", "2", "2.5", "3"}.contains(value) || !logical.contains("scale")) { invalid(); return; }
      previous = QString::number(logical.value("scale").toDouble());
    } else if (setting == "transform") {
      if (!QStringList{"normal", "90", "180", "270"}.contains(value) || !logical.contains("transform")) { invalid(); return; }
      previous = logical.value("transform").toString().toLower();
      if (previous.startsWith("flipped") && previous != "flipped") previous.insert(7, '-');
    } else if (setting == "mode") {
      const auto modes = output.value("modes").toList();
      const int index = output.value("currentMode").toInt();
      QStringList names;
      for (const auto &mode : modes) {
        const auto m = mode.toMap();
        names << QString("%1x%2@%3").arg(m.value("width").toInt()).arg(m.value("height").toInt()).arg(m.value("refresh_rate").toDouble() / 1000., 0, 'f', 3);
      }
      if (!names.contains(value) || index < 0 || index >= names.size()) { invalid(); return; }
      previous = names[index];
    } else { invalid(); return; }
    begin();
    run("niri", {"msg", "output", id, setting, value}, [this, id, setting, previous, key](Result result) {
      if (result.ok) {
        m_pending.remove(key);
        m_displayTrial = {{"name", id}, {"setting", setting}, {"previous", previous}, {"seconds", 15}};
        m_displayTimer.start(); Q_EMIT changed();
      } else finish(false, "display", {}, key);
    });
  } else if (action == "powerProfile") {
    const auto power = m_data.value("power").toMap();
    if (!power.value("profiles").toList().contains(id)) { invalid(); return; }
    begin();
    // Prefer the current name; retry the legacy name only for a missing service.
    bus("org.freedesktop.UPower.PowerProfiles", "/org/freedesktop/UPower/PowerProfiles", props, "Set",
        {"org.freedesktop.UPower.PowerProfiles", "ActiveProfile", QVariant::fromValue(QDBusVariant(id))}, [this, id, key](const QDBusMessage &r) {
      if (r.errorName() == "org.freedesktop.DBus.Error.ServiceUnknown")
        executeBus("power", "net.hadess.PowerProfiles", "/net/hadess/PowerProfiles", props, "Set", {"net.hadess.PowerProfiles", "ActiveProfile", QVariant::fromValue(QDBusVariant(id))}, key);
      else finish(r.type() != QDBusMessage::ErrorMessage, "power", r.type() == QDBusMessage::ErrorMessage ? errorKey(r.errorName()) : QString(), key);
    });
  } else if (action == "ntp" || action == "timezone") {
    if (action == "timezone" && (id.isEmpty() || id.contains("..") || id.startsWith('/') || !QFileInfo("/usr/share/zoneinfo/" + id).isFile())) { invalid(); return; }
    begin(); executeBus("locale", "org.freedesktop.timedate1", "/org/freedesktop/timedate1", "org.freedesktop.timedate1",
                        action == "ntp" ? "SetNTP" : "SetTimezone", action == "ntp" ? QVariantList{enabled, true} : QVariantList{id, true}, key);
  } else if (action == "keyboardLayout") {
    const auto layouts = m_data.value("locale").toMap().value("keyboard").toMap().value("names").toList();
    bool ok = false; const int index = id.toInt(&ok);
    if (m_compositor.isEmpty() || !ok || index < 0 || index >= layouts.size()) { invalid(); return; }
    begin(); execute("locale", "niri", {"msg", "action", "switch-layout", QString::number(index)}, {}, key);
  } else if (action == "Suspend" || action == "Reboot" || action == "PowerOff") {
    const auto capability = m_data.value("session").toMap().value(action).toString();
    if (capability != "yes" && capability != "challenge") { invalid(); return; }
    begin(); executeBus("session", "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", action, {true}, key);
  } else if (action == "logout" || action == "lock") {
    if (m_compositor.isEmpty()) { invalid(); return; }
    begin();
    if (action == "logout") execute("session", "niri", {"msg", "action", "quit", "--skip-confirmation"}, {}, key);
    else if (!lockScreen().isEmpty()) execute("session", lockScreen(), {"--daemonize"}, {}, key);
    else execute("session", "swaylock", {"--daemonize", "--color", "0a100b"}, {}, key);
  } else if (action == "defaultApp") {
    const auto mime = args.value("mime").toString();
    bool allowed = false;
    for (const auto &type : m_data.value("defaults").toMap().value("types").toList()) {
      const auto row = type.toMap(); if (row["mime"] != mime) continue;
      for (const auto &app : row.value("apps").toList()) if (app.toMap()["id"] == id) allowed = true;
    }
    if (!allowed || id.contains('/') || !id.endsWith(".desktop")) { invalid(); return; }
    auto *app = g_desktop_app_info_new(id.toUtf8().constData());
    if (!app) { invalid(); return; }
    begin(); GError *error = nullptr;
    bool ok = g_app_info_set_as_default_for_type(G_APP_INFO(app), mime.toUtf8().constData(), &error);
    if (ok && mime == "x-scheme-handler/http") ok = g_app_info_set_as_default_for_type(G_APP_INFO(app), "x-scheme-handler/https", &error);
    if (ok && mime == "x-scheme-handler/http") {            // local pages too, not only links
      if (error) { g_error_free(error); error = nullptr; }
      g_app_info_set_as_default_for_type(G_APP_INFO(app), "text/html", &error);
    }
    if (error) g_error_free(error);
    g_object_unref(app);
    finish(ok, "defaults", {}, key);
  } else if (action == "networkAdvanced") {
    if (tool("nm-connection-editor").isEmpty()) { invalid(); return; }
    const bool ok = QProcess::startDetached(tool("nm-connection-editor"), {});
    m_message = ok ? "openedSession" : "settingsActionFailed"; Q_EMIT changed();
  } else invalid();
}

void Devices::busEvent(const QDBusMessage &) {
  const QString section = "mobile";
  if (!m_data.value(section).toMap().value("available").toBool() || m_pendingRefresh.contains(section)) return;
  m_pendingRefresh.insert(section);
  QTimer::singleShot(300, this, [this, section] { m_pendingRefresh.remove(section); refresh(section); });
}

void Devices::confirmDisplay(bool keep) {
  if (m_displayTrial.isEmpty()) return;
  m_displayTimer.stop();
  const auto trial = m_displayTrial;
  m_displayTrial.clear();
  if (keep) { finish(true, "display", {}, "display"); return; }
  m_pending["display"] = "displayRevert";
  Q_EMIT changed();
  execute("display", "niri", {"msg", "output", trial.value("name").toString(), trial.value("setting").toString(), trial.value("previous").toString()}, {}, "display");
}

void Devices::refreshDefaults() {
  auto *watcher = new QFutureWatcher<QVariantList>(this);
  connect(watcher, &QFutureWatcher<QVariantList>::finished, this, [this, watcher] {
    const auto result = watcher->result(); watcher->deleteLater();
    publish("defaults", {{"available", true}, {"types", result}});
  });
  watcher->setFuture(QtConcurrent::run([] {
    QVariantList result;
    const QList<QPair<QString, QString>> types{{"defaultBrowser", "x-scheme-handler/http"}, {"defaultMail", "x-scheme-handler/mailto"},
      {"defaultFiles", "inode/directory"}, {"defaultText", "text/plain"}, {"defaultPdf", "application/pdf"},
      {"defaultImage", "image/jpeg"}, {"defaultVideo", "video/mp4"}, {"defaultAudio", "audio/mpeg"}};
    for (const auto &[label, mime] : types) {
      auto *current = g_app_info_get_default_for_type(mime.toUtf8().constData(), false);
      const QString currentId = current && g_app_info_get_id(current) ? QString::fromUtf8(g_app_info_get_id(current)) : QString();
      if (current) g_object_unref(current);
      QVariantList apps;
      auto *list = g_app_info_get_all_for_type(mime.toUtf8().constData());
      for (auto *entry = list; entry; entry = entry->next) {
        auto *app = G_APP_INFO(entry->data);
        if (!g_app_info_get_id(app) || !g_app_info_should_show(app)) continue;
        apps << QVariantMap{{"id", QString::fromUtf8(g_app_info_get_id(app))}, {"name", QString::fromUtf8(g_app_info_get_display_name(app))}};
      }
      g_list_free_full(list, g_object_unref);
      result << QVariantMap{{"label", label}, {"mime", mime}, {"current", currentId}, {"apps", apps}};
    }
    return result;
  }));
}

void Devices::stepVolume(int delta) {
  if (delta == 0) return;
  const auto change = QString::number(std::abs(delta)) + (delta > 0 ? "%+" : "%-");
  run("wpctl", {"set-volume", "-l", "1.0", "@DEFAULT_AUDIO_SINK@", change}, [this](Result) {
    run("wpctl", {"get-volume", "@DEFAULT_AUDIO_SINK@"}, [this](Result r) {
      const auto text = QString::fromUtf8(r.output);           // "Volume: 0.45 [MUTED]"
      const auto m = QRegularExpression("Volume:\\s*([0-9.]+)").match(text);
      if (m.hasMatch()) Q_EMIT volumeShown(qRound(m.captured(1).toDouble() * 100), text.contains("MUTED"));
    });
  });
}
