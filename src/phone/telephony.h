#pragma once
#include "contacts.h"
#include "history.h"
#include "modem.h"
#include "notifications.h"
#include <QProcess>
#include <functional>

namespace phone {
// Glue between the modems and the rest of the shell, as titan-phone's daemon: which SIM a call
// or an SMS goes from, the call log and the SMS archive with each record's SIM, missed-call and
// message notifications, the ringtone of the ringing SIM, the call's sound route, and the dual
// SIM rules of one radio (DSDS, modemmanager-frontend.md §4.3).
class Telephony : public QObject {
  Q_OBJECT
  Q_PROPERTY(bool ringing READ ringing NOTIFY changed)
  Q_PROPERTY(qint64 activeSince READ activeSince NOTIFY changed)
  Q_PROPERTY(bool speaker READ speaker NOTIFY changed)
  Q_PROPERTY(bool speakerAvailable READ speakerAvailable NOTIFY changed)
  // a call refused on one SIM while talking on the other: {slot, title, number, name, onTitle}
  Q_PROPERTY(QVariantMap lineNotice READ lineNotice NOTIFY changed)
  // preferences (~/.config/titan/phone.toml): "ask" | "1" | "2", and remembering a contact's SIM
  Q_PROPERTY(QString callSim READ callSim NOTIFY preferencesChanged)
  Q_PROPERTY(QString smsSim READ smsSim NOTIFY preferencesChanged)
  Q_PROPERTY(bool rememberSim READ rememberSim NOTIFY preferencesChanged)
public:
  // tr: the shell's catalog (key → text); enabled false: no modem traffic at all
  Telephony(Modems *modems, History *history, Contacts *contacts, Notifications *notifications,
            std::function<QString(const QString &)> tr, bool enabled, QObject *parent = nullptr);
  ~Telephony() override;
  bool ringing() const { return m_ringing; }
  qint64 activeSince() const { return m_activeSince; }
  bool speaker() const { return m_speaker; }
  bool speakerAvailable() const { return m_speakerAvailable; }
  QVariantMap lineNotice() const { return m_notice; }
  QString callSim() const;
  QString smsSim() const;
  bool rememberSim() const;
  Q_INVOKABLE void setPreference(const QString &key, const QVariant &value);

  // A call: slot 0 picks the SIM (one registered → it; both → the setting, the contact's last
  // SIM, else chooseSim asks). An emergency number goes from any SIM that can, no question.
  Q_INVOKABLE bool call(const QString &number, int slot = 0);
  // An SMS from slot (0: as for calls, the thread's last incoming SIM first)
  Q_INVOKABLE bool send(const QString &number, const QString &text, int slot = 0);
  Q_INVOKABLE bool resend(qint64 id);
  // the SIM a call / a reply would go from without asking; 0 — ask (or none can)
  Q_INVOKABLE int callSlot(const QString &number) const;
  Q_INVOKABLE int replySlot(const QString &number) const;
  // the characters and parts of an SMS: {chars, parts, perPart, left, unicode}
  Q_INVOKABLE static QVariantMap smsInfo(const QString &text);
  static bool emergency(const QString &number);
  Q_INVOKABLE void setSpeaker(bool on);
  // the incoming call goes quiet (ringtone and vibration), it keeps ringing on the screen:
  // the power or a volume key while it rings, as on Android
  Q_INVOKABLE bool silence();
  Q_INVOKABLE void dismissNotice();
  // Voice Call card profiles from `pw-dump`: device id → (profile index, name) per route
  struct Route {
    int device = -1, index = -1;
    QString name;
  };
  static Route voiceRoute(const QByteArray &pwDump, bool speaker);
Q_SIGNALS:
  void changed();
  void preferencesChanged();
  void showCall();
  void openThread(const QString &number);
  void openLog();                     // a missed call's notification tapped: the call log
  // the user picks the SIM: kind "call" or "sms" (text: the message waiting for it)
  void chooseSim(const QString &kind, const QString &number, const QString &text);

private:
  struct Record {
    qint64 id = 0;
    int slot = 0;
    bool answered = false;
  };
  struct Missed {
    QString number;
    int slot = 0, onSlot = 0;
  };
  void reconcile();
  void archive(Line *line, const QVariantMap &sms, bool announce);
  void ring(bool on);
  void probeSpeaker();
  void notifyMissed(const Missed &missed);
  int otherBusySlot(int slot) const;
  QList<int> candidates(bool sms) const;
  QString pref(const QString &file, const QString &key, const QString &fallback) const;
  QString lineTitle(int slot) const;
  void mark(bool ringing); // $XDG_RUNTIME_DIR/titan-ringing, as Titan's phone service kept it
  Modems *m_modems;
  History *m_history;
  Contacts *m_contacts;
  Notifications *m_notifications;
  std::function<QString(const QString &)> m_tr;
  QMap<QString, Record> m_records;   // call path → its call log row
  QSet<QString> m_seen, m_declined, m_deleting, m_alerted;
  QList<Missed> m_deferred;          // missed while talking on the other SIM: after the call
  QHash<uint, QString> m_smsActions;
  QHash<uint, int> m_smsSlots;      // the SIM a message came to: an inline reply goes from it
  QHash<uint, QPair<QString, int>> m_callActions;
  QVariantMap m_notice;
  bool m_ringing = false, m_enabled, m_speaker = false, m_speakerAvailable = false, m_silenced = false;
  int m_ringSlot = 0;
  QString m_activePath;
  qint64 m_activeSince = 0;
  QTimer m_ringTimer;
  QProcess m_ringtone;
};
} // namespace phone
