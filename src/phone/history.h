#pragma once
#include "rows.h"
#include <QSqlDatabase>
namespace phone {
class History : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::History")
  Q_PROPERTY(phone::Rows *callLog READ callLog CONSTANT)
  Q_PROPERTY(phone::Rows *threads READ threads CONSTANT)
  Q_PROPERTY(phone::Rows *messages READ messages CONSTANT)
  Q_PROPERTY(int unread READ unread NOTIFY changed)
  Q_PROPERTY(int missed READ missed NOTIFY changed)
  Q_PROPERTY(QString thread READ thread NOTIFY threadChanged)
public:
  explicit History(QString root = {}, QObject *parent = nullptr);
  ~History() override;
  Rows *callLog() { return &m_calls; }
  Rows *threads() { return &m_threads; }
  Rows *messages() { return &m_messages; }
  int unread() const { return m_unread; }
  int missed() const { return m_missed; }
  QString thread() const { return m_thread; }
  Q_INVOKABLE void openThread(const QString &number);
  Q_INVOKABLE void markCallsSeen();
  Q_INVOKABLE void deleteMessage(qint64 id);
  Q_INVOKABLE void deleteThread(const QString &number);
  Q_INVOKABLE void deleteCall(qint64 id);
  Q_INVOKABLE void refresh();
  // slot: the SIM (1, 2; 0 unknown), iccid: the card in it then. A message from the modem
  // (identity set) already archived — same peer, direction, time and text — is not added twice.
  qint64 addSms(const QString &number, const QString &direction, const QString &text, const QString &state,
                const QString &identity = {}, const QString &timestamp = {}, int slot = 0,
                const QString &iccid = {});
  QVariantMap sms(qint64 id) const;
  void smsState(qint64 id, const QString &state, const QString &error = {});
  void smsIdentity(qint64 id, const QString &identity);
  bool hasSms(const QString &identity) const;
  void forgetSms(const QString &identity);
  qint64 startCall(const QString &number, bool incoming, int slot = 0, const QString &iccid = {});
  void callNumber(qint64 id, const QString &number);
  void answerCall(qint64 id);
  // busy: refused by the plugin while the other SIM was talking ("line busy", §4.3)
  bool finishCall(qint64 id, bool declined, int reason, bool busy = false);
  // the SIM of the latest call with this number / of its latest incoming message; 0 none
  Q_INVOKABLE int lastCallSlot(const QString &number) const;
  Q_INVOKABLE int lastIncomingSlot(const QString &number) const;
  static QString peer(const QString &number);
  static QString normalize(const QString &number);
  static double timestamp(const QString &value);
  bool valid() const { return m_sms.isOpen() && m_log.isOpen(); }
Q_SIGNALS:
  void changed();
  void threadChanged();
  void error(const QString &message);

private:
  QVariantList query(const QSqlDatabase &db, const QString &sql, const QVariantList &args = {}) const;
  bool exec(const QSqlDatabase &db, const QString &sql, const QVariantList &args = {});
  static QSqlDatabase open(const QString &file, const QString &name);
  QSqlDatabase m_sms, m_log;
  Rows m_calls, m_threads, m_messages;
  QString m_thread;
  int m_unread = 0, m_missed = 0;
};
} // namespace phone
