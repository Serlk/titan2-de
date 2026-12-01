#include "callaudio.h"
#include "../pwmonitor.h"
#include <QDBusArgument>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusServiceWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <cmath>

namespace phone {
namespace {
const QString Service = "org.titan2.CallAudio1", Path = "/org/titan2/CallAudio1", Interface = "org.titan2.CallAudio1";

QJsonArray objects(const QByteArray &dump) { return QJsonDocument::fromJson(dump).array(); }
QJsonObject props(const QJsonObject &o) { return o["info"].toObject()["props"].toObject(); }
QJsonObject params(const QJsonObject &o) { return o["info"].toObject()["params"].toObject(); }
bool isDevice(const QJsonObject &o) { return o["type"].toString() == "PipeWire:Interface:Device"; }
bool isNode(const QJsonObject &o) { return o["type"].toString() == "PipeWire:Interface:Node"; }

// a Voice Call profile's route: "Voice Call (Earpiece, Mic)" at the ear, "(Mic, Speaker)" loud,
// "(Headphones, Headset)" a wired headset; the other mixes (the earpiece with a headset's
// microphone …) are no route of their own
QString voiceKind(const QJsonObject &profile) {
  const auto label = profile["description"].toString() + ' ' + profile["name"].toString();
  if (!label.contains("Voice Call", Qt::CaseInsensitive)) return {};
  const bool speaker = label.contains("Speaker", Qt::CaseInsensitive), earpiece = label.contains("Earpiece", Qt::CaseInsensitive);
  const bool mic = label.contains("Mic", Qt::CaseInsensitive), headphones = label.contains("Headphones", Qt::CaseInsensitive);
  const bool headset = label.contains("Headset", Qt::CaseInsensitive);
  if (earpiece && mic && !speaker && !headset) return "earpiece";
  if (speaker && mic && !headset) return "speaker";
  if (headphones && headset && !speaker && !earpiece) return "wired";
  return {};
}
// the phone's own card: the one with Voice Call profiles
QJsonObject builtinCard(const QJsonArray &all) {
  for (const auto &v : all) {
    const auto o = v.toObject();
    if (!isDevice(o)) continue;
    for (const auto &p : params(o)["EnumProfile"].toArray())
      if (!voiceKind(p.toObject()).isEmpty()) return o;
  }
  return {};
}
QString address(const QJsonObject &device) {
  auto a = props(device)["api.bluez5.address"].toString();
  if (a.isEmpty()) a = props(device)["device.name"].toString().section('.', 1);
  return a.replace(':', '_').toUpper();
}
bool handsfree(const QJsonObject &device) {
  if (props(device)["device.api"].toString() != "bluez5") return false;
  for (const auto &p : params(device)["EnumProfile"].toArray())
    if (p.toObject()["name"].toString().startsWith("headset-head-unit")) return true;
  return false;
}
QJsonObject firstParam(const QJsonObject &o, const char *name) {
  const auto list = params(o)[name].toArray();
  return list.isEmpty() ? QJsonObject() : list.first().toObject();
}
// the DE's own settings, read fresh each time (the settings program writes them)
QVariant preference(const QString &key, const QVariant &fallback = {}) { return QSettings("FieldSignal", "Prototype").value(key, fallback); }
} // namespace

CallAudio::CallAudio(QObject *parent, bool live)
    : QObject(parent), m_live(live), m_bus(live ? QDBusConnection::sessionBus() : QDBusConnection(QString())) {
  m_noticeTimer.setSingleShot(true);
  m_noticeTimer.setInterval(10000);
  connect(&m_noticeTimer, &QTimer::timeout, this, &CallAudio::dismissNotice);
  // a lost device: the service moves the voice back itself; if it has not in 2 s, ask (§4.2)
  m_lostTimer.setSingleShot(true);
  m_lostTimer.setInterval(2000);
  connect(&m_lostTimer, &QTimer::timeout, this, [this] {
    if (m_inCall && !m_lostId.isEmpty() && m_route == m_lostId) setRoute("earpiece", false);
  });
  // the service did not answer a SetRoute in 10 s: the voice is taken as at the ear (§9)
  m_switchTimer.setSingleShot(true);
  m_switchTimer.setInterval(10000);
  connect(&m_switchTimer, &QTimer::timeout, this, [this] {
    if (m_switching.isEmpty()) return;
    qWarning("call audio: no answer to SetRoute(%s) in 10 s", qPrintable(m_switching));
    const auto id = std::exchange(m_switching, {});
    m_route = "earpiece";
    say("failed", id);
    Q_EMIT changed();
  });
  // an emergency call does not wait for Bluetooth: at the ear after 3 s (§9)
  m_emergencyTimer.setSingleShot(true);
  m_emergencyTimer.setInterval(3000);
  connect(&m_emergencyTimer, &QTimer::timeout, this, [this] {
    if (m_inCall && m_route.startsWith("bt:") && m_state != "active") setRoute("earpiece", false);
  });
  if (!m_live) return;
  m_pw = new PwMonitor(this);
  connect(m_pw, &PwMonitor::changed, this, [this] { if (!m_service && m_inCall) refresh(); });
  if (!m_bus.isConnected()) return;
  m_watcher = new QDBusServiceWatcher(Service, m_bus, QDBusServiceWatcher::WatchForOwnerChange, this);
  connect(m_watcher, &QDBusServiceWatcher::serviceRegistered, this, &CallAudio::serviceUp);
  connect(m_watcher, &QDBusServiceWatcher::serviceUnregistered, this, &CallAudio::serviceDown);
  if (m_bus.interface() && m_bus.interface()->isServiceRegistered(Service)) serviceUp();
}
CallAudio::~CallAudio() = default;

bool CallAudio::autoHandsfree() { return preference("phone/autoHandsfree", true).toBool(); }

// —— the service ——
void CallAudio::serviceUp() {
  if (m_service) return;
  m_service = true;
  m_bus.connect(Service, Path, "org.freedesktop.DBus.Properties", "PropertiesChanged", this,
                SLOT(serviceProperties(QString, QVariantMap, QStringList)));
  m_bus.connect(Service, Path, Interface, "RouteChanged", this, SLOT(routeChanged(QString, QString, QString)));
  refresh();
}
void CallAudio::serviceDown() {
  if (!m_service) return;
  m_bus.disconnect(Service, Path, "org.freedesktop.DBus.Properties", "PropertiesChanged", this,
                   SLOT(serviceProperties(QString, QVariantMap, QStringList)));
  m_bus.disconnect(Service, Path, Interface, "RouteChanged", this, SLOT(routeChanged(QString, QString, QString)));
  m_service = false;
  m_switching.clear();
  m_switchTimer.stop();
  m_codec.clear();
  // gone mid-call (a restart): the voice is taken as at the ear until PipeWire says otherwise
  if (m_inCall) {
    m_route = "earpiece";
    m_state = "active";
    refresh();
  }
  Q_EMIT changed();
}
void CallAudio::serviceProperties(const QString &interface, const QVariantMap &changed, const QStringList &) {
  if (interface == Interface) apply(changed);
}
void CallAudio::serviceState(const QVariantMap &properties) {
  m_service = true;
  apply(properties);
}
void CallAudio::apply(const QVariantMap &p) {
  const auto before = m_routes;
  if (p.contains("Routes")) m_routes = serviceRoutes(p["Routes"]);
  if (p.contains("Route")) m_route = p["Route"].toString();
  if (p.contains("RouteState")) m_state = p["RouteState"].toString();
  if (p.contains("Codec")) m_codec = p["Codec"].toString();
  if (p.contains("MicMuted")) m_micMuted = p["MicMuted"].toBool();
  if (p.contains("Volume")) m_volume = int(p["Volume"].toUInt());
  if (p.contains("VolumeSteps")) m_steps = qMax(1, int(p["VolumeSteps"].toUInt()));
  if (!m_switching.isEmpty() && (m_state == "active" || m_state == "failed") && (m_route == m_switching || m_state == "failed")) {
    const auto asked = std::exchange(m_switching, {});
    m_switchTimer.stop();
    if (m_state == "failed") say("failed", asked);
  }
  if (p.contains("LastError")) {
    QString code;
    const auto v = p["LastError"];
    if (v.canConvert<QDBusArgument>()) {
      const auto arg = v.value<QDBusArgument>();
      QString text;
      arg.beginStructure();
      arg >> code >> text;
      arg.endStructure();
    } else code = v.toList().value(0).toString();
    if (code == "not-supported" && m_inCall) say("unsupported", m_route);
  }
  if (m_inCall && p.contains("Routes")) routesUpdated(before);
  Q_EMIT changed();
}
void CallAudio::routeChanged(const QString &from, const QString &, const QString &reason) {
  if (reason == "device-lost" && from.startsWith("bt:")) say("lost", from);
  else if (reason == "failed") say("failed", m_switching.isEmpty() ? from : m_switching);
}
QVariantList CallAudio::serviceRoutes(const QVariant &routes) {
  QVariantList out;
  auto add = [&out](const QString &id, const QString &kind, const QString &name, bool available) {
    out << QVariantMap{{"id", id}, {"kind", kind}, {"name", name}, {"available", available},
                       {"reason", available ? QString() : kind == "bluetooth" ? "notConnected" : "unplugged"}};
  };
  if (routes.canConvert<QDBusArgument>()) {
    const auto arg = routes.value<QDBusArgument>();
    arg.beginArray();
    while (!arg.atEnd()) {
      QString id, kind, name;
      bool available = false;
      QDBusObjectPath device;
      arg.beginStructure();
      arg >> id >> kind >> name >> available >> device;
      arg.endStructure();
      add(id, kind, name, available);
    }
    arg.endArray();
    return out;
  }
  for (const auto &r : routes.toList()) {
    const auto f = r.toList();
    if (f.size() >= 4) add(f[0].toString(), f[1].toString(), f[2].toString(), f[3].toBool());
  }
  return out;
}
void CallAudio::call(const QString &method, const QVariantList &args, std::function<void(bool, const QString &)> done) {
  if (!m_live || !m_bus.isConnected()) return;
  auto message = QDBusMessage::createMethodCall(Service, Path, Interface, method);
  message.setArguments(args);
  auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(message, 9000), this);
  connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, done] {
    const QDBusPendingReply<> reply = *watcher;
    watcher->deleteLater();
    if (done) done(!reply.isError(), reply.isError() ? reply.error().name() : QString());
  });
}

