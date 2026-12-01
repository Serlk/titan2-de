#include "media.h"
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusVariant>

namespace {
const QString kPrefix = "org.mpris.MediaPlayer2.", kPath = "/org/mpris/MediaPlayer2",
              kPlayer = "org.mpris.MediaPlayer2.Player", kProperties = "org.freedesktop.DBus.Properties";

QVariant plain(const QVariant &v) {
  if (v.metaType() == QMetaType::fromType<QDBusVariant>()) return plain(v.value<QDBusVariant>().variant());
  if (v.metaType() == QMetaType::fromType<QDBusArgument>()) {
    const auto a = v.value<QDBusArgument>();
    if (a.currentSignature() == "a{sv}") {
      auto map = qdbus_cast<QVariantMap>(a);
      for (auto &value : map) value = plain(value);
      return map;
    }
    if (a.currentSignature() == "as") return qdbus_cast<QStringList>(a);
  }
  return v;
}
} // namespace

Media::Media(QObject *parent) : QObject(parent) {}

void Media::start() {
  auto bus = QDBusConnection::sessionBus();
  if (m_started || !bus.isConnected()) return;
  m_started = true;
  // players come and go: the bus's own NameOwnerChanged, filtered by the MPRIS prefix
  bus.connect("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameOwnerChanged", this,
              SLOT(nameOwnerChanged(QString, QString, QString)));
  // one match for every player; the sender tells which one changed
  bus.connect({}, kPath, kProperties, "PropertiesChanged", this,
              SLOT(propertiesChanged(QString, QVariantMap, QStringList)));
  for (const auto &name : bus.interface()->registeredServiceNames().value())
    if (name.startsWith(kPrefix)) add(name);
}

void Media::add(const QString &service) {
  auto call = QDBusMessage::createMethodCall(service, kPath, kProperties, "GetAll");
  call << kPlayer;
  auto *watch = new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(call, 3000), this);
  connect(watch, &QDBusPendingCallWatcher::finished, this, [this, service, watch] {
    const auto reply = watch->reply();
    watch->deleteLater();
    if (reply.type() == QDBusMessage::ErrorMessage || reply.arguments().isEmpty()) return;
    m_players[service] = track(plain(reply.arguments().first()).toMap());
    if (m_players[service]["playing"].toBool()) m_last = service;
    Q_EMIT changed();
  });
}

void Media::nameOwnerChanged(const QString &name, const QString &, const QString &newOwner) {
  if (!name.startsWith(kPrefix)) return;
  if (!newOwner.isEmpty()) add(name);
  else if (m_players.remove(name)) Q_EMIT changed();
}

// The signal names no player (only its unique bus name): refresh the few there are
void Media::propertiesChanged(const QString &interface, const QVariantMap &changedProperties, const QStringList &) {
  if (interface != kPlayer || (!changedProperties.contains("Metadata") && !changedProperties.contains("PlaybackStatus")))
    return;
  for (const auto &service : m_players.keys()) add(service);
}

QVariantMap Media::track(const QVariantMap &properties) {
  const auto meta = plain(properties.value("Metadata")).toMap();
  const auto artists = plain(meta.value("xesam:artist")).toStringList();
  return {{"title", meta.value("xesam:title").toString()},
          {"artist", artists.join(", ")},
          {"playing", properties.value("PlaybackStatus").toString() == "Playing"}};
}

QVariantMap Media::current() const {
  QString chosen;
  for (auto it = m_players.cbegin(); it != m_players.cend(); ++it)
    if (it.value()["playing"].toBool()) chosen = it.key();
  if (chosen.isEmpty() && m_players.contains(m_last)) chosen = m_last;
  for (auto it = m_players.cbegin(); chosen.isEmpty() && it != m_players.cend(); ++it)
    if (!it.value()["title"].toString().isEmpty()) chosen = it.key();   // paused since before the shell
  if (chosen.isEmpty() || m_players[chosen]["title"].toString().isEmpty()) return {};
  auto out = m_players[chosen];
  out["player"] = chosen.mid(kPrefix.size());
  return out;
}

QStringList Media::pausePlaying() {
  QStringList paused;
  for (auto it = m_players.cbegin(); it != m_players.cend(); ++it) {
    if (!it.value()["playing"].toBool()) continue;
    QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(it.key(), kPath, kPlayer, "Pause"));
    paused << it.key();
  }
  return paused;
}
void Media::play(const QStringList &players) {
  for (const auto &service : players)
    if (m_players.contains(service))
      QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(service, kPath, kPlayer, "Play"));
}

bool Media::action(const QString &name) {
  const auto now = current();
  if (now.isEmpty()) return false;
  const QString method = name == "playpause" ? "PlayPause" : name == "next" ? "Next" : name == "previous" ? "Previous" : QString();
  if (method.isEmpty()) return false;
  QDBusConnection::sessionBus().asyncCall(QDBusMessage::createMethodCall(kPrefix + now["player"].toString(), kPath, kPlayer, method));
  return true;
}
