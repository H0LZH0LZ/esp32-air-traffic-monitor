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

#include <LittleFS.h>
#include <Preferences.h>
#include <time.h>

#include <algorithm>

#include "logbuf.h"
#include "lookup.h"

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
constexpr char kLolBase[] = "https://api.adsb.lol/v2/point/";
constexpr char kAplBase[] = "https://api.airplanes.live/v2/point/";
constexpr char kAirLabsFlight[] = "https://airlabs.co/api/v9/flight?flight_icao=";
constexpr char kAirLabsRoutes[] = "https://airlabs.co/api/v9/routes?limit=1&flight_icao=";
constexpr char kFaSearch[] = "https://aeroapi.flightaware.com/aeroapi/flights/search?max_pages=1&query=-idents%20";
constexpr char kFaFlights[] = "https://aeroapi.flightaware.com/aeroapi/flights/";
constexpr char kFr24Summary[] = "https://fr24api.flightradar24.com/api/flight-summary/light?limit=5&sort=desc&callsigns=";
constexpr char kOpenSkyTokenUrl[] =
    "https://auth.opensky-network.org/auth/realms/opensky-network/protocol/openid-connect/token";
constexpr char kOpenSkyBase[] = "https://opensky-network.org/api/states/all?";
constexpr char kAdsbDbBase[] = "https://api.adsbdb.com/v0/callsign/";
constexpr char kFr24Base[] =
    "https://fr24api.flightradar24.com/api/live/flight-positions/full?bounds=";
constexpr int kFr24Limit = 150;  // max. flights per answer
constexpr char kUserAgent[] = "AirTrafficMonitor/1.0 (ESP32-S3)";
constexpr size_t kMaxPayload = 512 * 1024;
constexpr uint32_t kRouteRetryMs = 60000;
constexpr float kMaxQueryNm = 250.0f;  // adsb.fi / adsb.lol upper bound for the radius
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

// Access data (empty = service not used); guarded by s_mutex.
String s_fr24_token;
String s_apl_key;
String s_osky_id;
String s_osky_secret;
uint32_t s_key_poll_ms = cfg::kFr24DefaultPollS * 1000UL;

// OpenSky OAuth2 access token (only touched by the feed task).
String s_osky_token;
uint32_t s_osky_token_until = 0;  // millis()

/** Per-source failover state (index = Source value). */
struct SourceState {
  uint32_t blocked_until = 0;  // millis(); 0 = usable
  uint32_t last_poll_ms = 0;   // 0 = never polled
  uint8_t fails = 0;           // consecutive failures
};
SourceState s_src[kSourceCount];

/** Order in which the sources are tried. */
constexpr Source kOrder[] = {Source::Fr24,   Source::AirplanesLive, Source::OpenSkyAcct,
                             Source::AdsbFi, Source::AdsbLol,       Source::OpenSky};

/** Copy of the access data for one poll round. */
struct Keys {
  String fr24, apl, osky_id, osky_secret;
  uint32_t poll_ms;
  bool fr24_positions = false;
  bool has(Source s) const {
    switch (s) {
      case Source::Fr24: return fr24.length() > 0 && fr24_positions;
      case Source::AirplanesLive: return apl.length() > 0;
      case Source::OpenSkyAcct: return osky_id.length() > 0 && osky_secret.length() > 0;
      default: return true;
    }
  }
};
bool isKeyed(Source s) {
  return s == Source::Fr24 || s == Source::AirplanesLive || s == Source::OpenSkyAcct;
}

Aircraft* s_list = nullptr;  // published list (PSRAM)
int s_count = 0;
uint32_t s_seq = 0;
Status s_status;

struct RouteSlot {
  RouteInfo info;
  uint32_t retry_after_ms = 0;
  uint32_t used_ms = 0;
  bool by_hand = false;     // paid route services allowed for this lookup
  bool paid_tried = false;  // paid services were already asked
};

// Route services (guarded by s_mutex)
String s_airlabs_key, s_fa_key;
bool s_fr24_positions = false;
uint16_t s_lim[3] = {0, 0, 0};  // AirLabs, FlightAware, FR24 per month
uint16_t s_used[3] = {0, 0, 0};
uint32_t s_used_month = 0;      // yyyymm the counters belong to (0 = clock not set)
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

/**
 * Callsign: letters and digits only. An aircraft that has no flight id set
 * transmits eight zero characters, which feeds pass on as "@@@@@@@@"; those and
 * any padding are dropped, so such an aircraft counts as "no callsign" and is
 * shown by registration or hex instead.
 */
void copyCallsign(char* dst, size_t dst_len, const char* src) {
  if (dst_len == 0) return;
  size_t n = 0;
  for (; src != nullptr && *src != '\0' && n + 1 < dst_len; ++src) {
    char c = *src;
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) dst[n++] = c;
  }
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

/** Check the server certificate (needed whenever access data is sent). */
void secure(WiFiClientSecure& client, bool verify) {
  if (!verify) {
    client.setInsecure();  // public, read-only data; no secrets are sent
    return;
  }
#if ESP_IDF_VERSION_MAJOR >= 5
  client.useBuiltinCACertBundle();   // Arduino core 3.x (Arduino IDE) brings its own list, in a newer format
#elif ATM_HAVE_CA_BUNDLE
  client.setCACertBundle(kCaBundle);
#else
  client.setInsecure();
  static bool warned = false;
  if (!warned) {
    logbuf::printf("%s", "[feed] WARNING: built without src/certs/ca_bundle.h, certificate not checked");
    warned = true;
  }
#endif
}

/** Extra request header; with one set the server certificate is checked. */
struct Header {
  const char* name = nullptr;
  String value;
};

