#pragma once
#include <QObject>
#include <QVariantMap>

// "Now playing" over MPRIS: the playing player (else the last one that played),
// its track, and play/pause/next/previous. Event driven: PropertiesChanged, no polling.
class Media : public QObject {
  Q_OBJECT
  Q_PROPERTY(QVariantMap current READ current NOTIFY changed)
public:
  explicit Media(QObject *parent = nullptr);
  void start();
  // {} or {player, title, artist, playing}
  QVariantMap current() const;
  Q_INVOKABLE bool action(const QString &name);   // playpause | next | previous
  // a call: every playing player pauses (the ones paused are returned), and those play again after
  QStringList pausePlaying();
  void play(const QStringList &players);
  static QVariantMap track(const QVariantMap &properties);
Q_SIGNALS:
  void changed();

private Q_SLOTS:
  void propertiesChanged(const QString &interface, const QVariantMap &changed, const QStringList &invalidated);
  void nameOwnerChanged(const QString &name, const QString &oldOwner, const QString &newOwner);

private:
  void add(const QString &service);
  QMap<QString, QVariantMap> m_players;   // service → track
  QString m_last;
  bool m_started = false;
};
