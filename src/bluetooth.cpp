#include "bluetooth.h"
#include "stableorder.h"
#include <QFile>
#include <QFileInfo>
#include <QLocalSocket>
#include <QPointer>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>

#ifndef FIELD_SIGNAL_BLUEZQT

struct Bluetooth::Private {};
Bluetooth::Bluetooth(QObject *parent) : QObject(parent), d(new Private) {}
Bluetooth::~Bluetooth() = default;
bool Bluetooth::supported() { return false; }
QVariantMap Bluetooth::data() const { return {{"available", false}, {"service", "BluezQt"}, {"status", "settingsUnavailable"}}; }
QVariantMap Bluetooth::prompt() const { return {}; }
QVariantMap Bluetooth::service() const { return {}; }
void Bluetooth::becomeDefaultAgent() {}
bool Bluetooth::defaultAgent() const { return false; }
void Bluetooth::perform(const QString &, const QString &, bool, Done done) { done(false, "settingsToolMissing"); }
void Bluetooth::answer(bool, const QString &) {}
void Bluetooth::answerService(bool, bool) {}
void Bluetooth::setDiscoveryTime(int) {}

#else

#include <QDBusObjectPath>
#include <BluezQt/Adapter>
#include <BluezQt/Agent>
#include <BluezQt/Battery>
#include <BluezQt/Device>
#include <BluezQt/InitManagerJob>
#include <BluezQt/Manager>
#include <BluezQt/PendingCall>
#include <BluezQt/Request>

namespace {
bool clean(const QString &s, int limit = 256) {
  return s.size() <= limit && !s.contains(QChar(0)) && !s.contains('\n') && !s.contains('\r');
}
QString errorKey(const QString &error) {
  if (error.contains("NotAuthorized", Qt::CaseInsensitive) || error.contains("AccessDenied", Qt::CaseInsensitive)
      || error.contains("Permission", Qt::CaseInsensitive) || error.contains("polkit", Qt::CaseInsensitive)) return "settingsPermission";
  return "settingsActionFailed";
}
// what a BlueZ failure means for the person (its error name, else bluetoothd's own text:
// "br-connection-page-timeout", "Host is down" …)
QString btError(BluezQt::PendingCall *c) {
  const auto text = c->errorText();
  auto has = [&text](const char *t) { return text.contains(QLatin1String(t), Qt::CaseInsensitive); };
  switch (c->error()) {
  case BluezQt::PendingCall::NotAuthorized: return "settingsPermission";
  case BluezQt::PendingCall::NotReady: return "bluetoothNotReady";
  case BluezQt::PendingCall::AuthenticationFailed:
  case BluezQt::PendingCall::AuthenticationRejected: return "bluetoothAuthFailed";
  case BluezQt::PendingCall::AuthenticationCanceled: return "bluetoothCanceled";
  case BluezQt::PendingCall::AuthenticationTimeout: return "bluetoothTimeout";
  case BluezQt::PendingCall::InProgress: return "bluetoothInProgress";
  default: break;
  }
  // the error's name did not always come through (BluezQt's table): bluetoothd's words then
  if (has("In Progress")) return "bluetoothInProgress";
  if (has("Not Ready")) return "bluetoothNotReady";
  if (has("Authentication Failed") || has("Authentication Rejected")) return "bluetoothAuthFailed";
  if (has("rfkill") || has("Blocked")) return "bluetoothBlocked";
  // the device forgot this phone (reset, paired elsewhere): pairing again is the way
  if (has("key-missing") || has("Key Missing")) return "bluetoothRepair";
  if (has("connection-busy") || has("Resource busy")) return "bluetoothInProgress";
  if (has("page-timeout") || has("Page Timeout") || has("Host is down") || has("No route to host") || has("create-socket"))
    return "bluetoothUnreachable";
  if (has("profile-unavailable") || has("Protocol not available") || has("Function not implemented")) return "bluetoothNoProfile";
  if (has("Did not receive a reply") || has("Timeout")) return "bluetoothTimeout";
  if (has("abort") || has("Connection refused") || has("Connection reset") || has("Software caused")) return "bluetoothAborted";
  return errorKey(text);
}
// no adapter yet in the first minutes after boot: its driver may come late (the Titan 2's after
// Wi-Fi, up to ~90 s) — "starting", not "not found"
QString noAdapterStatus() {
  double uptime = 0;
  if (QFile f("/proc/uptime"); f.open(QIODevice::ReadOnly)) uptime = f.readAll().split(' ').value(0).toDouble();
  return uptime > 0 && uptime < 180 ? "bluetoothStarting" : "settingsNoBluetooth";
}
}