/**
 * GET url into sink. With headers (access data) the server certificate is
 * checked against the built-in root certificates.
 */
// Rate-limit headers of the last response; only the worker task makes requests.
uint32_t s_retry_after_s = 0;  // Retry-After / X-Rate-Limit-Retry-After-Seconds, 0 = none
int32_t s_rate_remaining = -1;  // X-Rate-Limit-Remaining (OpenSky credits), -1 = none

bool httpGet(const String& url, PsramSink* sink, int* code_out, const Header& h1 = Header(),
             const Header& h2 = Header(), bool verify = false) {
  WiFiClientSecure client;
  secure(client, verify || h1.name != nullptr);
  HTTPClient http;
  http.setTimeout(cfg::kHttpTimeoutMs);
  http.setConnectTimeout(cfg::kHttpTimeoutMs);
  http.setUserAgent(kUserAgent);
  if (!http.begin(client, url)) {
    *code_out = -1;
    return false;
  }
  http.addHeader("Accept", "application/json");
  if (h1.name != nullptr) http.addHeader(h1.name, h1.value);
  if (h2.name != nullptr) http.addHeader(h2.name, h2.value);
  static const char* kRateHeaders[] = {"Retry-After", "X-Rate-Limit-Retry-After-Seconds",
                                       "X-Rate-Limit-Remaining"};
  http.collectHeaders(kRateHeaders, 3);
  const int code = http.GET();
  *code_out = code;
  // Seconds only; an HTTP date in Retry-After reads as 0 and the fixed pause applies.
  long retry = http.header("X-Rate-Limit-Retry-After-Seconds").toInt();
  if (retry <= 0) retry = http.header("Retry-After").toInt();
  s_retry_after_s = retry > 0 ? static_cast<uint32_t>(retry) : 0;
  const String rem = http.header("X-Rate-Limit-Remaining");
  s_rate_remaining = rem.length() ? static_cast<int32_t>(rem.toInt()) : -1;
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

  bool switched;
  {
    Lock l;
    switched = s_status.last_ok_ms == 0 || s_status.source != src;
  }
  if (switched) logbuf::printf("[feed] data from %s: %u aircraft", sourceName(src), total);

  Lock l;
  memcpy(s_list, staging, sizeof(Aircraft) * n);
  s_count = n;
  s_seq++;
  s_status.last_ok_ms = millis();
  s_status.fail_streak = 0;
  s_status.last_http_code = code;
  s_status.feed_total = total;
  s_status.source = src;
  if (s_rate_remaining >= 0) {
    s_status.credits_source = src;
    s_status.credits_left = s_rate_remaining;
  }
}

/**
 * adsb.fi and adsb.lol: both answer in the readsb format ({"ac": [...]}).
 * Returns the HTTP code; 200 = list published, < 0 = network/JSON error.
 */
int pollReadsb(Source src, const String& key = String()) {
  Query q;
  {
    Lock l;
    q = s_query;
  }
  if (!q.valid) return 0;

  float dist_nm = q.radius_km / kKmPerNm;
  if (dist_nm > kMaxQueryNm) dist_nm = kMaxQueryNm;
  if (dist_nm < 1) dist_nm = 1;

  String url;
  Header auth;
  if (src == Source::AdsbLol || src == Source::AirplanesLive) {  // /v2/point/{lat}/{lon}/{nm}
    url = src == Source::AdsbLol ? kLolBase : kAplBase;
    url += String(q.lat, 5) + "/" + String(q.lon, 5) + "/" + String(dist_nm, 1);
    if (src == Source::AirplanesLive) {
      auth.name = "X-API-Key";
      auth.value = key;
    }
  } else {  // /api/v3/lat/{lat}/lon/{lon}/dist/{nm}
    url = kAdsbBase;
    url += String(q.lat, 5);
    url += "/lon/";
    url += String(q.lon, 5);
    url += "/dist/";
    url += String(dist_nm, 1);
  }

  PsramSink body;
  int code = 0;
  if (!httpGet(url, &body, &code, auth)) {
    logbuf::printf("[%s] fetch failed (HTTP %d)\n", sourceName(src), code);
    return (code == 0 || code == 200) ? -1 : code;
  }

  JsonDocument filter;
  buildAdsbFilter(filter);
  JsonDocument doc(&s_json_alloc);
  const DeserializationError err = deserializeJson(doc, body.data(), body.length(),
                                                   DeserializationOption::Filter(filter));
  if (err || !doc["ac"].is<JsonArrayConst>()) {
    logbuf::printf("[%s] JSON error: %s\n", sourceName(src), err ? err.c_str() : "no \"ac\"");
    return -2;
  }

  Aircraft* staging = stagingBuffer();
  if (staging == nullptr) return -3;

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
    copyCallsign(a.callsign, sizeof(a.callsign), ac["flight"].as<const char*>());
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

  publish(staging, n, total, code, src);
  return code;
}

// ---------------------------------------------------------------------------
// OpenSky Network (anonymous REST API, last resort)

/**
 * OpenSky API client: exchange client ID and secret for an access token
 * (OAuth2 client credentials, valid about 30 minutes). Returns the HTTP code.
 */
