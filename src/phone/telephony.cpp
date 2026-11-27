#include "telephony.h"
#include "tomlfile.h"
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace phone {
namespace {
constexpr int RingRepeatMs = 3000;
const QString kRingtone = "/usr/share/sounds/freedesktop/stereo/phone-incoming-call.oga";
// GSM 03.38: the default alphabet, and its extension table (two septets each)
const QString kGsmBasic = QString::fromUtf8("@£$¥èéùìòÇ\nØø\rÅåΔ_ΦΓΛΩΠΨΣΘΞÆæßÉ !\"#¤%&'()*+,-./0123456789:;<=>?"
                                            "¡ABCDEFGHIJKLMNOPQRSTUVWXYZÄÖÑÜ§¿abcdefghijklmnopqrstuvwxyzäöñüà");
const QString kGsmExtended = QString::fromUtf8("^{}\\[~]|€\f");
} // namespace

Telephony::Telephony(Modems *modems, History *history, Contacts *contacts, Notifications *notifications,
                     std::function<QString(const QString &)> tr, bool enabled, QObject *parent)
    : QObject(parent), m_modems(modems), m_history(history), m_contacts(contacts), m_notifications(notifications),
      m_tr(std::move(tr)), m_enabled(enabled) {
  m_ringTimer.setInterval(RingRepeatMs);
  connect(&m_ringTimer, &QTimer::timeout, this, [this] {
    if (!m_silenced) ring(true);
  });
  if (!enabled) return;
  connect(modems, &Modems::changed, this, &Telephony::reconcile);
  connect(modems, &Modems::smsReceived, this, [this](Line *line, const QVariantMap &sms) { archive(line, sms, true); });
  connect(modems, &Modems::declined, this, [this](const QString &path) { m_declined.insert(path); });
  connect(modems, &Modems::simReplaced, this, [this](int slot) {
    m_notifications->Notify(m_tr("phone"), 0, "sim", m_tr("newSim").arg(slot), m_tr("newSimHint"), {}, {}, 0);
  });
  // a reply typed in the notification: sent from the SIM the message came to
  connect(notifications, &Notifications::NotificationReplied, this, [this](uint id, const QString &text) {
    if (!m_smsActions.contains(id)) return;
    const auto number = m_smsActions.take(id);
    send(number, text, m_smsSlots.take(id));
  });
  connect(notifications, &Notifications::ActionInvoked, this, [this](uint id, const QString &action) {
    if (m_smsActions.contains(id) && (action == "default" || action == "reply"))
      Q_EMIT openThread(m_smsActions.take(id));
    else if (m_callActions.contains(id) && action == "default") {
      m_callActions.remove(id);          // a tap shows the log; calling back is the button's
      Q_EMIT openLog();
    } else if (m_callActions.contains(id) && action == "call") {
      const auto [number, slot] = m_callActions.take(id);
      call(number, slot);
    } else if (m_callActions.contains(id) && action == "sms")
      Q_EMIT openThread(m_callActions.take(id).first);
  });
}

Telephony::~Telephony() { mark(false); }

QString Telephony::pref(const QString &file, const QString &key, const QString &fallback) const {
  return tomlfile::unquote(tomlfile::read(tomlfile::titanConfig(file)).value(key, fallback));
}
QString Telephony::callSim() const {
  const auto v = pref("phone", "call_sim", "ask");
  return v == "1" || v == "2" ? v : "ask";
}
QString Telephony::smsSim() const {
  const auto v = pref("phone", "sms_sim", "ask");
  return v == "1" || v == "2" ? v : "ask";
}
bool Telephony::rememberSim() const { return pref("phone", "remember_sim", "true") != "false"; }
void Telephony::setPreference(const QString &key, const QVariant &value) {
  const auto file = tomlfile::titanConfig("phone");
  if (key == "callSim" || key == "smsSim") {
    const auto v = value.toString();
    if (v != "ask" && v != "1" && v != "2") return;
    tomlfile::write(file, key == "callSim" ? "call_sim" : "sms_sim", '"' + v + '"');
  } else if (key == "rememberSim")
    tomlfile::write(file, "remember_sim", value.toBool() ? "true" : "false");
  else
    return;
  Q_EMIT preferencesChanged();
}
QString Telephony::lineTitle(int slot) const {
  auto *l = m_modems->lineFor(slot);
  return l ? l->title() : "SIM " + QString::number(slot);
}

// titan-gestured (the side keys) knows a call rings by this mark, and silences it then
void Telephony::mark(bool ringing) {
  const auto dir = qEnvironmentVariable("XDG_RUNTIME_DIR");
  if (!m_enabled || dir.isEmpty()) return;
  const auto path = dir + "/titan-ringing";
  if (ringing) {
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) f.write("call\n");
  } else
    QFile::remove(path);
}

