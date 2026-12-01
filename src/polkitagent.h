#pragma once
#include <QObject>
#include <QPointer>
#include <QStringList>

// The authentication agent of the session (polkit): when an application or the shell asks for
// a privileged action, the dialog is the shell's own (Main.qml, authDialog), in the look's
// style, instead of a foreign window or a silent failure. Built with polkit-qt6; without it (or
// when the session cannot be registered) the session starts the system's agent instead.
class PolkitAgent : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::PolkitAgent")
  Q_PROPERTY(bool active READ active NOTIFY changed)
  Q_PROPERTY(QString message READ message NOTIFY changed)      // what is asked, from the action
  Q_PROPERTY(QString prompt READ prompt NOTIFY changed)        // "Password:" etc.
  Q_PROPERTY(bool echo READ echo NOTIFY changed)
  Q_PROPERTY(QString error READ error NOTIFY changed)
  Q_PROPERTY(QString user READ user NOTIFY changed)
  Q_PROPERTY(bool registered READ registered NOTIFY changed)
public:
  explicit PolkitAgent(QObject *parent = nullptr);
  ~PolkitAgent() override;
  bool start();                       // registers for this process's session; false: not possible
  bool active() const { return m_active; }
  QString message() const { return m_message; }
  QString prompt() const { return m_prompt; }
  bool echo() const { return m_echo; }
  QString error() const { return m_error; }
  QString user() const { return m_user; }
  bool registered() const { return m_registered; }
  Q_INVOKABLE void respond(const QString &text);
  Q_INVOKABLE void cancel();
  // the backend's side (polkitagent.cpp)
  void begin(const QString &message, const QString &user);
  void ask(const QString &prompt, bool echo);
  void fail(const QString &text);
  void end();
Q_SIGNALS:
  void changed();
  void requested();                   // the shell comes forward with the dialog
  void responded(const QString &text);
  void cancelled();
private:
  struct Backend;
  Backend *d = nullptr;
  bool m_active = false, m_echo = false, m_registered = false;
  QString m_message, m_prompt, m_error, m_user;
};