int openSkyToken(const String& id, const String& secret) {
  if (s_osky_token.length() > 0 && static_cast<int32_t>(millis() - s_osky_token_until) < 0) {
    return 200;
  }
  s_osky_token = "";
  auto enc = [](const String& v) {
    String o;
    for (size_t i = 0; i < v.length(); ++i) {
      const char c = v[i];
      if (isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == '.' || c == '~') {
        o += c;
      } else {
        char b[4];
        snprintf(b, sizeof(b), "%%%02X", static_cast<unsigned char>(c));
        o += b;
      }
    }
    return o;
  };
  WiFiClientSecure client;
  secure(client, true);
  HTTPClient http;
  http.setTimeout(cfg::kHttpTimeoutMs);
  http.setConnectTimeout(cfg::kHttpTimeoutMs);
  http.setUserAgent(kUserAgent);
  if (!http.begin(client, kOpenSkyTokenUrl)) return -1;
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");
  const int code = http.POST("grant_type=client_credentials&client_id=" + enc(id) +
                             "&client_secret=" + enc(secret));
  if (code == HTTP_CODE_OK) {
    JsonDocument filter;
    filter["access_token"] = true;
    filter["expires_in"] = true;
    JsonDocument doc;
    if (!deserializeJson(doc, http.getString(), DeserializationOption::Filter(filter)) &&
        doc["access_token"].is<const char*>()) {
      s_osky_token = doc["access_token"].as<const char*>();
      const uint32_t life_s = doc["expires_in"] | 1800;
      s_osky_token_until = millis() + (life_s > 120 ? life_s - 60 : life_s / 2) * 1000UL;
    }
  }
  http.end();
  if (code != HTTP_CODE_OK) {
    logbuf::printf("[OpenSky] token request failed (HTTP %d)\n", code);
    return code > 0 ? code : -1;
  }
  return s_osky_token.length() > 0 ? 200 : -2;
}

/** Returns the HTTP code; 200 = list published. With an account the token is sent. */
int pollOpenSky(const Keys* acct = nullptr) {
  Header auth;
  if (acct != nullptr) {
    const int tc = openSkyToken(acct->osky_id, acct->osky_secret);
    if (tc != 200) return tc == 400 ? 401 : tc;  // 400/401 = wrong client ID or secret
    auth.name = "Authorization";
    auth.value = "Bearer " + s_osky_token;
  }
  Query q;
  {
    Lock l;
    q = s_query;
  }
  if (!q.valid) return 0;

  const float r = q.radius_km;
  const double dlat = r / 110.574;
  const double coslat = cos(q.lat * 3.14159265358979 / 180.0);
  const double dlon = r / (111.32 * (coslat < 0.05 ? 0.05 : coslat));
  String url = kOpenSkyBase;
  url += "lamin=" + String(std::max(-90.0, q.lat - dlat), 3);
  url += "&lomin=" + String(std::max(-180.0, q.lon - dlon), 3);
  url += "&lamax=" + String(std::min(90.0, q.lat + dlat), 3);
  url += "&lomax=" + String(std::min(180.0, q.lon + dlon), 3);

  PsramSink body;
  int code = 0;
  if (!httpGet(url, &body, &code, auth)) {
    logbuf::printf("[OpenSky] fetch failed (HTTP %d)\n", code);
    if (code == 401) s_osky_token = "";  // token expired early: fetch a new one next time
    return (code == 0 || code == 200) ? -1 : code;
  }
  JsonDocument doc(&s_json_alloc);
  const DeserializationError err = deserializeJson(doc, body.data(), body.length());
  if (err || !doc["time"].is<long>()) {
    logbuf::printf("[OpenSky] JSON error: %s\n", err ? err.c_str() : "no \"time\"");
    return -2;
  }
  const long t_now = doc["time"].as<long>();

  Aircraft* staging = stagingBuffer();
  if (staging == nullptr) return -3;
  int n = 0;
  uint16_t total = 0;
  // states: [icao24, callsign, country, time_position, last_contact, lon, lat,
  //          baro_altitude m, on_ground, velocity m/s, true_track, vertical_rate m/s,
  //          sensors, geo_altitude m, squawk, spi, position_source]
  for (JsonArrayConst s : doc["states"].as<JsonArrayConst>()) {  // null when empty
    ++total;
    if (n >= kStagingCap) break;
    if (!s[5].is<float>() || !s[6].is<float>()) continue;
    if (s[4].is<long>() && t_now - s[4].as<long>() > 60) continue;  // not heard for a while

    Aircraft a;
    a.lat = s[6].as<float>();
    a.lon = s[5].as<float>();
    copyStr(a.hex, sizeof(a.hex), s[0].as<const char*>());
    copyCallsign(a.callsign, sizeof(a.callsign), s[1].as<const char*>());
    copyStr(a.squawk, sizeof(a.squawk), s[14].as<const char*>());
    a.on_ground = s[8].as<bool>();
    JsonVariantConst alt = s[7].is<float>() ? s[7] : s[13];
    if (a.on_ground) {
      a.has_alt = true;
      a.alt_ft = 0;
    } else if (alt.is<float>()) {
      a.has_alt = true;
      a.alt_ft = static_cast<int32_t>(alt.as<float>() / 0.3048f);
    }
    if (q.alt_floor_ft > 0 && (a.on_ground || (a.has_alt && a.alt_ft < q.alt_floor_ft))) {
      continue;
    }
    if (s[9].is<float>()) a.gs_kt = s[9].as<float>() * 1.943844f;
    if (s[10].is<float>()) a.track_deg = s[10].as<float>();
    if (s[11].is<float>()) {
      a.vrate_fpm = static_cast<int16_t>(constrain(s[11].as<float>() * 196.85f, -32000.0f, 32000.0f));
      a.has_vrate = true;
    }
    // OpenSky positions can be several seconds old: move them to the answer time.
    if (s[3].is<long>() && a.gs_kt > 0) {
      const long age_s = std::min(30L, std::max(0L, t_now - s[3].as<long>()));
      const float d_km = a.gs_kt * kKmPerNm / 3600.0f * age_s;
      const float trk = a.track_deg * 3.14159265f / 180.0f;
      const float cl = std::max(0.05f, cosf(a.lat * 3.14159265f / 180.0f));
      a.lat += d_km * cosf(trk) / 110.574f;
      a.lon += d_km * sinf(trk) / (111.32f * cl);
    }
    geo::distanceBearing(q.lat, q.lon, a.lat, a.lon, &a.dist_km, &a.bearing_deg);
    if (a.dist_km > r) continue;  // box corners
    staging[n++] = a;
  }

  publish(staging, n, total, code, acct != nullptr ? Source::OpenSkyAcct : Source::OpenSky);
  return code;
}

