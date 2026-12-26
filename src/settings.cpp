#include "settings.h"

#include <Preferences.h>

namespace settings {

namespace {
constexpr char kNs[] = "atm";
Settings s_settings;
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
  s_settings.auto_cycle = p.getBool("autocyc", true);
  s_settings.lan_portal = p.getBool("lanweb", true);
  s_settings.lang = p.getUChar("lang", 0) == 1 ? Lang::En : Lang::De;
  const uint8_t theme = p.getUChar("theme", 0);
  s_settings.theme = theme <= 2 ? static_cast<Theme>(theme) : Theme::Dark;
  s_settings.motion = p.getUChar("motion", 1) == 0 ? Motion::Radar : Motion::Smooth;
  p.getString("fr24key", s_settings.fr24_key, sizeof(s_settings.fr24_key));
  p.getString("aplkey", s_settings.apl_key, sizeof(s_settings.apl_key));
  p.getString("oskyid", s_settings.osky_id, sizeof(s_settings.osky_id));
  p.getString("oskysec", s_settings.osky_secret, sizeof(s_settings.osky_secret));
  p.getString("alkey", s_settings.airlabs_key, sizeof(s_settings.airlabs_key));
  p.getString("fakey", s_settings.fa_key, sizeof(s_settings.fa_key));
  p.getString("appass", s_settings.ap_pass, sizeof(s_settings.ap_pass));
  if (strlen(s_settings.ap_pass) < 8) s_settings.ap_pass[0] = '\0';
  s_settings.fr24_positions = p.getBool("fr24pos", false);
  s_settings.lim_airlabs = p.getUShort("limal", cfg::kAirLabsDefaultLimit);
  s_settings.lim_fa = p.getUShort("limfa", cfg::kFlightAwareDefaultLimit);
  s_settings.lim_fr24 = p.getUShort("limfr", cfg::kFr24RouteDefaultLimit);
  s_settings.fr24_poll_s = p.getUShort("fr24poll", cfg::kFr24DefaultPollS);
  if (s_settings.fr24_poll_s < cfg::kFr24MinPollS) s_settings.fr24_poll_s = cfg::kFr24MinPollS;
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
  p.putBool("lanweb", s_settings.lan_portal);
  p.putUChar("lang", static_cast<uint8_t>(s_settings.lang));
  p.putUChar("theme", static_cast<uint8_t>(s_settings.theme));
  p.putUChar("motion", static_cast<uint8_t>(s_settings.motion));
  p.putString("fr24key", s_settings.fr24_key);
  p.putString("aplkey", s_settings.apl_key);
  p.putString("oskyid", s_settings.osky_id);
  p.putString("oskysec", s_settings.osky_secret);
  p.putString("alkey", s_settings.airlabs_key);
  p.putString("fakey", s_settings.fa_key);
  p.putString("appass", s_settings.ap_pass);
  p.putBool("fr24pos", s_settings.fr24_positions);
  p.putUShort("limal", s_settings.lim_airlabs);
  p.putUShort("limfa", s_settings.lim_fa);
  p.putUShort("limfr", s_settings.lim_fr24);
  p.putUShort("fr24poll", s_settings.fr24_poll_s);
  p.end();
}

void resetView() {
  static Settings d;  // static: the key buffers are too large for the web task's stack
  d = Settings();
  d.lat = s_settings.lat;
  d.lon = s_settings.lon;
  d.lang = s_settings.lang;
  d.lan_portal = s_settings.lan_portal;
  memcpy(d.fr24_key, s_settings.fr24_key, sizeof(d.fr24_key));
  memcpy(d.apl_key, s_settings.apl_key, sizeof(d.apl_key));
  memcpy(d.osky_id, s_settings.osky_id, sizeof(d.osky_id));
  memcpy(d.osky_secret, s_settings.osky_secret, sizeof(d.osky_secret));
  memcpy(d.airlabs_key, s_settings.airlabs_key, sizeof(d.airlabs_key));
  memcpy(d.fa_key, s_settings.fa_key, sizeof(d.fa_key));
  memcpy(d.ap_pass, s_settings.ap_pass, sizeof(d.ap_pass));
  s_settings = d;
  save();
}

void eraseAll() {
  for (const char* ns : {kNs, "atmusage"}) {
    Preferences p;
    if (!p.begin(ns, false)) continue;
    p.clear();
    p.end();
  }
}

}  // namespace settings