namespace {
QString padded(quint32 key) { return QString("%1").arg(key, 6, 10, QChar('0')); }

class PairingAgent : public BluezQt::Agent {
public:
  explicit PairingAgent(QObject *parent) : BluezQt::Agent(parent) {
    m_timeout.setSingleShot(true);
    m_timeout.setInterval(90000);
    QObject::connect(&m_timeout, &QTimer::timeout, this, [this] { answer(false); });
    // bluetoothd gives up after ~30 s itself (Cancel); this only bounds a lost Cancel
    m_serviceTimeout.setSingleShot(true);
    m_serviceTimeout.setInterval(40000);
    QObject::connect(&m_serviceTimeout, &QTimer::timeout, this, [this] { answerService(false); });
  }
  QDBusObjectPath objectPath() const override { return QDBusObjectPath("/org/fieldsignal/PairingAgent"); }
  // KeyboardDisplay is not among BluezQt's; DisplayYesNo is what Plasma uses: codes to confirm,
  // and a PIN typed for an old device
  Capability capability() const override { return DisplayYesNo; }

  QString expectedDevice;     // the pairing this shell started (a device path)
  QVariantMap prompt;
  QVariantMap service;        // {device, uuid}
  std::function<void()> changed, serviceRequested;

  void answer(bool accept, const QString &value = {}) {
    const auto kind = prompt.value("kind").toString();
    if (accept && kind == "pin" && (value.isEmpty() || value.size() > 16 || !clean(value))) return;
    if (accept && kind == "passkey" && !QRegularExpression("^[0-9]{1,6}$").match(value).hasMatch()) return;
    if (m_reply) {
      auto reply = std::move(m_reply);
      m_reply = nullptr;
      reply(accept, value);
    }
    m_timeout.stop();
    prompt.clear();
    if (changed) changed();
  }
  void reset() { answer(false); expectedDevice.clear(); }
  void answerService(bool accept) {
    if (m_serviceReply) {
      auto reply = std::move(m_serviceReply);
      m_serviceReply = nullptr;
      reply(accept);
    }
    m_serviceTimeout.stop();
    if (service.isEmpty()) return;
    service.clear();
    if (changed) changed();
  }

