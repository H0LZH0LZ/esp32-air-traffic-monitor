/**
 * Air Traffic Monitor — live ADS-B radar for the LilyGO T-Display-S3.
 *
 * Left half: sweeping radar scope around a fixed position.
 * Right half: callsign, airline, route and flight data of the selected aircraft.
 *
 * Buttons (landscape, both on the short edge next to USB-C):
 *   BOOT (GPIO0)  short: next aircraft          long (1 s): auto-cycle on/off
 *   KEY  (GPIO14) short: next range preset      long (3 s): setup portal (Wi-Fi + settings)
 *
 * Inspired by FlightScnr (https://github.com/yashmulgaonkar/FlightScnr).
 */
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <cmath>

#include "button.h"
#include "config.h"
#include "feed.h"
#include "model.h"
#include "settings.h"
#include "ui.h"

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

void applyRotation() { g_panel->setRotation(settings::get().flip ? 3 : 1); }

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
                 const char* l3 = nullptr, const char* l4 = nullptr) {
  ui::drawMessage(g_canvas, title, l1, l2, l3, l4);
  g_canvas->flush();
}

// ---------------------------------------------------------------------------
// State

Button g_btn_a(cfg::kPinButtonA, 1000);
Button g_btn_b(cfg::kPinButtonB, 3000);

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
  feed::setFr24(s.fr24_key, s.fr24_poll_s * 1000UL);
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

