#include "fingerprint.h"
#include "lockproto.h"
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusInterface>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusReply>
#include <QDBusVariant>
#include <pwd.h>
#include <unistd.h>

namespace {
const QString Service = "net.reactivated.Fprint", Device = "net.reactivated.Fprint.Device",
              Titan = "io.github.Serlk.Titan2.Fprint";
constexpr uint UnlockSeconds = 180;   // the enrollment stays open this long after the PIN
}

Fingerprint::Fingerprint(QObject *parent, const QString &user) : QObject(parent), m_user(user) {
  if (m_user.isEmpty())
    if (const passwd *pw = getpwuid(getuid())) m_user = QString::fromLocal8Bit(pw->pw_name);
}

QStringList Fingerprint::fingers() const { return lockproto::fingers(); }
QString Fingerprint::fingerName(const QString &finger) const { return lockproto::fingerName(finger, m_russian); }

// the statuses fprintd sends while enrolling, as the person reads them (string keys of the shell)
QString Fingerprint::statusKey(const QString &result) {
  if (result == "enroll-stage-passed") return "fpStagePassed";
  if (result == "enroll-completed") return "fpCompleted";
  if (result == "enroll-retry-scan") return "fpRetry";
  if (result == "enroll-swipe-too-short") return "fpTooShort";
  if (result == "enroll-finger-not-centered") return "fpNotCentered";
  if (result == "enroll-remove-and-retry") return "fpRemoveRetry";
  if (result == "enroll-duplicate") return "fpDuplicate";
  if (result == "enroll-data-full") return "fpFull";
  if (result == "enroll-disconnected") return "fpDisconnected";
  if (result == "enroll-failed") return "fpEnrollFailed";
  return "fpUnknown";
}
bool Fingerprint::finalStatus(const QString &result) {
  return result == "enroll-completed" || result == "enroll-failed" || result == "enroll-data-full" || result == "enroll-disconnected"
         || result == "enroll-duplicate" || result == "enroll-unknown-error";
}
QString Fingerprint::errorKey(const QString &name, const QString &message) {
  if (name.endsWith("PermissionDenied") || message.contains("Not Authorized", Qt::CaseInsensitive)) return "fpDenied";
  // ClaimDevice is also "not claimed before use" (an order of calls), not only someone else's claim
  if (name.endsWith("ClaimDevice") && message.contains("not claimed", Qt::CaseInsensitive)) return "fpInternal";
  if (name.endsWith("AlreadyInUse") || name.endsWith("ClaimDevice")) return "fpBusy";
  if (name.endsWith("LockedOut")) return "fpLockedOut";
  if (name.endsWith("NoEnrolledPrints")) return "";
  if (name.endsWith("InvalidFingername")) return "fpUnknown";
  if (name.endsWith("Internal")) return "fpInternal";
  if (name.contains("ServiceUnknown") || name.contains("NoReply") || name.contains("Timeout")) return "fpNoService";
  return "fpUnknown";
}

void Fingerprint::call(const QString &interface, const QString &method, const QVariantList &args,
                       std::function<void(const QDBusMessage &)> ok, std::function<void(const QString &)> failed) {
  auto message = QDBusMessage::createMethodCall(Service, m_device, interface, method);
  message.setArguments(args);
  auto *watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(message, 30000), this);
  connect(watcher, &QDBusPendingCallWatcher::finished, this, [watcher, ok, failed] {
    watcher->deleteLater();
    const QDBusMessage reply = watcher->reply();
    if (reply.type() == QDBusMessage::ErrorMessage) {
      if (failed) failed(reply.errorName() + '|' + reply.errorMessage());
      return;
    }
    if (ok) ok(reply);
  });
}

void Fingerprint::refresh() {
  auto bus = QDBusConnection::systemBus();
  auto *iface = bus.interface();
  const bool present = iface && (iface->isServiceRegistered(Service).value() || iface->activatableServiceNames().value().contains(Service));
  if (!present) {
    if (!m_device.isEmpty()) { m_device.clear(); m_enrolled.clear(); }
    m_error = "fpNoService";
    Q_EMIT changed();
    return;
  }
  QDBusInterface manager(Service, "/net/reactivated/Fprint/Manager", "net.reactivated.Fprint.Manager", bus);
  manager.setTimeout(3000);
  QDBusReply<QDBusObjectPath> device = manager.call("GetDefaultDevice");
  if (!device.isValid()) { m_device.clear(); m_error = errorKey(device.error().name(), device.error().message()); if (m_error.isEmpty()) m_error = "fpNoDevice"; Q_EMIT changed(); return; }
  if (m_device != device.value().path()) {
    if (!m_device.isEmpty())
      bus.disconnect(Service, m_device, Device, "EnrollStatus", this, SLOT(enrollStatus(QString, bool)));
    m_device = device.value().path();
    bus.connect(Service, m_device, Device, "EnrollStatus", this, SLOT(enrollStatus(QString, bool)));
  }
  QDBusInterface props(Service, m_device, "org.freedesktop.DBus.Properties", bus);
  props.setTimeout(3000);
  const QDBusMessage all = props.call("GetAll", Device);
  if (all.type() != QDBusMessage::ErrorMessage && !all.arguments().isEmpty()) {
    const auto p = qdbus_cast<QVariantMap>(all.arguments().first());
    m_name = p.value("name").toString();
    m_stages = p.value("num-enroll-stages").toInt();
  }
  // the Titan 2 extension: present when its introspection names it
  QDBusInterface intro(Service, m_device, "org.freedesktop.DBus.Introspectable", bus);
  intro.setTimeout(3000);
  const QDBusReply<QString> xml = intro.call("Introspect");
  m_extension = xml.isValid() && xml.value().contains(Titan);
  if (m_state == "idle") m_error.clear();
  call(Device, "ListEnrolledFingers", {m_user}, [this](const QDBusMessage &reply) {
    m_enrolled = reply.arguments().value(0).toStringList();
    Q_EMIT changed();
  }, [this](const QString &error) {
    m_enrolled.clear();   // NoEnrolledPrints is not an error: the list is empty
    if (const auto key = errorKey(error.section('|', 0, 0), error.section('|', 1)); !key.isEmpty()) m_error = key;
    Q_EMIT changed();
  });
  Q_EMIT changed();
}