// —— without the service (§3.5) ——
QVariantList CallAudio::fallbackRoutes(const QByteArray &pwDump) {
  const auto all = objects(pwDump);
  QVariantList out;
  const auto card = builtinCard(all);
  QMap<QString, bool> found;
  for (const auto &p : params(card)["EnumProfile"].toArray()) {
    const auto profile = p.toObject();
    const auto kind = voiceKind(profile);
    if (kind.isEmpty() || found.contains(kind)) continue;
    // a wired headset only when the card says it is plugged in ("unknown" is no headset)
    found[kind] = kind == "wired" ? profile["available"].toString() == "yes" : profile["available"].toString() != "no";
  }
  for (const char *kind : {"earpiece", "speaker", "wired"})
    if (found.contains(kind) && (QString(kind) != "wired" || found[kind]))
      out << QVariantMap{{"id", kind}, {"kind", kind}, {"name", QString()}, {"available", found[kind]}, {"reason", QString()}};
  // a hands-free device is there (its card has HFP profiles) but the system cannot take the
  // voice to it yet: listed, grey
  for (const auto &v : all) {
    const auto o = v.toObject();
    if (!isDevice(o) || !handsfree(o)) continue;
    const auto name = props(o)["device.description"].toString();
    out << QVariantMap{{"id", "bt:" + address(o)}, {"kind", "bluetooth"}, {"name", name.isEmpty() ? props(o)["device.alias"].toString() : name},
                       {"available", false}, {"reason", "unsupported"}};
  }
  return out;
}
QString CallAudio::currentFallback(const QByteArray &pwDump) {
  return voiceKind(firstParam(builtinCard(objects(pwDump)), "Profile"));
}
// the profile to set for a route; a wired headset's only when the card says it is plugged in —
// on Titan 2 every profile is "unknown" (no plug detection), and "(Headphones, Headset)" there
// takes the voice to nothing and the microphone off
CallAudio::Profile CallAudio::fallbackProfile(const QByteArray &pwDump, const QString &id) {
  const auto card = builtinCard(objects(pwDump));
  for (const auto &p : params(card)["EnumProfile"].toArray()) {
    const auto profile = p.toObject();
    if (voiceKind(profile) != id) continue;
    const auto available = profile["available"].toString();
    if (id == "wired" ? available != "yes" : available == "no") return {};
    return {card["id"].toInt(), profile["index"].toInt()};
  }
  return {};
}
CallAudio::Nodes CallAudio::voiceNodes(const QByteArray &pwDump) {
  const auto all = objects(pwDump);
  const auto card = builtinCard(all);
  Nodes out;
  if (card.isEmpty()) return out;
  const int cardId = card["id"].toInt();
  for (const auto &v : all) {
    const auto o = v.toObject();
    if (!isNode(o)) continue;
    const auto p = props(o);
    const int device = p["device.id"].isString() ? p["device.id"].toString().toInt() : p["device.id"].toInt(-2);
    if (device != cardId) continue;
    const auto cls = p["media.class"].toString();
    const auto values = firstParam(o, "Props");
    if (cls == "Audio/Sink" && out.sink < 0) {
      out.sink = o["id"].toInt();
      const auto volumes = values["channelVolumes"].toArray();
      if (!volumes.isEmpty()) out.volume = qRound(std::cbrt(volumes.first().toDouble()) * 100);   // as wpctl shows it
    } else if (cls == "Audio/Source" && out.source < 0) {
      out.source = o["id"].toInt();
      out.muted = values["mute"].toBool();
    }
  }
  return out;
}
QString CallAudio::builtinSink(const QByteArray &pwDump) {
  const auto all = objects(pwDump);
  const auto card = builtinCard(all);
  QString any;
  for (const auto &v : all) {
    const auto o = v.toObject();
    const auto p = props(o);
    if (!isNode(o) || p["media.class"].toString() != "Audio/Sink") continue;
    const bool ours = !card.isEmpty() ? p["device.id"].toInt(-2) == card["id"].toInt()
                                      : p["node.name"].toString().startsWith("alsa_output.");
    if (!ours) continue;
    const auto name = p["node.name"].toString();
    if (name.contains("Speaker", Qt::CaseInsensitive)) return name;
    if (any.isEmpty()) any = name;
  }
  return any;
}
QString CallAudio::defaultSink(const QByteArray &pwDump) {
  for (const auto &v : objects(pwDump)) {
    const auto o = v.toObject();
    if (o["type"].toString() != "PipeWire:Interface:Metadata") continue;
    for (const auto &m : o["metadata"].toArray())
      if (m.toObject()["key"].toString() == "default.audio.sink") {
        const auto value = m.toObject()["value"];
        return value.isObject() ? value.toObject()["name"].toString()
                                : QJsonDocument::fromJson(value.toString().toUtf8()).object()["name"].toString();
      }
  }
  return {};
}
bool CallAudio::sinkPresent(const QByteArray &pwDump, const QString &name) {
  for (const auto &v : objects(pwDump)) {
    const auto o = v.toObject();
    const auto p = props(o);
    if (!isNode(o) || p["node.name"].toString() != name) continue;
    // a headset's output is back for music only in A2DP (in HFP it has the same name)
    const auto profile = p["api.bluez5.profile"].toString();
    return profile.isEmpty() || profile.startsWith("a2dp");
  }
  return false;
}
QString CallAudio::startRoute(const QVariantList &routes, const QString &lastHandsfree) {
  QString handsfree;
  bool wired = false;
  for (const auto &r : routes) {
    const auto m = r.toMap();
    if (!m["available"].toBool()) continue;
    if (m["kind"] == "bluetooth") {
      if (m["id"] == lastHandsfree) return lastHandsfree;
      handsfree = m["id"].toString();          // else the last listed: connected the latest
    } else if (m["kind"] == "wired") wired = true;
  }
  return !handsfree.isEmpty() ? handsfree : wired ? "wired" : QString();
}
void CallAudio::fallbackDump(const QByteArray &pwDump) {
  m_dump = pwDump;
  if (m_service) return;
  const auto before = m_routes;
  m_routes = fallbackRoutes(pwDump);
  const auto now = currentFallback(pwDump);
  if (m_inCall) {
    if (!now.isEmpty()) {
      m_route = now;
      m_state = "active";
      if (m_switching == now) m_switching.clear();
    } else if (m_state == "idle") m_state = "pending";
    const auto nodes = voiceNodes(pwDump);
    if (nodes.source >= 0) m_micMuted = nodes.muted;
    if (nodes.sink >= 0) m_volume = nodes.volume;
    routesUpdated(before);
  }
  Q_EMIT changed();
}
// only without the service (it owns the card's profile when it is on the bus) and only in a call
void CallAudio::fallbackSet(const QString &id) {
  if (m_service || !m_inCall) return;
  m_switching = id;
  Q_EMIT changed();
  PwMonitor::dump(this, [this, id](const QByteArray &dump) {
    const auto profile = m_service || !m_inCall ? Profile{} : fallbackProfile(dump, id);
    if (profile.device < 0) {
      m_switching.clear();
      Q_EMIT changed();
      return;
    }
    QProcess::startDetached("pw-cli", {"s", QString::number(profile.device), "Profile",
                                       QString("{ index: %1, save: false }").arg(profile.index)});
    m_route = id;
    QTimer::singleShot(1500, this, [this, id] { if (m_switching == id) m_switching.clear(), refresh(); });
    Q_EMIT changed();
  });
}

