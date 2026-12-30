/**
 * Air Traffic Monitor — live ADS-B radar for the LilyGO T-Display-S3.
 *
 * Left half: sweeping radar scope around a fixed position.
 * Right half: callsign, airline, route and flight data of the selected aircraft.
 *
 * Buttons (landscape, both on the short edge next to USB-C):
 *   BOOT (GPIO0)  short: next aircraft          long (1 s): auto-cycle on/off
 *   KEY  (GPIO14) short: next range preset      long (3 s): light / dark
 *                 twice quickly: light / dark
 *                                               keep holding (8 s): setup portal (Wi-Fi + settings)
 *
 * Touch build (T-Display-S3 Touch, -D ATM_TOUCH=1), buttons keep working:
 *   tap an aircraft: select it    tap the info pane: next aircraft
 *   tap the range (top left): next range preset    hold 1 s: auto-cycle on/off
 *   double tap anywhere: light / dark
 *
 * Inspired by FlightScnr (https://github.com/yashmulgaonkar/FlightScnr).
 */
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>

#include <algorithm>

#include "lookup.h"
#include <cmath>
#include <ctime>

#include "button.h"
#include "config.h"
#include "feed.h"
#include "logbuf.h"
#include "names.h"
#include "model.h"
#include "settings.h"
#if ATM_TOUCH
#include "touch.h"
#endif
#include "ui.h"
#include "webpage.h"
#include "wifinets.h"

