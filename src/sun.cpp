#include "sun.h"
#include <QTimeZone>
#include <cmath>

namespace sun {
namespace {
constexpr double Pi = 3.14159265358979323846;
double rad(double d) { return d * Pi / 180.0; }
double deg(double r) { return r * 180.0 / Pi; }
double wrap(double v, double m) { v = std::fmod(v, m); return v < 0 ? v + m : v; }

// minutes after UTC midnight of the event; nullopt when the sun stays up or down all day.
// rising: sunrise, else sunset. polar: +1 always up, −1 always down.
std::optional<double> event(const QDate &date, double lat, double lon, bool rising, int &polar) {
  const int n = date.dayOfYear();
  const double lngHour = lon / 15.0;
  const double t = n + ((rising ? 6.0 : 18.0) - lngHour) / 24.0;
  const double m = 0.9856 * t - 3.289;                                   // mean anomaly
  double l = wrap(m + 1.916 * std::sin(rad(m)) + 0.020 * std::sin(rad(2 * m)) + 282.634, 360.0);   // true longitude
  double ra = wrap(deg(std::atan(0.91764 * std::tan(rad(l)))), 360.0);   // right ascension
  ra += std::floor(l / 90.0) * 90.0 - std::floor(ra / 90.0) * 90.0;      // same quadrant as L
  ra /= 15.0;
  const double sinDec = 0.39782 * std::sin(rad(l));
  const double cosDec = std::cos(std::asin(sinDec));
  const double cosH = (std::cos(rad(90.833)) - sinDec * std::sin(rad(lat))) / (cosDec * std::cos(rad(lat)));
  if (cosH > 1) { polar = -1; return std::nullopt; }
  if (cosH < -1) { polar = 1; return std::nullopt; }
  double h = rising ? 360.0 - deg(std::acos(cosH)) : deg(std::acos(cosH));
  h /= 15.0;
  const double local = h + ra - 0.06571 * t - 6.622;                      // local mean time
  return wrap(local - lngHour, 24.0) * 60.0;
}
}  // namespace

Day times(const QDate &date, double latitude, double longitude) {
  Day day;
  int polar = 0;
  const auto midnight = QDateTime(date, QTime(0, 0), QTimeZone::UTC);
  auto at = [&](double minutes) {
    auto when = midnight.addSecs(qint64(std::lround(minutes * 60)));
    return when;
  };
  const auto rise = event(date, latitude, longitude, true, polar);
  const auto set = event(date, latitude, longitude, false, polar);
  if (!rise || !set) {
    day.polarDay = polar > 0;
    day.polarNight = polar < 0;
    return day;
  }
  // UTC minutes wrap around midnight far from Greenwich: keep the day's own order
  QDateTime r = at(*rise), s = at(*set);
  const double noon = wrap(12.0 - longitude / 15.0, 24.0) * 60.0;   // solar noon, UTC minutes
  auto near = [&](QDateTime t, double target) {
    const double minutes = midnight.secsTo(t) / 60.0;
    if (minutes - target > 720) t = t.addDays(-1);
    else if (target - minutes > 720) t = t.addDays(1);
    return t;
  };
  day.sunrise = near(r, noon - 360);
  day.sunset = near(s, noon + 360);
  return day;
}

bool dark(const QDateTime &now, double latitude, double longitude) {
  const auto utc = now.toUTC();
  for (int offset : {0, -1, 1}) {
    const auto day = times(utc.date().addDays(offset), latitude, longitude);
    if (day.polarDay || day.polarNight) {
      if (offset == 0) return day.polarNight;
      continue;
    }
    if (*day.sunrise <= utc && utc < *day.sunset) return false;
  }
  return true;
}

std::optional<QDateTime> nextChange(const QDateTime &now, double latitude, double longitude) {
  const auto utc = now.toUTC();
  std::optional<QDateTime> best;
  for (int offset = -1; offset <= 2; ++offset) {
    const auto day = times(utc.date().addDays(offset), latitude, longitude);
    for (const auto &t : {day.sunrise, day.sunset})
      if (t && *t > utc && (!best || *t < *best)) best = t;
  }
  return best;
}

}  // namespace sun