// —— the rules ——
QVariantMap CallAudio::row(const QString &id) const {
  for (const auto &r : m_routes)
    if (r.toMap()["id"] == id) return r.toMap();
  return {};
}
bool CallAudio::usable(const QString &id) const { return row(id).value("available").toBool(); }
void CallAudio::say(const QString &kind, const QString &id) {
  auto name = row(id).value("name").toString();
  if (name.isEmpty()) name = m_notice.value("id") == id ? m_notice.value("name").toString() : QString();
  m_notice = {{"kind", kind}, {"id", id}, {"name", name}};
  m_noticeTimer.start();
  Q_EMIT changed();
}
void CallAudio::dismissNotice() {
  m_noticeTimer.stop();
  if (m_notice.isEmpty()) return;
  m_notice.clear();
  Q_EMIT changed();
}
void CallAudio::routesUpdated(const QVariantList &before) {
  QHash<QString, QVariantMap> was;
  for (const auto &r : before) was[r.toMap()["id"].toString()] = r.toMap();
  // the device the voice was in went away: back at the ear (the service does it; §4.2)
  if (m_route.startsWith("bt:") && was.value(m_route).value("available").toBool() && !usable(m_route)) {
    const auto name = was.value(m_route).value("name").toString();
    m_notice = {{"kind", "lost"}, {"id", m_route}, {"name", name}};
    m_noticeTimer.start();
    m_lostId = m_route;
    m_lostTimer.start();
  }
  for (const auto &r : m_routes) {
    const auto m = r.toMap();
    const auto id = m["id"].toString();
    if (!m["available"].toBool() || was.value(id).value("available").toBool()) continue;
    if (m["kind"] == "bluetooth") {
      // a hands-free device ready mid-call: it takes the voice from the earpiece by itself only
      // when the person has not chosen; else it is offered
      if (m_route == "earpiece" && !m_byPerson && autoHandsfree()) {
        setRoute(id, false);
        say("moved", id);
      } else say("offer", id);
    } else if (m["kind"] == "wired" && m_route == "earpiece")
      setRoute("wired", false);      // plugged in at the ear: into it, as phones do
  }
}