bool Telephony::silence() {
  if (!m_ringing || m_silenced) return false;
  m_silenced = true;
  ring(false);
  mark(false);
  Q_EMIT changed();
  return true;
}
void Telephony::dismissNotice() {
  if (m_notice.isEmpty()) return;
  m_notice.clear();
  Q_EMIT changed();
}

// Ringtone by the ringer mode (shared with notifications): sound, vibration or nothing; each
// SIM may have its own (phone.toml: ringtone, ringtone_sim2)
void Telephony::ring(bool on) {
  if (!on) {
    m_ringTimer.stop();
    m_notifications->haptics().stop();
    if (m_ringtone.state() != QProcess::NotRunning) m_ringtone.terminate();
    return;
  }
  const auto mode = m_notifications->ringer();
  if (mode == "vibrate") {
    if (!m_ringTimer.isActive()) m_notifications->haptics().buzz("ring"); // repeats by itself
    return;
  }
  if (mode != "sound" || m_ringtone.state() != QProcess::NotRunning) return;
  auto file = m_ringSlot > 1 ? pref("phone", "ringtone_sim" + QString::number(m_ringSlot), "") : QString();
  if (file.isEmpty() || !QFileInfo::exists(file)) file = pref("phone", "ringtone", "");
  if (file.isEmpty() || !QFileInfo::exists(file)) file = kRingtone;
  m_ringtone.start("pw-play", {file});
}

int Telephony::otherBusySlot(int slot) const {
  const auto terminated = m_modems->enums().call("terminated");
  for (auto *l : m_modems->lines()) {
    if (l->slot() == slot) continue;
    for (const auto &c : l->calls())
      if (c["State"].toInt() != terminated) return l->slot();
  }
  return 0;
}

void Telephony::notifyMissed(const Missed &missed) {
  const auto name = m_contacts->nameFor(missed.number);
  const auto who = missed.number.isEmpty() ? m_tr("unknownNumber") : name.isEmpty() ? missed.number : name;
  const auto dual = m_modems->dual() || m_modems->lines().size() > 2;
  auto summary = dual ? m_tr("missedOnSim").arg(lineTitle(missed.slot)) : m_tr("missedCall");
  auto body = who;
  if (missed.onSlot) body += " · " + m_tr("missedWhileTalking").arg(lineTitle(missed.onSlot));
  QStringList actions{"default", m_tr("open")};
  if (!missed.number.isEmpty())
    actions << "call" << (dual ? m_tr("callBackFrom").arg("SIM " + QString::number(missed.slot)) : m_tr("callBack"))
            << "sms" << m_tr("sms");
  const auto id = m_notifications->Notify(m_tr("phone"), 0, "call-missed", summary, body, actions,
                                          {{"x-field-signal-favorite", m_contacts->favoriteFor(missed.number)}}, 0);
  m_callActions[id] = {missed.number, missed.slot};
}