uint32_t pollIntervalFor(Source s, uint32_t key_poll_ms) {
  switch (s) {
    case Source::Fr24: return key_poll_ms;
    case Source::AirplanesLive: return key_poll_ms;
    case Source::OpenSkyAcct: return std::max(key_poll_ms, cfg::kOpenSkyAcctMinPollMs);
    case Source::AdsbLol: return cfg::kLolPollIntervalMs;
    case Source::OpenSky: return cfg::kOpenSkyPollIntervalMs;
    default: return cfg::kAdsbPollIntervalMs;
  }
}

// ---------------------------------------------------------------------------
// Flightradar24 (official API, fr24api.flightradar24.com)

/** Returns the HTTP code; 200 = list published. */
int pollFr24(const String& token) {
  Header ver, auth;
  ver.name = "Accept-Version";
  ver.value = "v1";
  auth.name = "Authorization";
  auth.value = "Bearer " + token;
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
  if (!httpGet(url, &body, &code, auth, ver)) {
    logbuf::printf("[fr24] fetch failed (HTTP %d)\n", code);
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
    logbuf::printf("[fr24] JSON error: %s\n", err.c_str());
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
    copyCallsign(a.callsign, sizeof(a.callsign), f["callsign"].as<const char*>());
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

// ---------------------------------------------------------------------------
// Route services with a key (AirLabs, FlightAware, FR24), monthly counters,
// flash cache. Order as in FlightScnr: AirLabs -> FlightAware -> FR24 ->
// adsbdb -> airline from the callsign prefix (built-in table).

enum RouteSvc { kSvcAirLabs = 0, kSvcFa = 1, kSvcFr24 = 2 };
const char* const kSvcName[] = {"AirLabs", "FlightAware", "FR24"};

uint32_t currentMonth() {
  const time_t now = time(nullptr);
  if (now < 1600000000) return 0;
  struct tm t;
  gmtime_r(&now, &t);
  return (t.tm_year + 1900) * 100 + t.tm_mon + 1;
}

void loadUsage() {
  Preferences p;
  if (!p.begin("atmusage", true)) return;
  s_used_month = p.getUInt("month", 0);
  s_used[0] = p.getUShort("al", 0);
  s_used[1] = p.getUShort("fa", 0);
  s_used[2] = p.getUShort("fr", 0);
  p.end();
}

uint32_t s_route_block_until[3] = {0, 0, 0};  // millis(), 0 = free; only the worker task

/** After HTTP 429: pause the route service as long as it asks (default 10 min). */
void blockRoute(RouteSvc svc, int code) {
  if (code != 429) return;
  const uint32_t s = s_retry_after_s != 0 ? std::min<uint32_t>(s_retry_after_s + 1, 86400) : 600;
  s_route_block_until[svc] = millis() + s * 1000UL;
  if (s_route_block_until[svc] == 0) s_route_block_until[svc] = 1;
  logbuf::printf("[route] %s: HTTP 429, paused for %lu s", kSvcName[svc], static_cast<unsigned long>(s));
}

bool routeBlocked(RouteSvc svc) {
  uint32_t& until = s_route_block_until[svc];
  if (until != 0 && static_cast<int32_t>(millis() - until) >= 0) until = 0;
  return until != 0;
}

/** Counts one request of svc; false when this month's limit is reached or the service pauses. */
bool takeQuota(RouteSvc svc) {
  if (routeBlocked(svc)) return false;
  uint16_t used;
  {
    Lock l;
    const uint32_t m = currentMonth();
    if (m != 0 && m != s_used_month) {  // new month: counters start again
      s_used_month = m;
      s_used[0] = s_used[1] = s_used[2] = 0;
    }
    if (s_lim[svc] != 0 && s_used[svc] >= s_lim[svc]) return false;
    used = ++s_used[svc];
  }
  Preferences p;
  if (p.begin("atmusage", false)) {
    p.putUInt("month", s_used_month);
    p.putUShort(svc == kSvcAirLabs ? "al" : svc == kSvcFa ? "fa" : "fr", used);
    p.end();
  }
  return true;
}

/** Fills code (IATA if known) and city of an airport from an ICAO or IATA code. */
void setAirport(const char* raw, const char* city_hint, char* code, size_t code_len, char* city,
                size_t city_len) {
  char raw_copy[8], hint_copy[24];  // raw / city_hint may be code / city themselves
  copyStr(raw_copy, sizeof(raw_copy), raw);
  copyStr(hint_copy, sizeof(hint_copy), city_hint);
  copyStr(code, code_len, raw_copy);
  copyStr(city, city_len, hint_copy);
  char iata[4], tcity[24];
  if (code[0] && lookup::airport(code, iata, sizeof(iata), tcity, sizeof(tcity))) {
    copyStr(code, code_len, iata);
    if (city[0] == '\0') copyStr(city, city_len, tcity);
  }
}

void setAirlineIcao(RouteInfo* info, const char* icao) {
  if (info->airline[0] != '\0') return;
  const char* name = lookup::airlineByIcao(icao);
  if (name != nullptr) copyStr(info->airline, sizeof(info->airline), name);
}

bool complete(const RouteInfo& r) { return r.origin_code[0] && r.dest_code[0]; }

/** AirLabs: /flight (live), then /routes (schedule). Returns true when a route was found. */
bool routeAirLabs(const char* cs, const String& key, RouteInfo* info) {
  for (const char* base : {kAirLabsFlight, kAirLabsRoutes}) {
    if (!takeQuota(kSvcAirLabs)) return false;
    PsramSink body;
    int code = 0;
    if (!httpGet(String(base) + cs + "&api_key=" + key, &body, &code, Header(), Header(), true)) {
      logbuf::printf("[route] AirLabs HTTP %d\n", code);
      blockRoute(kSvcAirLabs, code);
      continue;
    }
    JsonDocument doc(&s_json_alloc);
    if (deserializeJson(doc, body.data(), body.length())) continue;
    JsonObjectConst r = doc["response"].is<JsonArrayConst>() ? doc["response"][0].as<JsonObjectConst>()
                                                              : doc["response"].as<JsonObjectConst>();
    if (r.isNull()) continue;
    const char* dep = r["dep_iata"] | r["dep_icao"].as<const char*>();
    const char* arr = r["arr_iata"] | r["arr_icao"].as<const char*>();
    setAirport(dep, r["dep_city"].as<const char*>(), info->origin_code, sizeof(info->origin_code),
               info->origin_city, sizeof(info->origin_city));
    setAirport(arr, r["arr_city"].as<const char*>(), info->dest_code, sizeof(info->dest_code),
               info->dest_city, sizeof(info->dest_city));
    setAirlineIcao(info, r["airline_icao"].as<const char*>());
    if (complete(*info)) return true;
  }
  return false;
}

/** FlightAware AeroAPI: search airborne flights by designator, else /flights/{ident}. */
bool routeFlightAware(const char* cs, const String& key, RouteInfo* info) {
  Header h;
  h.name = "x-apikey";
  h.value = key;
  const String urls[] = {String(kFaSearch) + cs,
                         String(kFaFlights) + cs + "?ident_type=designator&max_pages=1"};
  for (const String& url : urls) {
    if (!takeQuota(kSvcFa)) return false;
    PsramSink body;
    int code = 0;
    if (!httpGet(url, &body, &code, h)) {
      logbuf::printf("[route] FlightAware HTTP %d\n", code);
      blockRoute(kSvcFa, code);
      continue;
    }
    JsonDocument filter;
    JsonObject f = filter["flights"].add<JsonObject>();
    f["status"] = true;
    f["operator"] = true;
    for (const char* side : {"origin", "destination"}) {
      f[side]["code_iata"] = true;
      f[side]["code_icao"] = true;
      f[side]["city"] = true;
    }
    JsonDocument doc(&s_json_alloc);
    if (deserializeJson(doc, body.data(), body.length(), DeserializationOption::Filter(filter))) {
      continue;
    }
    JsonObjectConst pick;
    for (int pass = 0; pass < 2 && pick.isNull(); ++pass) {  // prefer flights en route
      for (JsonObjectConst fl : doc["flights"].as<JsonArrayConst>()) {
        const char* st = fl["status"] | "";
        const bool codes = !fl["origin"].isNull() && !fl["destination"].isNull();
        if (codes && (pass == 1 || strncasecmp(st, "En Route", 8) == 0)) {
          pick = fl;
          break;
        }
      }
    }
    if (pick.isNull()) continue;
    for (int side = 0; side < 2; ++side) {
      JsonObjectConst ap = pick[side == 0 ? "origin" : "destination"];
      const char* c = ap["code_iata"] | ap["code_icao"].as<const char*>();
      if (side == 0) {
        setAirport(c, ap["city"], info->origin_code, sizeof(info->origin_code), info->origin_city,
                   sizeof(info->origin_city));
      } else {
        setAirport(c, ap["city"], info->dest_code, sizeof(info->dest_code), info->dest_city,
                   sizeof(info->dest_city));
      }
    }
    setAirlineIcao(info, pick["operator"].as<const char*>());
    if (complete(*info)) return true;
  }
  return false;
}

/** Flightradar24 flight summary (light) of the last 12 hours. */
bool routeFr24(const char* cs, const String& token, RouteInfo* info) {
  const time_t now = time(nullptr);
  if (now < 1600000000) return false;  // needs the clock (NTP)
  if (!takeQuota(kSvcFr24)) return false;
  char from[24], to[24];
  struct tm t;
  time_t a = now - 12 * 3600, b = now + 2 * 3600;
  gmtime_r(&a, &t);
  strftime(from, sizeof(from), "%Y-%m-%dT%H:%M:%S", &t);
  gmtime_r(&b, &t);
  strftime(to, sizeof(to), "%Y-%m-%dT%H:%M:%S", &t);
  Header ver, auth;
  ver.name = "Accept-Version";
  ver.value = "v1";
  auth.name = "Authorization";
  auth.value = "Bearer " + token;
  PsramSink body;
  int code = 0;
  if (!httpGet(String(kFr24Summary) + cs + "&flight_datetime_from=" + from +
                   "&flight_datetime_to=" + to,
               &body, &code, auth, ver)) {
    logbuf::printf("[route] FR24 HTTP %d\n", code);
    blockRoute(kSvcFr24, code);
    return false;
  }
  JsonDocument doc(&s_json_alloc);
  if (deserializeJson(doc, body.data(), body.length())) return false;
  JsonObjectConst f = doc["data"][0];
  for (JsonObjectConst c : doc["data"].as<JsonArrayConst>()) {
    if (c["flight_ended"].is<bool>() && !c["flight_ended"].as<bool>()) {
      f = c;
      break;
    }
  }
  if (f.isNull()) return false;
  const char* dest = f["dest_icao_actual"] | "";
  if (dest[0] == '\0') dest = f["dest_icao"] | "";
  setAirport(f["orig_icao"], nullptr, info->origin_code, sizeof(info->origin_code),
             info->origin_city, sizeof(info->origin_city));
  setAirport(dest, nullptr, info->dest_code, sizeof(info->dest_code), info->dest_city,
             sizeof(info->dest_city));
  const char* al = f["painted_as"] | "";
  setAirlineIcao(info, al[0] ? al : f["operating_as"] | "");
  return complete(*info);
}

// --- flash cache: one line per route, "CS|ORIG|DEST|OCITY|DCITY|AIRLINE|epoch"

struct CachedRoute {
  RouteInfo info;
  uint32_t t;
};
CachedRoute* s_cache = nullptr;  // PSRAM
int s_cache_n = 0;
bool s_fs_ok = false;
constexpr char kCacheFile[] = "/routes.txt";

void cacheLine(File& f, const CachedRoute& c) {
  f.printf("%s|%s|%s|%s|%s|%s|%lu\n", c.info.callsign, c.info.origin_code, c.info.dest_code,
           c.info.origin_city, c.info.dest_city, c.info.airline, static_cast<unsigned long>(c.t));
}

void cacheLoad() {
  s_cache = static_cast<CachedRoute*>(psramAlloc(sizeof(CachedRoute) * cfg::kRouteFlashCacheSize));
  s_fs_ok = LittleFS.begin(true);  // formats the partition on first use
  if (!s_fs_ok || s_cache == nullptr) {
    logbuf::printf("%s", "[route] flash cache not available");
    return;
  }
  File f = LittleFS.open(kCacheFile, "r");
  if (!f) return;
  while (f.available() && s_cache_n < cfg::kRouteFlashCacheSize) {
    String line = f.readStringUntil('\n');
    char* parts[7];
    char buf[200];
    copyStr(buf, sizeof(buf), line.c_str());
    int n = 0;
    char* p = buf;
    parts[n++] = p;
    while (*p && n < 7) {
      if (*p == '|') {
        *p = '\0';
        parts[n++] = p + 1;
      }
      ++p;
    }
    if (n < 7) continue;
    CachedRoute& c = s_cache[s_cache_n];
    c.info = RouteInfo{};
    c.info.state = RouteInfo::State::Found;
    copyStr(c.info.callsign, sizeof(c.info.callsign), parts[0]);
    copyStr(c.info.origin_code, sizeof(c.info.origin_code), parts[1]);
    copyStr(c.info.dest_code, sizeof(c.info.dest_code), parts[2]);
    copyStr(c.info.origin_city, sizeof(c.info.origin_city), parts[3]);
    copyStr(c.info.dest_city, sizeof(c.info.dest_city), parts[4]);
    copyStr(c.info.airline, sizeof(c.info.airline), parts[5]);
    c.t = strtoul(parts[6], nullptr, 10);
    if (c.info.callsign[0] && complete(c.info)) ++s_cache_n;
  }
  f.close();
  logbuf::printf("[route] %d routes in the flash cache\n", s_cache_n);
}

bool cacheFind(const char* cs, RouteInfo* out) {
  const time_t now = time(nullptr);
  for (int i = s_cache_n - 1; i >= 0; --i) {  // newest last
    const CachedRoute& c = s_cache[i];
    if (strcmp(c.info.callsign, cs) != 0) continue;
    if (now > 1600000000 && c.t != 0 && static_cast<uint32_t>(now) - c.t > cfg::kRouteFlashMaxAgeS) {
      return false;  // old: look it up again
    }
    *out = c.info;
    return true;
  }
  return false;
}

void cacheStore(const RouteInfo& info) {
  if (!s_fs_ok || s_cache == nullptr || !complete(info)) return;
  const time_t now = time(nullptr);
  CachedRoute c{info, now > 1600000000 ? static_cast<uint32_t>(now) : 0};
  // drop an older entry of the same callsign
  for (int i = 0; i < s_cache_n; ++i) {
    if (strcmp(s_cache[i].info.callsign, info.callsign) == 0) {
      memmove(&s_cache[i], &s_cache[i + 1], sizeof(CachedRoute) * (s_cache_n - i - 1));
      --s_cache_n;
      break;
    }
  }
  bool rewrite = false;
  if (s_cache_n >= cfg::kRouteFlashCacheSize) {  // full: forget the oldest fifth
    const int drop = cfg::kRouteFlashCacheSize / 5;
    memmove(s_cache, s_cache + drop, sizeof(CachedRoute) * (s_cache_n - drop));
    s_cache_n -= drop;
    rewrite = true;
  }
  s_cache[s_cache_n++] = c;
  if (rewrite || s_cache_n == 1) {
    File f = LittleFS.open(kCacheFile, "w");
    if (!f) return;
    for (int i = 0; i < s_cache_n; ++i) cacheLine(f, s_cache[i]);
    f.close();
  } else {
    File f = LittleFS.open(kCacheFile, "a");
    if (!f) return;
    cacheLine(f, c);
    f.close();
  }
}

/** adsbdb.com (free). Returns the HTTP code; fills info when a route or airline is known. */
int routeAdsbDb(const char* callsign, RouteInfo* info) {
  String url = kAdsbDbBase;
  url += callsign;

  PsramSink body;
  int code = 0;
  const bool ok = httpGet(url, &body, &code);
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
        if (info->airline[0] == '\0') {
          copyStr(info->airline, sizeof(info->airline), route["airline"]["name"].as<const char*>());
        }
        if (!complete(*info)) {
          copyAirport(route["origin"].as<JsonObjectConst>(), info->origin_code,
                      sizeof(info->origin_code), info->origin_city, sizeof(info->origin_city));
          copyAirport(route["destination"].as<JsonObjectConst>(), info->dest_code,
                      sizeof(info->dest_code), info->dest_city, sizeof(info->dest_city));
        }
      }
    }
  }
  return code;
}

