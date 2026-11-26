#include "titanlink.h"
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>

TitanLink::TitanLink(QObject *parent) : QObject(parent) {
  connect(&m_server, &QLocalServer::newConnection, this, [this] {
    while (auto *client = m_server.nextPendingConnection()) {
      m_clients << client;
      connect(client, &QLocalSocket::readyRead, this, [this, client] {
        auto &buffer = m_buffers[client];
        buffer += client->readAll();
        if (buffer.size() > (1 << 20)) buffer.clear();   // no line is that long: garbage
        qsizetype end;
        while ((end = buffer.indexOf('\n')) >= 0) {
          const auto line = buffer.left(end);
          buffer.remove(0, end + 1);
          receive(line);
        }
      });
      connect(client, &QLocalSocket::disconnected, this, [this, client] {
        m_clients.removeAll(client);
        m_buffers.remove(client);
        client->deleteLater();
        // a component gone: what it showed goes too (no mouse badge of a dead gestured)
        if (m_clients.isEmpty() && !m_state.isEmpty()) { m_state.clear(); Q_EMIT stateChanged(); }
        Q_EMIT connectedChanged();
      });
      Q_EMIT connectedChanged();
    }
  });
}

// The clients are the server's children: they go with it, after m_clients and m_buffers, and
// a socket going says "disconnected" — into a TitanLink half gone. Nothing may answer it.
TitanLink::~TitanLink() {
  for (auto *client : std::as_const(m_clients)) {
    disconnect(client, nullptr, this, nullptr);
    client->abort();
  }
}

bool TitanLink::listen(const QString &path) {
  QFile::remove(path);
  m_server.setSocketOptions(QLocalServer::UserAccessOption);
  return m_server.listen(path);
}

void TitanLink::receive(const QByteArray &line) {
  const auto object = QJsonDocument::fromJson(line).object();
  if (object.isEmpty()) return;
  if (object.contains("cmd")) {
    auto args = object.toVariantMap();
    const auto name = args.take("cmd").toString();
    Q_EMIT command(name, args);
    return;
  }
  bool changed = false;
  for (auto it = object.begin(); it != object.end(); ++it) {
    const auto value = it.value().toVariant();
    if (m_state.value(it.key()) == value) continue;
    m_state[it.key()] = value;
    changed = true;
  }
  if (changed) Q_EMIT stateChanged();
}

void TitanLink::send(const QVariantMap &event) {
  const auto data = QJsonDocument(QJsonObject::fromVariantMap(event)).toJson(QJsonDocument::Compact) + '\n';
  // a client that never reads (titan-keyboard's state link) must not grow the shell's memory
  for (auto *client : std::as_const(m_clients))
    if (client->bytesToWrite() < 64 * 1024) client->write(data);
}
