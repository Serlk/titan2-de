#pragma once
#include <QHash>
#include <QLocalServer>
#include <QLocalSocket>
#include <QObject>
#include <QVariantMap>

// The Titan input components' side of the shell: titan-gestured (gestures, mouse mode,
// hardware buttons) and titan-keyboard speak Titan DE's titan-shell.sock protocol, one JSON
// object per line. A line with "cmd" is a command (peek_*, power_menu_key, …); any other line
// is state, merged key by key: mouse, whichkey, hud, mode, toast, radial, scrub, kbd, …
// Events go back to every client: {"event": "peek", "open": true}, power_menu, notifs.
class TitanLink : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::TitanLink")
  Q_PROPERTY(QVariantMap state READ state NOTIFY stateChanged)
  Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
public:
  explicit TitanLink(QObject *parent = nullptr);
  ~TitanLink() override;
  bool listen(const QString &path);
  QVariantMap state() const { return m_state; }
  bool connected() const { return !m_clients.isEmpty(); }
  Q_INVOKABLE void send(const QVariantMap &event);
  void receive(const QByteArray &line);
Q_SIGNALS:
  void stateChanged();
  void connectedChanged();
  void command(const QString &name, const QVariantMap &args);
private:
  QLocalServer m_server;
  QList<QLocalSocket *> m_clients;
  QHash<QLocalSocket *, QByteArray> m_buffers;
  QVariantMap m_state;
};
