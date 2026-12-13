#include "feed.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <algorithm>

// Root certificates for the Flightradar24 API (tools/certs). Without them the
// token would be sent without checking the server certificate.
#if __has_include("certs/ca_bundle.h")
#include "certs/ca_bundle.h"
#define ATM_HAVE_CA_BUNDLE 1
#else
#define ATM_HAVE_CA_BUNDLE 0
#endif

namespace feed {

namespace {

constexpr char kAdsbBase[] = "https://opendata.adsb.fi/api/v3/lat/";
constexpr char kAdsbDbBase[] = "https://api.adsbdb.com/v0/callsign/";
constexpr char kFr24Base[] =
    "https://fr24api.flightradar24.com/api/live/flight-positions/full?bounds=";
constexpr int kFr24Limit = 150;  // max. flights per answer
constexpr char kUserAgent[] = "AirTrafficMonitor/1.0 (ESP32-S3)";
constexpr size_t kMaxPayload = 512 * 1024;
constexpr uint32_t kRouteRetryMs = 60000;
constexpr float kMaxQueryNm = 250.0f;  // adsb.fi upper bound for dist
constexpr int kStagingCap = 250;

// ---------------------------------------------------------------------------
// PSRAM helpers: keep large HTTP bodies and JSON trees out of internal RAM,
// which the Wi-Fi / TLS stack needs.

void* psramAlloc(size_t n) {
  void* p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p != nullptr ? p : malloc(n);
}

void* psramRealloc(void* ptr, size_t n) {
  void* p = heap_caps_realloc(ptr, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return p != nullptr ? p : realloc(ptr, n);
}

struct SpiRamAllocator : ArduinoJson::Allocator {
  void* allocate(size_t n) override { return psramAlloc(n); }
  void deallocate(void* p) override { heap_caps_free(p); }
  void* reallocate(void* p, size_t n) override { return psramRealloc(p, n); }
};
SpiRamAllocator s_json_alloc;

/** Stream sink so HTTPClient::writeToStream() de-chunks the body into PSRAM. */
class PsramSink : public Stream {
 public:
  ~PsramSink() { heap_caps_free(data_); }
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* buf, size_t n) override {
    if (len_ + n + 1 > cap_) {
      size_t want = std::max(cap_ * 2, std::max<size_t>(16384, len_ + n + 1));
      if (want > kMaxPayload) return 0;
      void* p = psramRealloc(data_, want);
      if (p == nullptr) return 0;
      data_ = static_cast<char*>(p);
      cap_ = want;
    }
    memcpy(data_ + len_, buf, n);
    len_ += n;
    data_[len_] = '\0';
    return n;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}
  const char* data() const { return data_; }
  size_t length() const { return len_; }

 private:
  char* data_ = nullptr;
  size_t len_ = 0;
  size_t cap_ = 0;
};

// ---------------------------------------------------------------------------
// Shared state

SemaphoreHandle_t s_mutex = nullptr;

struct Query {
  double lat = cfg::kDefaultLat;
  double lon = cfg::kDefaultLon;
  float radius_km = 25;
  int32_t alt_floor_ft = 0;
  bool valid = false;
};
Query s_query;

String s_fr24_token;            // empty = adsb.fi only
uint32_t s_fr24_poll_ms = cfg::kFr24DefaultPollS * 1000UL;
uint32_t s_fr24_blocked_until = 0;  // millis(); 0 = not blocked

Aircraft* s_list = nullptr;  // published list (PSRAM)
int s_count = 0;
uint32_t s_seq = 0;
Status s_status;

struct RouteSlot {
  RouteInfo info;
  uint32_t retry_after_ms = 0;
  uint32_t used_ms = 0;
};
RouteSlot s_routes[cfg::kRouteCacheSize];

class Lock {
 public:
  Lock() { xSemaphoreTake(s_mutex, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(s_mutex); }
};

void copyStr(char* dst, size_t dst_len, const char* src) {
  if (dst_len == 0) return;
  dst[0] = '\0';
  if (src == nullptr) return;
  // trim leading/trailing spaces (adsb "flight" is space padded)
  while (*src == ' ') ++src;
  size_t n = 0;
  while (src[n] != '\0' && n + 1 < dst_len) {
    dst[n] = src[n];
    ++n;
  }
  while (n > 0 && dst[n - 1] == ' ') --n;
  dst[n] = '\0';
}

RouteSlot* findRouteLocked(const char* cs) {
  for (auto& slot : s_routes) {
    if (slot.info.state != RouteInfo::State::None && strcmp(slot.info.callsign, cs) == 0) {
      return &slot;
    }
  }
  return nullptr;
}

// ---------------------------------------------------------------------------
// adsb.fi

void buildAdsbFilter(JsonDocument& f) {
  f["total"] = true;
  JsonObject el = f["ac"].add<JsonObject>();
  for (const char* k : {"lat", "lon", "flight", "hex", "t", "r", "alt_baro", "alt_geom", "gs",
                        "track", "true_heading", "baro_rate", "geom_rate", "squawk", "category",
                        "dbFlags"}) {
    el[k] = true;
  }
}

/** GET url into sink. With a bearer token the server certificate is checked. */
bool httpGet(const String& url, PsramSink* sink, int* code_out, const char* bearer = nullptr) {
  WiFiClientSecure client;
  if (bearer == nullptr) {
    client.setInsecure();  // public, read-only data; no secrets are sent
  } else {
#if ATM_HAVE_CA_BUNDLE
    client.setCACertBundle(kCaBundle);
#else
    client.setInsecure();
    static bool warned = false;
    if (!warned) {
      Serial.println("[fr24] WARNING: built without src/certs/ca_bundle.h, certificate not checked");
      warned = true;
    }
#endif
  }
  HTTPClient http;
  http.setTimeout(cfg::kHttpTimeoutMs);
  http.setConnectTimeout(cfg::kHttpTimeoutMs);
  http.setUserAgent(kUserAgent);
  if (!http.begin(client, url)) {
    *code_out = -1;
    return false;
  }
  http.addHeader("Accept", "application/json");
  if (bearer != nullptr) {
    http.addHeader("Accept-Version", "v1");
    http.addHeader("Authorization", String("Bearer ") + bearer);
  }
  const int code = http.GET();
  *code_out = code;
  bool ok = false;
  if (code == HTTP_CODE_OK) {
    ok = http.writeToStream(sink) > 0 && sink->length() > 0;
  }
  http.end();
  return ok;
}

Aircraft* stagingBuffer() {
  static Aircraft* staging = nullptr;
  if (staging == nullptr) {
    staging = static_cast<Aircraft*>(psramAlloc(sizeof(Aircraft) * kStagingCap));
  }
  return staging;
}

/** Sort by distance and hand the list to the UI. */
void publish(Aircraft* staging, int n, uint16_t total, int code, Source src) {
  std::sort(staging, staging + n,
            [](const Aircraft& x, const Aircraft& y) { return x.dist_km < y.dist_km; });
  if (n > cfg::kMaxAircraft) n = cfg::kMaxAircraft;

  Lock l;
  memcpy(s_list, staging, sizeof(Aircraft) * n);
  s_count = n;
  s_seq++;
  s_status.last_ok_ms = millis();
  s_status.fail_streak = 0;
  s_status.last_http_code = code;
  s_status.feed_total = total;
  s_status.source = src;
}

void pollAdsb() {
  Query q;
  {
    Lock l;
    q = s_query;
  }
  if (!q.valid) return;

  float dist_nm = q.radius_km / kKmPerNm;
  if (dist_nm > kMaxQueryNm) dist_nm = kMaxQueryNm;
  if (dist_nm < 1) dist_nm = 1;

  String url = kAdsbBase;
  url += String(q.lat, 5);
  url += "/lon/";
  url += String(q.lon, 5);
  url += "/dist/";
  url += String(dist_nm, 1);

  PsramSink body;
  int code = 0;
  const bool ok = httpGet(url, &body, &code);
  if (!ok) {
    Lock l;
    s_status.fail_streak++;
    s_status.last_http_code = code;
    Serial.printf("[adsb] fetch failed (HTTP %d)\n", code);
    return;
  }

  JsonDocument filter;
  buildAdsbFilter(filter);
  JsonDocument doc(&s_json_alloc);
  const DeserializationError err = deserializeJson(doc, body.data(), body.length(),
                                                   DeserializationOption::Filter(filter));
  if (err) {
    Lock l;
    s_status.fail_streak++;
    s_status.last_http_code = code;
    Serial.printf("[adsb] JSON error: %s\n", err.c_str());
    return;
  }

  Aircraft* staging = stagingBuffer();
  if (staging == nullptr) return;

  int n = 0;
  uint16_t total = 0;
  for (JsonObjectConst ac : doc["ac"].as<JsonArrayConst>()) {
    ++total;
    if (n >= kStagingCap) break;
    if (!ac["lat"].is<float>() || !ac["lon"].is<float>()) continue;

    Aircraft a;
    a.lat = ac["lat"].as<float>();
    a.lon = ac["lon"].as<float>();
    copyStr(a.hex, sizeof(a.hex), ac["hex"].as<const char*>());
    copyStr(a.callsign, sizeof(a.callsign), ac["flight"].as<const char*>());
    copyStr(a.type, sizeof(a.type), ac["t"].as<const char*>());
    copyStr(a.reg, sizeof(a.reg), ac["r"].as<const char*>());
    copyStr(a.squawk, sizeof(a.squawk), ac["squawk"].as<const char*>());
    copyStr(a.category, sizeof(a.category), ac["category"].as<const char*>());
    a.db_flags = ac["dbFlags"].as<uint8_t>();

    JsonVariantConst alt = ac["alt_baro"];
    if (alt.is<const char*>() && strcmp(alt.as<const char*>(), "ground") == 0) {
      a.on_ground = true;
      a.has_alt = true;
      a.alt_ft = 0;
    } else if (alt.is<int>() || alt.is<float>()) {
      a.has_alt = true;
      a.alt_ft = alt.as<int32_t>();
    } else if (ac["alt_geom"].is<int>() || ac["alt_geom"].is<float>()) {
      a.has_alt = true;
      a.alt_ft = ac["alt_geom"].as<int32_t>();
    }

    if (q.alt_floor_ft > 0 && (a.on_ground || (a.has_alt && a.alt_ft < q.alt_floor_ft))) {
      continue;
    }

    if (ac["gs"].is<float>()) a.gs_kt = ac["gs"].as<float>();
    if (ac["track"].is<float>()) {
      a.track_deg = ac["track"].as<float>();
    } else if (ac["true_heading"].is<float>()) {
      a.track_deg = ac["true_heading"].as<float>();
    }
    JsonVariantConst vr = ac["baro_rate"].is<int>() ? ac["baro_rate"] : ac["geom_rate"];
    if (vr.is<int>() || vr.is<float>()) {
      a.vrate_fpm = static_cast<int16_t>(constrain(vr.as<int>(), -32000, 32000));
      a.has_vrate = true;
    }

    geo::distanceBearing(q.lat, q.lon, a.lat, a.lon, &a.dist_km, &a.bearing_deg);
    staging[n++] = a;
  }

  publish(staging, n, total, code, Source::AdsbFi);
}

// ---------------------------------------------------------------------------
// Flightradar24 (official API, fr24api.flightradar24.com)

/** Returns the HTTP code; 200 = list published. */
int pollFr24(const String& token) {
  Query q;
  {
    Lock l;
    q = s_query;
  }
  if (!q.valid) return 0;

  // Bounding box around the circle: north,south,west,east.
  const float r = q.radius_km;
  const double dlat = r / 111.32;
  const double coslat = cos(q.lat * 3.14159265358979 / 180.0);
  const double dlon = r / (111.32 * (coslat < 0.05 ? 0.05 : coslat));
  String url = kFr24Base;
  url += String(std::min(89.9, q.lat + dlat), 4) + "," + String(std::max(-89.9, q.lat - dlat), 4) +
         "," + String(std::max(-180.0, q.lon - dlon), 4) + "," +
         String(std::min(180.0, q.lon + dlon), 4);
  url += "&limit=";
  url += kFr24Limit;

  PsramSink body;
  int code = 0;
  if (!httpGet(url, &body, &code, token.c_str())) {
    Serial.printf("[fr24] fetch failed (HTTP %d)\n", code);
    return (code == 0 || code == 200) ? -1 : code;
  }

  JsonDocument filter;
  JsonObject el = filter["data"].add<JsonObject>();
  for (const char* k : {"lat", "lon", "track", "alt", "gspeed", "vspeed", "squawk", "callsign",
                        "hex", "type", "reg", "painted_as", "operating_as", "orig_iata",
                        "orig_icao", "dest_iata", "dest_icao"}) {
    el[k] = true;
  }
  JsonDocument doc(&s_json_alloc);
  const DeserializationError err = deserializeJson(doc, body.data(), body.length(),
                                                   DeserializationOption::Filter(filter));
  if (err) {
    Serial.printf("[fr24] JSON error: %s\n", err.c_str());
    return -2;
  }

  Aircraft* staging = stagingBuffer();
  if (staging == nullptr) return -3;
  int n = 0;
  uint16_t total = 0;
  for (JsonObjectConst f : doc["data"].as<JsonArrayConst>()) {
    ++total;
    if (n >= kStagingCap) break;
    if (!f["lat"].is<float>() || !f["lon"].is<float>()) continue;

    Aircraft a;
    a.lat = f["lat"].as<float>();
    a.lon = f["lon"].as<float>();
    copyStr(a.hex, sizeof(a.hex), f["hex"].as<const char*>());
    for (char* c = a.hex; *c; ++c) *c = static_cast<char>(tolower(*c));
    copyStr(a.callsign, sizeof(a.callsign), f["callsign"].as<const char*>());
    copyStr(a.type, sizeof(a.type), f["type"].as<const char*>());
    copyStr(a.reg, sizeof(a.reg), f["reg"].as<const char*>());
    copyStr(a.squawk, sizeof(a.squawk), f["squawk"].as<const char*>());
    if (a.hex[0] == '\0') copyStr(a.hex, sizeof(a.hex), a.reg);  // trail key

    if (f["alt"].is<int>() || f["alt"].is<float>()) {
      a.has_alt = true;
      a.alt_ft = f["alt"].as<int32_t>();
    }
    if (f["gspeed"].is<int>() || f["gspeed"].is<float>()) a.gs_kt = f["gspeed"].as<float>();
    a.on_ground = a.has_alt && a.alt_ft <= 0 && a.gs_kt < 60;
    if (q.alt_floor_ft > 0 && (a.on_ground || (a.has_alt && a.alt_ft < q.alt_floor_ft))) {
      continue;
    }
    if (f["track"].is<int>() || f["track"].is<float>()) a.track_deg = f["track"].as<float>();
    if (f["vspeed"].is<int>() || f["vspeed"].is<float>()) {
      a.vrate_fpm = static_cast<int16_t>(constrain(f["vspeed"].as<int>(), -32000, 32000));
      a.has_vrate = true;
    }
    const char* o = f["orig_iata"].as<const char*>();
    copyStr(a.orig, sizeof(a.orig), (o != nullptr && o[0]) ? o : f["orig_icao"].as<const char*>());
    const char* d = f["dest_iata"].as<const char*>();
    copyStr(a.dest, sizeof(a.dest), (d != nullptr && d[0]) ? d : f["dest_icao"].as<const char*>());
    const char* al = f["painted_as"].as<const char*>();
    copyStr(a.airline_icao, sizeof(a.airline_icao),
            (al != nullptr && al[0]) ? al : f["operating_as"].as<const char*>());

    geo::distanceBearing(q.lat, q.lon, a.lat, a.lon, &a.dist_km, &a.bearing_deg);
    if (a.dist_km > r) continue;  // box corners
    staging[n++] = a;
  }

  publish(staging, n, total, code, Source::Fr24);
  return code;
}

// ---------------------------------------------------------------------------
// adsbdb.com route lookup

void copyAirport(JsonObjectConst ap, char* code, size_t code_len, char* city, size_t city_len) {
  const char* iata = ap["iata_code"].as<const char*>();
  copyStr(code, code_len, (iata != nullptr && iata[0] != '\0') ? iata
                                                               : ap["icao_code"].as<const char*>());
  copyStr(city, city_len, ap["municipality"].as<const char*>());
}

void lookupRoute(const char* callsign) {
  String url = kAdsbDbBase;
  url += callsign;

  PsramSink body;
  int code = 0;
  const bool ok = httpGet(url, &body, &code);

  RouteInfo info;
  copyStr(info.callsign, sizeof(info.callsign), callsign);
  bool retry = false;

  if (ok) {
    JsonDocument filter;
    JsonObject fr = filter["response"]["flightroute"].to<JsonObject>();
    fr["airline"]["name"] = true;
    for (const char* side : {"origin", "destination"}) {
      fr[side]["iata_code"] = true;
      fr[side]["icao_code"] = true;
      fr[side]["municipality"] = true;
    }
    JsonDocument doc(&s_json_alloc);
    if (!deserializeJson(doc, body.data(), body.length(), DeserializationOption::Filter(filter))) {
      JsonObjectConst route = doc["response"]["flightroute"].as<JsonObjectConst>();
      if (!route.isNull()) {
        copyStr(info.airline, sizeof(info.airline), route["airline"]["name"].as<const char*>());
        copyAirport(route["origin"].as<JsonObjectConst>(), info.origin_code,
                    sizeof(info.origin_code), info.origin_city, sizeof(info.origin_city));
        copyAirport(route["destination"].as<JsonObjectConst>(), info.dest_code,
                    sizeof(info.dest_code), info.dest_city, sizeof(info.dest_city));
      }
    }
    info.state = (info.origin_code[0] || info.airline[0]) ? RouteInfo::State::Found
                                                         : RouteInfo::State::NotFound;
  } else if (code == 404) {
    info.state = RouteInfo::State::NotFound;  // adsbdb: "unknown callsign"
  } else {
    retry = true;  // network / server problem: try again later
    info.state = RouteInfo::State::NotFound;
  }

  Lock l;
  RouteSlot* slot = findRouteLocked(callsign);
  if (slot == nullptr) return;  // evicted meanwhile
  slot->info = info;
  slot->retry_after_ms = retry ? millis() + kRouteRetryMs : 0;
  Serial.printf("[route] %s -> %s %s-%s (HTTP %d)\n", callsign,
                info.state == RouteInfo::State::Found ? "found" : "none", info.origin_code,
                info.dest_code, code);
}

bool nextPendingRoute(char* out, size_t out_len) {
  Lock l;
  for (auto& slot : s_routes) {
    if (slot.info.state == RouteInfo::State::Pending) {
      copyStr(out, out_len, slot.info.callsign);
      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------------------

void workerTask(void*) {
  uint32_t last_poll = 0;
  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }
    const uint32_t now = millis();
    String token;
    uint32_t fr24_poll_ms;
    bool use_fr24;
    uint32_t fail_streak;
    {
      Lock l;
      token = s_fr24_token;
      fr24_poll_ms = s_fr24_poll_ms;
      if (s_fr24_blocked_until != 0 && static_cast<int32_t>(now - s_fr24_blocked_until) >= 0) {
        s_fr24_blocked_until = 0;  // try FR24 again
      }
      use_fr24 = token.length() > 0 && s_fr24_blocked_until == 0;
      fail_streak = s_status.fail_streak;
    }
    // Back off a little when the API keeps failing (rate limit, outage).
    uint32_t interval = use_fr24 ? fr24_poll_ms : cfg::kAdsbPollIntervalMs;
    if (fail_streak > 3) interval *= 4;
    if (last_poll == 0 || now - last_poll >= interval) {
      last_poll = now;
      if (use_fr24) {
        const int code = pollFr24(token);
        Lock l;
        if (code == 200) {
          s_status.fr24_error = 0;
        } else {
          s_status.fr24_error = code;
          s_status.last_http_code = code;
          if (code == 401 || code == 402 || code == 403) {
            // Invalid token or no credits left: use adsb.fi for a while.
            s_fr24_blocked_until = millis() + cfg::kFr24BlockMs;
            if (s_fr24_blocked_until == 0) s_fr24_blocked_until = 1;
            last_poll = 0;
            Serial.printf("[fr24] HTTP %d, using adsb.fi for %lu min\n", code,
                          static_cast<unsigned long>(cfg::kFr24BlockMs / 60000));
          } else {
            s_status.fail_streak++;
          }
        }
      } else {
        pollAdsb();
      }
    }

    char cs[9];
    if (nextPendingRoute(cs, sizeof(cs))) {
      lookupRoute(cs);
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

}  // namespace

void begin() {
  s_mutex = xSemaphoreCreateMutex();
  s_list = static_cast<Aircraft*>(psramAlloc(sizeof(Aircraft) * cfg::kMaxAircraft));
  xTaskCreatePinnedToCore(workerTask, "feed", 12288, nullptr, 1, nullptr, 0);
}

void setFr24(const char* token, uint32_t poll_ms) {
  Lock l;
  s_fr24_token = token != nullptr ? token : "";
  s_fr24_token.trim();
  s_fr24_poll_ms = poll_ms;
  s_fr24_blocked_until = 0;
  s_status.fr24_enabled = s_fr24_token.length() > 0;
  s_status.fr24_error = 0;
}

void setQuery(double lat, double lon, float fetch_radius_km, int32_t alt_floor_ft) {
  Lock l;
  s_query.lat = lat;
  s_query.lon = lon;
  s_query.radius_km = fetch_radius_km;
  s_query.alt_floor_ft = alt_floor_ft;
  s_query.valid = true;
}

bool takeSnapshot(Aircraft* out, int max_count, int* count, uint32_t* seq) {
  Lock l;
  if (s_list == nullptr || *seq == s_seq) return false;
  const int n = std::min(s_count, max_count);
  memcpy(out, s_list, sizeof(Aircraft) * n);
  *count = n;
  *seq = s_seq;
  return true;
}

Status status() {
  Lock l;
  return s_status;
}

void requestRoute(const char* callsign) {
  if (callsign == nullptr || callsign[0] == '\0') return;
  Lock l;
  const uint32_t now = millis();
  RouteSlot* slot = findRouteLocked(callsign);
  if (slot != nullptr) {
    slot->used_ms = now;
    if (slot->retry_after_ms != 0 && static_cast<int32_t>(now - slot->retry_after_ms) >= 0) {
      slot->retry_after_ms = 0;
      slot->info.state = RouteInfo::State::Pending;
    }
    return;
  }
  // Evict least recently used slot.
  RouteSlot* victim = &s_routes[0];
  for (auto& s : s_routes) {
    if (s.info.state == RouteInfo::State::None) {
      victim = &s;
      break;
    }
    if (s.info.state != RouteInfo::State::Pending && s.used_ms < victim->used_ms) victim = &s;
  }
  *victim = RouteSlot{};
  copyStr(victim->info.callsign, sizeof(victim->info.callsign), callsign);
  victim->info.state = RouteInfo::State::Pending;
  victim->used_ms = now;
}

RouteInfo route(const char* callsign) {
  Lock l;
  RouteSlot* slot = callsign != nullptr ? findRouteLocked(callsign) : nullptr;
  return slot != nullptr ? slot->info : RouteInfo{};
}

}  // namespace feed
