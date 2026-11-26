#pragma once
#include "devices.h"
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <functional>
namespace phone {
// the shell declares these D-Bus types once (devices.h)
using Interfaces = DBusInterfaces;
using Objects = DBusObjects;
inline QVariant unbox(QVariant value) {
  if (value.metaType() == QMetaType::fromType<QDBusVariant>()) return unbox(value.value<QDBusVariant>().variant());
  if (value.metaType() == QMetaType::fromType<QDBusArgument>()) {
    const auto a = value.value<QDBusArgument>();
    const auto signature = a.currentSignature();
    if (signature == "as") return qdbus_cast<QStringList>(a);
    if (signature == "ay") return qdbus_cast<QByteArray>(a);
    if (signature == "ao") {
      QStringList paths;
      for (const auto &p : qdbus_cast<QList<QDBusObjectPath>>(a))
        paths << p.path();
      return paths;
    }
    if (signature == "a{sv}") {
      auto values = qdbus_cast<QVariantMap>(a);
      for (auto &entry : values)
        entry = unbox(entry);
      return values;
    }
    if (signature == "aa{sv}") {
      QVariantList list;
      for (const auto &entry : qdbus_cast<QList<QVariantMap>>(a)) {
        auto values = entry;
        for (auto &v : values)
          v = unbox(v);
        list.append(values);
      }
      return list;
    }
    if (signature == "av") {
      auto list = qdbus_cast<QVariantList>(a);
      for (auto &entry : list)
        entry = unbox(entry);
      return list;
    }
    // ModemManager's small structures, read once into plain values: a QDBusArgument shares its
    // read position between copies, a stored one cannot be read twice.
    if (signature == "(ub)") {   // SignalQuality
      uint level = 0;
      bool recent = false;
      a.beginStructure();
      a >> level >> recent;
      a.endStructure();
      return QVariantList{level, recent};
    }
    if (signature == "(uu)") {   // CurrentModes
      uint x = 0, y = 0;
      a.beginStructure();
      a >> x >> y;
      a.endStructure();
      return QVariantList{x, y};
    }
    if (signature == "a(uu)") {   // SupportedModes
      QVariantList list;
      a.beginArray();
      while (!a.atEnd()) {
        uint x = 0, y = 0;
        a.beginStructure();
        a >> x >> y;
        a.endStructure();
        list.append(QVariant(QVariantList{x, y}));
      }
      a.endArray();
      return list;
    }
    if (signature == "a{uu}") {   // UnlockRetries: lock → attempts left
      QVariantMap map;
      a.beginMap();
      while (!a.atEnd()) {
        uint k = 0, v = 0;
        a.beginMapEntry();
        a >> k >> v;
        a.endMapEntry();
        map.insert(QString::number(k), v);
      }
      a.endMap();
      return map;
    }
    // Leave unknown structured signatures intact for typed consumers.
  }
  return value;
}
inline QVariantMap unpackProperties(const QVariant &value) {
  auto map = value.metaType() == QMetaType::fromType<QDBusArgument>() ? qdbus_cast<QVariantMap>(value) : value.toMap();
  for (auto &i : map)
    i = unbox(i);
  return map;
}
inline QStringList objectPaths(const QVariant &value) {
  if (value.metaType() == QMetaType::fromType<QDBusArgument>()) {
    QStringList out;
    for (const auto &p : qdbus_cast<QList<QDBusObjectPath>>(value))
      out << p.path();
    return out;
  }
  if (value.metaType() == QMetaType::fromType<QDBusObjectPath>()) return {value.value<QDBusObjectPath>().path()};
  auto list = value.toStringList();
  if (!list.isEmpty()) return list;
  for (const auto &v : value.toList())
    list << v.value<QDBusObjectPath>().path();
  return list;
}
using Reply = std::function<void(bool, const QVariantList &, const QString &)>;
inline void dbusCall(QObject *context, const QDBusConnection &bus, const QString &service, const QString &path,
                     const QString &iface, const QString &method, const QVariantList &arguments, Reply callback = {},
                     int timeout = 30000) {
  auto message = QDBusMessage::createMethodCall(service, path, iface, method);
  message.setAutoStartService(false);
  message.setArguments(arguments);
  auto watcher = new QDBusPendingCallWatcher(bus.asyncCall(message, timeout), context);
  QObject::connect(watcher, &QDBusPendingCallWatcher::finished, context, [callback](QDBusPendingCallWatcher *w) {
    const auto reply = w->reply();
    if (callback)
      callback(reply.type() != QDBusMessage::ErrorMessage, reply.arguments(),
               reply.type() == QDBusMessage::ErrorMessage ? reply.errorName() + ": " + reply.errorMessage()
                                                          : QString());
    w->deleteLater();
  });
}
} // namespace phone
