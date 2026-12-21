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
#include <ESPmDNS.h>
#include <WiFiManager.h>
#include <esp_heap_caps.h>

#include <algorithm>

#include "lookup.h"
#include <cmath>
#include <ctime>

#include "button.h"
#include "config.h"
#include "feed.h"
#include "logbuf.h"
#include "model.h"
#include "settings.h"
#if ATM_TOUCH
#include "touch.h"
#endif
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
                 const char* l3 = nullptr, const char* l4 = nullptr) {
  ui::drawMessage(g_canvas, title, l1, l2, l3, l4);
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

// Text fields. WiFiManager keeps pointers to labels and HTML, so all texts
// live in buffers that are rewritten when the language changes.
char g_lat_buf[16], g_lon_buf[16], g_bright_buf[6], g_floor_buf[8], g_fr24poll_buf[6];
char g_lbl_lat[40], g_lbl_lon[40], g_lbl_bright[48], g_lbl_floor[80], g_lbl_fr24poll[120];
char g_lim_buf[3][6], g_lbl_lim[3][140];
char g_html_hdr[200], g_html_keys[700], g_html_routes[900], g_html_menu[120];
WiFiManagerParameter g_hdr(g_html_hdr);
WiFiManagerParameter g_keys_hdr(g_html_keys);
WiFiManagerParameter g_routes_hdr(g_html_routes);

/**
 * Password field for access data. The stored value is never sent back to the
 * browser: empty = keep, "-" = delete, anything else = replace.
 */
struct Secret {
  const char* id;
  char* store;
  size_t size;
  char label[200] = "";
  WiFiManagerParameter* param = nullptr;

  void create(const char* field_id, char* dst, size_t dst_size) {
    id = field_id;
    store = dst;
    size = dst_size;
    param = new WiFiManagerParameter(id, label, "", size - 1, "type='password' autocomplete='off'");
  }
  void set(const char* name) {
    snprintf(label, sizeof(label), "%s (%s)", name,
             store[0] ? ui::tr("gespeichert; leer = behalten, - = l&ouml;schen",
                               "stored; empty = keep, - = delete")
                      : ui::tr("keiner", "none"));
    if (param != nullptr) param->setValue("", size - 1);
  }
  void save() {
    String v = param->getValue();
    v.trim();
    if (v == "-") {
      store[0] = '\0';
    } else if (v.length() > 0) {
      snprintf(store, size, "%s", v.c_str());
    }
  }
};
Secret g_fr24, g_apl, g_osky_id, g_osky_sec, g_airlabs, g_fa;
WiFiManagerParameter* g_p_lim[3] = {nullptr, nullptr, nullptr};  // AirLabs, FlightAware, FR24
WiFiManagerParameter* g_p_lat = nullptr;
WiFiManagerParameter* g_p_lon = nullptr;
WiFiManagerParameter* g_p_bright = nullptr;
WiFiManagerParameter* g_p_floor = nullptr;
WiFiManagerParameter* g_p_fr24poll = nullptr;

/**
 * Drop-down field: a visible <select> (custom HTML) that copies its choice
 * into a hidden input, which WiFiManager submits like any other field.
 */
struct Choice {
  const char* id;
  char value[4] = "0";
  char html[520] = "";
  WiFiManagerParameter* hidden = nullptr;
  WiFiManagerParameter* select = nullptr;

  void create(const char* field_id) {
    id = field_id;
    hidden = new WiFiManagerParameter(id, "", value, 2, "type='hidden'", WFM_NO_LABEL);
    select = new WiFiManagerParameter(html);
  }
  /** Rebuild the HTML; options = {label0, label1, ...}. */
  void set(const char* label, int current, std::initializer_list<const char*> options) {
    snprintf(value, sizeof(value), "%d", current);
    hidden->setValue(value, 2);
    int n = snprintf(html, sizeof(html),
                     "<label for='%s_s'>%s</label><select id='%s_s' style='width:100%%;"
                     "padding:6px;margin:5px 0 10px;font-size:1em;border-radius:.3em' "
                     "onchange=\"document.getElementById('%s').value=this.value\">",
                     id, label, id, id);
    int i = 0;
    for (const char* opt : options) {
      n += snprintf(html + n, sizeof(html) - n, "<option value='%d'%s>%s</option>", i,
                    i == current ? " selected" : "", opt);
      ++i;
    }
    snprintf(html + n, sizeof(html) - n, "</select>");
  }
  int get() const { return atoi(hidden->getValue()); }
};
Choice g_lang, g_units, g_flip, g_cycle, g_theme, g_motion, g_fr24pos, g_lanweb;
bool g_apply_pending = false;  // settings saved from the home network: apply in loop()

/** Fill all portal texts and values in the current language. */
void fillPortal() {
  const Settings& s = settings::get();
  snprintf(g_lat_buf, sizeof(g_lat_buf), "%.5f", s.lat);
  snprintf(g_lon_buf, sizeof(g_lon_buf), "%.5f", s.lon);
  snprintf(g_bright_buf, sizeof(g_bright_buf), "%d", s.brightness);
  snprintf(g_floor_buf, sizeof(g_floor_buf), "%ld", static_cast<long>(s.alt_floor_ft));
  snprintf(g_fr24poll_buf, sizeof(g_fr24poll_buf), "%u", s.fr24_poll_s);

  snprintf(g_html_hdr, sizeof(g_html_hdr), "<h3>Air Traffic Monitor</h3><p>%s</p>",
           ui::tr("Position in Dezimalgrad, z.&nbsp;B. 50.0379 / 8.5622",
                  "Position in decimal degrees, e.g. 50.0379 / 8.5622"));
  snprintf(g_html_keys, sizeof(g_html_keys), "<h3>%s</h3><p>%s</p>",
           ui::tr("Dienste mit Zugang (optional)", "Services with access (optional)"),
           ui::tr("Ohne Eintrag kommen die Positionen kostenlos von adsb.fi, adsb.lol oder "
                  "OpenSky. Eingetragene Dienste werden zuerst gefragt: Flightradar24 (nur "
                  "wenn unten eingeschaltet), airplanes.live, OpenSky-Konto. Zugangsdaten "
                  "bleiben im Ger&auml;t und werden hier nie wieder angezeigt.",
                  "Without entries the positions come for free from adsb.fi, adsb.lol or "
                  "OpenSky. Services entered here are asked first: Flightradar24 (only when "
                  "switched on below), airplanes.live, OpenSky account. Access data stays on "
                  "the device and is never shown here again."));
  snprintf(g_html_routes, sizeof(g_html_routes), "<h3>%s</h3><p>%s</p>",
           ui::tr("Routen (optional)", "Routes (optional)"),
           ui::tr("Start und Ziel kommen kostenlos von adsbdb. Wenn du ein Flugzeug mit BOOT "
                  "oder Touch ausw&auml;hlst, fragt das Ger&auml;t vorher die Dienste mit "
                  "Schl&uuml;ssel, in dieser Reihenfolge: AirLabs, FlightAware, "
                  "Flightradar24 (Token von oben). Gefundene Routen bleiben im Flash, "
                  "die Limits begrenzen die Abfragen pro Monat.",
                  "Origin and destination come for free from adsbdb. When you select an "
                  "aircraft with BOOT or touch, the device first asks the services with a "
                  "key, in this order: AirLabs, FlightAware, Flightradar24 (token from "
                  "above). Routes found stay in flash; the limits cap the requests per month."));
  snprintf(g_html_menu, sizeof(g_html_menu),
           "<form action='/log' method='get'><button>%s</button></form><br/>",
           ui::tr("Protokoll und Status", "Log and status"));
  snprintf(g_lbl_lat, sizeof(g_lbl_lat), "%s", ui::tr("Breitengrad", "Latitude"));
  snprintf(g_lbl_lon, sizeof(g_lbl_lon), "%s", ui::tr("L&auml;ngengrad", "Longitude"));
  snprintf(g_lbl_bright, sizeof(g_lbl_bright), "%s",
           ui::tr("Helligkeit (10&ndash;255)", "Brightness (10&ndash;255)"));
  snprintf(g_lbl_floor, sizeof(g_lbl_floor), "%s",
           ui::tr("Mindesth&ouml;he in ft (0 = alles, auch am Boden)",
                  "Minimum altitude in ft (0 = everything, incl. on the ground)"));
  g_fr24.set(ui::tr("Flightradar24: API-Token", "Flightradar24: API token"));
  g_apl.set(ui::tr("airplanes.live: API-Schl&uuml;ssel", "airplanes.live: API key"));
  g_osky_id.set(ui::tr("OpenSky: Client-ID", "OpenSky: client ID"));
  g_osky_sec.set(ui::tr("OpenSky: Client-Secret", "OpenSky: client secret"));
  g_airlabs.set(ui::tr("AirLabs: API-Schl&uuml;ssel", "AirLabs: API key"));
  g_fa.set(ui::tr("FlightAware AeroAPI: Schl&uuml;ssel", "FlightAware AeroAPI: key"));
  g_fr24pos.set(ui::tr("Flightradar24 f&uuml;r Positionen", "Flightradar24 for positions"),
                s.fr24_positions ? 1 : 0,
                {ui::tr("Nein: nur f&uuml;r Routen (spart Credits)",
                        "No: routes only (saves credits)"),
                 ui::tr("Ja: auch Positionen (viele Credits)", "Yes: positions too (many credits)")});
  {
    uint16_t used[3];
    feed::routeUsage(&used[0], &used[1], &used[2]);
    const uint16_t lim[3] = {s.lim_airlabs, s.lim_fa, s.lim_fr24};
    const char* name[3] = {"AirLabs", "FlightAware", "Flightradar24"};
    for (int i = 0; i < 3; ++i) {
      snprintf(g_lim_buf[i], sizeof(g_lim_buf[i]), "%u", lim[i]);
      snprintf(g_lbl_lim[i], sizeof(g_lbl_lim[i]), "%s: %s %u)", name[i],
               ui::tr("Routen-Abfragen pro Monat (0 = unbegrenzt; diesen Monat",
                      "route requests per month (0 = no limit; this month"),
               used[i]);
    }
  }
  snprintf(g_lbl_fr24poll, sizeof(g_lbl_fr24poll), "%s",
           ui::tr("Abfrage dieser Dienste alle &hellip; Sekunden (min. 5; OpenSky min. 20)",
                  "Query these services every &hellip; seconds (min. 5; OpenSky min. 20)"));

  g_lang.set("Sprache / Language", s.lang == Lang::En ? 1 : 0, {"Deutsch", "English"});
  g_units.set(ui::tr("Einheiten", "Units"), s.units == Units::Aviation ? 1 : 0,
              {ui::tr("Metrisch: km, m, km/h", "Metric: km, m, km/h"),
               ui::tr("Luftfahrt: nm, ft, kt", "Aviation: nm, ft, kt")});
  g_flip.set(ui::tr("Display", "Display"), s.flip ? 1 : 0,
             {ui::tr("Normal", "Normal"), ui::tr("Um 180&deg; gedreht", "Rotated by 180&deg;")});
  g_theme.set(ui::tr("Design", "Colour scheme"), static_cast<int>(s.theme),
              {ui::tr("Dunkel", "Dark"), ui::tr("Hell", "Light"),
               ui::tr("Automatisch: tags hell, nachts dunkel", "Automatic: light by day, dark at night")});
  g_motion.set(ui::tr("Bewegung", "Motion"), static_cast<int>(s.motion),
               {ui::tr("Radar: Position springt, wenn der Sweep dar&uuml;berl&auml;uft",
                       "Radar: position jumps when the sweep passes"),
                ui::tr("Flie&szlig;end: Flugzeuge gleiten durchgehend",
                       "Smooth: aircraft glide continuously")});
  g_lanweb.set(ui::tr("Einstellungen im Heimnetz", "Settings in the home network"),
               s.lan_portal ? 1 : 0,
               {ui::tr("Aus: nur &uuml;ber das Setup-WLAN", "Off: only via the setup Wi-Fi"),
                ui::tr("An: unter http://air-traffic-monitor.local und der IP des Ger&auml;ts",
                       "On: at http://air-traffic-monitor.local and the device's IP")});
  g_cycle.set(ui::tr("Auto-Modus", "Auto mode"), s.auto_cycle ? 1 : 0,
              {ui::tr("Aus: nur mit BOOT bl&auml;ttern", "Off: step with BOOT only"),
               ui::tr("An: alle 8 s n&auml;chstes Flugzeug", "On: next aircraft every 8 s")});

  if (g_p_lat != nullptr) {
    g_p_lat->setValue(g_lat_buf, 15);
    g_p_lon->setValue(g_lon_buf, 15);
    g_p_bright->setValue(g_bright_buf, 4);
    g_p_floor->setValue(g_floor_buf, 6);
    g_p_fr24poll->setValue(g_fr24poll_buf, 5);
    for (int i = 0; i < 3; ++i) g_p_lim[i]->setValue(g_lim_buf[i], 5);
  }
}

void saveParams() {
  Settings& s = settings::get();
  const double lat = atof(g_p_lat->getValue());
  const double lon = atof(g_p_lon->getValue());
  if (lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180 && (lat != 0 || lon != 0)) {
    s.lat = lat;
    s.lon = lon;
  }
  s.lang = g_lang.get() == 1 ? Lang::En : Lang::De;
  s.units = g_units.get() == 1 ? Units::Aviation : Units::Metric;
  s.flip = g_flip.get() == 1;
  s.theme = static_cast<Theme>(constrain(g_theme.get(), 0, 2));
  s.motion = g_motion.get() == 1 ? Motion::Smooth : Motion::Radar;
  s.auto_cycle = g_cycle.get() == 1;
  s.lan_portal = g_lanweb.get() == 1;
  s.brightness = static_cast<uint8_t>(constrain(atoi(g_p_bright->getValue()), 10, 255));
  s.alt_floor_ft = constrain(atol(g_p_floor->getValue()), 0L, 60000L);
  for (Secret* k : {&g_fr24, &g_apl, &g_osky_id, &g_osky_sec, &g_airlabs, &g_fa}) k->save();
  s.fr24_positions = g_fr24pos.get() == 1;
  uint16_t* lim[3] = {&s.lim_airlabs, &s.lim_fa, &s.lim_fr24};
  for (int i = 0; i < 3; ++i) {
    *lim[i] = static_cast<uint16_t>(constrain(atol(g_p_lim[i]->getValue()), 0L, 60000L));
  }
  s.fr24_poll_s = static_cast<uint16_t>(
      constrain(atoi(g_p_fr24poll->getValue()), static_cast<int>(cfg::kFr24MinPollS), 3600));
  settings::save();
  ui::setLanguage(s.lang);
  fillPortal();  // portal page and display now in the chosen language
  g_apply_pending = true;
  logbuf::printf("Settings saved: %.5f %.5f units=%d flip=%d lang=%d", s.lat, s.lon,
                static_cast<int>(s.units), s.flip, static_cast<int>(s.lang));
}

void showPortalMessage(const char* title) {
  showMessage(title, ui::tr("Mit WLAN verbinden:", "Join Wi-Fi network:"), kPortalApLine.c_str(),
              ui::tr("Dann im Browser:", "Then open in browser:"), "*192.168.4.1");
}

// --- log page (/log): status, route usage and the last log lines -----------

void htmlEscape(String& out, const char* in) {
  for (; *in; ++in) {
    switch (*in) {
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      case '&': out += "&amp;"; break;
      case '"': out += "&quot;"; break;
      default: out += *in;
    }
  }
}

void statusRow(String& page, const char* name, const String& value) {
  page += "<tr><td>";
  page += name;
  page += "</td><td>";
  htmlEscape(page, value.c_str());
  page += "</td></tr>";
}

void handleLog() {
  const Settings& s = settings::get();
  const feed::Status st = feed::status();
  const uint32_t now = millis();
  String page;
  page.reserve(14000);
  page += "<!DOCTYPE html><html><head><meta charset='utf-8'>"
          "<meta name='viewport' content='width=device-width,initial-scale=1'>"
          "<meta http-equiv='refresh' content='10'><title>Air Traffic Monitor</title><style>"
          "body{font-family:system-ui,sans-serif;margin:12px;background:#060b13;color:#e6edf3}"
          "a{color:#7cc4ff}table{border-collapse:collapse;margin:8px 0 16px}"
          "td{padding:3px 12px 3px 0;vertical-align:top}td:first-child{color:#9aa7b4}"
          "pre{white-space:pre-wrap;word-break:break-word;font-size:12px;line-height:1.45;"
          "background:#0d1520;padding:8px;border-radius:6px}</style></head><body>";
  page += "<h2>Air Traffic Monitor</h2><p><a href='/'>";
  page += ui::tr("&larr; Men&uuml;", "&larr; Menu");
  page += "</a> &middot; <a href='/param'>";
  page += ui::tr("Einstellungen", "Settings");
  page += "</a> &middot; ";
  page += ui::tr("aktualisiert sich alle 10 s", "refreshes every 10 s");
  page += "</p><h3>Status</h3><table>";

  statusRow(page, ui::tr("Datenquelle", "Data source"),
            st.last_ok_ms ? String(feed::sourceName(st.source)) + ", " +
                                String(ui::tr("vor ", "")) + String((now - st.last_ok_ms) / 1000) +
                                ui::tr(" s", " s ago")
                          : String(ui::tr("noch keine Daten", "no data yet")));
  statusRow(page, ui::tr("Flugzeuge", "Aircraft"),
            String(g_count) + ui::tr(" angezeigt, ", " shown, ") + String(st.feed_total) +
                ui::tr(" in der Antwort", " in the answer"));
  statusRow(page, ui::tr("Abfrage alle", "Polled every"), String(st.poll_interval_ms / 1000) + " s");
  if (st.fail_streak) {
    statusRow(page, ui::tr("Fehler in Folge", "Errors in a row"),
              String(st.fail_streak) + " (HTTP " + String(st.last_http_code) + ")");
  }
  if (st.key_error) {
    statusRow(page, ui::tr("Zugang", "Access"),
              String(feed::sourceName(st.key_error_source)) + ": HTTP " + String(st.key_error));
  }
  if (st.credits_left >= 0) {
    statusRow(page, ui::tr("Rest-Credits", "Credits left"),
              String(feed::sourceName(st.credits_source)) + ": " + String(st.credits_left));
  }
  uint16_t used[3];
  feed::routeUsage(&used[0], &used[1], &used[2]);
  const char* svc[3] = {"AirLabs", "FlightAware", "Flightradar24"};
  const bool have[3] = {s.airlabs_key[0] != 0, s.fa_key[0] != 0, s.fr24_key[0] != 0};
  const uint16_t lim[3] = {s.lim_airlabs, s.lim_fa, s.lim_fr24};
  for (int i = 0; i < 3; ++i) {
    if (!have[i]) continue;
    String v = String(used[i]) + " / ";
    v += lim[i] ? String(lim[i]) : String(ui::tr("unbegrenzt", "no limit"));
    statusRow(page, (String(ui::tr("Routen diesen Monat: ", "Routes this month: ")) + svc[i]).c_str(), v);
  }
  statusRow(page, ui::tr("WLAN", "Wi-Fi"), WiFi.SSID() + " (" + String(WiFi.RSSI()) + " dBm)");
  statusRow(page, "IP", WiFi.localIP().toString() + ", " + cfg::kHostname + ".local");
  statusRow(page, ui::tr("Laufzeit", "Uptime"), String(now / 3600000) + " h " + String(now / 60000 % 60) + " min");
  statusRow(page, ui::tr("Freier Speicher", "Free memory"),
            String(ESP.getFreeHeap() / 1024) + " KB RAM, " + String(ESP.getFreePsram() / 1024) + " KB PSRAM");
  page += "</table><h3>";
  page += ui::tr("Protokoll (neueste oben, Zeit in UTC)", "Log (newest first, time in UTC)");
  page += "</h3><pre>";
  logbuf::forEach([](const char* line, void* ctx) {
    String& p = *static_cast<String*>(ctx);
    htmlEscape(p, line);
    p += '\n';
  }, &page);
  page += "</pre></body></html>";
  g_wm.server->sendHeader("Cache-Control", "no-store");
  g_wm.server->send(200, "text/html; charset=utf-8", page);
}

void addWebRoutes() { g_wm.server->on("/log", HTTP_GET, handleLog); }

void setupWifiManager() {
  g_lang.create("lang");
  g_units.create("units");
  g_flip.create("flip");
  g_cycle.create("cycle");
  g_theme.create("theme");
  g_motion.create("motion");
  g_lanweb.create("lanweb");
  g_fr24pos.create("fr24pos");
  Settings& st = settings::get();
  g_fr24.create("fr24key", st.fr24_key, sizeof(st.fr24_key));
  g_apl.create("aplkey", st.apl_key, sizeof(st.apl_key));
  g_osky_id.create("oskyid", st.osky_id, sizeof(st.osky_id));
  g_osky_sec.create("oskysec", st.osky_secret, sizeof(st.osky_secret));
  g_airlabs.create("alkey", st.airlabs_key, sizeof(st.airlabs_key));
  g_fa.create("fakey", st.fa_key, sizeof(st.fa_key));
  g_p_lim[0] = new WiFiManagerParameter("limal", g_lbl_lim[0], g_lim_buf[0], 5);
  g_p_lim[1] = new WiFiManagerParameter("limfa", g_lbl_lim[1], g_lim_buf[1], 5);
  g_p_lim[2] = new WiFiManagerParameter("limfr", g_lbl_lim[2], g_lim_buf[2], 5);
  fillPortal();
  g_p_lat = new WiFiManagerParameter("lat", g_lbl_lat, g_lat_buf, 15);
  g_p_lon = new WiFiManagerParameter("lon", g_lbl_lon, g_lon_buf, 15);
  g_p_bright = new WiFiManagerParameter("bright", g_lbl_bright, g_bright_buf, 4);
  g_p_floor = new WiFiManagerParameter("floor", g_lbl_floor, g_floor_buf, 6);
  g_p_fr24poll = new WiFiManagerParameter("fr24poll", g_lbl_fr24poll, g_fr24poll_buf, 5);

  g_wm.addParameter(&g_hdr);
  for (Choice* c : {&g_lang}) {
    g_wm.addParameter(c->select);
    g_wm.addParameter(c->hidden);
  }
  g_wm.addParameter(g_p_lat);
  g_wm.addParameter(g_p_lon);
  for (Choice* c : {&g_units, &g_theme, &g_motion, &g_flip, &g_cycle, &g_lanweb}) {
    g_wm.addParameter(c->select);
    g_wm.addParameter(c->hidden);
  }
  g_wm.addParameter(g_p_bright);
  g_wm.addParameter(g_p_floor);
  g_wm.addParameter(&g_keys_hdr);
  g_wm.addParameter(g_fr24.param);
  g_wm.addParameter(g_fr24pos.select);
  g_wm.addParameter(g_fr24pos.hidden);
  for (Secret* k : {&g_apl, &g_osky_id, &g_osky_sec}) g_wm.addParameter(k->param);
  g_wm.addParameter(g_p_fr24poll);
  g_wm.addParameter(&g_routes_hdr);
  g_wm.addParameter(g_airlabs.param);
  g_wm.addParameter(g_fa.param);
  for (WiFiManagerParameter* p : g_p_lim) g_wm.addParameter(p);

  std::vector<const char*> menu = {"wifi", "param", "custom", "info", "sep", "restart", "exit"};
  g_wm.setMenu(menu);
  g_wm.setParamsPage(true);
  g_wm.setTitle("Air Traffic Monitor");
  g_wm.setDarkMode(true);
  g_wm.setConfigPortalTimeout(cfg::kPortalTimeoutSec);
  g_wm.setConnectTimeout(20);
  g_wm.setSaveParamsCallback(saveParams);
  g_wm.setAPCallback([](WiFiManager*) { showPortalMessage(ui::tr("WLAN Setup", "Wi-Fi setup")); });
  g_wm.setHostname(cfg::kHostname);
  g_wm.setCustomMenuHTML(g_html_menu);
  g_wm.setWebServerCallback(addWebRoutes);
}

// ---------------------------------------------------------------------------
// Settings and log in the home network: the same pages as the setup portal,
// served at http://air-traffic-monitor.local and the device's IP while it is
// connected (no setup Wi-Fi needed). Access data is never shown, as in the portal.

std::vector<const char*> kMenuSetup = {"wifi", "param", "custom", "info", "sep", "restart", "exit"};
std::vector<const char*> kMenuLan = {"param", "custom", "info", "sep", "restart"};
bool g_lan_web = false;

void lanWebStart() {
  if (g_lan_web || !settings::get().lan_portal || WiFi.status() != WL_CONNECTED) return;
  if (MDNS.begin(cfg::kHostname)) MDNS.addService("http", "tcp", 80);
  g_wm.setMenu(kMenuLan);
  g_wm.startWebPortal();
  g_lan_web = true;
  logbuf::printf("Settings in the home network: http://%s.local or http://%s", cfg::kHostname,
                 WiFi.localIP().toString().c_str());
}

void lanWebStop() {
  if (!g_lan_web) return;
  g_wm.stopWebPortal();
  MDNS.end();
  g_lan_web = false;
}

void applySettingsChange() {
  applyTheme();
  applyBrightness();
  applyRotation();
  clearTraffic();
  pushQuery();
}

void openPortal() {
  showPortalMessage(ui::tr("Einstellungen", "Settings"));
  lanWebStop();
  g_wm.setMenu(kMenuSetup);
  fillPortal();
  g_wm.startConfigPortal(cfg::kPortalApName);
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
  Serial.println("\nAir Traffic Monitor (T-Display-S3)");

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

  showMessage("Air Traffic", "Monitor", ui::tr("Verbinde mit WLAN ...", "Connecting to Wi-Fi ..."));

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

  // UTC from NTP for the automatic colour scheme; SNTP keeps retrying once Wi-Fi is up.
  configTime(0, 0, "pool.ntp.org", "time.google.com");

  if (connected) {
    const String ssid = "*" + WiFi.SSID();
    if (settings::get().lan_portal) {
      // where the settings are reachable from now on
      const String ip = "*http://" + WiFi.localIP().toString();
      const String host = String("*") + cfg::kHostname + ".local";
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

  // settings and log page in the home network
  if (g_lan_web) g_wm.process();
  if (g_apply_pending) {
    g_apply_pending = false;
    applySettingsChange();
    if (!settings::get().lan_portal) lanWebStop();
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