void Telephony::reconcile() {
  const auto &e = m_modems->enums();
  const auto terminated = e.call("terminated");
  QSet<QString> present;
  for (auto *line : m_modems->lines()) {
    for (auto i = line->calls().cbegin(); i != line->calls().cend(); ++i) {
      const auto &path = i.key();
      const auto &call = i.value();
      const auto state = call["State"].toInt();
      present.insert(path);
      if (!m_seen.contains(path)) {
        m_seen.insert(path);
        if (state == terminated) {
          // CallAdded already terminated, incoming, refused-or-busy: the plugin refused it because
          // the other SIM is talking (§4.3) — no ringing, no incoming screen; a missed call
          // "line busy", a quiet notice now and a notification after the conversation
          if (call["incoming"].toBool() && call["reasonName"] == "refused-or-busy") {
            const int on = otherBusySlot(line->slot());
            const auto number = call["Number"].toString();
            const auto id = m_history->startCall(number, true, line->slot(), line->iccid());
            m_history->finishCall(id, false, call["StateReason"].toInt(), on != 0);
            const Missed missed{number, line->slot(), on};
            if (on) {
              const auto name = m_contacts->nameFor(number);
              m_notice = {{"slot", line->slot()},
                          {"title", line->title()},
                          {"number", number},
                          {"name", name != number ? name : QString()},
                          {"onSlot", on},
                          {"onTitle", lineTitle(on)}};
              m_deferred << missed;
              m_notifications->haptics().buzz("notify");
            } else
              notifyMissed(missed);
            line->deleteCall(path);
            Q_EMIT changed();
          }
          continue;   // an old terminated call (the shell restarted): not ours to log
        }
        m_records[path] = {m_history->startCall(call["Number"].toString(), call["incoming"].toBool(), line->slot(),
                                                line->iccid()),
                           line->slot(), false};
      }
      if (!m_records.contains(path)) continue;
      auto &record = m_records[path];
      if (!call["Number"].toString().isEmpty()) m_history->callNumber(record.id, call["Number"].toString());
      if (state == e.call("active") && !record.answered) {
        record.answered = true;
        m_history->answerCall(record.id);
      }
    }
  }
  for (const auto &path : m_records.keys()) {
    auto *line = m_modems->lineOfCall(path);
    const auto call = line ? line->calls().value(path) : QVariantMap{};
    if (line && call["State"].toInt() != terminated) continue;
    const auto record = m_records.take(path);
    const auto number = call.value("Number").toString();
    const int on = otherBusySlot(record.slot);
    const bool missed = m_history->finishCall(record.id, m_declined.remove(path) > 0, call.value("StateReason").toInt(),
                                              false);
    if (missed) {
      if (on) m_deferred << Missed{number, record.slot, on};
      else notifyMissed({number, record.slot, 0});
    }
    // the record is written: the call object goes (§4.4)
    if (line) line->deleteCall(path);
  }
  for (const auto &path : m_seen.values())
    if (!present.contains(path)) m_seen.remove(path);
  for (const auto &path : m_alerted.values())
    if (!present.contains(path)) m_alerted.remove(path);

  const auto call = m_modems->activeCall();
  const auto path = call["path"].toString();
  const auto stateName = call["stateName"].toString();
  // the full ringing is only for a call alone; a second line rings as a banner (§4.3)
  const bool ringing = !call.isEmpty() && (stateName == "ringing-in" || stateName == "waiting");
  if (ringing != m_ringing || (ringing && m_ringSlot != call["slot"].toInt())) {
    m_ringing = ringing;
    m_ringSlot = ringing ? call["slot"].toInt() : 0;
    m_silenced = false;
    mark(ringing);
    ring(false);
    if (ringing) {
      ring(true);
      m_ringTimer.start();
      QProcess::startDetached("niri", {"msg", "action", "power-on-monitors"});
    }
    Q_EMIT changed();
  }
  const auto second = m_modems->secondCall();
  if (!second.isEmpty() && !m_alerted.contains(second["path"].toString())) {
    m_alerted.insert(second["path"].toString());
    m_notifications->haptics().buzz("notify");
  }
  if (path != m_activePath) {
    m_activePath = path;
    m_activeSince = 0;
    m_speaker = false;
    if (!path.isEmpty()) {
      probeSpeaker();
      Q_EMIT showCall();
    }
    Q_EMIT changed();
  }
  if (!call.isEmpty() && stateName == "active" && m_activeSince == 0) {
    m_activeSince = QDateTime::currentMSecsSinceEpoch();
    Q_EMIT changed();
  }
  // the conversation is over: what was missed meanwhile, and the notice goes
  if (!m_modems->busy()) {
    for (const auto &missed : std::exchange(m_deferred, {}))
      notifyMissed(missed);
    if (!m_notice.isEmpty()) {
      m_notice.clear();
      Q_EMIT changed();
    }
  }

  QSet<QString> onModem;
  for (auto *line : m_modems->lines()) {
    const auto messages = line->sms();
    for (auto i = messages.cbegin(); i != messages.cend(); ++i) {
      onModem.insert(i.key());
      const auto &sms = i.value();
      const auto smsState = sms["State"].toInt(), pdu = sms["PduType"].toInt();
      if ((pdu == e.pdu("deliver") && smsState == e.sms("received")) ||
          (pdu == e.pdu("submit") && smsState == e.sms("sent")))
        archive(line, sms, false);
    }
  }
  for (const auto &deleting : m_deleting.values())
    if (!onModem.contains(deleting)) m_deleting.remove(deleting);
}

