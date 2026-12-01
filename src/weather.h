#pragma once
#include <QNetworkAccessManager>
#include <QObject>
#include <QSettings>
#include <QTimer>
#include <QVariantMap>

// Weather for the home channel from Open-Meteo (no account, no key): the city is set in
// the settings and found by its geocoder; the forecast is refreshed every 30 minutes and
// kept, so a phone offline still shows the last one with its time.
class Weather : public QObject {
  Q_OBJECT
  Q_CLASSINFO("RemoteObject Type", "FieldSignal::Weather")
  Q_PROPERTY(QVariantMap current READ current NOTIFY changed)
  Q_PROPERTY(QString city READ city NOTIFY changed)
  Q_PROPERTY(bool busy READ busy NOTIFY changed)
  Q_PROPERTY(QString error READ error NOTIFY changed)
public:
  explicit Weather(QObject *parent = nullptr);
  void start();                                   // the shell's own session only: no network otherwise
  QVariantMap current() const { return m_current; }
  QString city() const { return m_settings.value("weather/city").toString(); }
  bool busy() const { return m_busy; }
  QString error() const { return m_error; }
  Q_INVOKABLE void setCity(const QString &name);
  Q_INVOKABLE void refresh();
  // pure parts, for the tests
  static QVariantMap parseForecast(const QByteArray &json);                    // {} if unusable
  static QVariantMap parseCity(const QByteArray &json);                        // {name, latitude, longitude}
  static QString condition(int wmoCode);                                       // key: clear | cloudy | …
Q_SIGNALS:
  void changed();

private:
  void fail(const QString &key);
  QNetworkAccessManager m_network;
  QSettings m_settings;
  QTimer m_timer;
  QVariantMap m_current;
  QString m_error;
  bool m_busy = false, m_started = false;
};