void lookupRoute(const char* callsign, bool by_hand) {
  RouteInfo info;
  copyStr(info.callsign, sizeof(info.callsign), callsign);
  bool retry = false;
  int code = 200;
  const char* src = "cache";

  if (!cacheFind(callsign, &info)) {
    info = RouteInfo{};
    copyStr(info.callsign, sizeof(info.callsign), callsign);
    src = nullptr;
    if (by_hand) {
      String al, fa, fr;
      {
        Lock l;
        al = s_airlabs_key;
        fa = s_fa_key;
        fr = s_fr24_token;
      }
      if (al.length() && routeAirLabs(callsign, al, &info)) src = kSvcName[kSvcAirLabs];
      if (!src && fa.length() && routeFlightAware(callsign, fa, &info)) src = kSvcName[kSvcFa];
      if (!src && fr.length() && routeFr24(callsign, fr, &info)) src = kSvcName[kSvcFr24];
    }
    if (src == nullptr) {
      code = routeAdsbDb(callsign, &info);
      if (code == 200 || code == 404) {
        src = "adsbdb";
      } else {
        retry = true;  // network / server problem: try again later
      }
    }
    // Built-in tables: cities and IATA codes, airline from the callsign prefix.
    setAirport(info.origin_code, info.origin_city, info.origin_code, sizeof(info.origin_code),
               info.origin_city, sizeof(info.origin_city));
    setAirport(info.dest_code, info.dest_city, info.dest_code, sizeof(info.dest_code),
               info.dest_city, sizeof(info.dest_city));
    if (info.airline[0] == '\0') {
      const char* name = lookup::airlineForCallsign(callsign);
      if (name != nullptr) copyStr(info.airline, sizeof(info.airline), name);
    }
    if (complete(info)) cacheStore(info);
  }
  info.state = (complete(info) || info.airline[0]) ? RouteInfo::State::Found
                                                    : RouteInfo::State::NotFound;

  Lock l;
  RouteSlot* slot = findRouteLocked(callsign);
  if (slot == nullptr) return;  // evicted meanwhile
  slot->info = info;
  slot->paid_tried = slot->paid_tried || by_hand;
  slot->retry_after_ms = retry ? millis() + kRouteRetryMs : 0;
  logbuf::printf("[route] %s -> %s %s-%s (%s, HTTP %d)\n", callsign,
                complete(info) ? "found" : "none", info.origin_code, info.dest_code,
                src ? src : "-", code);
}

