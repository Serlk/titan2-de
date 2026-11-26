#include "weather.h"
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QUrlQuery>

Weather::Weather(QObject *parent) : QObject(parent) {
  m_current = m_settings.value("weather/last").toMap();   // the last forecast, until a new one
  m_timer.setInterval(30 * 60 * 1000);
  connect(&m_timer, &QTimer::timeout, this, &Weather::refresh);
}

void Weather::start() {
  if (m_started) return;
  m_started = true;
  m_network.setTransferTimeout(15000);
  m_timer.start();
  refresh();
}

QString Weather::condition(int code) {   // WMO weather interpretation codes
  if (code == 0) return "clear";
  if (code <= 2) return "partly";
  if (code == 3) return "cloudy";
  if (code == 45 || code == 48) return "fog";
  if (code >= 51 && code <= 57) return "drizzle";
  if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return "rain";
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) return "snow";
  if (code >= 95) return "storm";
  return "cloudy";
}

QVariantMap Weather::parseForecast(const QByteArray &json) {
  const auto root = QJsonDocument::fromJson(json).object();
  const auto now = root["current"].toObject();
  const auto daily = root["daily"].toObject();
  if (!now.contains("temperature_2m") || !now.contains("weather_code")) return {};
  const int code = now["weather_code"].toInt();
  QVariantMap out{{"temperature", qRound(now["temperature_2m"].toDouble())},
                  {"feels", qRound(now["apparent_temperature"].toDouble(now["temperature_2m"].toDouble()))},
                  {"wind", qRound(now["wind_speed_10m"].toDouble())},
                  {"humidity", now["relative_humidity_2m"].toInt()},
                  {"code", code}, {"condition", condition(code)}};
  if (!daily["temperature_2m_max"].toArray().isEmpty()) {
    out["high"] = qRound(daily["temperature_2m_max"].toArray().first().toDouble());
    out["low"] = qRound(daily["temperature_2m_min"].toArray().first().toDouble());
  }
  return out;
}

QVariantMap Weather::parseCity(const QByteArray &json) {
  const auto results = QJsonDocument::fromJson(json).object()["results"].toArray();
  if (results.isEmpty()) return {};
  const auto place = results.first().toObject();
  if (!place.contains("latitude") || !place.contains("longitude")) return {};
  return {{"name", place["name"].toString()}, {"latitude", place["latitude"].toDouble()}, {"longitude", place["longitude"].toDouble()}};
}

void Weather::fail(const QString &key) {
  m_busy = false;
  m_error = key;
  Q_EMIT changed();
}

void Weather::setCity(const QString &name) {
  const auto query = name.trimmed();
  if (query.isEmpty() || query.size() > 100) return;
  m_busy = true; m_error.clear(); Q_EMIT changed();
  QUrl url("https://geocoding-api.open-meteo.com/v1/search");
  url.setQuery(QUrlQuery{{"name", query}, {"count", "1"}, {"language", m_settings.value("language", "en").toString()}});
  auto *reply = m_network.get(QNetworkRequest(url));
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    reply->deleteLater();
    const auto place = reply->error() == QNetworkReply::NoError ? parseCity(reply->readAll()) : QVariantMap{};
    if (place.isEmpty()) { fail(reply->error() == QNetworkReply::NoError ? "weatherNoCity" : "weatherOffline"); return; }
    m_settings.setValue("weather/city", place["name"]);
    m_settings.setValue("weather/latitude", place["latitude"]);
    m_settings.setValue("weather/longitude", place["longitude"]);
    m_settings.remove("weather/last");
    m_current.clear();
    refresh();
  });
}

void Weather::refresh() {
  if (!m_settings.contains("weather/latitude")) { m_busy = false; Q_EMIT changed(); return; }
  m_busy = true; Q_EMIT changed();
  QUrl url("https://api.open-meteo.com/v1/forecast");
  url.setQuery(QUrlQuery{{"latitude", m_settings.value("weather/latitude").toString()},
                         {"longitude", m_settings.value("weather/longitude").toString()},
                         {"current", "temperature_2m,apparent_temperature,relative_humidity_2m,weather_code,wind_speed_10m"},
                         {"daily", "temperature_2m_max,temperature_2m_min"},
                         {"wind_speed_unit", "ms"}, {"forecast_days", "1"}, {"timezone", "auto"}});
  auto *reply = m_network.get(QNetworkRequest(url));
  connect(reply, &QNetworkReply::finished, this, [this, reply] {
    reply->deleteLater();
    auto forecast = reply->error() == QNetworkReply::NoError ? parseForecast(reply->readAll()) : QVariantMap{};
    if (forecast.isEmpty()) { fail("weatherOffline"); return; }   // the last forecast stays, with its time
    forecast["updated"] = QTime::currentTime().toString("HH:mm");
    m_current = forecast;
    m_settings.setValue("weather/last", forecast);
    m_busy = false; m_error.clear();
    Q_EMIT changed();
  });
}
