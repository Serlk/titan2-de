#pragma once
#include "rows.h"
#include <QFileSystemWatcher>
#include <QFutureWatcher>
#include <QTimer>
namespace phone {
class Contacts : public Rows {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Contacts")
public:
  explicit Contacts(QString root = {}, QObject *parent = nullptr);
  Q_INVOKABLE void refresh();
  Q_INVOKABLE QVariantList search(const QString &text, int limit = 30) const;
  Q_INVOKABLE QString nameFor(const QString &number) const;
  // a starred contact (X-TITAN-FAVORITE): its calls and messages arrive with their own pulse
  Q_INVOKABLE bool favoriteFor(const QString &number) const;
  Q_INVOKABLE bool save(const QVariantMap &contact);
  Q_INVOKABLE bool remove(const QString &path);
  Q_INVOKABLE int importFile(const QString &path);
  static QVariantList parse(const QString &text);
  static QString serialize(const QVariantMap &contact);
  QString root() const { return m_root; }
Q_SIGNALS:
  void error(const QString &message);

private:
  void watch();
  QString m_root;
  QFileSystemWatcher m_watch;
  QFutureWatcher<QVariantList> m_worker;
  QTimer m_debounce;
  bool m_again = false;
};
} // namespace phone
