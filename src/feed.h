#pragma once

#include <cstdint>

#include "model.h"

/**
 * Background data feed (FreeRTOS task on core 0):
 *  - polls traffic around the center from the first source that answers:
 *    Flightradar24, airplanes.live, OpenSky account (each only with access
 *    data), then adsb.fi, adsb.lol and anonymous OpenSky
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
  Source key_error_source = Source::Fr24;  // service with access data that failed last
  int key_error = 0;  // its HTTP error (0 = ok); the next sources are used meanwhile
  uint32_t poll_interval_ms = 3000;  // poll interval of the current source
  Source credits_source = Source::OpenSky;  // service that reported its remaining credits
  int32_t credits_left = -1;                // X-Rate-Limit-Remaining, -1 = not reported
};

void begin();

/** Area to poll. fetch_radius_km should be a bit larger than the scope range. */
void setQuery(double lat, double lon, float fetch_radius_km, int32_t alt_floor_ft);

/** Short name of a source for the display and the log ("adsb.fi", "OpenSky", ...). */
const char* sourceName(Source s);

/** Very short tag for error messages on the display ("FR24", "APL", "OSKY"). */
const char* sourceTag(Source s);

/** Access data of the optional services; empty strings = service not used. */
struct Credentials {
  const char* fr24_token = "";
  const char* apl_key = "";
  const char* osky_id = "";
  const char* osky_secret = "";
  uint32_t poll_ms = 30000;  // interval for these services
  bool fr24_positions = false;  // FR24 also for positions (else only for routes)
  // Route services and their monthly limits (0 = no limit)
  const char* airlabs_key = "";
  const char* fa_key = "";
  uint16_t lim_airlabs = 0, lim_fa = 0, lim_fr24 = 0;
};
void setCredentials(const Credentials& c);

/**
 * Copy the latest aircraft list (sorted by distance) when it changed since
 * `seq`. Returns true and updates `seq` and `count` when new data was copied.
 */
bool takeSnapshot(Aircraft* out, int max_count, int* count, uint32_t* seq);

Status status();

/**
 * Ask for route info of a callsign (no-op when cached or already queued).
 * by_hand: the aircraft was selected by the user; only then the paid route
 * services (AirLabs, FlightAware, Flightradar24) are asked, like FlightScnr
 * does on tapping a blip. Otherwise flash cache and adsbdb only.
 */
void requestRoute(const char* callsign, bool by_hand);

/** Route lookups this month per service: AirLabs, FlightAware, FR24. */
void routeUsage(uint16_t* airlabs, uint16_t* fa, uint16_t* fr24);

/** Cached route info; state None if never requested. */
RouteInfo route(const char* callsign);

}  // namespace feed