void CallAudio::begin(bool emergency) {
  if (m_inCall) return;
  m_inCall = true;
  m_byPerson = false;
  m_emergency = emergency;
  m_notice.clear();
  m_lostId.clear();
  if (!m_service) { m_route = "earpiece"; m_state = "pending"; }
  if (m_pw) m_pw->watch(true);
  if (emergency) m_emergencyTimer.start();
  const auto choose = [this] {
    if (!m_inCall) return;
    const auto id = startRoute(m_routes, preference("phone/lastHandsfree").toString());
    if (!id.isEmpty() && id != m_route) setRoute(id, false);
  };
  if (m_service && m_live) {
    auto message = QDBusMessage::createMethodCall(Service, Path, "org.freedesktop.DBus.Properties", "GetAll");
    message.setArguments({Interface});
    auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(message, 3000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher, choose] {
      const QDBusPendingReply<QVariantMap> reply = *watcher;
      watcher->deleteLater();
      if (!reply.isError()) apply(reply.value());
      choose();
    });
  } else if (m_live) {
    PwMonitor::dump(this, [this, choose](const QByteArray &dump) { fallbackDump(dump); choose(); });
  } else choose();
  Q_EMIT changed();
}
void CallAudio::end() {
  if (!m_inCall) return;
  if (m_route.startsWith("bt:") && m_state == "active") QSettings("FieldSignal", "Prototype").setValue("phone/lastHandsfree", m_route);
  m_inCall = false;
  m_byPerson = false;
  if (m_pw) m_pw->watch(false);
  for (auto *t : {&m_lostTimer, &m_switchTimer, &m_emergencyTimer}) t->stop();
  m_switching.clear();
  m_lostId.clear();
  if (!m_service) {
    m_route.clear();
    m_state = "idle";
    m_codec.clear();
    m_micMuted = false;
  }
  dismissNotice();
  Q_EMIT changed();
}

