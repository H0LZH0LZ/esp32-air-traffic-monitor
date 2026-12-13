#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

#include "config.h"

/** One aircraft as reported by the ADS-B feed, plus geometry relative to home. */
struct Aircraft {
  char hex[7] = "";
  char callsign[9] = "";
  char type[5] = "";
  char reg[13] = "";
  char squawk[5] = "";
  char category[3] = "";
  float lat = 0;
  float lon = 0;
  int32_t alt_ft = 0;
  bool on_ground = false;
  bool has_alt = false;
  float gs_kt = -1;      // < 0 = unknown
  float track_deg = -1;  // < 0 = unknown
  int16_t vrate_fpm = 0;
  bool has_vrate = false;
  uint8_t db_flags = 0;  // bit0 = military
  // Route as reported by Flightradar24 (empty with adsb.fi)
  char orig[5] = "";
  char dest[5] = "";
  char airline_icao[4] = "";

  // Derived (relative to configured center)
  float dist_km = 0;
  float bearing_deg = 0;
  bool hidden = false;  // not drawn yet (radar mode: waits for the first sweep)

  bool isMilitary() const { return (db_flags & 0x01) != 0; }
  bool isEmergency() const {
    return strcmp(squawk, "7700") == 0 || strcmp(squawk, "7600") == 0 ||
           strcmp(squawk, "7500") == 0;
  }
  /** Callsign if present, else registration, else hex. */
  const char* label() const {
    if (callsign[0]) return callsign;
    if (reg[0]) return reg;
    return hex;
  }
};

/**
 * Data source of the aircraft list. Services with access data come first
 * (Flightradar24, airplanes.live, OpenSky account), then the free ones
 * (adsb.fi, adsb.lol, anonymous OpenSky); the first one that answers wins.
 */
enum class Source : uint8_t {
  AdsbFi = 0,
  Fr24 = 1,
  AdsbLol = 2,
  OpenSky = 3,        // anonymous
  AirplanesLive = 4,  // with API key
  OpenSkyAcct = 5,    // with OpenSky API client (OAuth2)
};
constexpr int kSourceCount = 6;

/** Route / airline info for a callsign (route services, adsbdb.com or flash cache). */
struct RouteInfo {
  enum class State : uint8_t { None, Pending, Found, NotFound };
  State state = State::None;
  char callsign[9] = "";
  char airline[32] = "";
  char origin_code[5] = "";  // IATA if known, else ICAO
  char dest_code[5] = "";
  char origin_city[24] = "";
  char dest_city[24] = "";
};

/** Recent positions of one aircraft, as km offsets east/north of the center. */
struct Trail {
  char hex[7] = "";
  float east_km[cfg::kTrailPoints];
  float north_km[cfg::kTrailPoints];
  uint32_t t_ms[cfg::kTrailPoints];  // when each point was taken (for the fading)
  uint8_t count = 0;  // valid points, oldest first
  uint32_t seen_ms = 0;
  bool visible = true;  // drawn only while its aircraft is shown as a symbol
  // Smooth mode: correction after new data, faded out so the aircraft glides instead of jumping.
  float off_east_km = 0;
  float off_north_km = 0;
  uint32_t off_ms = 0;
  // Smooth mode: the trail is drawn on to the aircraft's current position.
  bool live_tail = false;
  float tail_east_km = 0;
  float tail_north_km = 0;
  // Position shown on the radar: only updated when the sweep passes over the aircraft.
  bool painted = false;
  float paint_dist_km = 0;
  float paint_bearing_deg = 0;
  float paint_track_deg = -1;
};

enum class Units : uint8_t { Metric = 0, Aviation = 1 };

/** Language of display and setup portal. */
enum class Lang : uint8_t { De = 0, En = 1 };

/** Colour scheme; Auto = light while the sun is up at the configured position. */
enum class Theme : uint8_t { Dark = 0, Light = 1, Auto = 2 };

/** Radar = positions renewed when the sweep passes; Smooth = aircraft glide continuously. */
enum class Motion : uint8_t { Radar = 0, Smooth = 1 };

/** Range presets; outer ring = selected preset. */
constexpr int kRangePresetCount = 5;
constexpr float kRangePresetsKm[kRangePresetCount] = {5, 10, 20, 40, 80};
constexpr float kRangePresetsNm[kRangePresetCount] = {3, 5, 10, 20, 40};
constexpr float kKmPerNm = 1.852f;

inline float rangeKm(Units u, int idx) {
  if (idx < 0) idx = 0;
  if (idx >= kRangePresetCount) idx = kRangePresetCount - 1;
  return u == Units::Aviation ? kRangePresetsNm[idx] * kKmPerNm : kRangePresetsKm[idx];
}

namespace geo {

constexpr double kPi = 3.14159265358979323846;
constexpr double kEarthRadiusKm = 6371.0;

inline double deg2rad(double d) { return d * kPi / 180.0; }
inline double rad2deg(double r) { return r * 180.0 / kPi; }

/** Great-circle distance (km) and initial bearing (deg, 0 = north). */
inline void distanceBearing(double lat1, double lon1, double lat2, double lon2,
                            float* dist_km, float* bearing_deg) {
  const double p1 = deg2rad(lat1), p2 = deg2rad(lat2);
  const double dp = p2 - p1, dl = deg2rad(lon2 - lon1);
  const double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
  *dist_km = static_cast<float>(2 * kEarthRadiusKm * atan2(sqrt(a), sqrt(1 - a)));
  const double y = sin(dl) * cos(p2);
  const double x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
  double b = rad2deg(atan2(y, x));
  if (b < 0) b += 360.0;
  *bearing_deg = static_cast<float>(b);
}

}  // namespace geo
