#pragma once
#include <QJsonObject>
#include <QLocalSocket>
#include <QMap>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <optional>

// Explicitly enabled adapter. It never discovers or connects to a host session
// on its own.
class Niri : public QObject {
  Q_OBJECT
public:
  explicit Niri(QObject *parent = nullptr);
  ~Niri() override;
  void start(const QString &socketPath);
  bool enabled() const { return !m_path.isEmpty(); }
  bool connected() const { return m_ready; }
  QString state() const {
    return !enabled() ? "standalone" : m_ready ? "connected" : "disconnected";
  }
  QVariantList windows() const;
  QString focusedTask() const;
  bool contains(const QString &task) const;
  bool shellFocused() const { return m_shellId && m_focused == m_shellId; }
  void focus(const QString &task);
  void close(const QString &task);
  void focusShell();
Q_SIGNALS:
  void changed();
  void error(const QString &message);

private:
  void connectStream();
  void lostConnection();
  void consume(const QJsonObject &event);
  void action(const QString &name, qulonglong id);
  QString taskId(qulonglong id) const;
  // a window that is part of another one: an Android program's dialog (ATL opens it as a window of
  // its own, app_id "android-translation-layer", the program's pid) belongs to the program's window
  qulonglong owner(qulonglong id) const;
  std::optional<qulonglong> nativeId(const QString &task) const;
  QLocalSocket m_stream;
  QTimer m_retry, m_handshake;
  QByteArray m_buffer;
  QString m_path;
  QMap<qulonglong, QVariantMap> m_windows;
  std::optional<qulonglong> m_shellId, m_focused;
  quint64 m_generation = 0;
  bool m_ready = false, m_stopping = false;
  int m_retryDelay = 250;
};