bool nextPendingRoute(char* out, size_t out_len, bool* by_hand) {
  Lock l;
  for (auto& slot : s_routes) {
    if (slot.info.state == RouteInfo::State::Pending) {
      copyStr(out, out_len, slot.info.callsign);
      *by_hand = slot.by_hand;
      return true;
    }
  }
  return false;
}

// ---------------------------------------------------------------------------

/**
 * Failover: use the first source in kOrder that is not blocked. A source is
 * blocked after two failures in a row, at once after an HTTP 4xx answer; when
 * the block ends it is tried again, so the device returns to the preferred
 * source by itself.
 */
void pollSources(const Keys& keys) {
  const uint32_t now = millis();
  Source src = Source::AdsbFi;
  bool found = false;
  {
    Lock l;
    for (Source s : kOrder) {
      if (!keys.has(s)) continue;
      SourceState& st = s_src[static_cast<int>(s)];
      if (st.blocked_until != 0 && static_cast<int32_t>(now - st.blocked_until) >= 0) {
        st.blocked_until = 0;
        st.fails = 0;
        logbuf::printf("[feed] trying %s again\n", sourceName(s));
      }
      if (st.blocked_until == 0) {
        src = s;
        found = true;
        break;
      }
    }
  }
  if (!found) return;  // all blocked: keep the last list until a block ends

  SourceState& st = s_src[static_cast<int>(src)];
  const uint32_t interval = pollIntervalFor(src, keys.poll_ms);
  if (st.last_poll_ms != 0 && now - st.last_poll_ms < interval) return;
  st.last_poll_ms = now == 0 ? 1 : now;

  int code;
  switch (src) {
    case Source::Fr24: code = pollFr24(keys.fr24); break;
    case Source::AirplanesLive: code = pollReadsb(src, keys.apl); break;
    case Source::OpenSkyAcct: code = pollOpenSky(&keys); break;
    case Source::OpenSky: code = pollOpenSky(); break;
    default: code = pollReadsb(src); break;
  }
  if (code == 0) return;  // no location yet

  Lock l;
  if (code == 200) {
    st.fails = 0;
    s_status.poll_interval_ms = interval;
    if (isKeyed(src) && s_status.key_error_source == src) s_status.key_error = 0;
    return;
  }
  s_status.fail_streak++;
  s_status.last_http_code = code;
  if (isKeyed(src)) {
    s_status.key_error_source = src;
    s_status.key_error = code;
  }
  st.fails++;
  uint32_t block_ms = 0;
  if (code == 429 && s_retry_after_s != 0) {
    // The service says how long to wait: that long plus a second, 10 s to 24 h.
    block_ms = std::min<uint32_t>(std::max<uint32_t>(s_retry_after_s + 1, 10), 86400) * 1000UL;
  } else if (code == 429) {
    block_ms = src == Source::OpenSky ? cfg::kOpenSkyLimitMs : cfg::kSourceLimitMs;
  } else if (isKeyed(src) && (code == 401 || code == 402 || code == 403)) {
    block_ms = cfg::kFr24BlockMs;  // invalid access data or no credits left
  } else if ((code >= 400 && code < 500) || st.fails >= 2) {
    block_ms = cfg::kSourceRetryMs;
  }
  if (block_ms != 0) {
    st.blocked_until = millis() + block_ms;
    if (st.blocked_until == 0) st.blocked_until = 1;
    if (block_ms < 120000) {
      logbuf::printf("[feed] %s: HTTP %d, skipped for %lu s", sourceName(src), code,
                     static_cast<unsigned long>(block_ms / 1000));
    } else {
      logbuf::printf("[feed] %s: HTTP %d, skipped for %lu min%s", sourceName(src), code,
                     static_cast<unsigned long>(block_ms / 60000),
                     code == 429 && s_retry_after_s ? " (Retry-After)" : "");
    }
  }
}