// Into the archive (titan-phone's messages.sqlite) with its SIM, then off the modem: SIM
// memory is small (§5.2)
void Telephony::archive(Line *line, const QVariantMap &sms, bool announce) {
  const auto path = sms["path"].toString(), identity = m_modems->identity(path);
  const bool incoming = sms["PduType"].toInt() == m_modems->enums().pdu("deliver");
  if (!m_history->hasSms(identity)) {
    if (!m_history->addSms(sms["Number"].toString(), incoming ? "in" : "out", sms["Text"].toString(),
                           incoming ? "received" : "sent", identity, sms["Timestamp"].toString(), line->slot(),
                           line->iccid()))
      return;
    if (incoming && announce && pref("messages", "notify", "true") != "false") {
      const auto number = sms["Number"].toString(), name = m_contacts->nameFor(number);
      const auto body = pref("messages", "preview", "true") != "false" ? sms["Text"].toString() : m_tr("newMessage");
      auto summary = name.isEmpty() ? number : name;
      if (m_modems->dual() || m_modems->lines().size() > 2) summary = m_tr("smsOnSim").arg(line->tag(), summary);
      const auto id = m_notifications->Notify(m_tr("messages"), 0, "mail-unread", summary, body,
                                              {"default", m_tr("open"), "inline-reply", m_tr("reply"), "reply", m_tr("openThread")},
                                              {{"x-field-signal-favorite", m_contacts->favoriteFor(number)},
                                               {"x-kde-reply-placeholder-text", m_tr("replyPlaceholder")}}, 0);
      m_smsActions[id] = number;
      m_smsSlots[id] = line->slot();
    }
  }
  if (pref("messages", "delete_from_modem", "true") != "false" && !m_deleting.contains(path)) {
    m_deleting.insert(path);
    line->deleteSms(path, [this, path, identity](bool ok) {
      if (ok) m_history->forgetSms(identity);
      else m_deleting.remove(path);
    });
  }
}

bool Telephony::emergency(const QString &number) {
  static const QStringList numbers{"112", "911", "999", "101", "102", "103", "104", "01", "02", "03", "04"};
  return numbers.contains(number.trimmed());
}
QList<int> Telephony::candidates(bool sms) const {
  QList<int> out;
  for (auto *l : m_modems->lines())
    if (sms ? l->canSms() : l->canCall()) out << l->slot();
  return out;
}
int Telephony::callSlot(const QString &number) const {
  const auto lines = candidates(false);
  if (lines.size() <= 1) return lines.value(0, 0);
  // during a call only its SIM can call (one radio, §4.1)
  if (const int busy = m_modems->busySlot()) return lines.contains(busy) ? busy : 0;
  const auto choice = callSim();
  if (choice != "ask" && lines.contains(choice.toInt())) return choice.toInt();
  if (rememberSim() && !number.isEmpty()) {
    const int last = m_history->lastCallSlot(number);
    if (lines.contains(last)) return last;
  }
  return 0;
}
int Telephony::replySlot(const QString &number) const {
  const auto lines = candidates(true);
  if (lines.size() <= 1) return lines.value(0, 0);
  // in a conversation: the SIM the other person last wrote to (§5.1)
  if (!number.isEmpty()) {
    const int last = m_history->lastIncomingSlot(number);
    if (lines.contains(last)) return last;
  }
  const auto choice = smsSim();
  if (choice != "ask" && lines.contains(choice.toInt())) return choice.toInt();
  return 0;
}
bool Telephony::call(const QString &number, int slot) {
  const auto digits = number.trimmed();
  if (!m_enabled || digits.isEmpty()) return false;
  m_modems->setError({});
  if (emergency(digits)) {
    // any SIM that is on a network, emergency-only included; no dialog
    for (auto *l : m_modems->lines())
      if (l->canCall()) return m_modems->dial(digits, l->slot());
    for (auto *l : m_modems->lines())
      if (l->present() && !l->standby() && l->indicator() == "emergency") return l->dial(digits);
    m_modems->setError("errNoNetwork");
    return false;
  }
  if (slot == 0) slot = callSlot(digits);
  if (slot == 0) {
    if (candidates(false).isEmpty()) {
      m_modems->setError("errNoNetwork");
      return false;
    }
    Q_EMIT chooseSim("call", digits, {});
    return false;
  }
  return m_modems->dial(digits, slot);
}
bool Telephony::send(const QString &number, const QString &text, int slot) {
  if (!m_enabled || number.trimmed().isEmpty() || text.trimmed().isEmpty()) return false;
  m_modems->setError({});
  if (slot == 0) slot = replySlot(number);
  if (slot == 0) {
    if (candidates(true).isEmpty()) {
      m_modems->setError("errNoNetwork");
      return false;
    }
    Q_EMIT chooseSim("sms", number, text);
    return false;
  }
  auto *line = m_modems->lineFor(slot);
  if (!line || line->smsBusy()) return false;
  const auto id = m_history->addSms(number, "out", text, "sending", {}, {}, slot, line->iccid());
  if (!id) return false;
  line->sendSms(
      number, text,
      // an error is shown on the message ("not sent · retry"), never resent by itself (§5.1)
      [this, id](bool ok, const QString &error) { m_history->smsState(id, ok ? "sent" : "failed", error); },
      [this, id](const QString &path) { m_history->smsIdentity(id, m_modems->identity(path)); });
  return true;
}
bool Telephony::resend(qint64 id) {
  const auto row = m_history->sms(id);
  if (row.isEmpty() || row["direction"] != "out" || row["state"] != "failed") return false;
  int slot = row["slot"].toInt();
  auto *line = m_modems->lineFor(slot);
  if (!line || !line->canSms()) slot = replySlot(row["number"].toString());
  line = m_modems->lineFor(slot);
  if (!line || line->smsBusy()) return false;
  m_history->deleteMessage(id);
  return send(row["number"].toString(), row["text"].toString(), slot);
}
QVariantMap Telephony::smsInfo(const QString &text) {
  bool unicode = false;
  int septets = 0;
  for (const auto ch : text) {
    if (kGsmBasic.contains(ch)) ++septets;
    else if (kGsmExtended.contains(ch)) septets += 2;
    else {
      unicode = true;
      break;
    }
  }
  // UCS-2 counts UTF-16 units: a character outside the BMP takes two
  const int units = unicode ? int(text.size()) : septets;
  const int single = unicode ? 70 : 160, multi = unicode ? 67 : 153;
  const int parts = units == 0 ? 0 : units <= single ? 1 : (units + multi - 1) / multi;
  const int perPart = parts > 1 ? multi : single;
  const int left = parts == 0 ? single : parts * perPart - units;
  return {{"chars", units}, {"parts", parts}, {"perPart", perPart}, {"left", left}, {"unicode", unicode}};
}

