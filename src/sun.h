#pragma once
#include <QDateTime>
#include <optional>

// Sunrise and sunset from a place's coordinates, offline (the NOAA solar position
// approximation, good to a minute or two): the adaptive themes switch to "Night" after
// sunset and back after sunrise without asking any service.
namespace sun {

struct Day {
  std::optional<QDateTime> sunrise, sunset;   // UTC; empty on a polar day or night
  bool polarDay = false, polarNight = false;
};

// zenith 90.833°: the upper limb on the horizon with refraction (official sunrise/sunset)
Day times(const QDate &date, double latitude, double longitude);
// is it dark now (between sunset and sunrise) at that place
bool dark(const QDateTime &now, double latitude, double longitude);
// the next sunrise or sunset after now (UTC), within two days; empty in polar periods
std::optional<QDateTime> nextChange(const QDateTime &now, double latitude, double longitude);

}