  void requestPinCode(BluezQt::DevicePtr device, const BluezQt::Request<QString> &request) override {
    ask(device, "pin", {}, [request](bool ok, const QString &v) { ok ? request.accept(v) : request.reject(); }, [request] { request.reject(); });
  }
  void requestPasskey(BluezQt::DevicePtr device, const BluezQt::Request<quint32> &request) override {
    ask(device, "passkey", {}, [request](bool ok, const QString &v) { ok ? request.accept(v.toUInt()) : request.reject(); }, [request] { request.reject(); });
  }
  void displayPinCode(BluezQt::DevicePtr device, const QString &pin) override { ask(device, "display", pin, nullptr, nullptr); }
  void displayPasskey(BluezQt::DevicePtr device, const QString &passkey, const QString &entered) override {
    ask(device, "display", QString("%1 · %2/6").arg(padded(passkey.toUInt()), entered.isEmpty() ? "0" : entered), nullptr, nullptr);
  }
  void requestConfirmation(BluezQt::DevicePtr device, const QString &passkey, const BluezQt::Request<> &request) override {
    ask(device, "confirm", padded(passkey.toUInt()), [request](bool ok, const QString &) { ok ? request.accept() : request.reject(); }, [request] { request.reject(); });
  }
  void requestAuthorization(BluezQt::DevicePtr device, const BluezQt::Request<> &request) override {
    ask(device, "authorize", {}, [request](bool ok, const QString &) { ok ? request.accept() : request.reject(); }, [request] { request.reject(); });
  }
  void authorizeService(BluezQt::DevicePtr device, const QString &uuid, const BluezQt::Request<> &request) override {
    if (device && !expectedDevice.isEmpty() && device->ubi() == expectedDevice) {   // our own pairing
      ask(device, "authorize", uuid, [request](bool ok, const QString &) { ok ? request.accept() : request.reject(); }, [request] { request.reject(); });
      return;
    }
    // a device this phone is paired with, connecting by itself (headphones switched on):
    // ask the person (a notification); anything else is refused
    if (!device || !device->isPaired()) { request.reject(); return; }
    answerService(false);                    // one at a time
    m_serviceReply = [request](bool ok) { ok ? request.accept() : request.reject(); };
    service = {{"device", device->ubi()}, {"uuid", uuid.toLower()}};
    m_serviceTimeout.start();
    if (serviceRequested) serviceRequested();
    if (changed) changed();
  }
  void cancel() override {
    // bluetoothd gave up on the request it made last: a service authorisation, or our pairing
    if (!service.isEmpty()) {
      m_serviceReply = nullptr;              // cancelled: no reply is wanted any more
      answerService(false);
      return;
    }
    m_reply = nullptr;
    answer(false);
  }
  void release() override { reset(); answerService(false); }

private:
  // Only a pairing explicitly initiated by this shell may ask the person anything.
  void ask(BluezQt::DevicePtr device, const QString &kind, const QString &value,
           std::function<void(bool, const QString &)> reply, std::function<void()> refuse) {
    if (!device || expectedDevice.isEmpty() || device->ubi() != expectedDevice) {
      if (refuse) refuse();
      return;
    }
    if (m_reply) answer(false);
    m_reply = std::move(reply);
    if (m_reply) m_timeout.start();
    prompt = {{"kind", kind}, {"device", device->ubi()}, {"value", value}};
    if (changed) changed();
  }
  std::function<void(bool, const QString &)> m_reply;
  std::function<void(bool)> m_serviceReply;
  QTimer m_timeout, m_serviceTimeout;
};
}

struct Bluetooth::Private {
  Bluetooth *q;
  BluezQt::Manager manager;
  PairingAgent agent;
  bool ready = false, failed = false, registered = false, wantDefault = false;
  QTimer debounce, discovery;
  QString discoveryAdapter;
  QStringList order;                    // the devices' order on screen (stableOrder)
  QPointer<QLocalSocket> lease;
  QPointer<BluezQt::InitManagerJob> init;
  QSet<const QObject *> batteries;      // the batteries already followed
  std::function<void()> abortPairing;   // a pairing waited for past its D-Bus call, refused by the person
  int pairing = 0;                      // the current pairing's number: an older one's end touches nothing
  // the receiver of BluezQt's signals: last here, so gone first — the manager's own teardown
  // (its adapters and devices removed) reaches nothing of ours already destroyed
  QObject context;

  explicit Private(Bluetooth *owner) : q(owner), agent(nullptr) {}