// Titan 2 (titan-phone audio_route): the call's sound is hardware (modem ⇄ codec), PipeWire
// only owns the codec card's UCM profiles: "Voice Call (Earpiece, Mic)" at the ear,
// "Voice Call (Mic, Speaker)" loud. WirePlumber enters/leaves Voice Call; the speaker
// button switches between those two profiles.
Telephony::Route Telephony::voiceRoute(const QByteArray &pwDump, bool speaker) {
  const QString want = speaker ? "Speaker" : "Earpiece";
  for (const auto &value : QJsonDocument::fromJson(pwDump).array()) {
    const auto object = value.toObject();
    if (object["type"].toString() != "PipeWire:Interface:Device") continue;
    for (const auto &p : object["info"].toObject()["params"].toObject()["EnumProfile"].toArray()) {
      const auto profile = p.toObject();
      const auto label = profile["description"].toString() + ' ' + profile["name"].toString();
      if (label.contains("Voice Call", Qt::CaseInsensitive) && label.contains(want, Qt::CaseInsensitive))
        return {object["id"].toInt(), profile["index"].toInt(), profile["description"].toString()};
    }
  }
  return {};
}
void Telephony::probeSpeaker() {
  auto *dump = new QProcess(this);
  connect(dump, &QProcess::finished, this, [this, dump] {
    const auto out = dump->readAllStandardOutput();
    dump->deleteLater();
    const bool available = voiceRoute(out, true).device >= 0 && voiceRoute(out, false).device >= 0;
    if (available != m_speakerAvailable) {
      m_speakerAvailable = available;
      Q_EMIT changed();
    }
  });
  dump->start("pw-dump", {});
}
void Telephony::setSpeaker(bool on) {
  if (!m_enabled || m_activePath.isEmpty()) return;
  auto *dump = new QProcess(this);
  connect(dump, &QProcess::finished, this, [this, dump, on] {
    const auto route = voiceRoute(dump->readAllStandardOutput(), on);
    dump->deleteLater();
    if (route.device < 0) return;
    QProcess::startDetached("pw-cli", {"s", QString::number(route.device), "Profile",
                                       QString("{ index: %1, save: false }").arg(route.index)});
    m_speaker = on;
    Q_EMIT changed();
  });
  dump->start("pw-dump", {});
}
} // namespace phone
