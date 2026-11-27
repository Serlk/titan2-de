#include "niri.h"
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>

Niri::Niri(QObject *parent) : QObject(parent) {
  m_handshake.setSingleShot(true);
  connect(&m_handshake, &QTimer::timeout, this, &Niri::lostConnection);
  m_retry.setSingleShot(true);
  connect(&m_retry, &QTimer::timeout, this, &Niri::connectStream);
  connect(&m_stream, &QLocalSocket::connected, this,
          [this] { m_stream.write("\"EventStream\"\n"); });
  connect(&m_stream, &QLocalSocket::errorOccurred, this,
          [this](auto) { lostConnection(); });
  connect(&m_stream, &QLocalSocket::disconnected, this, &Niri::lostConnection);
  connect(&m_stream, &QLocalSocket::readyRead, this, [this] {
    m_buffer += m_stream.readAll();
    if (m_buffer.size() > 1024 * 1024) {
      lostConnection();
      return;
    }
    while (m_buffer.contains('\n')) {
      const auto end = m_buffer.indexOf('\n');
      const auto line = m_buffer.left(end);
      m_buffer.remove(0, end + 1);
      QJsonParseError parse;
      const auto doc = QJsonDocument::fromJson(line, &parse);
      if (parse.error != QJsonParseError::NoError || !doc.isObject()) {
        lostConnection();
        return;
      }
      if (doc.object().contains("Err")) {
        lostConnection();
        return;
      }
      consume(doc.object());
    }
  });
}
Niri::~Niri() {
  m_stopping = true;
  m_retry.stop();
  m_handshake.stop();
  m_stream.disconnect(this);
  m_stream.abort();
  for (auto *socket :
       findChildren<QLocalSocket *>(QString(), Qt::FindDirectChildrenOnly)) {
    socket->disconnect();
    socket->abort();
    delete socket;
  }
}
void Niri::start(const QString &path) {
  if (path.isEmpty() || enabled())
    return;
  m_path = path;
  connectStream();
}
void Niri::connectStream() {
  if (m_stopping || !enabled())
    return;
  m_buffer.clear();
  ++m_generation;
  m_handshake.start(2500);
  m_stream.connectToServer(m_path);
}
void Niri::lostConnection() {
  if (m_stopping || m_retry.isActive())
    return;
  m_handshake.stop();
  m_ready = false;
  m_windows.clear();
  m_shellId.reset();
  m_focused.reset();
  m_buffer.clear();
  // Arm first: abort() can synchronously emit disconnected.
  m_retry.start(m_retryDelay);
  m_retryDelay = qMin(8000, m_retryDelay * 2);
  m_stream.abort();
  Q_EMIT changed();
}
qulonglong Niri::owner(qulonglong id) const {
  const auto w = m_windows.value(id);
  const auto pid = w.value("pid").toLongLong();
  if (w.value("appId").toString() != "android-translation-layer" || pid <= 0)
    return id;
  for (auto it = m_windows.cbegin(); it != m_windows.cend(); ++it)
    if (it.key() != id && it.key() != m_shellId && it.value().value("pid").toLongLong() == pid &&
        it.value().value("appId").toString() != "android-translation-layer")
      return it.key();
  return id;
}
QString Niri::taskId(qulonglong id) const {
  return QString("window:%1:%2").arg(m_generation).arg(id);
}
std::optional<qulonglong> Niri::nativeId(const QString &task) const {
  if (!m_ready)
    return {};
  for (auto it = m_windows.cbegin(); it != m_windows.cend(); ++it)
    if (it.key() != m_shellId && taskId(it.key()) == task)
      return it.key();
  return {};
}
bool Niri::contains(const QString &task) const {
  return nativeId(task).has_value();
}
QVariantList Niri::windows() const {
  QVariantList rows;
  for (auto it = m_windows.cbegin(); it != m_windows.cend(); ++it) {
    if (it.key() == m_shellId || owner(it.key()) != it.key())
      continue;
    auto row = it.value();
    row["id"] = taskId(it.key());
    row["focused"] = m_focused && owner(*m_focused) == it.key();
    rows.append(row);
  }
  return rows;
}
QString Niri::focusedTask() const {
  if (!m_focused || m_focused == m_shellId || !m_windows.contains(*m_focused))
    return {};
  return taskId(owner(*m_focused));
}
void Niri::consume(const QJsonObject &event) {
  auto put = [this](const QJsonObject &w) {
    if (!w.value("id").isDouble())
      return;
    const auto raw = w.value("id").toInteger(-1);
    if (raw < 0)
      return;
    const auto id = qulonglong(raw);
    m_windows[id] = {{"title", w.value("title").toString()},
                     {"appId", w.value("app_id").toString()},
                     {"urgent", w.value("is_urgent").toBool()},
                     {"pid", w.value("pid").toInteger(-1)}};
    if (w.value("pid").toInteger(-1) == QCoreApplication::applicationPid() ||
        w.value("app_id").toString() == "org.fieldsignal.Shell")
      m_shellId = id;
    if (w.value("is_focused").toBool())
      m_focused = id;
  };
  if (event.contains("WindowsChanged")) {
    m_windows.clear();
    m_shellId.reset();
    m_focused.reset();
    for (const auto &value :
         event["WindowsChanged"].toObject()["windows"].toArray())
      put(value.toObject());
    m_handshake.stop();
    m_ready = true;
    m_retryDelay = 250;
  } else if (event.contains("WindowOpenedOrChanged")) {
    put(event["WindowOpenedOrChanged"].toObject()["window"].toObject());
  } else if (event.contains("WindowClosed")) {
    const auto id =
        qulonglong(event["WindowClosed"].toObject()["id"].toInteger(-1));
    m_windows.remove(id);
    if (m_focused == id)
      m_focused.reset();
    if (m_shellId == id)
      m_shellId.reset();
  } else if (event.contains("WindowFocusChanged")) {
    const auto value = event["WindowFocusChanged"].toObject()["id"];
    if (value.isNull())
      m_focused.reset();
    else if (value.isDouble() && value.toInteger(-1) >= 0)
      m_focused = qulonglong(value.toInteger());
  } else if (event.contains("WindowUrgencyChanged")) {
    const auto value = event["WindowUrgencyChanged"].toObject();
    const auto id = qulonglong(value["id"].toInteger(-1));
    if (m_windows.contains(id))
      m_windows[id]["urgent"] = value["urgent"].toBool();
  } else
    return; // Future protocol events are intentionally ignored.
  Q_EMIT changed();
}
void Niri::action(const QString &name, qulonglong id) {
  if (!m_ready || !m_windows.contains(id))
    return;
  const auto generation = m_generation;
  auto *socket = new QLocalSocket(this);
  auto *timeout = new QTimer(socket);
  timeout->setSingleShot(true);
  auto bytes = std::make_shared<QByteArray>();
  const auto finish = [socket, timeout] {
    timeout->stop();
    socket->disconnect();
    socket->abort();
    socket->deleteLater();
  };
  connect(timeout, &QTimer::timeout, this, [this, finish] {
    Q_EMIT error(tr("Window action timed out"));
    finish();
  });
  connect(socket, &QLocalSocket::errorOccurred, this,
          [this, socket, finish](auto) {
            Q_EMIT error(socket->errorString());
            finish();
          });
  connect(
      socket, &QLocalSocket::connected, this,
      [this, socket, generation, name, id, finish] {
        if (!m_ready || m_generation != generation || !m_windows.contains(id)) {
          finish();
          return;
        }
        const QJsonObject action{
            {"Action", QJsonObject{{name, QJsonObject{{"id", qint64(id)}}}}}};
        socket->write(QJsonDocument(action).toJson(QJsonDocument::Compact) +
                      '\n');
      });
  connect(socket, &QLocalSocket::readyRead, this,
          [this, socket, bytes, finish] {
            *bytes += socket->readAll();
            if (bytes->size() > 65536) {
              Q_EMIT error(tr("Invalid compositor reply"));
              finish();
              return;
            }
            if (!bytes->contains('\n'))
              return;
            const auto doc =
                QJsonDocument::fromJson(bytes->left(bytes->indexOf('\n')));
            if (doc.object().contains("Err"))
              Q_EMIT error(doc.object()["Err"].toString());
            else if (!doc.object().contains("Ok"))
              Q_EMIT error(tr("Invalid compositor reply"));
            finish();
          });
  timeout->start(2500);
  socket->connectToServer(m_path);
}
void Niri::focus(const QString &task) {
  if (const auto id = nativeId(task))
    action("FocusWindow", *id);
}
void Niri::close(const QString &task) {
  if (const auto id = nativeId(task))
    action("CloseWindow", *id);
}
void Niri::focusShell() {
  if (m_shellId)
    action("FocusWindow", *m_shellId);
}
