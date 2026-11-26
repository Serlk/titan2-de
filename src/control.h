#pragma once
#include <QLocalServer>
#include <QObject>
class Shell;
class Control : public QObject {
  Q_OBJECT
public:
  explicit Control(Shell *shell, QObject *parent = nullptr);
  bool listen(const QString &path);
  QString errorString() const { return m_server.errorString(); }

private:
  Shell *m_shell;
  QLocalServer m_server;
};