void workerTask(void*) {
  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }
    Keys keys;
    {
      Lock l;
      keys.fr24 = s_fr24_token;
      keys.apl = s_apl_key;
      keys.osky_id = s_osky_id;
      keys.osky_secret = s_osky_secret;
      keys.poll_ms = s_key_poll_ms;
      keys.fr24_positions = s_fr24_positions;
    }
    pollSources(keys);

    char cs[9];
    bool by_hand = false;
    if (nextPendingRoute(cs, sizeof(cs), &by_hand)) {
      lookupRoute(cs, by_hand);
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

}  // namespace

void begin() {
  s_mutex = xSemaphoreCreateMutex();
  s_list = static_cast<Aircraft*>(psramAlloc(sizeof(Aircraft) * cfg::kMaxAircraft));
  loadUsage();
  cacheLoad();
  xTaskCreatePinnedToCore(workerTask, "feed", 12288, nullptr, 1, nullptr, 0);
}

void setCredentials(const Credentials& c) {
  auto take = [](String& dst, const char* v) {
    String n = v != nullptr ? v : "";
    n.trim();
    const bool changed = n != dst;
    dst = n;
    return changed;
  };
  Lock l;
  // Changed access data: forget pauses and errors of that service.
  if (take(s_fr24_token, c.fr24_token)) s_src[static_cast<int>(Source::Fr24)] = SourceState{};
  if (take(s_apl_key, c.apl_key)) s_src[static_cast<int>(Source::AirplanesLive)] = SourceState{};
  const bool id_changed = take(s_osky_id, c.osky_id);
  if (take(s_osky_secret, c.osky_secret) || id_changed) {
    s_src[static_cast<int>(Source::OpenSkyAcct)] = SourceState{};
    s_osky_token_until = millis();  // new token on the next request
  }
  s_key_poll_ms = c.poll_ms;
  s_status.key_error = 0;
  if (s_fr24_positions != c.fr24_positions) s_src[static_cast<int>(Source::Fr24)] = SourceState{};
  s_fr24_positions = c.fr24_positions;
  take(s_airlabs_key, c.airlabs_key);
  take(s_fa_key, c.fa_key);
  s_lim[kSvcAirLabs] = c.lim_airlabs;
  s_lim[kSvcFa] = c.lim_fa;
  s_lim[kSvcFr24] = c.lim_fr24;
}

