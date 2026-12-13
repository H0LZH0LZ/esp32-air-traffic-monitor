#pragma once

#include <cstdint>

#include "model.h"

struct Settings {
  double lat;
  double lon;
  Units units;
  uint8_t range_idx;
  bool flip;            // rotate 180° (USB on the other side)
  uint8_t brightness;   // 10..255
  int32_t alt_floor_ft; // hide traffic below this altitude (0 = show all incl. ground)
  bool auto_cycle;      // step through aircraft automatically
};

namespace settings {

Settings& get();
void load();
void save();

}  // namespace settings