namespace {

// ---------------------------------------------------------------------------
// Display: ST7789 on the 8-bit parallel bus, drawn through a PSRAM canvas so
// every frame is pushed in one flicker-free blit.

class PsramCanvas : public Arduino_Canvas {
 public:
  using Arduino_Canvas::Arduino_Canvas;
  bool begin(int32_t speed = GFX_NOT_DEFINED) override {
    if (_framebuffer == nullptr) {
      _framebuffer = static_cast<uint16_t*>(heap_caps_aligned_alloc(
          16, static_cast<size_t>(_width) * _height * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    }
    return Arduino_Canvas::begin(speed);
  }
};

Arduino_DataBus* g_bus = nullptr;
Arduino_GFX* g_panel = nullptr;
PsramCanvas* g_canvas = nullptr;

void applyBrightness() { analogWrite(cfg::kPinBacklight, settings::get().brightness); }

void applyRotation() {
  g_panel->setRotation(settings::get().flip ? 3 : 1);
#if ATM_TOUCH
  touch::setFlipped(settings::get().flip);
#endif
}

// ---------------------------------------------------------------------------
// Colour scheme

bool g_light = false;          // scheme currently drawn
uint32_t g_last_theme_ms = 0;  // last automatic check
uint32_t g_last_lan_try_ms = 0;  // last attempt to start the settings in the home network

/** Sun elevation in degrees at a UTC time and position (NOAA low-precision formulas). */
float sunElevationDeg(time_t t, double lat, double lon) {
  constexpr double k = M_PI / 180.0;
  const double d = (static_cast<double>(t) - 946728000.0) / 86400.0;  // days since J2000.0
  const double g = (357.529 + 0.98560028 * d) * k;                    // mean anomaly
  const double q = 280.459 + 0.98564736 * d;                          // mean longitude
  const double l = (q + 1.915 * sin(g) + 0.020 * sin(2 * g)) * k;    // ecliptic longitude
  const double e = (23.439 - 0.00000036 * d) * k;                     // obliquity
  const double ra = atan2(cos(e) * sin(l), cos(l));
  const double dec = asin(sin(e) * sin(l));
  const double gmst = fmod(18.697374558 + 24.06570982441908 * d, 24.0) * 15.0 * k;
  const double ha = gmst + lon * k - ra;
  const double el = asin(sin(lat * k) * sin(dec) + cos(lat * k) * cos(dec) * cos(ha));
  return static_cast<float>(el / k);
}

/** Light or dark according to the setting; Auto follows the sun (dark until the clock is set). */
bool wantLight() {
  const Settings& s = settings::get();
  if (s.theme != Theme::Auto) return s.theme == Theme::Light;
  const time_t now = time(nullptr);
  if (now < 1700000000) return false;  // no NTP time yet
  const float el = sunElevationDeg(now, s.lat, s.lon);
  return g_light ? el > -4.0f : el > -2.0f;  // a little hysteresis around civil dusk
}

void applyTheme() {
  g_light = wantLight();
  ui::setTheme(g_light);
}

void displayInit() {
  g_bus = new Arduino_ESP32PAR8Q(cfg::kPinLcdDc, cfg::kPinLcdCs, cfg::kPinLcdWr, cfg::kPinLcdRd,
                                 cfg::kPinLcdD0, cfg::kPinLcdD1, cfg::kPinLcdD2, cfg::kPinLcdD3,
                                 cfg::kPinLcdD4, cfg::kPinLcdD5, cfg::kPinLcdD6, cfg::kPinLcdD7);
  g_panel = new Arduino_ST7789(g_bus, cfg::kPinLcdRst, 1 /* landscape */, true /* IPS */,
                               cfg::kPanelNativeW, cfg::kPanelNativeH, cfg::kPanelColOffset, 0,
                               cfg::kPanelColOffset, 0);
  g_canvas = new PsramCanvas(cfg::kScreenW, cfg::kScreenH, g_panel);
  if (!g_canvas->begin()) {
    Serial.println("Display init failed (canvas allocation?)");
  }
  applyRotation();
  g_canvas->fillScreen(0);
  g_canvas->flush();
  pinMode(cfg::kPinBacklight, OUTPUT);
  applyBrightness();
}

void showMessage(const char* title, const char* l1, const char* l2 = nullptr,
                 const char* l3 = nullptr, const char* l4 = nullptr, const char* l5 = nullptr) {
  ui::drawMessage(g_canvas, title, l1, l2, l3, l4, l5);
  g_canvas->flush();
}

// ---------------------------------------------------------------------------
// State

Button g_btn_a(cfg::kPinButtonA, 1000);
Button g_btn_b(cfg::kPinButtonB, 3000, 8000, 300);

Aircraft* g_list = nullptr;  // PSRAM
Aircraft* g_view = nullptr;  // PSRAM: g_list moved along track to "now" (dead reckoning)
int g_count = 0;
uint32_t g_seq = 0;
uint32_t g_snapshot_ms = 0;  // when g_list arrived

char g_selected_hex[7] = "";
int g_selected = -1;
uint32_t g_last_manual_ms = 0;
uint32_t g_last_cycle_ms = 0;

Trail* g_trails = nullptr;  // PSRAM, parallel to nothing; looked up by hex
int g_trail_count = 0;

uint32_t g_last_frame_ms = 0;
uint32_t g_last_route_req_ms = 0;

float currentRangeKm() {
  const Settings& s = settings::get();
  return rangeKm(s.units, s.range_idx);
}

void pushQuery() {
  const Settings& s = settings::get();
  // Fetch a bit beyond the outer ring so traffic shows up on the rim before entering.
  feed::setQuery(s.lat, s.lon, currentRangeKm() * 1.5f + 2.0f, s.alt_floor_ft);
  feed::Credentials c;
  c.fr24_token = s.fr24_key;
  c.apl_key = s.apl_key;
  c.osky_id = s.osky_id;
  c.osky_secret = s.osky_secret;
  c.poll_ms = s.fr24_poll_s * 1000UL;
  c.fr24_positions = s.fr24_positions;
  c.airlabs_key = s.airlabs_key;
  c.fa_key = s.fa_key;
  c.lim_airlabs = s.lim_airlabs;
  c.lim_fa = s.lim_fa;
  c.lim_fr24 = s.lim_fr24;
  feed::setCredentials(c);
}

// ---------------------------------------------------------------------------
// Selection

bool inRange(int i) { return g_list[i].dist_km <= currentRangeKm(); }

void select(int i) {
  g_selected = i;
  if (i >= 0 && i < g_count) {
    snprintf(g_selected_hex, sizeof(g_selected_hex), "%s", g_list[i].hex);
    g_last_route_req_ms = 0;  // request route right away
  } else {
    g_selected_hex[0] = '\0';
  }
}

/** Step to the next aircraft (by distance), preferring those inside the scope. */
void selectNext() {
  if (g_count == 0) {
    select(-1);
    return;
  }
  const bool any_in_range = ui::countInRange(g_list, g_count, currentRangeKm()) > 0;
  for (int step = 1; step <= g_count; ++step) {
    const int i = (g_selected + step + g_count) % g_count;
    if (!any_in_range || inRange(i)) {
      select(i);
      return;
    }
  }
}

void reselectAfterUpdate() {
  int found = -1;
  if (g_selected_hex[0] != '\0') {
    for (int i = 0; i < g_count; ++i) {
      if (strcmp(g_list[i].hex, g_selected_hex) == 0) {
        found = i;
        break;
      }
    }
  }
  if (found >= 0) {
    g_selected = found;
    return;
  }
  // Selected aircraft left the area (or none yet): pick the nearest one.
  select(g_count > 0 ? 0 : -1);
}

// ---------------------------------------------------------------------------
// Trails

int* g_trail_of = nullptr;  // PSRAM: g_trail_of[i] = trail index of g_list[i], -1 = none

/** Trail (and paint state) of aircraft i, created on first use. */
Trail* trailOf(int i, uint32_t now) {
  int k = g_trail_of[i];
  if (k < 0) {
    if (g_trail_count >= cfg::kMaxAircraft) return nullptr;
    k = g_trail_count++;
    g_trails[k] = Trail{};
    snprintf(g_trails[k].hex, sizeof(g_trails[k].hex), "%s", g_list[i].hex);
    g_trail_of[i] = k;
  }
  g_trails[k].seen_ms = now;
  return &g_trails[k];
}

/** After new data: drop trails of aircraft gone for a minute, re-link the rest by hex. */
void relinkTrails(uint32_t now) {
  for (int k = 0; k < g_trail_count;) {
    if (now - g_trails[k].seen_ms > 60000) {
      g_trails[k] = g_trails[--g_trail_count];
    } else {
      ++k;
    }
  }
  for (int i = 0; i < g_count; ++i) {
    g_trail_of[i] = -1;
    for (int k = 0; k < g_trail_count; ++k) {
      if (strcmp(g_trails[k].hex, g_list[i].hex) == 0) {
        g_trail_of[i] = k;
        Trail& t = g_trails[k];
        t.seen_ms = now;
        if (t.live_tail) {
          // Smooth mode: the new report rarely matches where the aircraft was drawn.
          // Keep the difference and let it fade out, so the symbol glides over.
          const float b = g_list[i].bearing_deg * 3.14159265f / 180.0f;
          t.off_east_km = t.tail_east_km - g_list[i].dist_km * sinf(b);
          t.off_north_km = t.tail_north_km - g_list[i].dist_km * cosf(b);
          if (t.off_east_km * t.off_east_km + t.off_north_km * t.off_north_km > 9.0f) {
            t.off_east_km = t.off_north_km = 0;  // more than 3 km: a real jump, show it
          }
          t.off_ms = now;
        }
        break;
      }
    }
  }
}

/** Show the aircraft at position v from now on and add that point to its trail. */
void paint(Trail* t, const Aircraft& v, uint32_t now) {
  t->painted = true;
  t->paint_dist_km = v.dist_km;
  t->paint_bearing_deg = v.bearing_deg;
  t->paint_track_deg = v.track_deg;
  const float b = v.bearing_deg * 3.14159265f / 180.0f;
  const float east = v.dist_km * sinf(b), north = v.dist_km * cosf(b);
  if (t->count > 0) {
    const float de = east - t->east_km[t->count - 1];
    const float dn = north - t->north_km[t->count - 1];
    if (de * de + dn * dn < 0.15f * 0.15f) return;  // hardly moved
  }
  if (t->count == cfg::kTrailPoints) {
    memmove(t->east_km, t->east_km + 1, sizeof(float) * (cfg::kTrailPoints - 1));
    memmove(t->north_km, t->north_km + 1, sizeof(float) * (cfg::kTrailPoints - 1));
    memmove(t->t_ms, t->t_ms + 1, sizeof(uint32_t) * (cfg::kTrailPoints - 1));
    t->count--;
  }
  t->east_km[t->count] = east;
  t->north_km[t->count] = north;
  t->t_ms[t->count] = now;
  t->count++;
}

void clearTraffic() {
  g_trail_count = 0;
  g_count = 0;
  select(-1);
}

// ---------------------------------------------------------------------------
// Wi-Fi + setup portal (WiFiManager)

WiFiManager g_wm;
const String kPortalApLine = String("*") + cfg::kPortalApName;


bool g_net_added = false;      // network saved in the setup Wi-Fi: leave it and join
bool g_reconnect = false;      // "reconnect" on the page in the home network
bool g_apply_pending = false;  // settings saved from the web page: apply in loop()
bool g_feed_started = false;   // feed::status() needs feed::begin() first

/** Password of the setup Wi-Fi, or nullptr for an open network. */
const char* apPass() {
  const char* p = settings::get().ap_pass;
  return strlen(p) >= 8 ? p : nullptr;
}

/** Setup screen. With a password it is shown on the display: whoever can see the device
 *  can join, but nobody else in radio range (and a forgotten password is no dead end). */
void showPortalMessage(const char* title) {
  String pw;
  if (apPass() != nullptr) pw = String(ui::tr("Passwort: ", "Password: ")) + apPass();
  showMessage(title, ui::tr("Mit WLAN verbinden:", "Join Wi-Fi network:"), kPortalApLine.c_str(),
              pw.length() ? pw.c_str() : ui::tr("Dann im Browser:", "Then open in browser:"),
              pw.length() ? ui::tr("Dann im Browser:", "Then open in browser:") : "*192.168.4.1",
              pw.length() ? "*192.168.4.1" : nullptr);
}

// ---------------------------------------------------------------------------
// Web page (web/index.html, packed into webpage.h by tools/gen_webpage.py) and
// its JSON interface. Served in the setup Wi-Fi and, if enabled, in the home
// network. Access data is never sent back: only whether something is stored.

bool inSetupAp() { return (WiFi.getMode() & WIFI_AP) != 0; }

void sendJson(const JsonDocument& doc) {
  String out;
  serializeJson(doc, out);
  g_wm.server->sendHeader("Cache-Control", "no-store");
  g_wm.server->send(200, "application/json", out);
}

void sendConfig() {
  const Settings& s = settings::get();
  JsonDocument d;
  d["lang"] = s.lang == Lang::En ? "en" : "de";
  d["lat"] = s.lat;
  d["lon"] = s.lon;
  d["units"] = static_cast<int>(s.units);
  d["theme"] = static_cast<int>(s.theme);
  d["motion"] = static_cast<int>(s.motion);
  d["flip"] = s.flip;
  d["cycle"] = s.auto_cycle;
  d["lanweb"] = s.lan_portal;
  d["bright"] = s.brightness;
  d["floor"] = s.alt_floor_ft;
  d["fr24pos"] = s.fr24_positions;
  d["poll"] = s.fr24_poll_s;
  d["limal"] = s.lim_airlabs;
  d["limfa"] = s.lim_fa;
  d["limfr"] = s.lim_fr24;
  uint16_t used[3];
  feed::routeUsage(&used[0], &used[1], &used[2]);
  JsonArray u = d["used"].to<JsonArray>();
  for (uint16_t n : used) u.add(n);
  JsonObject k = d["keys"].to<JsonObject>();
  k["fr24"] = s.fr24_key[0] != 0;
  k["apl"] = s.apl_key[0] != 0;
  k["oskyid"] = s.osky_id[0] != 0;
  k["oskysec"] = s.osky_secret[0] != 0;
  k["al"] = s.airlabs_key[0] != 0;
  k["fa"] = s.fa_key[0] != 0;
  k["appw"] = s.ap_pass[0] != 0;
  JsonArray nl = d["nets"].to<JsonArray>();  // names only, never passwords
  for (int i = 0; i < nets::count(); ++i) nl.add(nets::ssid(i));
  d["ap"] = inSetupAp();
  sendJson(d);
}

/** POST /api/config: only the fields sent are changed, with the same limits as on the device. */
void handleConfigPost() {
  WebServer& w = *g_wm.server;
  Settings& s = settings::get();
  auto has = [&](const char* n) { return w.hasArg(n); };
  auto num = [&](const char* n, long lo, long hi) { return constrain(w.arg(n).toInt(), lo, hi); };
  if (has("lat") && has("lon")) {
    const double lat = w.arg("lat").toDouble(), lon = w.arg("lon").toDouble();
    if (lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180 && (lat != 0 || lon != 0)) {
      s.lat = lat;
      s.lon = lon;
    }
  }
  if (has("lang")) s.lang = w.arg("lang") == "en" ? Lang::En : Lang::De;
  if (has("units")) s.units = num("units", 0, 1) == 1 ? Units::Aviation : Units::Metric;
  if (has("theme")) s.theme = static_cast<Theme>(num("theme", 0, 2));
  if (has("motion")) s.motion = num("motion", 0, 1) == 1 ? Motion::Smooth : Motion::Radar;
  if (has("flip")) s.flip = num("flip", 0, 1) == 1;
  if (has("cycle")) s.auto_cycle = num("cycle", 0, 1) == 1;
  if (has("lanweb")) s.lan_portal = num("lanweb", 0, 1) == 1;
  if (has("fr24pos")) s.fr24_positions = num("fr24pos", 0, 1) == 1;
  if (has("bright")) s.brightness = static_cast<uint8_t>(num("bright", 10, 255));
  if (has("floor")) s.alt_floor_ft = num("floor", 0, 60000);
  if (has("poll")) s.fr24_poll_s = static_cast<uint16_t>(num("poll", cfg::kFr24MinPollS, 3600));
  if (has("limal")) s.lim_airlabs = static_cast<uint16_t>(num("limal", 0, 60000));
  if (has("limfa")) s.lim_fa = static_cast<uint16_t>(num("limfa", 0, 60000));
  if (has("limfr")) s.lim_fr24 = static_cast<uint16_t>(num("limfr", 0, 60000));
  // access data: "-" deletes, anything else replaces; never sent back or logged
  struct Key { const char* arg; char* dst; size_t size; };
  const Key keys[] = {{"fr24key", s.fr24_key, sizeof(s.fr24_key)},
                      {"aplkey", s.apl_key, sizeof(s.apl_key)},
                      {"oskyidkey", s.osky_id, sizeof(s.osky_id)},
                      {"oskyseckey", s.osky_secret, sizeof(s.osky_secret)},
                      {"alkey", s.airlabs_key, sizeof(s.airlabs_key)},
                      {"fakey", s.fa_key, sizeof(s.fa_key)},
                      {"appwkey", s.ap_pass, sizeof(s.ap_pass)}};
  for (const Key& k : keys) {
    if (!has(k.arg)) continue;
    String v = w.arg(k.arg);
    v.trim();
    if (v == "-") {
      k.dst[0] = '\0';
    } else if (k.dst == s.ap_pass && (v.length() < 8 || v.length() > 63)) {
      continue;  // WPA2 needs 8 to 63 characters; the page checks this before sending
    } else if (v.length() > 0) {
      snprintf(k.dst, k.size, "%s", v.c_str());
    }
  }
  settings::save();
  ui::setLanguage(s.lang);
  g_apply_pending = true;
  logbuf::printf("Settings saved: %.5f %.5f units=%d flip=%d lang=%d", s.lat, s.lon,
                 static_cast<int>(s.units), s.flip, static_cast<int>(s.lang));
  sendConfig();
}

void handleStatus() {
  const Settings& s = settings::get();
  const uint32_t now = millis();
  JsonDocument d;
  if (g_feed_started) {
    const feed::Status st = feed::status();
    d["src"] = feed::sourceName(st.source);
    d["age"] = st.last_ok_ms ? static_cast<long>((now - st.last_ok_ms) / 1000) : -1L;
    d["total"] = st.feed_total;
    d["poll"] = st.poll_interval_ms / 1000;
    d["fail"] = st.fail_streak;
    d["http"] = st.last_http_code;
    d["kerr"] = st.key_error;
    d["kerr_src"] = feed::sourceName(st.key_error_source);
    d["cr"] = st.credits_left;
    d["cr_src"] = feed::sourceName(st.credits_source);
  } else {
    d["src"] = "";
    d["age"] = -1;
    d["total"] = 0;
    d["poll"] = 0;
    d["fail"] = 0;
    d["cr"] = -1;
  }
  d["shown"] = g_count;
  d["v"] = FIRMWARE_VERSION;
  uint16_t used[3];
  feed::routeUsage(&used[0], &used[1], &used[2]);
  const bool have[3] = {s.airlabs_key[0] != 0, s.fa_key[0] != 0, s.fr24_key[0] != 0};
  const uint16_t lim[3] = {s.lim_airlabs, s.lim_fa, s.lim_fr24};
  JsonArray u = d["used"].to<JsonArray>(), h = d["have"].to<JsonArray>(), l = d["lim"].to<JsonArray>();
  for (int i = 0; i < 3; ++i) {
    u.add(used[i]);
    h.add(have[i]);
    l.add(lim[i]);
  }
  d["ap"] = inSetupAp();
  d["ssid"] = WiFi.SSID();
  d["rssi"] = WiFi.RSSI();
  d["ip"] = inSetupAp() && WiFi.status() != WL_CONNECTED ? WiFi.softAPIP().toString()
                                                         : WiFi.localIP().toString();
  d["host"] = names::host() + ".local";
  d["base"] = names::base();
  const String boards = names::json();
  d["boards"] = serialized(boards.substring(boards.indexOf('[')));  // the others with this name
  d["up"] = now / 1000;
  d["heap"] = ESP.getFreeHeap() / 1024;
  d["psram"] = ESP.getFreePsram() / 1024;
  sendJson(d);
}

void handleLogText() {
  String out;
  out.reserve(12000);
  logbuf::forEach([](const char* line, void* ctx) {
    String& o = *static_cast<String*>(ctx);
    o += line;
    o += '\n';
  }, &out);
  g_wm.server->sendHeader("Cache-Control", "no-store");
  g_wm.server->send(200, "text/plain; charset=utf-8", out);
}

/**
 * GET /api/screen: the display picture as run-length pairs. Header: width,
 * height (uint16 LE); then pairs count, colour (uint16 LE each, RGB565).
 */
void handleScreen() {
  static uint8_t* buf = nullptr;
  const size_t px = static_cast<size_t>(cfg::kScreenW) * cfg::kScreenH;
  const size_t cap = 4 + px * 4;
  if (buf == nullptr) buf = static_cast<uint8_t*>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  const uint16_t* fb = g_canvas != nullptr ? g_canvas->getFramebuffer() : nullptr;
  if (buf == nullptr || fb == nullptr) {
    g_wm.server->send(503, "text/plain", "no screen");
    return;
  }
  size_t n = 0;
  auto put = [&](uint16_t v) { buf[n++] = v & 0xff; buf[n++] = v >> 8; };
  put(cfg::kScreenW);
  put(cfg::kScreenH);
  for (size_t i = 0; i < px;) {
    const uint16_t c = fb[i];
    uint16_t run = 1;
    while (i + run < px && fb[i + run] == c && run < 65535) ++run;
    put(run);
    put(c);
    i += run;
  }
  g_wm.server->sendHeader("Cache-Control", "no-store");
  g_wm.server->send_P(200, "application/octet-stream", reinterpret_cast<const char*>(buf), n);
}

void sendPage() {
  g_wm.server->sendHeader("Content-Encoding", "gzip");
  g_wm.server->sendHeader("Cache-Control", "no-cache");
  g_wm.server->send_P(200, "text/html; charset=utf-8", reinterpret_cast<const char*>(INDEX_HTML_GZ),
                      INDEX_HTML_GZ_LEN);
}

/** Reply of the Wi-Fi actions: {"ok":..,"msg":..} */
void sendResult(bool ok, const char* msg) {
  JsonDocument d;
  d["ok"] = ok;
  d["msg"] = msg;
  sendJson(d);
}

/** GET /api/scan: networks in range. The scan runs in the background; the page asks
 *  again while "running" is true. */
void handleScan() {
  const int n = WiFi.scanComplete();
  JsonDocument d;
  if (n == WIFI_SCAN_FAILED) {
    WiFi.scanNetworks(true, false);
    d["running"] = true;
  } else if (n == WIFI_SCAN_RUNNING) {
    d["running"] = true;
  } else {
    d["running"] = false;
    JsonArray a = d["networks"].to<JsonArray>();
    for (int i = 0; i < n; ++i) {
      const String id = WiFi.SSID(i);
      if (id.isEmpty()) continue;
      bool dup = false;  // one entry per name (several access points)
      for (JsonObject o : a)
        if (o["ssid"] == id) {
          dup = true;
          if (WiFi.RSSI(i) > o["rssi"].as<int>()) o["rssi"] = WiFi.RSSI(i);
        }
      if (dup) continue;
      JsonObject o = a.add<JsonObject>();
      o["ssid"] = id;
      o["rssi"] = WiFi.RSSI(i);
      o["open"] = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
    }
    WiFi.scanDelete();
  }
  sendJson(d);
}

/** POST /api/wifi (ssid, pw): save a network. In the setup Wi-Fi the device then leaves
 *  it and joins the strongest saved network. */
void handleWifiAdd() {
  WebServer& w = *g_wm.server;
  String id = w.arg("ssid"), pw = w.arg("pw");
  id.trim();
  if (id.isEmpty() || id.length() > 32 || pw.length() > 63 || (pw.length() > 0 && pw.length() < 8)) {
    sendResult(false, ui::tr("Ungültig: Name 1–32 Zeichen, Passwort leer oder 8–63 Zeichen",
                             "Invalid: name 1–32 characters, password empty or 8–63 characters"));
    return;
  }
  if (!nets::add(id.c_str(), pw.c_str())) {
    sendResult(false, ui::tr("Liste voll (8 Netze) – bitte erst ein Netz löschen",
                             "List full (8 networks) – please delete one first"));
    return;
  }
  if (inSetupAp()) {
    char msg[240];
    snprintf(msg, sizeof(msg),
             ui::tr("Gespeichert. Das Gerät beendet jetzt das Setup-WLAN und verbindet sich; "
                    "danach ist diese Seite im Heimnetz unter http://%s.local erreichbar.",
                    "Saved. The device now closes the setup Wi-Fi and connects; afterwards this page "
                    "is at http://%s.local in the home network."),
             names::base().c_str());
    sendResult(true, msg);
    g_net_added = true;
    g_wm.stopConfigPortal();  // ends the portal loop after this reply
  } else {
    sendResult(true, ui::tr("Gespeichert. Wird beim nächsten Verbinden genutzt (oder „Neu verbinden“).",
                            "Saved. Used on the next connect (or “Reconnect”)."));
  }
}

void handleWifiDelete() {
  const bool ok = nets::remove(g_wm.server->arg("ssid").c_str());
  sendResult(ok, ok ? ui::tr("Gelöscht", "Deleted") : ui::tr("Nicht gefunden", "Not found"));
}

void handleReconnect() {
  if (nets::count() == 0) {
    sendResult(false, ui::tr("Kein Netz gespeichert", "No network saved"));
    return;
  }
  sendResult(true, ui::tr("Verbindet neu – die Seite ist gleich wieder erreichbar.",
                          "Reconnecting – the page will be back in a moment."));
  if (inSetupAp()) {
    g_net_added = true;
    g_wm.stopConfigPortal();
  } else {
    g_reconnect = true;  // done in loop() after this reply
  }
}

void addWebRoutes() {
  WebServer& w = *g_wm.server;
  // registered before WiFiManager's own pages, so "/" is this page; /wifi, /exit and
  // /info stay WiFiManager's (choose a Wi-Fi in the setup portal)
  w.on("/", HTTP_GET, sendPage);
  w.on("/log", HTTP_GET, [] {  // old address of the log page
    g_wm.server->sendHeader("Location", "/#s_log");
    g_wm.server->send(302, "text/plain", "");
  });
  w.on("/font.woff2", HTTP_GET, [] {
    g_wm.server->sendHeader("Cache-Control", "max-age=31536000");
    g_wm.server->send_P(200, "font/woff2", reinterpret_cast<const char*>(FONT_WOFF2), FONT_WOFF2_LEN);
  });
  w.on("/api/config", HTTP_GET, sendConfig);
  w.on("/api/config", HTTP_POST, handleConfigPost);
  w.on("/api/status", HTTP_GET, handleStatus);
  w.on("/api/log", HTTP_GET, handleLogText);
  w.on("/api/screen", HTTP_GET, handleScreen);
  w.on("/api/scan", HTTP_GET, handleScan);
  w.on("/api/wifi", HTTP_POST, handleWifiAdd);
  w.on("/api/wifi/delete", HTTP_POST, handleWifiDelete);
  w.on("/api/reconnect", HTTP_POST, handleReconnect);
  w.on("/api/host", HTTP_POST, [] {
    const bool ok = names::set(g_wm.server->arg("name"));
    sendResult(ok, ok ? ui::tr("Gespeichert", "Saved")
                      : ui::tr("Nur Buchstaben, Ziffern und Bindestrich", "Letters, digits and hyphens only"));
  });
  w.on("/api/defaults", HTTP_POST, [] {
    settings::resetView();
    logbuf::printf("Settings reset to defaults");
    g_apply_pending = true;
    sendConfig();
  });
  w.on("/api/reset", HTTP_POST, [] {
    g_wm.server->send(200, "text/plain", "ok");
    delay(300);  // let the reply reach the browser
    settings::eraseAll();
    names::erase();
    nets::eraseAll();
    ESP.restart();
  });
  w.on("/api/restart", HTTP_POST, [] {
    g_wm.server->send(200, "text/plain", "ok");
    delay(300);
    ESP.restart();
  });
}

void setupWifiManager() {
  std::vector<const char*> menu = {"wifi", "info", "sep", "restart", "exit"};
  g_wm.setMenu(menu);
  g_wm.setTitle("Air Traffic Monitor");
  g_wm.setDarkMode(true);
  g_wm.setConfigPortalTimeout(cfg::kPortalTimeoutSec);
  g_wm.setConnectTimeout(20);
  // keep the setup Wi-Fi open while a phone is connected (the page above does not
  // count as portal access for WiFiManager's timeout)
  g_wm.setAPClientCheck(true);
  g_wm.setAPCallback([](WiFiManager*) { showPortalMessage(ui::tr("WLAN Setup", "Wi-Fi setup")); });
  g_wm.setHostname(names::base());
  g_wm.setWebServerCallback(addWebRoutes);
}

// ---------------------------------------------------------------------------
// The same page in the home network, at http://air-traffic-monitor.local and
// the device's IP while it is connected (no setup Wi-Fi needed).

bool g_lan_web = false;

void lanWebStart() {
  if (g_lan_web || !settings::get().lan_portal || WiFi.status() != WL_CONNECTED) return;
  names::enable(true);
  g_wm.startWebPortal();
  g_lan_web = true;
  logbuf::printf("Settings in the home network: http://%s.local or http://%s", names::host().c_str(),
                 WiFi.localIP().toString().c_str());
}

void lanWebStop() {
  if (!g_lan_web) return;
  g_wm.stopWebPortal();
  names::enable(false);
  g_lan_web = false;
}

void applySettingsChange() {
  applyTheme();
  applyBrightness();
  applyRotation();
  clearTraffic();
  pushQuery();
}

/** Joins the strongest saved network and says so on the display. */
bool joinSaved() {
  showMessage("Air Traffic", "Monitor " FIRMWARE_VERSION, ui::tr("Verbinde mit WLAN ...", "Connecting to Wi-Fi ..."));
  return nets::connectBest();
}

/**
 * Setup Wi-Fi with the device's page until a network works, the time runs out or the
 * setup is ended. A network saved on the page (or chosen on WiFiManager's /wifi page,
 * which is kept as a fallback) ends it; if joining fails, the setup Wi-Fi opens again.
 */
bool runSetupAp(const char* title) {
  for (;;) {
    showPortalMessage(title);
    g_net_added = false;
    if (g_wm.startConfigPortal(cfg::kPortalApName, apPass())) {
      nets::add(WiFi.SSID().c_str(), WiFi.psk().c_str());  // chosen on WiFiManager's page
      return true;
    }
    if (!g_net_added) return WiFi.status() == WL_CONNECTED;
    if (joinSaved()) return true;
    showMessage(ui::tr("Keine Verbindung", "No connection"),
                ui::tr("Kein gespeichertes WLAN", "No saved Wi-Fi"), ui::tr("hat geantwortet.", "answered."),
                ui::tr("Setup-WLAN startet neu ...", "Setup Wi-Fi restarts ..."));
    delay(2500);
  }
}

void openPortal() {
  lanWebStop();
  if (!runSetupAp(ui::tr("Einstellungen", "Settings")) && WiFi.status() != WL_CONNECTED) joinSaved();
  g_apply_pending = false;
  applySettingsChange();
  lanWebStart();
  g_btn_a.reset();
  g_btn_b.reset();
#if ATM_TOUCH
  touch::reset();
#endif
}

// ---------------------------------------------------------------------------

void toggleAutoCycle(uint32_t now) {
  settings::get().auto_cycle = !settings::get().auto_cycle;
  settings::save();
  g_last_cycle_ms = now;
}

void nextRange() {
  Settings& s = settings::get();
  s.range_idx = (s.range_idx + 1) % kRangePresetCount;
  settings::save();
  pushQuery();
}

Theme g_theme_before_key = Theme::Dark;

/** Switch to the other colour scheme and keep it (also leaves "automatic"). */
void toggleTheme() {
  Settings& s = settings::get();
  s.theme = g_light ? Theme::Dark : Theme::Light;
  settings::save();
  applyTheme();
}

void handleButtons(uint32_t now) {
  switch (g_btn_a.poll(now)) {
    case Button::Event::Short:
      selectNext();
      g_last_manual_ms = now;
      break;
    case Button::Event::Long:
      toggleAutoCycle(now);
      break;
    default:
      break;
  }

  switch (g_btn_b.poll(now)) {
    case Button::Event::Short:
      nextRange();
      break;
    case Button::Event::Double:
      toggleTheme();
      break;
    case Button::Event::Long:
      g_theme_before_key = settings::get().theme;
      toggleTheme();
      break;
    case Button::Event::VeryLong:
      // Held on to 8 s: the user wanted the portal, so undo the switch.
      settings::get().theme = g_theme_before_key;
      settings::save();
      applyTheme();
      openPortal();
      break;
    default:
      break;
  }
}

#if ATM_TOUCH
/** Aircraft closest to a screen point in the radar pane, or -1 if none is near. */
int aircraftAt(int16_t x, int16_t y) {
  const float range = currentRangeKm();
  const float px_per_km = cfg::kRadarRadius / range;
  int best = -1;
  float best_d2 = 20.0f * 20.0f;  // fingers are wide: 20 px catch radius
  for (int i = 0; i < g_count; ++i) {
    const Aircraft& a = g_view[i];
    if (a.hidden) continue;
    const float r = a.dist_km > range ? cfg::kRadarRadius - 4 : a.dist_km * px_per_km;
    const float b = a.bearing_deg * static_cast<float>(M_PI) / 180.0f;
    const float dx = cfg::kRadarCx + sinf(b) * r - x;
    const float dy = cfg::kRadarCy - cosf(b) * r - y;
    const float d2 = dx * dx + dy * dy;
    if (d2 < best_d2) {
      best_d2 = d2;
      best = i;
    }
  }
  return best;
}

void handleTouch(uint32_t now) {
  const touch::Gesture g = touch::poll(now);
  switch (g.event) {
    case touch::Event::Tap:
      if (g.x >= cfg::kInfoPaneX) {
        selectNext();
        g_last_manual_ms = now;
      } else if (g.x < 48 && g.y < 22) {
        nextRange();
      } else {
        const int i = aircraftAt(g.x, g.y);
        if (i >= 0) {
          select(i);
          g_last_manual_ms = now;
        }
      }
      break;
    case touch::Event::DoubleTap:
      toggleTheme();
      break;
    case touch::Event::Long:
      toggleAutoCycle(now);
      break;
    default:
      break;
  }
}
#endif

void tickAutoCycle(uint32_t now) {
  if (!settings::get().auto_cycle) return;
  // Pause auto-cycling for a while after a manual selection.
  if (now - g_last_manual_ms < 20000) return;
  if (now - g_last_cycle_ms >= cfg::kAutoCycleMs) {
    g_last_cycle_ms = now;
    selectNext();
  }
}

void render(uint32_t now) {
  const Settings& s = settings::get();
  const feed::Status st = feed::status();

  RouteInfo route;
  const Aircraft* sel = (g_selected >= 0 && g_selected < g_count) ? &g_list[g_selected] : nullptr;
  if (sel != nullptr && sel->callsign[0] != '\0') {
    if (now - g_last_route_req_ms > 1000) {
      // Chosen by hand (BOOT, touch) in the last 20 s: route services may be asked.
      const bool by_hand = g_last_manual_ms != 0 && now - g_last_manual_ms < 20000;
      feed::requestRoute(sel->callsign, by_hand);
      g_last_route_req_ms = now;
    }
    route = feed::route(sel->callsign);
  }
  if (sel != nullptr && sel->orig[0] && sel->dest[0]) {
    // Flightradar24 knows the current route: it wins over the adsbdb lookup,
    // whose cities are only kept where the airport matches.
    if (route.state != RouteInfo::State::Found) {
      route = RouteInfo{};
      route.state = RouteInfo::State::Found;
      snprintf(route.callsign, sizeof(route.callsign), "%s", sel->callsign);
    }
    char code[5], city[24];
    for (int side = 0; side < 2; ++side) {
      const char* raw = side == 0 ? sel->orig : sel->dest;
      char* rc = side == 0 ? route.origin_code : route.dest_code;
      char* rcity = side == 0 ? route.origin_city : route.dest_city;
      snprintf(code, sizeof(code), "%s", raw);
      city[0] = '\0';
      lookup::airport(raw, code, sizeof(code), city, sizeof(city));  // IATA code and city
      if (strcmp(rc, code) != 0) {
        snprintf(rc, 5, "%s", code);
        snprintf(rcity, 24, "%s", city);
      }
    }
    if (route.airline[0] == '\0') {
      const char* name = lookup::airlineByIcao(sel->airline_icao);
      snprintf(route.airline, sizeof(route.airline), "%s", name ? name : sel->airline_icao);
    }
  }

  // Move every aircraft along its track since the data arrived (the source may be
  // polled rarely, e.g. Flightradar24), but like a real radar only show the new
  // position once the sweep passes over it.
  const float sweep = static_cast<float>(now % cfg::kSweepPeriodMs) * 360.0f / cfg::kSweepPeriodMs;
  static float s_prev_sweep = 0;
  float swept = fmodf(sweep - s_prev_sweep + 360.0f, 360.0f);  // degrees since last frame
  if (swept > 45.0f) swept = 0;  // first frame or after a blocking screen
  s_prev_sweep = sweep;
  const float age_s =
      static_cast<float>(std::min<uint32_t>(now - g_snapshot_ms, cfg::kMaxExtrapolateMs)) / 1000.0f;
  for (int i = 0; i < g_count; ++i) {
    Aircraft& v = g_view[i];
    v = g_list[i];
    if (v.on_ground || v.gs_kt <= 0 || v.track_deg < 0) continue;
    const float d = v.gs_kt * kKmPerNm * age_s / 3600.0f;
    const float b = v.bearing_deg * 3.14159265f / 180.0f, t = v.track_deg * 3.14159265f / 180.0f;
    const float east = v.dist_km * sinf(b) + d * sinf(t);
    const float north = v.dist_km * cosf(b) + d * cosf(t);
    v.dist_km = sqrtf(east * east + north * north);
    v.bearing_deg = fmodf(atan2f(east, north) * 180.0f / 3.14159265f + 360.0f, 360.0f);
  }
  const bool smooth = s.motion == Motion::Smooth;
  const float range_km = currentRangeKm();
  for (int k = 0; k < g_trail_count; ++k) g_trails[k].visible = false;  // gone aircraft: no trail
  for (int i = 0; i < g_count; ++i) {
    Aircraft& v = g_view[i];
    Trail* t = trailOf(i, now);
    if (t == nullptr) continue;
    if (smooth) {
      // Glide: blend out the correction from the last report (1.5 s).
      const float b = v.bearing_deg * 3.14159265f / 180.0f;
      float east = v.dist_km * sinf(b), north = v.dist_km * cosf(b);
      const float k = 1.0f - static_cast<float>(now - t->off_ms) / 1500.0f;
      if (t->live_tail && k > 0) {
        const float w = k * k * (3.0f - 2.0f * k);
        east += t->off_east_km * w;
        north += t->off_north_km * w;
        v.dist_km = sqrtf(east * east + north * north);
        v.bearing_deg = fmodf(atan2f(east, north) * 180.0f / 3.14159265f + 360.0f, 360.0f);
      }
      t->live_tail = true;
      t->tail_east_km = east;
      t->tail_north_km = north;
    }
    // Behind the sweep line by less than it moved since the last frame = just passed.
    // Trail points are taken there in both modes, so they stay evenly spaced.
    const float behind = fmodf(sweep - v.bearing_deg + 360.0f, 360.0f);
    if (behind <= swept || (smooth && !t->painted)) paint(t, v, now);
    if (smooth) {  // drawn at its current position, trail drawn on up to it
      t->visible = v.dist_km <= range_km;
      continue;
    }
    t->live_tail = false;
    if (!t->painted) {  // new aircraft: appears when the sweep first reaches it
      v.hidden = true;
      continue;
    }
    v.dist_km = t->paint_dist_km;
    v.bearing_deg = t->paint_bearing_deg;
    v.track_deg = t->paint_track_deg;
    t->visible = v.dist_km <= range_km;  // outside the ring only a rim mark, no trail
  }

  ui::Frame f;
  f.aircraft = g_view;
  f.count = g_count;
  f.selected = g_selected;
  f.route = sel != nullptr ? &route : nullptr;
  f.trails = g_trails;
  f.trail_count = g_trail_count;
  f.units = s.units;
  f.range_km = currentRangeKm();
  f.sweep_deg = sweep;
  f.now_ms = now;
  f.radar_motion = !smooth;
  f.auto_cycle = s.auto_cycle;
  f.wifi_ok = WiFi.status() == WL_CONNECTED;
  f.has_data = st.last_ok_ms != 0;
  f.data_age_ms = f.has_data ? now - st.last_ok_ms : 0;
  f.http_error = st.fail_streak > 0 ? st.last_http_code : 0;
  f.key_error_tag = st.key_error != 0 ? feed::sourceTag(st.key_error_source) : nullptr;
  f.source_tag = st.source == Source::AdsbFi ? nullptr : feed::sourceName(st.source);
  // slow sources (FR24, OpenSky) are not "stale" between two regular polls
  f.stale_after_ms = std::max(cfg::kStaleAfterMs, st.poll_interval_ms + 15000);
  f.key_error = st.key_error;

  const uint32_t t0 = micros();
  ui::drawFrame(g_canvas, f);
  const uint32_t t1 = micros();
  g_canvas->flush();
  const uint32_t t2 = micros();

  // Render timing for the serial console, every 10 s.
  static uint32_t s_draw_us = 0, s_flush_us = 0, s_frames = 0, s_last_log_ms = 0;
  s_draw_us += t1 - t0;
  s_flush_us += t2 - t1;
  ++s_frames;
  if (now - s_last_log_ms > 10000) {
    Serial.printf("Frame: draw %.1f ms, flush %.1f ms (%lu frames, %d aircraft)\n",
                  s_draw_us / 1000.0f / s_frames, s_flush_us / 1000.0f / s_frames,
                  static_cast<unsigned long>(s_frames), g_count);
    s_draw_us = s_flush_us = s_frames = 0;
    s_last_log_ms = now;
  }
}

}  // namespace

void setup() {
  // Keeps the LCD powered when running from battery.
  pinMode(cfg::kPinPowerOn, OUTPUT);
  digitalWrite(cfg::kPinPowerOn, HIGH);

  Serial.begin(115200);
  delay(200);
  Serial.println("\nAir Traffic Monitor " FIRMWARE_VERSION " (T-Display-S3)");

  settings::load();
  ui::setLanguage(settings::get().lang);
  applyTheme();
  displayInit();
  g_btn_a.begin();
  g_btn_b.begin();
#if ATM_TOUCH
  touch::begin();
#endif

  g_list = static_cast<Aircraft*>(
      heap_caps_malloc(sizeof(Aircraft) * cfg::kMaxAircraft, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  g_view = static_cast<Aircraft*>(
      heap_caps_malloc(sizeof(Aircraft) * cfg::kMaxAircraft, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  g_trails = static_cast<Trail*>(
      heap_caps_malloc(sizeof(Trail) * cfg::kMaxAircraft, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  g_trail_of = static_cast<int*>(
      heap_caps_malloc(sizeof(int) * cfg::kMaxAircraft, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (g_list == nullptr || g_view == nullptr || g_trails == nullptr || g_trail_of == nullptr) {
    showMessage(ui::tr("Fehler", "Error"), ui::tr("Kein PSRAM gefunden.", "No PSRAM found."),
                "Board: T-Display-S3", ui::tr("8 MB PSRAM erforderlich", "8 MB PSRAM required"));
    for (;;) delay(1000);
  }

  showMessage("Air Traffic", "Monitor " FIRMWARE_VERSION, ui::tr("Verbinde mit WLAN ...", "Connecting to Wi-Fi ..."));

  names::begin(cfg::kHostname);
  names::enable(settings::get().lan_portal);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  setupWifiManager();

  // Hold KEY while powering on to force the setup portal.
  // Saved networks (strongest first); hold KEY while powering on to open the setup Wi-Fi.
  nets::load();
  bool connected = false;
  if (digitalRead(cfg::kPinButtonB) != LOW) connected = nets::connectBest();
  if (!connected) connected = runSetupAp(ui::tr("WLAN Setup", "Wi-Fi setup"));
  applyBrightness();
  applyRotation();

  // UTC from NTP for the automatic colour scheme; SNTP keeps retrying once Wi-Fi is up.
  configTime(0, 0, "pool.ntp.org", "time.google.com");

  if (connected) {
    const String ssid = "*" + WiFi.SSID();
    if (settings::get().lan_portal) {
      // where the settings are reachable from now on
      const String ip = "*http://" + WiFi.localIP().toString();
      const String host = String("*") + names::host() + ".local";
      showMessage(ui::tr("Verbunden", "Connected"), ssid.c_str(), ip.c_str(), host.c_str());
      delay(2500);
    } else {
      String ip = WiFi.localIP().toString();
      showMessage(ui::tr("Verbunden", "Connected"), ssid.c_str(), ip.c_str(),
                  ui::tr("Lade Flugdaten ...", "Loading flight data ..."));
    }
  } else {
    showMessage("Offline", ui::tr("Kein WLAN verbunden.", "No Wi-Fi connection."),
                ui::tr("KEY 8 s halten:", "Hold KEY for 8 s:"), ui::tr("*Setup-Portal", "*Setup portal"));
    delay(2000);
  }

  feed::begin();
  g_feed_started = true;
  pushQuery();
  lanWebStart();
  g_btn_a.reset();
  g_btn_b.reset();
}

void loop() {
  const uint32_t now = millis();

  handleButtons(now);
#if ATM_TOUCH
  handleTouch(now);
#endif

  if (feed::takeSnapshot(g_list, cfg::kMaxAircraft, &g_count, &g_seq)) {
    g_snapshot_ms = now;
    reselectAfterUpdate();
    relinkTrails(now);
  }

  tickAutoCycle(now);

  // web page in the home network
  if (g_lan_web) g_wm.process();
  if (g_apply_pending) {
    g_apply_pending = false;
    applySettingsChange();
    if (!settings::get().lan_portal) lanWebStop();
  }
  // "Reconnect" on the page, or the network is gone for a minute: join the strongest
  // saved network (maybe another one)
  static uint32_t s_wifi_lost_ms = 0;
  if (WiFi.status() == WL_CONNECTED) {
    s_wifi_lost_ms = 0;
  } else if (s_wifi_lost_ms == 0) {
    s_wifi_lost_ms = now | 1;
  }
  if (g_reconnect || (s_wifi_lost_ms && now - s_wifi_lost_ms > 60000 && nets::count() > 0)) {
    g_reconnect = false;
    s_wifi_lost_ms = 0;
    delay(300);  // let the reply reach the browser
    lanWebStop();
    if (!joinSaved()) {
      // no saved network answers: open the setup Wi-Fi like the other projects do, and try the
      // saved networks again every minute as long as nobody is connected to it
      g_wm.setConfigPortalTimeout(60);
      while (WiFi.status() != WL_CONNECTED && !runSetupAp(ui::tr("Kein WLAN", "No Wi-Fi")) && !joinSaved()) {}
      g_wm.setConfigPortalTimeout(cfg::kPortalTimeoutSec);
      applySettingsChange();
      g_btn_a.reset();
      g_btn_b.reset();
#if ATM_TOUCH
      touch::reset();
#endif
    }
    lanWebStart();
    g_last_lan_try_ms = millis();
  }
  if (!g_lan_web && settings::get().lan_portal && now - g_last_lan_try_ms > 10000) {
    g_last_lan_try_ms = now;  // started late when Wi-Fi came up after boot
    lanWebStart();
  }

  if (settings::get().theme == Theme::Auto && now - g_last_theme_ms >= 30000) {
    g_last_theme_ms = now;
    if (wantLight() != g_light) applyTheme();
  }

  if (now - g_last_frame_ms >= cfg::kFrameIntervalMs) {
    g_last_frame_ms = now;
    render(now);
  }

  delay(1);
}