void updateTrails(uint32_t now) {
  const Settings& s = settings::get();
  const float km_per_deg_lat = 110.574f;
  const float km_per_deg_lon = 111.320f * cosf(static_cast<float>(s.lat) * 3.14159265f / 180.0f);

  for (int i = 0; i < g_count; ++i) {
    const Aircraft& a = g_list[i];
    const float east = (a.lon - static_cast<float>(s.lon)) * km_per_deg_lon;
    const float north = (a.lat - static_cast<float>(s.lat)) * km_per_deg_lat;

    Trail* t = nullptr;
    for (int k = 0; k < g_trail_count; ++k) {
      if (strcmp(g_trails[k].hex, a.hex) == 0) {
        t = &g_trails[k];
        break;
      }
    }
    if (t == nullptr) {
      if (g_trail_count >= cfg::kMaxAircraft) continue;
      t = &g_trails[g_trail_count++];
      *t = Trail{};
      snprintf(t->hex, sizeof(t->hex), "%s", a.hex);
    }
    t->seen_ms = now;
    if (t->count > 0) {
      const float de = east - t->east_km[t->count - 1];
      const float dn = north - t->north_km[t->count - 1];
      if (de * de + dn * dn < 0.15f * 0.15f) continue;  // hardly moved
    }
    if (t->count == cfg::kTrailPoints) {
      memmove(t->east_km, t->east_km + 1, sizeof(float) * (cfg::kTrailPoints - 1));
      memmove(t->north_km, t->north_km + 1, sizeof(float) * (cfg::kTrailPoints - 1));
      t->count--;
    }
    t->east_km[t->count] = east;
    t->north_km[t->count] = north;
    t->count++;
  }

  // Drop trails of aircraft not seen for a minute.
  for (int k = 0; k < g_trail_count;) {
    if (now - g_trails[k].seen_ms > 60000) {
      g_trails[k] = g_trails[--g_trail_count];
    } else {
      ++k;
    }
  }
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
char g_lat_buf[16], g_lon_buf[16], g_units_buf[4], g_flip_buf[4], g_bright_buf[6],
    g_floor_buf[8], g_cycle_buf[4], g_fr24poll_buf[6];
char g_fr24_label[160];

WiFiManagerParameter g_hdr("<h3>Air Traffic Monitor</h3><p>Position (Dezimalgrad, z.B. 50.0379 / 8.5622)</p>");
WiFiManagerParameter* g_p_lat = nullptr;
WiFiManagerParameter* g_p_lon = nullptr;
WiFiManagerParameter* g_p_units = nullptr;
WiFiManagerParameter* g_p_flip = nullptr;
WiFiManagerParameter* g_p_bright = nullptr;
WiFiManagerParameter* g_p_floor = nullptr;
WiFiManagerParameter* g_p_cycle = nullptr;
WiFiManagerParameter g_fr24_hdr(
    "<h3>Flightradar24 (optional)</h3><p>Mit einem API-Token von fr24api.flightradar24.com "
    "kommen die Daten von Flightradar24 statt von adsb.fi. Jede Abfrage verbraucht Credits "
    "deines FR24-Tarifs.</p>");
WiFiManagerParameter* g_p_fr24 = nullptr;
WiFiManagerParameter* g_p_fr24poll = nullptr;

/** Label of the token field: shows whether a token is stored, never the token itself. */
const char* fr24Label() {
  const Settings& s = settings::get();
  snprintf(g_fr24_label, sizeof(g_fr24_label),
           "API-Token (%s; leer lassen = unver&auml;ndert, - = l&ouml;schen)",
           s.fr24_key[0] ? "gespeichert" : "keiner, adsb.fi aktiv");
  return g_fr24_label;
}

void fillParamBuffers() {
  const Settings& s = settings::get();
  snprintf(g_lat_buf, sizeof(g_lat_buf), "%.5f", s.lat);
  snprintf(g_lon_buf, sizeof(g_lon_buf), "%.5f", s.lon);
  snprintf(g_units_buf, sizeof(g_units_buf), "%d", static_cast<int>(s.units));
  snprintf(g_flip_buf, sizeof(g_flip_buf), "%d", s.flip ? 1 : 0);
  snprintf(g_bright_buf, sizeof(g_bright_buf), "%d", s.brightness);
  snprintf(g_floor_buf, sizeof(g_floor_buf), "%ld", static_cast<long>(s.alt_floor_ft));
  snprintf(g_cycle_buf, sizeof(g_cycle_buf), "%d", s.auto_cycle ? 1 : 0);
  snprintf(g_fr24poll_buf, sizeof(g_fr24poll_buf), "%u", s.fr24_poll_s);
}

void saveParams() {
  Settings& s = settings::get();
  const double lat = atof(g_p_lat->getValue());
  const double lon = atof(g_p_lon->getValue());
  if (lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180 && (lat != 0 || lon != 0)) {
    s.lat = lat;
    s.lon = lon;
  }
  s.units = atoi(g_p_units->getValue()) == 1 ? Units::Aviation : Units::Metric;
  s.flip = atoi(g_p_flip->getValue()) == 1;
  s.brightness = static_cast<uint8_t>(constrain(atoi(g_p_bright->getValue()), 10, 255));
  s.alt_floor_ft = constrain(atol(g_p_floor->getValue()), 0L, 60000L);
  s.auto_cycle = atoi(g_p_cycle->getValue()) == 1;
  // Token: empty = keep, "-" = delete, otherwise replace.
  String token = g_p_fr24->getValue();
  token.trim();
  if (token == "-") {
    s.fr24_key[0] = '\0';
  } else if (token.length() > 0) {
    snprintf(s.fr24_key, sizeof(s.fr24_key), "%s", token.c_str());
  }
  g_p_fr24->setValue("", sizeof(s.fr24_key) - 1);
  fr24Label();
  s.fr24_poll_s = static_cast<uint16_t>(
      constrain(atoi(g_p_fr24poll->getValue()), static_cast<int>(cfg::kFr24MinPollS), 3600));
  settings::save();
  Serial.printf("Settings saved: %.5f %.5f units=%d flip=%d\n", s.lat, s.lon,
                static_cast<int>(s.units), s.flip);
}

void setupWifiManager() {
  fillParamBuffers();
  g_p_lat = new WiFiManagerParameter("lat", "Breitengrad", g_lat_buf, 15);
  g_p_lon = new WiFiManagerParameter("lon", "Laengengrad", g_lon_buf, 15);
  g_p_units = new WiFiManagerParameter("units", "Einheiten: 0 = km, m, km/h | 1 = nm, ft, kt",
                                       g_units_buf, 2);
  g_p_flip = new WiFiManagerParameter("flip", "Display drehen (0/1)", g_flip_buf, 2);
  g_p_bright = new WiFiManagerParameter("bright", "Helligkeit (10-255)", g_bright_buf, 4);
  g_p_floor = new WiFiManagerParameter("floor", "Mindesthoehe in ft (0 = alles inkl. Boden)",
                                       g_floor_buf, 6);
  g_p_cycle = new WiFiManagerParameter("cycle", "Flugzeuge automatisch durchblaettern (0/1)",
                                       g_cycle_buf, 2);
  // The stored token is never sent back to the browser.
  g_p_fr24 = new WiFiManagerParameter("fr24key", fr24Label(), "",
                                      sizeof(settings::get().fr24_key) - 1,
                                      "type='password' autocomplete='off'");
  g_p_fr24poll = new WiFiManagerParameter(
      "fr24poll", "Abfrage alle ... Sekunden (min. 5; seltener = weniger Credits)",
      g_fr24poll_buf, 5);
  g_wm.addParameter(&g_hdr);
  g_wm.addParameter(g_p_lat);
  g_wm.addParameter(g_p_lon);
  g_wm.addParameter(g_p_units);
  g_wm.addParameter(g_p_flip);
  g_wm.addParameter(g_p_bright);
  g_wm.addParameter(g_p_floor);
  g_wm.addParameter(g_p_cycle);
  g_wm.addParameter(&g_fr24_hdr);
  g_wm.addParameter(g_p_fr24);
  g_wm.addParameter(g_p_fr24poll);

  std::vector<const char*> menu = {"wifi", "param", "info", "sep", "restart", "exit"};
  g_wm.setMenu(menu);
  g_wm.setParamsPage(true);
  g_wm.setTitle("Air Traffic Monitor");
  g_wm.setDarkMode(true);
  g_wm.setConfigPortalTimeout(cfg::kPortalTimeoutSec);
  g_wm.setConnectTimeout(20);
  g_wm.setSaveParamsCallback(saveParams);
  g_wm.setAPCallback([](WiFiManager*) {
    showMessage("WLAN Setup", "Mit WLAN verbinden:", kPortalApLine.c_str(), "Dann im Browser:",
                "*192.168.4.1");
  });
}

void applySettingsChange() {
  applyBrightness();
  applyRotation();
  clearTraffic();
  pushQuery();
}

void openPortal() {
  showMessage("Einstellungen", "Mit WLAN verbinden:", kPortalApLine.c_str(), "Dann im Browser:",
              "*192.168.4.1");
  fillParamBuffers();
  g_p_lat->setValue(g_lat_buf, 15);
  g_p_lon->setValue(g_lon_buf, 15);
  g_p_units->setValue(g_units_buf, 2);
  g_p_flip->setValue(g_flip_buf, 2);
  g_p_bright->setValue(g_bright_buf, 4);
  g_p_floor->setValue(g_floor_buf, 6);
  g_p_cycle->setValue(g_cycle_buf, 2);
  fr24Label();  // the field label points at this buffer
  g_p_fr24->setValue("", sizeof(settings::get().fr24_key) - 1);
  g_p_fr24poll->setValue(g_fr24poll_buf, 5);
  g_wm.startConfigPortal(cfg::kPortalApName);
  applySettingsChange();
  g_btn_a.reset();
  g_btn_b.reset();
}

// ---------------------------------------------------------------------------

void handleButtons(uint32_t now) {
  switch (g_btn_a.poll(now)) {
    case Button::Event::Short:
      selectNext();
      g_last_manual_ms = now;
      break;
    case Button::Event::Long:
      settings::get().auto_cycle = !settings::get().auto_cycle;
      settings::save();
      g_last_cycle_ms = now;
      break;
    default:
      break;
  }

  switch (g_btn_b.poll(now)) {
    case Button::Event::Short: {
      Settings& s = settings::get();
      s.range_idx = (s.range_idx + 1) % kRangePresetCount;
      settings::save();
      pushQuery();
      break;
    }
    case Button::Event::Long:
      openPortal();
      break;
    default:
      break;
  }
}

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
      feed::requestRoute(sel->callsign);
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
    if (strcmp(route.origin_code, sel->orig) != 0) {
      snprintf(route.origin_code, sizeof(route.origin_code), "%s", sel->orig);
      route.origin_city[0] = '\0';
    }
    if (strcmp(route.dest_code, sel->dest) != 0) {
      snprintf(route.dest_code, sizeof(route.dest_code), "%s", sel->dest);
      route.dest_city[0] = '\0';
    }
    if (route.airline[0] == '\0') {
      snprintf(route.airline, sizeof(route.airline), "%s", sel->airline_icao);
    }
  }

  // Move every aircraft along its track since the data arrived, so the radar
  // stays smooth even when the source is polled rarely (Flightradar24).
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

  ui::Frame f;
  f.aircraft = g_view;
  f.count = g_count;
  f.selected = g_selected;
  f.route = sel != nullptr ? &route : nullptr;
  f.trails = g_trails;
  f.trail_count = g_trail_count;
  f.units = s.units;
  f.range_km = currentRangeKm();
  f.sweep_deg = static_cast<float>(now % cfg::kSweepPeriodMs) * 360.0f / cfg::kSweepPeriodMs;
  f.auto_cycle = s.auto_cycle;
  f.wifi_ok = WiFi.status() == WL_CONNECTED;
  f.has_data = st.last_ok_ms != 0;
  f.data_age_ms = f.has_data ? now - st.last_ok_ms : 0;
  f.http_error = st.fail_streak > 0 ? st.last_http_code : 0;
  f.fr24 = st.fr24_enabled;
  f.fr24_live = st.source == Source::Fr24;
  f.fr24_error = st.fr24_error;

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
  Serial.println("\nAir Traffic Monitor (T-Display-S3)");

  settings::load();
  displayInit();
  g_btn_a.begin();
  g_btn_b.begin();

  g_list = static_cast<Aircraft*>(
      heap_caps_malloc(sizeof(Aircraft) * cfg::kMaxAircraft, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  g_view = static_cast<Aircraft*>(
      heap_caps_malloc(sizeof(Aircraft) * cfg::kMaxAircraft, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  g_trails = static_cast<Trail*>(
      heap_caps_malloc(sizeof(Trail) * cfg::kMaxAircraft, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (g_list == nullptr || g_view == nullptr || g_trails == nullptr) {
    showMessage("Fehler", "Kein PSRAM gefunden.", "Board: T-Display-S3", "8 MB PSRAM erforderlich");
    for (;;) delay(1000);
  }

  showMessage("Air Traffic", "Monitor", "Verbinde mit WLAN ...");

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  setupWifiManager();

  // Hold KEY while powering on to force the setup portal.
  bool connected;
  if (digitalRead(cfg::kPinButtonB) == LOW) {
    connected = g_wm.startConfigPortal(cfg::kPortalApName);
  } else {
    connected = g_wm.autoConnect(cfg::kPortalApName);
  }
  applyBrightness();
  applyRotation();

  if (connected) {
    String ip = WiFi.localIP().toString();
    const String ssid = "*" + WiFi.SSID();
    showMessage("Verbunden", ssid.c_str(), ip.c_str(), "Lade Flugdaten ...");
  } else {
    showMessage("Offline", "Kein WLAN verbunden.", "KEY 3 s halten:", "*Setup-Portal");
    delay(2000);
  }

  feed::begin();
  pushQuery();
  g_btn_a.reset();
  g_btn_b.reset();
}

void loop() {
  const uint32_t now = millis();

  handleButtons(now);

  if (feed::takeSnapshot(g_list, cfg::kMaxAircraft, &g_count, &g_seq)) {
    g_snapshot_ms = now;
    reselectAfterUpdate();
    updateTrails(now);
  }

  tickAutoCycle(now);

  if (now - g_last_frame_ms >= cfg::kFrameIntervalMs) {
    g_last_frame_ms = now;
    render(now);
  }

  delay(1);
}