  void update() { debounce.start(); }
  void watch(BluezQt::DevicePtr device) {
    // the battery's level lives on its own interface: its own signals
    auto battery = [this](BluezQt::BatteryPtr b) {
      if (b && !batteries.contains(b.data())) {
        batteries.insert(b.data());
        QObject::connect(b.data(), &BluezQt::Battery::percentageChanged, &context, [this] { update(); });
        QObject::connect(b.data(), &QObject::destroyed, &context, [this, p = b.data()] { batteries.remove(p); });
      }
      update();
    };
    QObject::connect(device.data(), &BluezQt::Device::batteryChanged, &context, battery);
    if (device->battery()) battery(device->battery());
  }
  void registerAgent(std::function<void(bool)> done) {
    if (registered) { done(true); return; }
    if (!manager.isOperational()) { done(false); return; }
    auto *call = manager.registerAgent(&agent);
    QObject::connect(call, &BluezQt::PendingCall::finished, &context, [this, done](BluezQt::PendingCall *c) {
      // already registered (a second call raced this one) is as good as registered
      registered = !c->error() || c->error() == BluezQt::PendingCall::AlreadyExists;
      done(registered);
    });
  }
  void requestDefault() {
    if (!wantDefault) return;
    registerAgent([this](bool ok) { if (ok) manager.requestDefaultAgent(&agent); });
  }
  // a sleep lease while searching (t2-powerd: the scan freezes in suspend with the screen off);
  // the lease lives while the socket is open. Elsewhere there is no such socket.
  void holdLease(bool on) {
    if (!on) {
      if (lease) { lease->abort(); lease->deleteLater(); lease = nullptr; }
      return;
    }
    const auto path = qEnvironmentVariable("FIELD_SIGNAL_POWERD_SOCKET", "/run/t2-powerd.sock");
    if (lease || !QFileInfo::exists(path)) return;
    lease = new QLocalSocket(q);
    QObject::connect(lease, &QLocalSocket::connected, lease, [socket = lease] { socket->write("inhibit bt-scan field-signal\n"); });
    lease->connectToServer(path);
  }
  void stopDiscovery() {
    discovery.stop();
    if (auto adapter = manager.adapterForUbi(discoveryAdapter)) adapter->stopDiscovery();
    discoveryAdapter.clear();
    holdLease(false);
  }
  // Connected decides within ms: a reply that did not come in time, a connection the device
  // was already making by itself
  void waitConnected(BluezQt::DevicePtr device, int ms, Bluetooth::Done done, const QString &reason) {
    if (device->isConnected()) { done(true, {}); return; }
    auto *wait = new QTimer(&context);
    wait->setSingleShot(true);
    auto settled = std::make_shared<bool>(false);
    QObject::connect(wait, &QTimer::timeout, wait, [done, wait, reason, settled] {
      if (*settled) return;
      *settled = true;
      done(false, reason);
      wait->deleteLater();
    });
    QObject::connect(device.data(), &BluezQt::Device::connectedChanged, wait, [done, wait, settled](bool connected) {
      if (!connected || *settled) return;
      *settled = true;
      done(true, {});
      wait->deleteLater();
    });
    wait->start(ms);
  }
  // a connection: an attempt dropped by the radio or a device just waking gets one more; a slow
  // one (BluezQt's D-Bus wait is 25 s, BlueZ may take longer) is waited for
  // force: right after pairing the link that paired reads as Connected, yet no profile (A2DP,
  // HFP) is up — the call is made anyway
  void connectDevice(BluezQt::DevicePtr device, Bluetooth::Done done, int attempt = 0, bool force = false) {
    if (device->isConnected() && !force) { done(true, {}); return; }
    auto *call = device->connectToDevice();
    QObject::connect(call, &BluezQt::PendingCall::finished, &context, [this, device, done, attempt](BluezQt::PendingCall *c) {
      update();
      if (!c->error() || c->error() == BluezQt::PendingCall::AlreadyConnected || c->errorText().contains("Already Connected", Qt::CaseInsensitive)) {
        done(true, {});
        return;
      }
      const auto reason = btError(c);
      if (reason == "bluetoothTimeout" || reason == "bluetoothInProgress") { waitConnected(device, 30000, done, reason); return; }
      if ((reason == "bluetoothAborted" || reason == "bluetoothUnreachable") && attempt == 0) {
        QTimer::singleShot(2000, &context, [this, device, done] { connectDevice(device, done, 1, true); });
        return;
      }
      done(false, reason);
    });
  }
  void lost() {          // bluetoothd went away (or restarts)
    agent.reset();
    agent.answerService(false);
    registered = false;
    discovery.stop();
    discoveryAdapter.clear();
    holdLease(false);
    update();
  }
};