const char* sourceName(Source s) {
  switch (s) {
    case Source::Fr24: return "FR24";
    case Source::AdsbLol: return "adsb.lol";
    case Source::OpenSky: return "OpenSky";
    case Source::OpenSkyAcct: return "OpenSky";
    case Source::AirplanesLive: return "airplanes.live";
    default: return "adsb.fi";
  }
}

const char* sourceTag(Source s) {
  switch (s) {
    case Source::Fr24: return "FR24";
    case Source::AirplanesLive: return "APL";
    case Source::OpenSkyAcct: return "OSKY";
    default: return sourceName(s);
  }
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

void routeUsage(uint16_t* airlabs, uint16_t* fa, uint16_t* fr24) {
  if (s_mutex == nullptr) loadUsage();  // portal is filled before begin()
  struct MaybeLock {
    bool on = s_mutex != nullptr;
    MaybeLock() { if (on) xSemaphoreTake(s_mutex, portMAX_DELAY); }
    ~MaybeLock() { if (on) xSemaphoreGive(s_mutex); }
  } l;
  const uint32_t m = currentMonth();
  const bool same = m == 0 || m == s_used_month;
  *airlabs = same ? s_used[0] : 0;
  *fa = same ? s_used[1] : 0;
  *fr24 = same ? s_used[2] : 0;
}

void requestRoute(const char* callsign, bool by_hand) {
  if (callsign == nullptr || callsign[0] == '\0') return;
  Lock l;
  const uint32_t now = millis();
  RouteSlot* slot = findRouteLocked(callsign);
  if (slot != nullptr) {
    slot->used_ms = now;
    // Chosen by hand now, but so far only the free sources were asked and
    // they had no route: ask the route services once.
    if (by_hand && !slot->paid_tried && slot->info.state != RouteInfo::State::Pending &&
        !(slot->info.origin_code[0] && slot->info.dest_code[0])) {
      slot->by_hand = true;
      slot->info.state = RouteInfo::State::Pending;
      return;
    }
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
  victim->by_hand = by_hand;
}

RouteInfo route(const char* callsign) {
  Lock l;
  RouteSlot* slot = callsign != nullptr ? findRouteLocked(callsign) : nullptr;
  return slot != nullptr ? slot->info : RouteInfo{};
}

}  // namespace feed
