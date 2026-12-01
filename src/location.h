#pragma once
#include <QObject>
#include <QString>

// The device's position from GeoClue2 (the freedesktop location service), at city accuracy:
// the weather and the sunset of the adaptive looks follow where the phone is, instead of a
// typed city. Off unless the person switches it on (the "Location" tile or Settings).
class Location : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Location")
  Q_PROPERTY(bool enabled READ enabled NOTIFY changed)
  Q_PROPERTY(bool available READ available NOTIFY changed)
  Q_PROPERTY(QString error READ error NOTIFY changed)
public:
  explicit Location(QObject *parent = nullptr);
  ~Location() override;
  bool enabled() const { return m_enabled; }
  bool available() const;
  QString error() const { return m_error; }
  Q_INVOKABLE void setEnabled(bool on);
Q_SIGNALS:
  void changed();
  void located(double latitude, double longitude);
private Q_SLOTS:
  void updated(const class QDBusObjectPath &old, const class QDBusObjectPath &current);
private:
  void stop();
  bool m_enabled = false;
  QString m_client, m_error;
};