Bluetooth::Bluetooth(QObject *parent) : QObject(parent), d(new Private(this)) {
  d->agent.changed = [this] { Q_EMIT changed(); };
  d->agent.serviceRequested = [this] { Q_EMIT serviceRequested(); };
  d->debounce.setSingleShot(true);
  d->debounce.setInterval(150);
  connect(&d->debounce, &QTimer::timeout, this, [this] {
    bool discovering = false;
    for (const auto &adapter : d->manager.adapters()) discovering = discovering || adapter->isDiscovering();
    if (!discovering && d->discoveryAdapter.isEmpty()) d->holdLease(false);
    Q_EMIT changed();
  });
  d->discovery.setSingleShot(true);
  d->discovery.setInterval(30000);
  connect(&d->discovery, &QTimer::timeout, this, [this] { d->stopDiscovery(); d->update(); });

  auto *m = &d->manager;
  auto update = [this] { d->update(); };
  connect(m, &BluezQt::Manager::adapterAdded, &d->context, update);
  connect(m, &BluezQt::Manager::adapterRemoved, &d->context, update);
  connect(m, &BluezQt::Manager::adapterChanged, &d->context, update);
  connect(m, &BluezQt::Manager::deviceRemoved, &d->context, update);
  connect(m, &BluezQt::Manager::deviceChanged, &d->context, update);
  connect(m, &BluezQt::Manager::bluetoothBlockedChanged, &d->context, update);
  connect(m, &BluezQt::Manager::deviceAdded, &d->context, [this](BluezQt::DevicePtr device) { d->watch(device); d->update(); });
  connect(m, &BluezQt::Manager::operationalChanged, &d->context, [this](bool operational) {
    // bluetoothd (re)started: the default agent registers again (it comes ~90 s after boot here)
    if (!operational) d->lost();
    else { d->requestDefault(); d->update(); }
  });
  auto *job = m->init();
  d->init = job;
  connect(job, &BluezQt::InitManagerJob::result, &d->context, [this](BluezQt::InitManagerJob *j) {
    d->failed = j->error() != 0;
    d->ready = !d->failed;
    if (d->ready) {
      for (const auto &device : d->manager.devices()) d->watch(device);
      if (d->manager.isOperational()) d->requestDefault();
    }
    Q_EMIT changed();
  });
  job->start();
}

Bluetooth::~Bluetooth() {
  // going away: the last answers (no to a pending question) are not news for anyone
  d->agent.changed = nullptr;
  d->agent.serviceRequested = nullptr;
  blockSignals(true);
  // a shell gone again before BlueZ answered (tests): the job stops quietly
  if (d->init && d->init->isRunning()) d->init->kill();
  d->agent.reset();
  d->agent.answerService(false);
  if (!d->discoveryAdapter.isEmpty()) d->stopDiscovery();
  d->holdLease(false);
  if (d->registered) d->manager.unregisterAgent(&d->agent);
}

bool Bluetooth::supported() { return true; }
bool Bluetooth::defaultAgent() const { return d->wantDefault; }
void Bluetooth::setDiscoveryTime(int ms) { d->discovery.setInterval(ms); }

QVariantMap Bluetooth::data() const {
  if (!d->ready) return {{"available", false}, {"loading", !d->failed}, {"service", "BlueZ"},
                         {"status", d->failed ? "settingsUnavailable" : "settingsNotLoaded"}};
  if (!d->manager.isOperational()) return {{"available", false}, {"service", "BlueZ"}};
  QVariantList adapters, devices;
  for (const auto &a : d->manager.adapters())
    adapters << QVariantMap{{"path", a->ubi()}, {"name", a->name()}, {"powered", a->isPowered()},
                            {"discovering", a->isDiscovering()}, {"discoverable", a->isDiscoverable()}};
  for (const auto &v : d->manager.devices()) {
    // a device that says no name (beacons, trackers, TVs' remotes: dozens in a street) is not
    // listed, as on Android — unless this phone knows it or is pairing it
    if (v->remoteName().isEmpty() && !v->isPaired() && !v->isConnected() && v->ubi() != d->agent.expectedDevice) continue;
    devices << QVariantMap{{"path", v->ubi()}, {"name", v->name().isEmpty() ? v->address() : v->name()},
                           {"address", v->address()}, {"paired", v->isPaired()}, {"connected", v->isConnected()},
                           {"trusted", v->isTrusted()}, {"adapter", v->adapter() ? v->adapter()->ubi() : QString()},
                           {"icon", v->icon()}, {"battery", v->battery() ? v->battery()->percentage() : -1}};
  }
  // found devices keep their places while the search goes on; paired ones above
  devices = stableOrder(d->order, devices, [](const QVariantMap &m) { return m["path"].toString(); },
                        [](const QVariantMap &m) { return m["paired"].toBool() ? 0 : 1; });
  return {{"available", true}, {"adapters", adapters}, {"devices", devices}, {"blocked", d->manager.isBluetoothBlocked()},
          {"status", !adapters.isEmpty() ? "settingsReady" : noAdapterStatus()}};
}

