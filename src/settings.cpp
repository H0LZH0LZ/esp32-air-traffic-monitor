#include "settings.h"

#include <Preferences.h>

namespace settings {

namespace {
constexpr char kNs[] = "atm";
Settings s_settings{cfg::kDefaultLat, cfg::kDefaultLon, Units::Metric, 2, false, 200, 0, false};
}  // namespace

Settings& get() { return s_settings; }

void load() {
  Preferences p;
  if (!p.begin(kNs, true)) {
    return;  // first boot: namespace does not exist yet, keep defaults
  }
  s_settings.lat = p.getDouble("lat", cfg::kDefaultLat);
  s_settings.lon = p.getDouble("lon", cfg::kDefaultLon);
  s_settings.units = p.getUChar("units", 0) == 1 ? Units::Aviation : Units::Metric;
  s_settings.range_idx = p.getUChar("range", 2);
  if (s_settings.range_idx >= kRangePresetCount) s_settings.range_idx = 2;
  s_settings.flip = p.getBool("flip", false);
  s_settings.brightness = p.getUChar("bright", 200);
  if (s_settings.brightness < 10) s_settings.brightness = 10;
  s_settings.alt_floor_ft = p.getInt("altfloor", 0);
  s_settings.auto_cycle = p.getBool("autocyc", false);
  p.end();
}

void save() {
  Preferences p;
  if (!p.begin(kNs, false)) {
    return;
  }
  p.putDouble("lat", s_settings.lat);
  p.putDouble("lon", s_settings.lon);
  p.putUChar("units", static_cast<uint8_t>(s_settings.units));
  p.putUChar("range", s_settings.range_idx);
  p.putBool("flip", s_settings.flip);
  p.putUChar("bright", s_settings.brightness);
  p.putInt("altfloor", s_settings.alt_floor_ft);
  p.putBool("autocyc", s_settings.auto_cycle);
  p.end();
}

}  // namespace settings