void Fingerprint::setState(const QString &state) {
  m_state = state;
  Q_EMIT changed();
}

void Fingerprint::fail(const QString &error) {
  const auto key = errorKey(error.section('|', 0, 0), error.section('|', 1));
  m_error = key.isEmpty() ? "fpUnknown" : key;
  if (m_error == "fpUnknown") m_error = error.section('|', 1);   // the service's own words
  finish("failed");
}

// the enrollment ends either way: the sensor goes back, the enrollment closes again
void Fingerprint::finish(const QString &state) {
  // one connection keeps the order: stop, close the enrollment (it needs the claim), release
  if (m_claimed && m_state == "enrolling") call(Device, "EnrollStop", {}, {}, {});
  if (m_unlocked) { call(Titan, "EnrollLock", {}, {}, {}); m_unlocked = false; }
  if (m_claimed) { call(Device, "Release", {}, {}, {}); m_claimed = false; }
  setState(state);
  refresh();
}

// t2-fprintd answers its own methods only to the client that claimed the device: Claim first,
// then the PIN opens the enrollment (Titan 2), then EnrollStart; EnrollStatus reports the stages
void Fingerprint::enroll(const QString &finger, const QString &pin) {
  if (m_device.isEmpty() || (m_state != "idle" && m_state != "done" && m_state != "failed")) return;
  m_finger = finger;
  m_stage = 0;
  m_status.clear();
  m_error.clear();
  // this enrollment's own number: answers that arrive after a cancel (the claim, the unlock)
  // give the sensor back instead of starting what the person stopped
  const int attempt = ++m_attempt;
  auto start = [this, attempt] {
    if (attempt != m_attempt) return;
    setState("enrolling");
    call(Device, "EnrollStart", {m_finger}, {}, [this](const QString &e) { fail(e); });
  };
  setState(m_extension ? "unlocking" : "enrolling");
  call(Device, "Claim", {m_user}, [this, pin, start, attempt](const QDBusMessage &) {
    if (attempt != m_attempt) { call(Device, "Release", {}, {}, {}); return; }
    m_claimed = true;
    if (!m_extension) { start(); return; }
    call(Titan, "EnrollUnlock", {pin, UnlockSeconds}, [this, start, attempt](const QDBusMessage &) {
      if (attempt != m_attempt) {
        call(Titan, "EnrollLock", {}, {}, {});
        if (m_claimed) { call(Device, "Release", {}, {}, {}); m_claimed = false; }
        return;
      }
      m_unlocked = true;
      start();
    }, [this, attempt](const QString &e) {
      if (attempt != m_attempt) return;
      // a wrong PIN is the likely reason the enrollment stays closed
      const auto name = e.section('|', 0, 0), message = e.section('|', 1);
      m_error = name.endsWith("PermissionDenied") || message.contains("PIN", Qt::CaseInsensitive) || message.contains("gatekeeper", Qt::CaseInsensitive)
                    ? "fpWrongPin" : errorKey(name, message);
      finish("failed");
    });
  }, [this](const QString &e) { fail(e); });
}

void Fingerprint::enrollStatus(const QString &result, bool done) {
  if (m_state != "enrolling") return;
  m_status = statusKey(result);
  if (result == "enroll-stage-passed") ++m_stage;
  if (result == "enroll-completed") m_stage = std::max(m_stage, m_stages);
  Q_EMIT changed();
  if (done || finalStatus(result)) {
    if (result == "enroll-completed") finish("done");
    else { m_error = m_status; finish("failed"); }
  }
}

void Fingerprint::cancel() {
  if (m_state != "enrolling" && m_state != "unlocking") return;
  ++m_attempt;          // what is still on its way for this enrollment is let go
  finish("idle");
}

void Fingerprint::reset() {
  m_status.clear();
  m_error.clear();
  m_stage = 0;
  setState("idle");
}

void Fingerprint::remove(const QString &finger) {
  if (m_device.isEmpty() || m_state != "idle") return;
  setState("deleting");
  call(Device, "Claim", {m_user}, [this, finger](const QDBusMessage &) {
    m_claimed = true;
    call(Device, "DeleteEnrolledFinger", {finger}, [this](const QDBusMessage &) {
      call(Device, "Release", {}, {}, {});
      m_claimed = false;
      setState("idle");
      refresh();
    }, [this](const QString &e) { removeFailed(e); });
  }, [this](const QString &e) { removeFailed(e); });
}

// a removal that did not happen (the lock screen holds the sensor): said on the page, and the
// page stays usable — the "failed" state of an enrollment left every button dead
void Fingerprint::removeFailed(const QString &error) {
  if (m_claimed) { call(Device, "Release", {}, {}, {}); m_claimed = false; }
  const auto key = errorKey(error.section('|', 0, 0), error.section('|', 1));
  m_error = key.isEmpty() || key == "fpUnknown" ? error.section('|', 1) : key;
  setState("idle");
  refresh();
}