QVariantMap Bluetooth::prompt() const { return d->agent.prompt; }

QVariantMap Bluetooth::service() const {
  if (d->agent.service.isEmpty()) return {};
  auto request = d->agent.service;
  if (auto device = d->manager.deviceForUbi(request.value("device").toString())) {
    request["name"] = device->name();
    request["kind"] = device->icon();
  }
  return request;
}

void Bluetooth::becomeDefaultAgent() {
  d->wantDefault = true;
  if (d->ready && d->manager.isOperational()) d->requestDefault();
}

void Bluetooth::answer(bool accept, const QString &value) {
  if (!accept && !d->agent.expectedDevice.isEmpty())
    if (auto device = d->manager.deviceForUbi(d->agent.expectedDevice)) device->cancelPairing();
  d->agent.answer(accept, value);
  if (!accept && d->abortPairing) d->abortPairing();
}

void Bluetooth::answerService(bool allow, bool always) {
  const auto path = d->agent.service.value("device").toString();
  if (path.isEmpty()) return;
  if (allow && always)       // Trusted: its profiles connect without asking from now on
    if (auto device = d->manager.deviceForUbi(path)) device->setTrusted(true);
  d->agent.answerService(allow);
}

void Bluetooth::perform(const QString &action, const QString &id, bool enabled, Done done) {
  // a call's end; "fine" errors are none (already so: connected, not connected, gone)
  auto finished = [this, done](BluezQt::PendingCall *call, QList<int> fine = {}) {
    if (!call) { done(false, "settingsActionFailed"); return; }
    connect(call, &BluezQt::PendingCall::finished, &d->context, [this, done, fine](BluezQt::PendingCall *c) {
      d->update();
      const auto text = c->errorText();
      const bool ok = !c->error() || fine.contains(c->error())
                      || (fine.contains(BluezQt::PendingCall::NotConnected) && text.contains("Not Connected", Qt::CaseInsensitive))
                      || (fine.contains(BluezQt::PendingCall::DoesNotExist) && text.contains("Does Not Exist", Qt::CaseInsensitive));
      done(ok, ok ? QString() : btError(c));
    });
  };
  if (action == "bluetoothPower" || action == "bluetoothScan" || action == "bluetoothVisible") {
    auto adapter = d->manager.adapterForUbi(id);
    if (!adapter) { done(false, "settingsInvalidInput"); return; }
    if (action == "bluetoothPower") {
      // switched on by the person: a radio blocked by rfkill is unblocked first (as on Android,
      // Bluetooth can be on in airplane mode)
      if (enabled && d->manager.isBluetoothBlocked()) {
        d->manager.setBluetoothBlocked(false);
        // the unblock is asynchronous: the adapter is asked a moment later
        QTimer::singleShot(800, &d->context, [adapter, finished] { finished(adapter->setPowered(true), {}); });
        return;
      }
      finished(adapter->setPowered(enabled), {});
    } else if (action == "bluetoothVisible") finished(adapter->setDiscoverable(enabled), {});
    else {
      // a search of ours still running: said so; one that ended without us (the adapter switched
      // off, bluetoothd stopped it) no longer counts
      if (!d->discoveryAdapter.isEmpty()) {
        auto running = d->manager.adapterForUbi(d->discoveryAdapter);
        if (running && running->isPowered() && running->isDiscovering()) { done(false, "settingsDiscoveryActive"); return; }
        d->stopDiscovery();
      }
      d->order.clear();                // the person asked: the list is laid out afresh, now
      d->update();
      auto *call = adapter->startDiscovery();
      connect(call, &BluezQt::PendingCall::finished, &d->context, [this, id, done](BluezQt::PendingCall *c) {
        // searching already (another program started it): searching it is
        const bool ok = !c->error() || c->error() == BluezQt::PendingCall::InProgress;
        if (ok) { d->discoveryAdapter = id; d->discovery.start(); d->holdLease(true); }
        d->update();
        done(ok, ok ? QString() : btError(c));
      });
    }
    return;
  }
  auto device = d->manager.deviceForUbi(id);
  if (!device) { done(false, "settingsInvalidInput"); return; }
  if (action == "bluetoothConnect") {
    if (!device->adapter() || !device->adapter()->isPowered()) { done(false, "bluetoothNotReady"); return; }
    d->connectDevice(device, done);
  } else if (action == "bluetoothDisconnect") finished(device->disconnectFromDevice(), {BluezQt::PendingCall::NotConnected});
  else if (action == "bluetoothTrust") finished(device->setTrusted(enabled), {});
  else if (action == "bluetoothForget") {
    if (!device->adapter()) { done(false, "settingsInvalidInput"); return; }
    finished(device->adapter()->removeDevice(device), {BluezQt::PendingCall::DoesNotExist});
  } else if (action == "bluetoothPair") {
    d->registerAgent([this, device, done](bool ok) {
      if (!ok) { done(false, "settingsActionFailed"); return; }
      // one pairing at a time: another one still going (its code still on screen) is cancelled
      // first — else that prompt's answer would go to this device
      if (!d->agent.expectedDevice.isEmpty() && d->agent.expectedDevice != device->ubi()) {
        if (auto before = d->manager.deviceForUbi(d->agent.expectedDevice)) before->cancelPairing();
        if (d->abortPairing) d->abortPairing();
        d->agent.reset();
      }
      const int number = ++d->pairing;
      d->agent.expectedDevice = device->ubi();
      auto settled = std::make_shared<bool>(false);
      auto complete = [this, device, done, settled, number](bool paired, const QString &error) {
        if (*settled) return;
        *settled = true;
        if (d->pairing == number) {          // still the current one
          d->abortPairing = nullptr;
          d->agent.reset();
        }
        // paired: trusted at once — headphones connect by themselves later, and an untrusted
        // device has every profile (A2DP, HFP) authorised one by one or refused: no sound —
        // and connected now, as on Android (its own result does not undo the pairing)
        if (paired) {
          device->setTrusted(true);
          QTimer::singleShot(500, &d->context, [this, device] { d->connectDevice(device, [](bool, const QString &) {}, 0, true); });
        }
        d->update();
        done(paired, error);
      };
      auto *call = device->pair();
      connect(call, &BluezQt::PendingCall::finished, &d->context, [this, device, complete](BluezQt::PendingCall *c) {
        // paired already (bluetoothd remembered it): that is the point
        if (!c->error() || c->error() == BluezQt::PendingCall::AlreadyExists || c->errorText().contains("Already Exists", Qt::CaseInsensitive)) {
          complete(true, {});
          return;
        }
        // the D-Bus call timed out while the person is still reading the code: bluetoothd keeps
        // pairing; the device's Paired decides (or the agent's own 90 s)
        if (c->errorText().contains("Did not receive a reply", Qt::CaseInsensitive) && !d->agent.prompt.isEmpty()) {
          auto *wait = new QTimer(this);
          wait->setSingleShot(true);
          connect(wait, &QTimer::timeout, wait, [complete, wait] { complete(false, "settingsActionFailed"); wait->deleteLater(); });
          connect(device.data(), &BluezQt::Device::pairedChanged, wait, [complete, wait](bool paired) {
            if (paired) { complete(true, {}); wait->deleteLater(); }
          });
          d->abortPairing = [complete, wait] { complete(false, {}); wait->deleteLater(); };
          wait->start(95000);
          return;
        }
        complete(false, btError(c));
      });
    });
  } else done(false, "settingsInvalidInput");
}

#endif
