#include "modem.h"
#include "tomlfile.h"
#include <QDBusConnectionInterface>
#include <QRegularExpression>
namespace phone {
namespace {
const QString kService = "org.freedesktop.ModemManager1", root = "/org/freedesktop/ModemManager1";
const QString iModem = kService + ".Modem", iVoice = iModem + ".Voice", iMessaging = iModem + ".Messaging",
              iSim = kService + ".Sim", iCall = kService + ".Call", iSms = kService + ".Sms", iGpp = iModem + ".Modem3gpp",
              iSignal = iModem + ".Signal";
const QString iProperties = "org.freedesktop.DBus.Properties", iObjects = "org.freedesktop.DBus.ObjectManager";
// Modem.Device of the Titan 2 plugin (modemmanager-frontend.md §2.1): the only SIM criterion
const QString kSim1Device = "mtk-ccci", kSim2Device = "mtk-ccci-sim2";
QString objectPath(const QVariant &v) {
  if (v.metaType() == QMetaType::fromType<QDBusObjectPath>()) return v.value<QDBusObjectPath>().path();
  return v.toString();
}
bool realPath(const QString &p) { return !p.isEmpty() && p != "/"; }
QString pref(const QString &key) {
  return tomlfile::unquote(tomlfile::read(Modems::settingsFile()).value(key));
}
void setPref(const QString &key, const QString &value) {
  tomlfile::write(Modems::settingsFile(), key, '"' + QString(value).remove('"').remove('\n') + '"');
}
// MMModemMode bits, highest first
QString modeLabel(uint mask) {
  QStringList out;
  for (const auto &[bit, name] : QList<QPair<uint, QString>>{{16, "5G"}, {8, "4G"}, {4, "3G"}, {2, "2G"}})
    if (mask & bit) out << name;
  return out.join('/');
}
} // namespace

QString Modems::settingsFile() { return tomlfile::titanConfig("phone"); }

QString Modems::operatorFor(const QString &code) {
  // the plugin gives SIM 2's operator only as its PLMN; Russian networks at least (§2.2)
  static const QHash<QString, QString> names{
      {"25001", "МТС"},   {"25002", "МегаФон"}, {"25011", "Yota"},    {"25020", "t2"},
      {"25099", "Билайн"}, {"25035", "Мотив"},   {"25032", "Win mobile"}, {"25034", "Крымтелеком"},
      {"25060", "Волна"}};
  return names.value(code.trimmed());
}

// ───────────────────────────────────────────── Line

Line::Line(Modems *owner, int slot, const QString &device)
    : QObject(owner), m_owner(owner), m_slot(slot), m_device(device) {
  loadSettings();
}
void Line::touch() { m_owner->notify(); }
QString Line::key() const {
  if (m_slot == 1 || m_slot == 2) return "sim" + QString::number(m_slot);
  return "modem_" + QString(m_device).replace(QRegularExpression("[^A-Za-z0-9]"), "_");
}
void Line::loadSettings() {
  m_name = pref(key() + "_name");
  m_color = pref(key() + "_color");
}
QVariant Line::prop(const QString &iface, const QString &k, const QVariant &fallback) const {
  return m_props.value(iface).value(k, fallback);
}
void Line::setError(const QString &raw) {
  // polkit refused (§1: shown as such, polkit is not the shell's to change): name the action
  QString error = raw;
  static const QRegularExpression helperError("org\\.titan\\.ModemControl\\.Error\\.(\\w+): ?(.*)");
  if (const auto h = helperError.match(raw); h.hasMatch())
    error = (h.captured(1) == "NotAuthorized" ? "errUnauthorized|org.titan.modemcontrol.manage"
             : h.captured(1) == "LastAttempt" ? "errPinLastAttempt"
             : h.captured(1) == "TooFast"     ? "errPinTooFast"
                                              : "errControl|" + h.captured(2));
  else if (raw.contains("Error.Core.Unauthorized")) {
    static const QRegularExpression action("for '([^']+)'");
    const auto m = action.match(raw);
    error = "errUnauthorized|" + (m.hasMatch() ? m.captured(1) : raw);
  }
  if (error == m_error) return;
  m_error = error;
  touch();
  if (!error.isEmpty()) m_owner->setError(error);
}
void Line::run(const QString &path, const QString &iface, const QString &method, const QVariantList &args,
               Reply done) {
  if (!present()) {
    if (done) done(false, {}, "errNoModem");
    return;
  }
  const auto generation = m_generation;
  QPointer<Line> self(this);
  m_owner->run(path, iface, method, args, [self, generation, done](bool ok, const auto &values, const auto &error) {
    // a reply for an older modem object of this SIM is late: drop it
    if (self && self->m_generation == generation && done) done(ok, values, error);
  });
}
void Line::bind(const QString &path, const Interfaces &interfaces, bool standby) {
  if (present() && path != m_path) unbind("errModemChanged");
  if (path != m_path) {
    ++m_generation;
    m_path = path;
    m_props.clear();
  }
  m_standby = standby;
  for (auto i = interfaces.cbegin(); i != interfaces.cend(); ++i) {
    auto props = i.value();
    for (auto &v : props)
      v = unbox(v);
    m_props[i.key()] = props;
  }
  m_device = prop(iModem, "Device", m_device).toString();
  setError({});
}
void Line::unbind(const QString &reason) {
  ++m_generation;
  m_path.clear();
  m_props.clear();
  m_calls.clear();
  m_messages.clear();
  m_sim.clear();
  m_simPath.clear();
  m_announced.clear();
  m_dialPending = false;
  m_smsPending = false;
  m_watchers = 0;
  auto done = std::move(m_smsDone);
  m_smsDone = {};
  if (done) done(false, reason);
  touch();
}
void Line::setStandby(bool on) {
  if (on == m_standby) return;
  m_standby = on;
  touch();
}
void Line::update(const QString &path, const QString &iface, QVariantMap props, bool announce) {
  for (auto &v : props)
    v = unbox(v);
  if (path == m_path) {
    auto &current = m_props[iface];
    for (auto i = props.cbegin(); i != props.cend(); ++i)
      current[i.key()] = i.value();
    return;
  }
  if (iface == iSim) {
    if (path != m_simPath) return;
    for (auto i = props.cbegin(); i != props.cend(); ++i)
      m_sim[i.key()] = i.value();
    simLoaded();
    return;
  }
  if (iface != iCall && iface != iSms) return;
  auto &item = (iface == iCall ? m_calls : m_messages)[path];
  const auto &e = m_owner->enums();
  const auto before = item.value("State").toInt();
  for (auto i = props.cbegin(); i != props.cend(); ++i)
    item[i.key()] = i.value();
  item["path"] = path;
  item["slot"] = m_slot;
  if (iface == iCall) {
    item["stateName"] = e.nick("call", item["State"].toInt());
    item["reasonName"] = e.nick("reason", item["StateReason"].toInt());
    item["incoming"] = item["Direction"].toInt() == e.direction("incoming");
  }
  if (iface == iSms && item["PduType"].toInt() == e.pdu("deliver") && item["State"].toInt() == e.sms("received") &&
      (announce || before == e.sms("receiving")) && !m_announced.contains(path)) {
    m_announced.insert(path);
    Q_EMIT m_owner->smsReceived(this, item);
  }
}
void Line::drop(const QString &path) {
  m_calls.remove(path);
  m_messages.remove(path);
  if (path == m_simPath) m_sim.clear();
}
void Line::simLoaded() {
  if (m_slot != 1 && m_slot != 2) return;
  const auto id = iccid();
  if (id.isEmpty()) return;
  const auto stored = pref(key() + "_iccid");
  if (stored == id) return;
  setPref(key() + "_iccid", id);
  if (stored.isEmpty()) return;
  // another card in this slot: the old card's name and color do not apply (§2.2)
  setPref(key() + "_name", "");
  setPref(key() + "_color", "");
  loadSettings();
  Q_EMIT m_owner->simReplaced(m_slot);
}
QString Line::status() const {
  if (!present()) return "no-modem";
  return m_owner->enums().nick("modem", prop(iModem, "State").toInt());
}
bool Line::powered() const {
  const auto value = prop(iModem, "PowerState");
  if (!value.isValid()) return true;
  const auto &e = m_owner->enums();
  const auto state = value.toInt();
  return state != e.get("power", "low") && state != e.get("power", "off");
}
QString Line::indicator() const {
  if (!m_owner->service()) return "no-service";
  if (m_standby) return "standby";
  if (!present()) return "no-modem";
  const auto state = status();
  if (state == "failed") return prop(iModem, "StateFailedReason").toUInt() == 2 ? "no-sim" : "failed";
  if (!realPath(m_simPath)) return "no-sim";
  if (state == "locked" || !unlock().isEmpty()) return "locked";
  if (!powered()) return "off";
  if (m_props.contains(iGpp)) {
    const auto reg = m_owner->enums().nick("registration", prop(iGpp, "RegistrationState").toInt());
    if (reg.startsWith("home")) return "registered";
    if (reg.startsWith("roaming")) return "roaming";
    if (reg == "emergency-only") return "emergency";
    return "searching";
  }
  const auto &e = m_owner->enums();
  const auto value = prop(iModem, "State").toInt();
  if (value >= e.state("registered")) return "registered";
  return "searching";
}
bool Line::registered() const {
  const auto i = indicator();
  return i == "registered" || i == "roaming";
}
bool Line::roaming() const { return indicator() == "roaming"; }
int Line::signal() const {
  const auto q = prop(iModem, "SignalQuality").toList();
  return present() && q.size() == 2 ? int(q[0].toUInt()) : -1;
}
bool Line::signalRecent() const {
  const auto q = prop(iModem, "SignalQuality").toList();
  return q.size() == 2 && q[1].toBool() && powered();
}
int Line::bars() const {
  const int s = signal();
  if (s < 0) return -1;
  if (!registered() && indicator() != "emergency") return 0;
  return qBound(0, (s + 19) / 20, 4);
}
QString Line::technology() const {
  if (!registered() && indicator() != "emergency") return {};
  const auto mask = prop(iModem, "AccessTechnologies").toUInt();
  if (mask & (1 << 15)) return "5G";
  if (mask & ((1 << 14) | (1 << 16) | (1 << 17))) return "4G";
  if (mask & 0x3e0) return "3G";   // umts, hsdpa, hsupa, hspa, hspa+
  if (mask & 0x1e) return "2G";    // gsm, gsm compact, gprs, edge
  return {};
}
QString Line::operatorCode() const {
  auto code = prop(iGpp, "OperatorCode").toString();
  if (code.isEmpty()) code = m_sim.value("OperatorIdentifier").toString();
  return code;
}
QString Line::operatorName() const {
  static const QRegularExpression plmn("^\\d{5,6}$");
  for (const auto &candidate : {m_sim.value("OperatorName").toString(), prop(iGpp, "OperatorName").toString(),
                                prop(iGpp, "OperatorCode").toString(), m_sim.value("OperatorIdentifier").toString()}) {
    if (candidate.trimmed().isEmpty()) continue;
    if (!plmn.match(candidate.trimmed()).hasMatch()) return candidate.trimmed();
    const auto known = Modems::operatorFor(candidate);
    if (!known.isEmpty()) return known;
  }
  // only a code nobody knows: show it rather than nothing
  return Modems::operatorFor(operatorCode()).isEmpty() ? operatorCode() : Modems::operatorFor(operatorCode());
}
QString Line::label() const { return m_name.isEmpty() ? operatorName() : m_name; }
QString Line::tag() const {
  if (m_slot == 1 || m_slot == 2) return "SIM " + QString::number(m_slot);
  const auto model = prop(iModem, "Model").toString();
  return model.isEmpty() ? prop(iModem, "Manufacturer", m_device).toString() : model;
}
QString Line::title() const {
  const auto l = label();
  return l.isEmpty() ? tag() : tag() + " · " + l;
}
QString Line::unlock() const {
  const auto value = prop(iModem, "UnlockRequired");
  if (!value.isValid()) return {};
  const auto nick = m_owner->enums().nick("lock", value.toInt());
  return nick == "none" || nick == "unknown" ? QString() : nick;
}
int Line::unlockRetries() const {
  const auto retries = prop(iModem, "UnlockRetries").toMap();
  const auto lock = prop(iModem, "UnlockRequired");
  if (!lock.isValid()) return -1;
  return retries.value(QString::number(lock.toInt()), -1).toInt();
}
bool Line::canCall() const {
  if (!present() || m_standby || !m_props.contains(iVoice)) return false;
  const auto i = indicator();
  return i == "registered" || i == "roaming";
}
bool Line::canSms() const { return canCall() && m_props.contains(iMessaging); }
QVariantMap Line::activeCall() const {
  const auto &e = m_owner->enums();
  QVariantMap first;
  for (const auto &c : m_calls)
    if (c["State"].toInt() != e.call("terminated")) {
      if (c["State"].toInt() == e.call("active")) return c;
      if (first.isEmpty()) first = c;
    }
  return first;
}
QVariantList Line::modes() const {
  QVariantList out;
  for (const auto &v : prop(iModem, "SupportedModes").toList()) {
    const auto pair = v.toList();
    if (pair.size() != 2) continue;
    const auto allowed = pair[0].toUInt(), preferred = pair[1].toUInt();
    if (!modeLabel(allowed).size()) continue;
    out << QVariantMap{{"key", QString("%1:%2").arg(allowed).arg(preferred)},
                       {"allowed", allowed},
                       {"preferred", preferred},
                       {"label", modeLabel(allowed)},
                       {"preferredLabel", modeLabel(preferred)}};
  }
  return out;
}
QString Line::mode() const {
  const auto pair = prop(iModem, "CurrentModes").toList();
  return pair.size() == 2 ? QString("%1:%2").arg(pair[0].toUInt()).arg(pair[1].toUInt()) : QString();
}
QVariantMap Line::signalDetails() const {
  // the richest technology that has values; snr is sinr on LTE / NR
  for (const auto &[key, tech] : QList<QPair<QString, QString>>{{"Nr5g", "5G NR"}, {"Lte", "LTE"}, {"Umts", "UMTS"},
                                                                {"Gsm", "GSM"}}) {
    const auto values = prop(iSignal, key).toMap();
    QVariantMap out;
    for (const auto &name : {"rsrp", "rsrq", "snr", "rssi", "rscp", "ecio"})
      if (values.contains(name) && values[name].toDouble() > -1e5) out[name] = values[name].toDouble();
    if (!out.isEmpty()) {
      out["technology"] = tech;
      return out;
    }
  }
  return {};
}

bool Line::dial(const QString &number) {
  if (!present() || !m_props.contains(iVoice) || busy() || m_standby) {
    setError(busy() ? "errLineBusy" : "errNoModem");
    return false;
  }
  m_dialPending = true;
  setError({});
  touch();
  m_owner->notify();
  run(m_path, iVoice, "CreateCall", {QVariantMap{{"number", number}}}, [this](bool ok, const auto &args, const auto &error) {
    if (!ok || args.isEmpty()) {
      m_dialPending = false;
      setError(error);
      m_owner->notify();
      return;
    }
    const auto path = objectPath(args[0]);
    m_owner->load(this, path, iCall, true, [this, path](bool loaded) {
      if (!loaded || m_calls.value(path).value("State").toInt() == m_owner->enums().call("terminated")) {
        m_dialPending = false;
        m_owner->notify();
        return;
      }
      run(path, iCall, "Start", {}, [this](bool ok, const auto &, const auto &error) {
        m_dialPending = false;
        if (!ok) setError(error);
        m_owner->notify();
      });
    });
  });
  return true;
}
void Line::start(const QString &path) {
  run(path, iCall, "Start", {}, [this](bool ok, const auto &, const auto &error) {
    if (!ok && !error.contains("already", Qt::CaseInsensitive)) setError(error);
    m_owner->notify();
  });
}
void Line::accept(const QString &path) {
  run(path, iCall, "Accept", {}, [this](bool ok, const auto &, const auto &error) {
    if (!ok) setError(error);
  });
}
void Line::hangup(const QString &path) {
  Q_EMIT m_owner->declined(path);
  run(path, iCall, "Hangup", {}, [this](bool ok, const auto &, const auto &error) {
    if (!ok) setError(error);
  });
}
void Line::dtmf(const QString &path, const QString &tones) {
  // not verified on the phone (§4.4): an error is shown, not hidden
  run(path, iCall, "SendDtmf", {tones}, [this](bool ok, const auto &, const auto &error) {
    if (!ok) setError("errDtmf|" + error);
  });
}
void Line::deleteCall(const QString &path) {
  // the call object may already be gone (the plugin deletes some itself): no error then
  run(m_path, iVoice, "DeleteCall", {QVariant::fromValue(QDBusObjectPath(path))});
}
void Line::control(const QString &path, const QString &iface, const QString &method, const QVariantList &args,
                   const QString &helperMethod, const QVariantList &helperArgs, Reply done) {
  if (!present()) {
    if (done) done(false, {}, "errNoModem");
    return;
  }
  const bool slotted = m_slot == 1 || m_slot == 2;   // the helper knows SIM 1 and SIM 2 only
  const auto viaHelper = [this, helperMethod, helperArgs, done](const QString &refused) {
    const auto generation = m_generation;
    QPointer<Line> self(this);
    m_owner->helper(helperMethod, QVariantList{uint(m_slot)} + helperArgs,
                    [self, generation, done, refused](bool ok, const auto &values, const auto &error) {
                      if (!self || self->m_generation != generation || !done) return;
                      // no helper installed: polkit's refusal is the answer
                      const bool absent = error.contains("ServiceUnknown") || error.contains("NameHasNoOwner");
                      done(ok, values, absent && !refused.isEmpty() ? refused : error);
                    });
  };
  if (m_owner->m_viaHelper && slotted) {
    viaHelper({});
    return;
  }
  run(path, iface, method, args, [this, slotted, viaHelper, done](bool ok, const auto &values, const auto &error) {
    if (!ok && slotted && error.contains("Error.Core.Unauthorized")) {
      m_owner->m_viaHelper = true;
      viaHelper(error);
    } else if (done)
      done(ok, values, error);
  });
}
void Line::power(bool on, Reply done) {
  control(m_path, iModem, "SetPowerState", {uint(m_owner->enums().get("power", on ? "on" : "low"))}, "SetSimPower",
          {on}, std::move(done));
}
void Line::setPowered(bool on) {
  const auto &e = m_owner->enums();
  const auto state = e.get("power", on ? "on" : "low");
  if (on && m_owner->m_airplane) {
    m_owner->m_airplane = false;   // a SIM switched on by hand ends airplane mode
    m_owner->m_quieted.clear();
    tomlfile::write(Modems::settingsFile(), "airplane", "false");
  }
  Q_UNUSED(state);
  power(on, [this](bool ok, const auto &, const auto &error) {
    if (!ok) setError(error);
    m_owner->notify();
  });
}
void Line::sendPin(const QString &pin) {
  control(m_simPath, iSim, "SendPin", {pin}, "SendPin", {pin}, [this](bool ok, const auto &, const auto &error) {
    setError(ok ? QString() : error);
  });
}
void Line::sendPuk(const QString &puk, const QString &pin) {
  control(m_simPath, iSim, "SendPuk", {puk, pin}, "SendPuk", {puk, pin}, [this](bool ok, const auto &, const auto &error) {
    setError(ok ? QString() : error);
  });
}
void Line::ussd(const QString &command) {
  run(m_path, iGpp + ".Ussd", "Initiate", {command}, [this](bool ok, const auto &args, const auto &error) {
    if (!ok) setError(error);
    Q_EMIT ussdReply(ok, ok && !args.isEmpty() ? args[0].toString() : error);
  });
}
void Line::watchSignal(bool on) {
  const int before = m_watchers;
  m_watchers = qMax(0, m_watchers + (on ? 1 : -1));
  if ((before == 0) == (m_watchers == 0) || !m_props.contains(iSignal)) return;
  control(m_path, iSignal, "Setup", {uint(m_watchers ? 10 : 0)}, "SignalWatch", {m_watchers > 0},
          [this](bool ok, const auto &, const auto &error) {
    if (!ok) setError(error);
  });
}
void Line::setMode(const QString &k) {
  const auto parts = k.split(':');
  if (parts.size() != 2) return;
  bool known = false;
  for (const auto &m : modes())
    if (m.toMap()["key"] == k) known = true;
  if (!known) return;
  setPref(key() + "_mode", k);
  m_modeGeneration = m_generation;
  control(m_path, iModem, "SetCurrentModes", {QVariant::fromValue(ModemModes{parts[0].toUInt(), parts[1].toUInt()})},
          "SetModes", {parts[0].toUInt(), parts[1].toUInt()}, [this](bool ok, const auto &, const auto &error) {
    if (!ok) setError(error);
  });
}
void Line::applyMode() {
  // the user's choice lasts until the modem restarts: once per modem object (§6.2)
  if (!present() || m_modeGeneration == m_generation) return;
  if (prop(iModem, "State").toInt() < m_owner->enums().state("enabled")) return;
  m_modeGeneration = m_generation;
  const auto saved = pref(key() + "_mode");
  if (saved.isEmpty() || saved == mode()) return;
  for (const auto &m : modes())
    if (m.toMap()["key"] == saved) {
      setMode(saved);
      return;
    }
}
void Line::rename(const QString &name) {
  m_name = name.trimmed().left(24);
  setPref(key() + "_name", m_name);
  touch();
}
void Line::setColor(const QString &color) {
  static const QRegularExpression hex("^#[0-9A-Fa-f]{6}$");
  m_color = hex.match(color).hasMatch() ? color : QString();
  setPref(key() + "_color", m_color);
  touch();
}
void Line::activate() {
  if (!m_standby) return;
  for (auto *l : m_owner->lines())
    if (l->present() && l->m_device == kSim1Device) {
      l->run(l->m_path, iModem, "SetPrimarySimSlot", {uint(m_slot)}, [this](bool ok, const auto &, const auto &error) {
        if (!ok) setError(error);
      });
      return;
    }
}
void Line::sendSms(const QString &number, const QString &text, std::function<void(bool, QString)> done,
                   std::function<void(QString)> created) {
  if (!present() || !m_props.contains(iMessaging) || m_smsPending || m_standby) {
    if (done) done(false, m_smsPending ? "errSmsBusy" : "errNoModem");
    return;
  }
  m_smsPending = true;
  m_smsDone = done;
  setError({});
  touch();
  auto finished = [this](bool ok, const QString &error) {
    m_smsPending = false;
    auto done = std::move(m_smsDone);
    m_smsDone = {};
    if (!ok) setError(error);
    if (done) done(ok, error);
    m_owner->notify();
  };
  run(m_path, iMessaging, "Create", {QVariantMap{{"number", number}, {"text", text}}},
      [this, created, finished](bool ok, const auto &args, const auto &error) {
        if (!ok || args.isEmpty()) {
          finished(false, error);
          return;
        }
        const auto path = objectPath(args[0]);
        if (created) created(path);
        m_owner->load(this, path, iSms, false, [this, path, finished](bool loaded) {
          if (!loaded) {
            finished(false, "errSmsGone");
            return;
          }
          // Send returning is acceptance, not delivery; no automatic resend (§5.1)
          run(path, iSms, "Send", {}, [finished](bool ok, const auto &, const auto &error) { finished(ok, error); });
        });
      });
}
void Line::deleteSms(const QString &path, std::function<void(bool)> done) {
  run(m_path, iMessaging, "Delete", {QVariant::fromValue(QDBusObjectPath(path))},
      [this, path, done](bool ok, const auto &, const auto &) {
        if (ok) {
          drop(path);
          m_owner->notify();
        }
        if (done) done(ok);
      });
}

// ───────────────────────────────────────────── Modems

Modems::Modems(bool enabled, QObject *p)
    : QObject(p), m_bus(qEnvironmentVariable("TITAN_MM_BUS") == "session" ? QDBusConnection::sessionBus()
                                                                          : QDBusConnection::systemBus()) {
  qDBusRegisterMetaType<Interfaces>();
  qDBusRegisterMetaType<Objects>();
  m_lines << new Line(this, 1, kSim1Device) << new Line(this, 2, kSim2Device);
  qDBusRegisterMetaType<ModemModes>();
  const auto settings = tomlfile::read(settingsFile());
  m_airplane = settings.value("airplane") == "true";
  for (const auto &key : {"sim1", "sim2"})
    if (settings.contains(QString(key) + "_before_airplane"))
      m_beforeAirplane[key] = settings.value(QString(key) + "_before_airplane") != "false";
  m_acceptTimer.setSingleShot(true);
  m_acceptTimer.setInterval(10000);
  connect(&m_acceptTimer, &QTimer::timeout, this, [this] {
    if (m_accepting.isEmpty()) return;
    m_accepting.clear();
    setError("errAnswerFailed");
    notify();
  });
  if (!enabled) return;
  if (!m_enum.valid()) {
    setError("errMmEnums");
    return;
  }
  m_watcher.setConnection(m_bus);
  m_watcher.setWatchMode(QDBusServiceWatcher::WatchForOwnerChange);
  m_watcher.addWatchedService(kService);
  connect(&m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, &Modems::ownerChanged);
  // subscriptions first, then the snapshot (§9 rule 4)
  m_bus.connect(kService, root, iObjects, "InterfacesAdded", this, SLOT(added(QDBusObjectPath, phone::Interfaces)));
  m_bus.connect(kService, root, iObjects, "InterfacesRemoved", this, SLOT(removed(QDBusObjectPath, QStringList)));
  m_bus.connect(kService, QString(), iProperties, "PropertiesChanged", this,
                SLOT(properties(QString, QVariantMap, QStringList, QDBusMessage)));
  m_bus.connect(kService, QString(), iVoice, "CallAdded", this, SLOT(callAdded(QDBusObjectPath, QDBusMessage)));
  m_bus.connect(kService, QString(), iVoice, "CallDeleted", this, SLOT(callDeleted(QDBusObjectPath, QDBusMessage)));
  m_bus.connect(kService, QString(), iMessaging, "Added", this, SLOT(smsAdded(QDBusObjectPath, bool, QDBusMessage)));
  m_bus.connect(kService, QString(), iMessaging, "Deleted", this, SLOT(smsDeleted(QDBusObjectPath, QDBusMessage)));
  m_bus.connect(kService, QString(), iCall, "StateChanged", this, SLOT(callState(int, int, uint, QDBusMessage)));
  dbusCall(this, m_bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetId", {},
           [this](bool ok, const auto &args, const auto &) {
             if (ok && !args.isEmpty()) m_busId = args[0].toString();
           });
  dbusCall(this, m_bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner",
           {kService}, [this](bool ok, const auto &args, const auto &) {
             if (ok && !args.isEmpty() && m_owner.isEmpty()) ownerChanged(kService, {}, args[0].toString());
           });
}
void Modems::setError(const QString &error) {
  if (error == m_error) return;
  m_error = error;
  Q_EMIT errorChanged();
}
bool Modems::available() const {
  for (auto *l : m_lines)
    if (l->present()) return true;
  return false;
}
bool Modems::dual() const {
  for (auto *l : m_lines)
    if (l->present() && l->device() == kSim2Device) return true;
  return false;
}
QVariantList Modems::lineObjects() const {
  QVariantList out;
  for (auto *l : m_lines)
    out << QVariant::fromValue(l);
  return out;
}
QObject *Modems::line(int slot) const { return lineFor(slot); }
Line *Modems::lineFor(int slot) const {
  for (auto *l : m_lines)
    if (l->slot() == slot) return l;
  return nullptr;
}
Line *Modems::lineOfCall(const QString &path) const {
  for (auto *l : m_lines)
    if (l->calls().contains(path)) return l;
  return nullptr;
}
int Modems::registeredCount() const {
  int n = 0;
  for (auto *l : m_lines)
    n += l->canCall();
  return n;
}
bool Modems::busy() const { return busySlot() != 0; }
int Modems::busySlot() const {
  for (auto *l : m_lines)
    if (l->busy()) return l->slot();
  return 0;
}
// The call on the screen: one talking (or dialing) call — the radio carries one SIM at a time
// (DSDS) — else the one ringing. A second ringing call is secondCall().
QVariantMap Modems::activeCall() const {
  QVariantMap ringing, other;
  for (auto *l : m_lines) {
    const auto c = l->activeCall();
    if (c.isEmpty()) continue;
    auto call = c;
    call["lineTitle"] = l->title();
    call["lineTag"] = l->tag();
    call["lineColor"] = l->color();
    const auto state = call["stateName"].toString();
    if (state == "active") return call;
    if (state == "ringing-in" || state == "waiting") {
      if (ringing.isEmpty()) ringing = call;
    } else if (other.isEmpty())
      other = call;
  }
  return other.isEmpty() ? ringing : other;
}
QVariantMap Modems::secondCall() const {
  const auto first = activeCall();
  if (first.isEmpty()) return {};
  const auto &e = m_enum;
  for (auto *l : m_lines)
    for (const auto &c : l->calls()) {
      if (c["path"] == first["path"]) continue;
      const auto state = c["State"].toInt();
      if (state != e.call("ringing-in") && state != e.call("waiting")) continue;
      auto call = c;
      call["lineTitle"] = l->title();
      call["lineTag"] = l->tag();
      call["lineColor"] = l->color();
      call["sameLine"] = l->slot() == first["slot"].toInt();
      return call;
    }
  return {};
}
QString Modems::operatorName() const {
  const auto slot = busySlot();
  if (auto *l = lineFor(slot ? slot : 1); l && l->present()) return l->label();
  for (auto *l : m_lines)
    if (l->present()) return l->label();
  return {};
}
int Modems::signal() const {
  for (auto *l : m_lines)
    if (l->present()) return qMax(0, l->signal());
  return 0;
}
QString Modems::technology() const {
  for (auto *l : m_lines)
    if (!l->technology().isEmpty()) return l->technology();
  return {};
}
QString Modems::identity(const QString &path) const { return m_busId + ':' + m_owner + ':' + path; }

bool Modems::dial(const QString &number, int slot) {
  setError({});   // a new action: the last one's error goes
  auto *l = lineFor(slot);
  if (!l) {
    setError("errNoModem");
    return false;
  }
  // one radio: no call on another SIM while one is in progress (§4.1)
  const int other = busySlot();
  if (other && other != slot) {
    l->setError("errOtherLineBusy");
    return false;
  }
  return l->dial(number);
}
void Modems::accept(const QString &path) {
  if (auto *l = lineOfCall(path)) l->accept(path);
}
void Modems::hangup(const QString &path) {
  if (auto *l = lineOfCall(path)) l->hangup(path);
}
void Modems::dtmf(const QString &path, const QString &tones) {
  if (auto *l = lineOfCall(path)) l->dtmf(path, tones);
}
void Modems::endAndAccept(const QString &path) {
  auto *target = lineOfCall(path);
  if (!target) return;
  m_accepting = path;
  m_acceptTimer.start();
  const auto terminated = m_enum.call("terminated");
  for (auto *l : m_lines) {
    if (l == target) continue;
    for (const auto &c : l->calls())
      if (c["State"].toInt() != terminated) l->hangup(c["path"].toString());
  }
  notify();
}
void Modems::setAirplane(bool on) {
  if (on == m_airplane) return;
  const auto file = settingsFile();
  if (on)
    for (auto *l : m_lines) {
      if (!l->present()) continue;
      m_beforeAirplane[l->key()] = l->powered();
      tomlfile::write(file, l->key() + "_before_airplane", l->powered() ? "true" : "false");
    }
  m_airplane = on;
  m_quieted.clear();
  tomlfile::write(file, "airplane", on ? "true" : "false");
  for (auto *l : m_lines) {
    if (!l->present()) continue;
    const bool power = !on && m_beforeAirplane.value(l->key(), true);
    l->power(power, [l](bool ok, const auto &, const auto &error) {
      if (!ok) l->setError(error);
    });
  }
  notify();
}
void Modems::helper(const QString &method, const QVariantList &args, Reply done) {
  // titan-modem-control on the bus ModemManager is on (the system one; a test's session bus)
  dbusCall(this, m_bus, "org.titan.ModemControl", "/org/titan/ModemControl", "org.titan.ModemControl1", method, args,
           std::move(done), 40000);
}
void Modems::restoreAirplane() {
  // a modem that appears in airplane mode (a ModemManager restart) stays quiet
  if (!m_airplane) return;
  for (auto *l : m_lines)
    if (l->present() && l->powered() && !m_quieted.contains(l->path()) && l->status() != "initializing" &&
        l->status() != "unknown") {
      m_quieted.insert(l->path());
      l->power(false);
    }
}

void Modems::reset() {
  ++m_generation;
  m_byPath.clear();
  m_loading.clear();
  m_removed.clear();
  m_events.clear();
  m_snapshot = false;
  m_accepting.clear();
  for (auto *l : m_lines)
    if (l->present()) l->unbind("errModemChanged");
  bool removed = false;
  for (auto *l : m_lines.mid(2)) {
    m_lines.removeOne(l);
    l->deleteLater();
    removed = true;
  }
  if (removed) Q_EMIT linesChanged();
}
void Modems::ownerChanged(const QString &, const QString &, const QString &owner) {
  if (owner == m_owner) return;
  // a restarted ModemManager: both modems go, both come back with new paths (§2.3)
  reset();
  m_owner = owner;
  setError({});
  if (!owner.isEmpty()) discover();
  notify();
}
void Modems::run(const QString &path, const QString &iface, const QString &method, const QVariantList &args,
                 Reply done) {
  if (m_owner.isEmpty() || path.isEmpty()) {
    if (done) done(false, {}, "errNoService");
    return;
  }
  const auto generation = m_generation;
  dbusCall(this, m_bus, m_owner, path, iface, method, args,
           [this, generation, done](bool ok, const auto &values, const auto &error) {
             if (generation == m_generation && done) done(ok, values, error);
           });
}
bool Modems::defer(std::function<void()> event) {
  if (!m_snapshot) return false;
  m_events.append(std::move(event));
  return true;
}
void Modems::discover() {
  if (m_owner.isEmpty() || m_snapshot) return;
  m_snapshot = true;
  run(root, iObjects, "GetManagedObjects", {}, [this](bool ok, const auto &args, const auto &error) {
    auto events = std::move(m_events);
    m_events.clear();
    m_snapshot = false;
    if (ok && !args.isEmpty()) {
      const auto managed = qdbus_cast<Objects>(args[0]);
      for (auto i = managed.cbegin(); i != managed.cend(); ++i)
        if (i.value().contains(iModem)) bindModem(i.key().path(), i.value());
    } else
      setError(error);
    for (auto &event : events)
      event();
    notify();
  });
}
void Modems::bindModem(const QString &path, const Interfaces &interfaces) {
  m_removed.remove(path);
  if (auto *bound = m_byPath.value(path).data(); bound && bound->path() == path) {
    // more interfaces of a modem already bound (Voice and Messaging appear once it is enabled)
    for (auto i = interfaces.cbegin(); i != interfaces.cend(); ++i)
      bound->update(path, i.key(), i.value(), false);
    children(bound);
    return;
  }
  const auto modem = interfaces.value(iModem);
  const auto device = unbox(modem.value("Device")).toString();
  const auto slots = objectPaths(unbox(modem.value("SimSlots")));
  int realSlots = 0;
  for (const auto &s : slots)
    realSlots += realPath(s) || s == "/";
  // single-modem fallback (ID_MM_MTK_CCCI_DUAL_MODEM=0): one mtk-ccci modem with SimSlots, the
  // SIM it serves is PrimarySimSlot; the other slot's card is "not active"
  const bool single = device == kSim1Device && realSlots > 1;
  int slot = 0;
  if (device == kSim1Device) slot = single ? qBound(1, int(unbox(modem.value("PrimarySimSlot")).toUInt()), 2) : 1;
  else if (device == kSim2Device) slot = 2;
  Line *line = nullptr;
  if (slot) line = lineFor(slot);
  else {
    for (auto *l : m_lines.mid(2))
      if (l->device() == device && !l->present()) line = l;
    if (!line) {
      int next = 3;
      for (auto *l : m_lines)
        next = qMax(next, l->slot() + 1);
      line = new Line(this, next, device);
      m_lines << line;
      Q_EMIT linesChanged();
    }
  }
  if (line->present() && line->path() != path) unbindModem(line->path());
  line->bind(path, interfaces, false);
  line->m_device = device.isEmpty() ? line->m_device : device;
  m_byPath[path] = line;
  children(line);
  refreshStandby();
  restoreAirplane();
  line->applyMode();
}
void Modems::unbindModem(const QString &path) {
  auto *line = m_byPath.value(path).data();
  if (!line || line->path() != path) return;
  for (auto i = m_byPath.begin(); i != m_byPath.end();)
    i = i.value() == line ? m_byPath.erase(i) : std::next(i);
  for (const auto &key : m_loading.keys())
    if (m_loading[key].line == line) {
      const auto p = m_loading.take(key);
      for (const auto &cb : p.done)
        cb(false);
    }
  line->unbind("errModemChanged");
  if (line->slot() > 2) {
    m_lines.removeOne(line);
    line->deleteLater();
    Q_EMIT linesChanged();
  }
  refreshStandby();
}
void Modems::refreshStandby() {
  bool single = false;
  int primary = 0;
  for (auto *l : m_lines)
    if (l->present() && l->device() == kSim1Device) {
      int n = 0;
      for (const auto &s : objectPaths(l->prop(iModem, "SimSlots")))
        n += s == "/" || realPath(s);
      single = n > 1;
      primary = l->slot();
    }
  for (auto *l : m_lines.mid(0, 2))
    l->setStandby(single && !l->present() && l->slot() != primary);
}
void Modems::children(Line *line) {
  if (!line || !line->present()) return;
  const auto sim = objectPath(line->prop(iModem, "Sim"));
  if (sim != line->m_simPath) {
    line->m_simPath = sim;
    line->m_sim.clear();
  }
  if (realPath(sim)) load(line, sim, iSim);
  for (const auto &entry :
       QList<QStringList>{{iVoice, "Calls", "ListCalls", iCall}, {iMessaging, "Messages", "List", iSms}}) {
    if (!line->m_props.contains(entry[0])) continue;
    const auto value = line->prop(entry[0], entry[1]);
    if (value.isValid()) {
      for (const auto &p : objectPaths(value))
        load(line, p, entry[3]);
    } else {
      QPointer<Line> self(line);
      line->run(line->path(), entry[0], entry[2], {}, [this, self, iface = entry[3]](bool ok, const auto &args, const auto &) {
        if (ok && self && !args.isEmpty())
          for (const auto &p : objectPaths(args[0]))
            load(self, p, iface);
      });
    }
  }
}
void Modems::load(Line *line, const QString &path, const QString &iface, bool announce, std::function<void(bool)> done,
                  bool force) {
  if (!line || !realPath(path) || m_removed.contains(path)) {
    if (done) done(false);
    return;
  }
  m_byPath[path] = line;
  const auto key = path + '|' + iface;
  if (m_loading.contains(key)) {
    auto &p = m_loading[key];
    p.announce |= announce;
    if (done) p.done.append(done);
    return;
  }
  const bool cached = (iface == iCall && line->m_calls.contains(path)) ||
                      (iface == iSms && line->m_messages.contains(path)) ||
                      (iface == iSim && path == line->m_simPath && !line->m_sim.isEmpty());
  if (cached && !force) {
    if (announce) line->update(path, iface, {}, true);
    if (done) done(true);
    return;
  }
  Pending pending;
  pending.line = line;
  pending.generation = line->generation();
  pending.announce = announce;
  if (done) pending.done.append(done);
  m_loading[key] = pending;
  run(path, iProperties, "GetAll", {iface}, [this, path, iface, key](bool ok, const auto &args, const auto &error) {
    if (!m_loading.contains(key)) return;
    const auto pending = m_loading.take(key);
    auto *line = pending.line.data();
    const bool current = line && line->generation() == pending.generation && !m_removed.contains(path);
    if (ok && current && !args.isEmpty()) {
      auto props = unpackProperties(args[0]);
      for (auto i = pending.delta.cbegin(); i != pending.delta.cend(); ++i)
        props[i.key()] = i.value();
      line->update(path, iface, props, pending.announce);
      notify();
    } else if (!ok && current && iface != iSim) {
      line->setError(error);
      notify();
    }
    for (const auto &cb : pending.done)
      cb(ok && current);
  });
}
void Modems::added(const QDBusObjectPath &p, const Interfaces &interfaces) {
  if (defer([this, p, interfaces] { added(p, interfaces); })) return;
  auto *line = m_byPath.value(p.path()).data();
  if (interfaces.contains(iModem) || (line && line->path() == p.path()))
    bindModem(p.path(), interfaces);
  notify();
}
void Modems::removed(const QDBusObjectPath &p, const QStringList &ifaces) {
  if (defer([this, p, ifaces] { removed(p, ifaces); })) return;
  auto *line = m_byPath.value(p.path()).data();
  if (line && line->path() == p.path()) {
    if (ifaces.contains(iModem))
      unbindModem(p.path());   // this SIM's modem only; the other line is untouched (§2.3)
    else
      for (const auto &i : ifaces)
        line->m_props.remove(i);
  } else {
    m_removed.insert(p.path());
    m_byPath.remove(p.path());
    if (line) line->drop(p.path());
  }
  notify();
}
void Modems::properties(const QString &iface, const QVariantMap &props, const QStringList &invalidated,
                        const QDBusMessage &message) {
  if (message.service() != m_owner) return;
  if (defer([this, iface, props, invalidated, message] { properties(iface, props, invalidated, message); })) return;
  const auto path = message.path(), key = path + '|' + iface;
  auto *line = m_byPath.value(path).data();
  if (!line) return;
  if (m_loading.contains(key)) {
    for (auto i = props.cbegin(); i != props.cend(); ++i)
      m_loading[key].delta[i.key()] = unbox(i.value());
    return;
  }
  if (path == line->path()) {
    auto &current = line->m_props[iface];
    for (auto i = props.cbegin(); i != props.cend(); ++i)
      current[i.key()] = unbox(i.value());
    for (const auto &k : invalidated)
      current.remove(k);
    if (props.contains("Sim") || props.contains("Calls") || props.contains("Messages")) children(line);
    if (iface == iModem && props.contains("SimSlots")) refreshStandby();
    if (iface == iModem && (props.contains("PowerState") || props.contains("State"))) restoreAirplane();
    line->applyMode();
  } else if (!invalidated.isEmpty())
    load(line, path, iface, false, {}, true);
  else
    line->update(path, iface, props, false);
  notify();
}
void Modems::callAdded(const QDBusObjectPath &p, const QDBusMessage &message) {
  if (defer([this, p, message] { callAdded(p, message); })) return;
  if (auto *line = m_byPath.value(message.path()).data(); line && line->path() == message.path())
    load(line, p.path(), iCall, true);
}
void Modems::callDeleted(const QDBusObjectPath &p, const QDBusMessage &message) {
  if (defer([this, p, message] { callDeleted(p, message); })) return;
  if (auto *line = m_byPath.value(p.path()).data()) line->drop(p.path());
  m_byPath.remove(p.path());
  m_removed.insert(p.path());
  notify();
}
void Modems::smsAdded(const QDBusObjectPath &p, bool received, const QDBusMessage &message) {
  if (defer([this, p, received, message] { smsAdded(p, received, message); })) return;
  if (auto *line = m_byPath.value(message.path()).data(); line && line->path() == message.path())
    load(line, p.path(), iSms, received);
}
void Modems::smsDeleted(const QDBusObjectPath &p, const QDBusMessage &message) {
  if (defer([this, p, message] { smsDeleted(p, message); })) return;
  if (auto *line = m_byPath.value(p.path()).data()) line->drop(p.path());
  m_byPath.remove(p.path());
  m_removed.insert(p.path());
  notify();
}
void Modems::callState(int old, int state, uint reason, const QDBusMessage &message) {
  if (message.service() != m_owner) return;
  if (defer([this, old, state, reason, message] { callState(old, state, reason, message); })) return;
  const auto path = message.path(), key = path + '|' + iCall;
  auto *line = m_byPath.value(path).data();
  if (!line) return;   // CallAdded loads it, with its state
  const QVariantMap delta{{"State", state}, {"StateReason", reason}};
  if (m_loading.contains(key)) {
    for (auto i = delta.cbegin(); i != delta.cend(); ++i)
      m_loading[key].delta[i.key()] = i.value();
  } else if (line->m_calls.contains(path)) {
    line->update(path, iCall, delta, true);
    notify();
  }
}
void Modems::notify() {
  // endAndAccept: the other SIM's call is over, now answer this one
  if (!m_accepting.isEmpty()) {
    auto *target = lineOfCall(m_accepting);
    const auto terminated = m_enum.call("terminated");
    if (!target || target->calls()[m_accepting]["State"].toInt() == terminated) {
      m_accepting.clear();
      m_acceptTimer.stop();
      setError("errAnswerFailed");
    } else {
      bool others = false;
      for (auto *l : m_lines)
        if (l != target)
          for (const auto &c : l->calls())
            others |= c["State"].toInt() != terminated;
      if (!others) {
        const auto path = m_accepting;
        m_accepting.clear();
        m_acceptTimer.stop();
        target->run(path, iCall, "Accept", {}, [this, target](bool ok, const auto &, const auto &error) {
          if (!ok) target->setError("errAnswerFailed|" + error);
          notify();
        });
      }
    }
  }
  for (auto *l : m_lines)
    Q_EMIT l->changed();
  Q_EMIT changed();
}
} // namespace phone

QDataStream &operator<<(QDataStream &stream, phone::Line *const &line) { return stream << qint32(line ? line->slot() : -1); }
QDataStream &operator>>(QDataStream &stream, phone::Line *&line) {
  qint32 slot = -1;
  stream >> slot;
  line = nullptr;
  return stream;
}
