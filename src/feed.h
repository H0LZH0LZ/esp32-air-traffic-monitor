#pragma once

#include <cstdint>

#include "model.h"

/**
 * Background data feed (FreeRTOS task on core 0):
 *  - polls adsb.fi (v3 lat/lon/dist API) for traffic around the center, or
 *    Flightradar24 (official API) when an API token is configured
 *  - looks up route/airline for the selected callsign on adsbdb.com
 * All public functions are thread-safe.
 */
namespace feed {

struct Status {
  uint32_t last_ok_ms = 0;  // millis() of last successful poll, 0 = never
  uint32_t fail_streak = 0;
  int last_http_code = 0;
  uint16_t feed_total = 0;  // aircraft in the API answer (before filtering)
  Source source = Source::AdsbFi;  // source of the current list
  bool fr24_enabled = false;       // an FR24 token is configured
  int fr24_error = 0;              // last FR24 HTTP error (0 = ok); adsb.fi is used meanwhile
};

void begin();

/** Area to poll. fetch_radius_km should be a bit larger than the scope range. */
void setQuery(double lat, double lon, float fetch_radius_km, int32_t alt_floor_ft);

/** Flightradar24 API token (empty = adsb.fi only) and its poll interval. */
void setFr24(const char* token, uint32_t poll_ms);

/**
 * Copy the latest aircraft list (sorted by distance) when it changed since
 * `seq`. Returns true and updates `seq` and `count` when new data was copied.
 */
bool takeSnapshot(Aircraft* out, int max_count, int* count, uint32_t* seq);

Status status();

/** Ask for route info of a callsign (no-op when cached or already queued). */
void requestRoute(const char* callsign);

/** Cached route info; state None if never requested. */
RouteInfo route(const char* callsign);

}  // namespace feed
