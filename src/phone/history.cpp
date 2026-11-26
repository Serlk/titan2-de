#include "history.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QSqlError>
#include <QSqlQuery>
#include <QSqlRecord>
#include <QStandardPaths>
#include <QUuid>
namespace phone {
namespace {
QString nonnull(const QString &s) { return s.isNull() ? QStringLiteral("") : s; }
} // namespace
QSqlDatabase History::open(const QString &file, const QString &name) {
  auto db = QSqlDatabase::addDatabase("QSQLITE", name);
  db.setDatabaseName(file);
  db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=2000");
  if (db.open()) {
    QSqlQuery q(db);
    q.exec("PRAGMA journal_mode=WAL");
    QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner);
  }
  return db;
}
History::History(QString root, QObject *p) : QObject(p), m_calls(this), m_threads(this), m_messages(this) {
  if (root.isEmpty())
    root = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/titan"; // shared with titan-phone
  QDir().mkpath(root);
  auto id = QUuid::createUuid().toString();
  m_sms = open(root + "/messages.sqlite", "sms-" + id);
  m_log = open(root + "/calls.sqlite", "calls-" + id);
  if (!valid()) {
    Q_EMIT error(m_sms.lastError().text() + m_log.lastError().text());
    return;
  }
  exec(m_sms, "CREATE TABLE IF NOT EXISTS messages(id INTEGER PRIMARY KEY AUTOINCREMENT,number TEXT NOT NULL,peer "
              "TEXT NOT NULL,direction TEXT NOT NULL,text TEXT NOT NULL,ts REAL NOT NULL,state TEXT NOT NULL,read "
              "INTEGER NOT NULL DEFAULT 0,modem_path TEXT,error TEXT NOT NULL DEFAULT '')");
  exec(m_log, "CREATE TABLE IF NOT EXISTS calls(id INTEGER PRIMARY KEY,number TEXT NOT NULL,incoming "
              "INTEGER NOT NULL,started REAL NOT NULL,answered REAL,ended REAL,missed INTEGER NOT NULL "
              "DEFAULT 0,seen INTEGER NOT NULL DEFAULT 1,reason INTEGER NOT NULL DEFAULT 0)");
  if (!m_sms.record("messages").contains("error"))
    exec(m_sms, "ALTER TABLE messages ADD COLUMN error TEXT NOT NULL DEFAULT ''");
  if (!m_log.record("calls").contains("reason"))
    exec(m_log, "ALTER TABLE calls ADD COLUMN reason INTEGER NOT NULL DEFAULT 0");
  // two SIMs (modemmanager-frontend.md §4.4, §5.2): the slot and the card of every record
  for (const auto &[db, table] : {std::pair{&m_sms, "messages"}, std::pair{&m_log, "calls"}}) {
    if (!db->record(table).contains("slot"))
      exec(*db, QString("ALTER TABLE %1 ADD COLUMN slot INTEGER NOT NULL DEFAULT 0").arg(table));
    if (!db->record(table).contains("iccid"))
      exec(*db, QString("ALTER TABLE %1 ADD COLUMN iccid TEXT NOT NULL DEFAULT ''").arg(table));
  }
  if (!m_log.record("calls").contains("busy"))
    exec(m_log, "ALTER TABLE calls ADD COLUMN busy INTEGER NOT NULL DEFAULT 0");
  exec(m_sms, "CREATE INDEX IF NOT EXISTS messages_peer ON messages(peer,ts)");
  exec(m_sms, "CREATE UNIQUE INDEX IF NOT EXISTS messages_modem ON messages(modem_path) WHERE modem_path "
              "IS NOT NULL");
  exec(m_log, "CREATE INDEX IF NOT EXISTS calls_started ON calls(started DESC)");
  refresh();
}
History::~History() {
  auto a = m_sms.connectionName(), b = m_log.connectionName();
  m_sms.close();
  m_log.close();
  m_sms = {};
  m_log = {};
  QSqlDatabase::removeDatabase(a);
  QSqlDatabase::removeDatabase(b);
}
QVariantList History::query(const QSqlDatabase &db, const QString &sql, const QVariantList &args) const {
  QSqlQuery q(db);
  q.prepare(sql);
  for (const auto &v : args)
    q.addBindValue(v);
  if (!q.exec()) return {};
  QVariantList rows;
  while (q.next()) {
    QVariantMap row;
    const auto record = q.record();
    for (int i = 0; i < record.count(); ++i)
      row[record.fieldName(i)] = q.value(i);
    rows.append(row);
  }
  return rows;
}
bool History::exec(const QSqlDatabase &db, const QString &sql, const QVariantList &args) {
  QSqlQuery q(db);
  q.prepare(sql);
  for (const auto &v : args)
    q.addBindValue(v);
  if (q.exec()) return true;
  Q_EMIT error(q.lastError().text());
  return false;
}
QString History::normalize(const QString &number) {
  QString digits;
  bool plus = number.trimmed().startsWith('+');
  for (auto c : number)
    if (c.isDigit()) digits += c;
  if (!plus && digits.size() == 11 && (digits[0] == '7' || digits[0] == '8')) return "+7" + digits.mid(1);
  if (!plus && digits.size() == 10) return "+7" + digits;
  return (plus ? "+" : "") + digits;
}
QString History::peer(const QString &number) {
  const auto normalized = normalize(number);
  return normalized.size() - (normalized.startsWith('+') ? 1 : 0) >= 3 ? normalized : number.trimmed().toLower();
}
double History::timestamp(const QString &value) {
  auto t = QDateTime::fromString(value, Qt::ISODate);
  return t.isValid() ? t.toMSecsSinceEpoch() / 1000.0 : QDateTime::currentMSecsSinceEpoch() / 1000.0;
}
void History::refresh() {
  m_calls.replace(query(m_log,
                        "SELECT *,CASE WHEN answered IS NOT NULL AND ended IS NOT NULL THEN MAX(0,ended-answered) "
                        "ELSE 0 END AS duration FROM calls ORDER BY started DESC LIMIT 100"));
  m_threads.replace(query(m_sms,
                          "SELECT m.*,(SELECT COUNT(*) FROM messages u WHERE u.peer=m.peer AND u.read=0) AS "
                          "unread FROM messages m WHERE m.id=(SELECT id FROM messages x WHERE x.peer=m.peer ORDER "
                          "BY ts DESC,id DESC LIMIT 1) ORDER BY m.ts DESC"));
  if (!m_thread.isEmpty())
    m_messages.replace(query(m_sms, "SELECT * FROM messages WHERE peer=? ORDER BY ts,id", {m_thread}));
  auto unread = query(m_sms, "SELECT COUNT(*) AS n FROM messages WHERE read=0"),
       missed = query(m_log, "SELECT COUNT(*) AS n FROM calls WHERE missed=1 AND seen=0");
  m_unread = unread.isEmpty() ? 0 : unread[0].toMap()["n"].toInt();
  m_missed = missed.isEmpty() ? 0 : missed[0].toMap()["n"].toInt();
  Q_EMIT changed();
}
void History::openThread(const QString &number) {
  m_thread = peer(number);
  exec(m_sms, "UPDATE messages SET read=1 WHERE peer=?", {m_thread});
  refresh();
  Q_EMIT threadChanged();
}
void History::markCallsSeen() {
  exec(m_log, "UPDATE calls SET seen=1 WHERE seen=0");
  refresh();
}
void History::deleteMessage(qint64 id) {
  exec(m_sms, "DELETE FROM messages WHERE id=?", {id});
  refresh();
}
void History::deleteThread(const QString &number) {
  exec(m_sms, "DELETE FROM messages WHERE peer=?", {peer(number)});
  refresh();
}
void History::deleteCall(qint64 id) {
  exec(m_log, "DELETE FROM calls WHERE id=?", {id});
  refresh();
}
qint64 History::addSms(const QString &number, const QString &direction, const QString &text, const QString &state,
                       const QString &identity, const QString &stamp, int slot, const QString &iccid) {
  if (!identity.isEmpty()) {
    auto existing = query(m_sms, "SELECT id FROM messages WHERE modem_path=?", {identity});
    if (!existing.isEmpty()) return existing[0].toMap()["id"].toLongLong();
    // read again from the modem's storage (the shell restarted before deleting it): the same
    // message has a new object path, not a new number, time and text
    if (!stamp.isEmpty()) {
      existing = query(m_sms, "SELECT id FROM messages WHERE peer=? AND direction=? AND text=? AND ABS(ts-?)<1",
                       {nonnull(peer(number)), direction, nonnull(text), timestamp(stamp)});
      if (!existing.isEmpty()) return existing[0].toMap()["id"].toLongLong();
    }
  }
  QSqlQuery q(m_sms);
  q.prepare("INSERT INTO messages(number,peer,direction,text,ts,state,read,modem_path,slot,iccid)"
            "VALUES(?,?,?,?,?,?,?,?,?,?)");
  for (const auto &v : QVariantList{nonnull(number), nonnull(peer(number)), direction, nonnull(text), timestamp(stamp),
                                    state, direction == "out" || peer(number) == m_thread,
                                    identity.isEmpty() ? QVariant() : QVariant(identity), slot, nonnull(iccid)})
    q.addBindValue(v);
  if (!q.exec()) {
    Q_EMIT error(q.lastError().text());
    return 0;
  }
  auto id = q.lastInsertId().toLongLong();
  refresh();
  return id;
}
void History::smsState(qint64 id, const QString &state, const QString &error) {
  exec(m_sms, "UPDATE messages SET state=?,error=? WHERE id=?", {state, nonnull(error), id});
  refresh();
}
void History::smsIdentity(qint64 id, const QString &identity) {
  exec(m_sms, "UPDATE messages SET modem_path=? WHERE id=?", {identity, id});
}
bool History::hasSms(const QString &identity) const {
  return !query(m_sms, "SELECT id FROM messages WHERE modem_path=?", {identity}).isEmpty();
}
void History::forgetSms(const QString &identity) {
  exec(m_sms, "UPDATE messages SET modem_path=NULL WHERE modem_path=?", {identity});
}
QVariantMap History::sms(qint64 id) const {
  const auto rows = query(m_sms, "SELECT * FROM messages WHERE id=?", {id});
  return rows.isEmpty() ? QVariantMap{} : rows[0].toMap();
}
int History::lastCallSlot(const QString &number) const {
  const auto want = peer(number);
  for (const auto &row : query(m_log, "SELECT number,slot FROM calls WHERE slot>0 ORDER BY started DESC LIMIT 300"))
    if (peer(row.toMap()["number"].toString()) == want) return row.toMap()["slot"].toInt();
  return 0;
}
int History::lastIncomingSlot(const QString &number) const {
  const auto rows = query(m_sms, "SELECT slot FROM messages WHERE peer=? AND direction='in' AND slot>0 "
                                 "ORDER BY ts DESC,id DESC LIMIT 1",
                          {peer(number)});
  return rows.isEmpty() ? 0 : rows[0].toMap()["slot"].toInt();
}
qint64 History::startCall(const QString &number, bool incoming, int slot, const QString &iccid) {
  QSqlQuery q(m_log);
  q.prepare("INSERT INTO calls(number,incoming,started,slot,iccid)VALUES(?,?,?,?,?)");
  q.addBindValue(nonnull(number));
  q.addBindValue(incoming);
  q.addBindValue(timestamp({}));
  q.addBindValue(slot);
  q.addBindValue(nonnull(iccid));
  if (!q.exec()) {
    Q_EMIT error(q.lastError().text());
    return 0;
  }
  auto id = q.lastInsertId().toLongLong();
  refresh();
  return id;
}
void History::callNumber(qint64 id, const QString &number) {
  exec(m_log, "UPDATE calls SET number=? WHERE id=? AND number != ?", {number, id, number});
}
void History::answerCall(qint64 id) {
  exec(m_log, "UPDATE calls SET answered=? WHERE id=? AND answered IS NULL", {timestamp({}), id});
  refresh();
}
bool History::finishCall(qint64 id, bool declined, int reason, bool busy) {
  auto rows = query(m_log, "SELECT incoming,answered FROM calls WHERE id=?", {id});
  if (rows.isEmpty()) return false;
  auto row = rows[0].toMap();
  bool missed = row["incoming"].toBool() && row["answered"].isNull() && !declined;
  exec(m_log, "UPDATE calls SET ended=?,missed=?,seen=?,reason=?,busy=? WHERE id=?",
       {timestamp({}), missed, !missed, reason, busy, id});
  refresh();
  return missed;
}
} // namespace phone
