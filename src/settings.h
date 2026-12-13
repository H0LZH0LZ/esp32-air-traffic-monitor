#pragma once

#include <cstdint>

#include "model.h"

struct Settings {
  double lat = cfg::kDefaultLat;
  double lon = cfg::kDefaultLon;
  Units units = Units::Metric;
  uint8_t range_idx = 2;
  bool flip = false;            // rotate 180° (USB on the other side)
  uint8_t brightness = 200;     // 10..255
  int32_t alt_floor_ft = 0;     // hide traffic below this altitude (0 = show all incl. ground)
  bool auto_cycle = true;       // step through aircraft automatically
  Lang lang = Lang::De;         // display and portal language
  Theme theme = Theme::Dark;    // colour scheme
  Motion motion = Motion::Smooth;  // how aircraft move on the scope
  char fr24_key[512] = "";      // Flightradar24 API token; empty = use adsb.fi
  uint16_t fr24_poll_s = cfg::kFr24DefaultPollS;  // seconds between Flightradar24 queries
};

namespace settings {

Settings& get();
void load();
void save();

}  // namespace settings
