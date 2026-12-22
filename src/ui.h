#pragma once

#include <cstdint>

#include "model.h"

class Arduino_Canvas;

/**
 * Screen rendering. Pure drawing into a RAM canvas (PSRAM on the device, a host
 * canvas for the PNG preview), anti-aliased via aa.h — no Wi-Fi / RTOS here.
 *
 *   +-------------------+-----------------+
 *   |                   | DLH4AB     3/12 |
 *   |    radar scope    | Lufthansa       |
 *   |   (174 x 170)     | FRA  >  JFK     |
 *   |                   | ALT  SPD  ...   |
 *   +-------------------+-----------------+
 */
namespace ui {

struct Frame {
  const Aircraft* aircraft = nullptr;  // sorted by distance
  int count = 0;
  int selected = -1;                   // index into aircraft, -1 = none
  const RouteInfo* route = nullptr;    // route of the selected aircraft (may be null)
  const Trail* trails = nullptr;
  int trail_count = 0;

  Units units = Units::Metric;
  float range_km = 20;
  float sweep_deg = 0;   // 0 = north, clockwise
  uint32_t now_ms = 0;   // clock of Trail::t_ms
  bool radar_motion = false;  // trails change only where the sweep passes
  bool auto_cycle = false;

  bool wifi_ok = false;
  bool has_data = false;
  uint32_t data_age_ms = 0;
  int http_error = 0;    // last HTTP status when polling fails, 0 = ok

  const char* source_tag = nullptr;  // shown bottom right when not adsb.fi ("FR24", "adsb.lol", ...)
  uint32_t stale_after_ms = 30000;   // data older than this is flagged
  const char* key_error_tag = nullptr;  // service with access data that fails ("FR24", "APL", "OSKY")
  int key_error = 0;                    // its HTTP error; the next sources are used meanwhile
};

void drawFrame(Arduino_Canvas* g, const Frame& f);

/** Full-screen status message (boot, Wi-Fi setup, errors). Lines may be null. */
void drawMessage(Arduino_Canvas* g, const char* title, const char* line1, const char* line2,
                 const char* line3, const char* line4 = nullptr,
                 const char* line5 = nullptr);

/** Language of all texts (display and setup portal). */
void setLanguage(Lang lang);

/** Light (true) or dark (false) colour scheme for everything drawn afterwards. */
void setTheme(bool light);

/** Picks the text for the current language. */
const char* tr(const char* de, const char* en);

/** Number of aircraft inside the outer ring. */
int countInRange(const Aircraft* list, int count, float range_km);

}  // namespace ui
