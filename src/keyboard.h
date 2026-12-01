#pragma once
#include <QFileSystemWatcher>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>

// Settings of the Titan 2 keyboard engine (titan2-keyboard), edited in place.
// The engine runs as its own session service and reloads config.toml when it
// changes; this class only reads and writes the subset the shell exposes.
class Keyboard : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Keyboard")
  Q_PROPERTY(bool available READ available NOTIFY changed)
  Q_PROPERTY(QVariantList layouts READ layouts NOTIFY changed)
  Q_PROPERTY(QVariantMap options READ options NOTIFY changed)
public:
  // Empty paths: $TITAN_KEYBOARD_DATA (or /usr/share/titan-keyboard/data) and
  // $XDG_CONFIG_HOME/titan/keyboard/config.toml. Tests pass their own.
  explicit Keyboard(QObject *parent = nullptr, const QString &dataDir = {}, const QString &configPath = {});
  bool available() const { return !m_names.isEmpty(); }
  QVariantList layouts() const;
  QVariantMap options() const { return m_options; }
  QString configPath() const { return m_config; }
  Q_INVOKABLE void setOption(const QString &key, const QVariant &value);
  Q_INVOKABLE void setLayout(const QString &id, bool enabled);
  Q_INVOKABLE void moveLayout(const QString &id, int delta);
  static QVariant parseValue(const QString &text);
Q_SIGNALS:
  void changed();
private:
  void load();
  void write(const QString &key, const QString &value);
  QString m_config;
  QMap<QString, QString> m_names;     // layout id → name, from the engine's data
  QStringList m_enabled;
  QVariantMap m_options;
  QFileSystemWatcher m_watcher;
};