void CallAudio::setRoute(const QString &id, bool byPerson) {
  if (!m_inCall || id.isEmpty()) return;
  if (byPerson) m_byPerson = true;
  if (m_notice.value("kind") == "offer" || m_notice.value("kind") == "failed") dismissNotice();
  if (!m_service) {
    if (id.startsWith("bt:")) { say("unsupported", id); return; }
    if (id != "earpiece" && id != "speaker" && !(id == "wired" && usable("wired"))) return;
    if (m_live) fallbackSet(id);
    else { m_route = id; Q_EMIT changed(); }
    return;
  }
  m_switching = id;
  m_switchTimer.start();
  Q_EMIT changed();
  call("SetRoute", {id}, [this, id](bool ok, const QString &error) {
    if (ok || m_switching != id) return;
    m_switching.clear();
    m_switchTimer.stop();
    if (error.endsWith(".Busy") || error.endsWith(".NotInCall")) { Q_EMIT changed(); return; }
    say(error.endsWith(".Unavailable") ? "unavailable" : "failed", id);
  });
}
void CallAudio::setMicMuted(bool muted) {
  if (!m_inCall) return;
  m_micMuted = muted;
  Q_EMIT changed();
  if (m_service) { call("SetMicMuted", {muted}); return; }
  if (!m_live) return;
  PwMonitor::dump(this, [muted](const QByteArray &dump) {
    const auto nodes = voiceNodes(dump);
    if (nodes.source >= 0) QProcess::startDetached("wpctl", {"set-mute", QString::number(nodes.source), muted ? "1" : "0"});
  });
}
void CallAudio::stepVolume(int direction) {
  if (!m_inCall || direction == 0) return;
  if (m_service) {
    const int step = qMax(1, 100 / qMax(1, m_steps));
    const int now = m_volume < 0 ? 60 : m_volume;
    const int next = qBound(0, now + (direction > 0 ? step : -step), 100);
    m_volume = next;
    Q_EMIT changed();
    call("SetVolume", {uint(next)});
    return;
  }
  if (!m_live) return;
  PwMonitor::dump(this, [this, direction](const QByteArray &dump) {
    const auto nodes = voiceNodes(dump);
    if (nodes.sink < 0) return;
    QProcess::startDetached("wpctl", {"set-volume", "-l", "1.0", QString::number(nodes.sink), direction > 0 ? "5%+" : "5%-"});
    m_volume = qBound(0, (nodes.volume < 0 ? 60 : nodes.volume) + (direction > 0 ? 5 : -5), 100);
    Q_EMIT changed();
  });
}
void CallAudio::refresh() {
  if (!m_live) return;
  if (m_service) {
    auto message = QDBusMessage::createMethodCall(Service, Path, "org.freedesktop.DBus.Properties", "GetAll");
    message.setArguments({Interface});
    auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(message, 3000), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
      const QDBusPendingReply<QVariantMap> reply = *watcher;
      watcher->deleteLater();
      if (!reply.isError()) apply(reply.value());
    });
    return;
  }
  PwMonitor::dump(this, [this](const QByteArray &dump) { fallbackDump(dump); });
}
} // namespace phone
