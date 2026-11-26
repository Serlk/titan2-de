#include "contacts.h"
#include "history.h"
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <QUuid>
#include <QtConcurrent>
namespace phone {
namespace {
QString unescape(QString s) {
  s.replace("\\n", "\n");
  s.replace("\\N", "\n");
  s.replace("\\,", ",");
  s.replace("\\;", ";");
  s.replace("\\\\", "\\");
  return s;
}
QString escape(QString s) {
  s.replace("\\", "\\\\");
  s.replace("\n", "\\n");
  s.replace(",", "\\,");
  s.replace(";", "\\;");
  return s;
}
} // namespace
Contacts::Contacts(QString root, QObject *p) : Rows(p), m_root(std::move(root)) {
  if (m_root.isEmpty())
    m_root =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/contacts"; // vdir, as titan-phone
  QDir().mkpath(m_root + "/local");
  m_debounce.setSingleShot(true);
  m_debounce.setInterval(150);
  connect(&m_watch, &QFileSystemWatcher::directoryChanged, &m_debounce, qOverload<>(&QTimer::start));
  connect(&m_watch, &QFileSystemWatcher::fileChanged, &m_debounce, qOverload<>(&QTimer::start));
  connect(&m_debounce, &QTimer::timeout, this, &Contacts::refresh);
  connect(&m_worker, &QFutureWatcher<QVariantList>::finished, this, [this] {
    replace(m_worker.result());
    watch();
    if (m_again) {
      m_again = false;
      refresh();
    }
  });
  watch();
  refresh();
}
void Contacts::watch() {
  QStringList dirs{m_root};
  QDirIterator it(m_root, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
  while (it.hasNext())
    dirs << it.next();
  for (const auto &d : dirs)
    if (!m_watch.directories().contains(d)) m_watch.addPath(d);
}
void Contacts::refresh() {
  if (m_worker.isRunning()) {
    m_again = true;
    return;
  }
  const auto root = m_root;
  m_worker.setFuture(QtConcurrent::run([root] {
    QVariantList result;
    QDirIterator it(root, {"*.vcf"}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
      const auto path = it.next();
      QFile file(path);
      if (!file.open(QIODevice::ReadOnly)) continue;
      auto cards = parse(QString::fromUtf8(file.readAll()));
      for (auto &v : cards) {
        auto c = v.toMap();
        c["path"] = path;
        c["book"] = QFileInfo(path).dir().dirName();
        result.append(c);
      }
    }
    std::stable_sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
      auto x = a.toMap(), y = b.toMap();
      if (x["favorite"] != y["favorite"]) return x["favorite"].toBool();
      return QString::localeAwareCompare(x["name"].toString(), y["name"].toString()) < 0;
    });
    return result;
  }));
}
QVariantList Contacts::parse(const QString &text) {
  QString unfolded = text;
  unfolded.replace(QRegularExpression("\\r?\\n[ \\t]"), "");
  QVariantList result;
  QVariantMap card;
  QStringList extra;
  for (const auto &line : unfolded.split('\n')) {
    const auto s = line.trimmed();
    if (s == "BEGIN:VCARD") {
      card = {{"name", ""}, {"phones", QVariantList{}}, {"emails", QVariantList{}}, {"favorite", false}};
      extra.clear();
      continue;
    }
    if (s == "END:VCARD") {
      if (!card.isEmpty()) {
        card["extra"] = extra;
        if (card["name"].toString().isEmpty()) {
          const auto phones = card["phones"].toList();
          if (!phones.isEmpty()) card["name"] = phones[0].toMap()["number"];
        }
        auto words = card["name"].toString().split(' ', Qt::SkipEmptyParts);
        QString initials;
        for (const auto &w : words.mid(0, 2))
          initials += w.left(1).toUpper();
        card["initials"] = initials;
        result.append(card);
      }
      card.clear();
      continue;
    }
    const auto split = s.indexOf(':');
    if (split < 0 || card.isEmpty()) continue;
    const auto head = s.left(split), value = unescape(s.mid(split + 1));
    const auto type = head.section(';', 0, 0).section('.', -1).toUpper();
    if (type == "FN")
      card["name"] = value;
    else if (type == "N" && card["name"].toString().isEmpty()) {
      auto parts = value.split(';');
      QStringList name;
      for (int i : {1, 0})
        if (i < parts.size() && !parts[i].isEmpty()) name << parts[i];
      card["name"] = name.join(' ');
    } else if (type == "TEL" || type == "EMAIL") {
      auto list = card[type == "TEL" ? "phones" : "emails"].toList();
      list.append(QVariantMap{{type == "TEL" ? "number" : "address", value},
                              {"type", head.contains("WORK", Qt::CaseInsensitive) ? "work" : "cell"}});
      card[type == "TEL" ? "phones" : "emails"] = list;
    } else if (type == "UID")
      card["uid"] = value;
    else if (type == "NOTE")
      card["note"] = value;
    else if (type == "ORG")
      card["org"] = value;
    else if (type == "X-TITAN-FAVORITE")
      card["favorite"] = value == "1" || value == "true";
    else if (type != "VERSION")
      extra << s;
  }
  return result;
}
QString Contacts::serialize(const QVariantMap &c) {
  QStringList lines{"BEGIN:VCARD", "VERSION:3.0",
                    "UID:" + c.value("uid", QUuid::createUuid().toString(QUuid::WithoutBraces)).toString(),
                    "FN:" + escape(c["name"].toString())};
  for (const auto &p : c["phones"].toList())
    lines << "TEL;TYPE=" + p.toMap().value("type", "CELL").toString() + ':' + escape(p.toMap()["number"].toString());
  for (const auto &p : c["emails"].toList())
    lines << "EMAIL;TYPE=" + p.toMap().value("type", "HOME").toString() + ':' + escape(p.toMap()["address"].toString());
  if (!c["org"].toString().isEmpty()) lines << "ORG:" + escape(c["org"].toString());
  if (!c["note"].toString().isEmpty()) lines << "NOTE:" + escape(c["note"].toString());
  if (c["favorite"].toBool()) lines << "X-TITAN-FAVORITE:1";
  lines << c["extra"].toStringList() << "END:VCARD";
  return lines.join("\r\n") + "\r\n";
}
QVariantList Contacts::search(const QString &text, int limit) const {
  QVariantList result;
  const auto q = text.toLower().trimmed();
  for (const auto &v : items()) {
    auto c = v.toMap();
    auto content = c["name"].toString() + ' ' + c["org"].toString();
    for (const auto &p : c["phones"].toList())
      content += ' ' + p.toMap()["number"].toString();
    for (const auto &e : c["emails"].toList())
      content += ' ' + e.toMap()["address"].toString();
    if (q.isEmpty() || content.contains(q, Qt::CaseInsensitive)) {
      result.append(c);
      if (result.size() >= limit) break;
    }
  }
  return result;
}
QString Contacts::nameFor(const QString &number) const {
  const auto peer = History::peer(number);
  for (const auto &v : items())
    for (const auto &p : v.toMap()["phones"].toList())
      if (History::peer(p.toMap()["number"].toString()) == peer) return v.toMap()["name"].toString();
  return number;
}
bool Contacts::favoriteFor(const QString &number) const {
  if (number.isEmpty()) return false;
  const auto peer = History::peer(number);
  for (const auto &v : items())
    for (const auto &p : v.toMap()["phones"].toList())
      if (History::peer(p.toMap()["number"].toString()) == peer) return v.toMap()["favorite"].toBool();
  return false;
}
bool Contacts::save(const QVariantMap &contact) {
  auto c = contact;
  auto path = c["path"].toString();
  if (path.isEmpty()) {
    auto uid = c["uid"].toString();
    if (uid.isEmpty()) uid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    c["uid"] = uid;
    path = m_root + "/local/" + uid + ".vcf";
  }
  const auto root = QDir(m_root).absolutePath() + '/';
  if (!QFileInfo(path).absoluteFilePath().startsWith(root)) {
    Q_EMIT error(tr("Контакт вне адресной книги"));
    return false;
  }
  QDir().mkpath(QFileInfo(path).absolutePath());
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly) || file.write(serialize(c).toUtf8()) < 0 || !file.commit()) {
    Q_EMIT this->error(file.errorString());
    return false;
  }
  QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
  refresh();
  return true;
}
bool Contacts::remove(const QString &path) {
  if (!QFileInfo(path).absoluteFilePath().startsWith(QDir(m_root).absolutePath() + '/')) return false;
  bool ok = QFile::remove(path);
  if (ok) refresh();
  return ok;
}
int Contacts::importFile(const QString &path) {
  QFile file(QUrl(path).isLocalFile() ? QUrl(path).toLocalFile() : path);
  if (!file.open(QIODevice::ReadOnly)) {
    Q_EMIT error(file.errorString());
    return 0;
  }
  int count = 0;
  for (auto v : parse(QString::fromUtf8(file.readAll())))
    if (save(v.toMap())) ++count;
  return count;
}
} // namespace phone
