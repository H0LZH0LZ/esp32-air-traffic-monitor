#include "ui.h"

#include <canvas/Arduino_Canvas.h>

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "aa.h"
#include "fonts/b612_aa.h"
#include "lookup.h"

namespace ui {

namespace {

Lang g_lang = Lang::De;

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// --- Palette (dark = classic radar, light = for bright rooms) ---
struct Palette {
  float blipFade;  // how far idle blips fade towards the background
  uint16_t paneBg, scopeBg, ring, ringDim, sweep, blip, blipGround, selected, military, emergency, trail, rim, panelBg, divider, text, textDim, accent, climb, descent, warn;
};
constexpr Palette kDarkPalette = {0.5f, rgb(0, 0, 0), rgb(2, 14, 5), rgb(24, 96, 44), rgb(14, 58, 27), rgb(70, 255, 120), rgb(120, 255, 150), rgb(110, 130, 115), rgb(255, 214, 0), rgb(255, 120, 60), rgb(255, 40, 40), rgb(70, 190, 100), rgb(60, 150, 80), rgb(6, 10, 14), rgb(30, 60, 45), rgb(240, 245, 240), rgb(120, 140, 135), rgb(255, 190, 50), rgb(60, 230, 90), rgb(255, 60, 50), rgb(255, 80, 60)};
constexpr Palette kLightPalette = {0.3f, rgb(226, 232, 227), rgb(244, 250, 245), rgb(110, 160, 122), rgb(196, 216, 200), rgb(30, 170, 75), rgb(0, 120, 45), rgb(125, 138, 130), rgb(200, 140, 0), rgb(225, 85, 20), rgb(215, 15, 15), rgb(70, 160, 95), rgb(60, 135, 85), rgb(246, 248, 246), rgb(180, 200, 186), rgb(18, 24, 20), rgb(92, 108, 100), rgb(185, 110, 0), rgb(15, 155, 50), rgb(210, 35, 25), rgb(205, 45, 25)};
Palette C = kDarkPalette;  // active palette

// --- Fonts (B612, anti-aliased) ---
const aa::Font& kLabel = fonts::kB612Bold9;
const aa::Font& kSmall = fonts::kB612Regular11;
const aa::Font& kBody = fonts::kB612Bold14;
const aa::Font& kValue = fonts::kB612Bold16;
const aa::Font& kRoute = fonts::kB612Bold22;

constexpr float kSweepTrailDeg = 50.0f;
constexpr int kSweepWedges = 25;

uint16_t blend(uint16_t a, uint16_t b, float t) {  // t=0 -> a, t=1 -> b
  if (t <= 0) return a;
  if (t >= 1) return b;
  return aa::mix(a, b, static_cast<uint8_t>(t * 255.0f + 0.5f));
}

float rad(float deg) { return deg * 3.14159265f / 180.0f; }

/** Screen point at bearing (0 = north, clockwise) and pixel radius from the scope center. */
void polar(float bearing_deg, float r_px, float* x, float* y) {
  *x = cfg::kRadarCx + sinf(rad(bearing_deg)) * r_px;
  *y = cfg::kRadarCy - cosf(rad(bearing_deg)) * r_px;
}

// --- Text helpers (y = baseline) ---

int16_t tw(const aa::Font& f, const char* s) {
  return static_cast<int16_t>(aa::textWidth(f, s));
}

int16_t txt(const aa::Font& f, int16_t x, int16_t y, const char* s, uint16_t color) {
  return static_cast<int16_t>(aa::text(f, x, y, s, color));
}

void textRight(const aa::Font& f, int16_t right_x, int16_t y, const char* s, uint16_t color) {
  txt(f, right_x - tw(f, s), y, s, color);
}

void textCenter(const aa::Font& f, int16_t cx, int16_t y, const char* s, uint16_t color) {
  txt(f, cx - tw(f, s) / 2, y, s, color);
}

/** Removes the last UTF-8 character of buf. */
void popChar(char* buf, size_t* n) {
  while (*n > 0) {
    const uint8_t c = static_cast<uint8_t>(buf[--*n]);
    buf[*n] = '\0';
    if ((c & 0xC0) != 0x80) break;
  }
}

/**
 * Copy s into buf so it fits max_w: first drop whole trailing words
 * ("Frankfurt am Main" -> "Frankfurt"), then cut with '.'.
 */
const char* fit(const aa::Font& f, const char* s, int16_t max_w, char* buf, size_t buf_len) {
  snprintf(buf, buf_len, "%s", s);
  if (tw(f, buf) <= max_w) return buf;
  for (char* sp = strrchr(buf, ' '); sp != nullptr; sp = strrchr(buf, ' ')) {
    *sp = '\0';
    // Also drop trailing lowercase filler words ("Frankfurt am" -> "Frankfurt").
    for (char* w = strrchr(buf, ' '); w != nullptr && islower(static_cast<unsigned char>(w[1]));
         w = strrchr(buf, ' ')) {
      *w = '\0';
    }
    if (sp != buf && tw(f, buf) <= max_w) return buf;
  }
  snprintf(buf, buf_len, "%s", s);
  size_t n = strlen(buf);
  while (n > 2 && tw(f, buf) > max_w) {
    popChar(buf, &n);
    popChar(buf, &n);
    while (n > 1 && buf[n - 1] == ' ') buf[--n] = '\0';
    if (n + 1 < buf_len) {
      buf[n++] = '.';
      buf[n] = '\0';
    }
  }
  return buf;
}

/** The largest of the fonts in which s fits max_w. */
const aa::Font& fitFont(const char* s, int16_t max_w, const aa::Font* const* fonts, int n) {
  for (int i = 0; i < n - 1; ++i) {
    if (tw(*fonts[i], s) <= max_w) return *fonts[i];
  }
  return *fonts[n - 1];
}

// --- Formatting: number and unit separately (unit is drawn small) ---

void fmtAltitude(const Aircraft& a, Units u, char* num, size_t len, const char** unit) {
  *unit = "";
  if (!a.has_alt) {
    snprintf(num, len, "---");
  } else if (a.on_ground) {
    snprintf(num, len, "%s", tr("Boden", "GND"));
  } else if (u == Units::Aviation) {
    snprintf(num, len, "%ld", static_cast<long>(a.alt_ft));
    *unit = "ft";
  } else {
    snprintf(num, len, "%ld", static_cast<long>(lroundf(a.alt_ft * 0.3048f)));
    *unit = "m";
  }
}

void fmtSpeed(const Aircraft& a, Units u, char* num, size_t len, const char** unit) {
  *unit = "";
  if (a.gs_kt < 0) {
    snprintf(num, len, "---");
  } else if (u == Units::Aviation) {
    snprintf(num, len, "%d", static_cast<int>(lroundf(a.gs_kt)));
    *unit = "kt";
  } else {
    snprintf(num, len, "%d", static_cast<int>(lroundf(a.gs_kt * kKmPerNm)));
    *unit = "km/h";
  }
}

void fmtDistance(float km, Units u, char* num, size_t len, const char** unit) {
  const float v = u == Units::Aviation ? km / kKmPerNm : km;
  *unit = u == Units::Aviation ? "nm" : "km";
  if (v < 10) {
    snprintf(num, len, "%.1f", v);
    if (g_lang == Lang::De) {
      char* dot = strchr(num, '.');
      if (dot != nullptr) *dot = ',';  // German decimal comma
    }
  } else {
    snprintf(num, len, "%d", static_cast<int>(lroundf(v)));
  }
}

void fmtRange(float km, Units u, char* buf, size_t len) {
  const float v = u == Units::Aviation ? km / kKmPerNm : km;
  snprintf(buf, len, "%d %s", static_cast<int>(lroundf(v)), u == Units::Aviation ? "nm" : "km");
}

uint16_t aircraftColor(const Aircraft& a) {
  if (a.isEmergency()) return C.emergency;
  if (a.isMilitary()) return C.military;
  if (a.on_ground) return C.blipGround;
  return C.blip;
}

// --- Radar pane ---

void drawAircraftIcon(float x, float y, float track_deg, float size, uint16_t color) {
  if (track_deg < 0) {
    aa::disc(x, y, size * 0.55f, color);
    return;
  }
  // Arrow-head silhouette pointing along the track.
  const float t = rad(track_deg);
  const float fx = sinf(t), fy = -cosf(t);  // forward
  const float rx = -fy, ry = fx;            // right
  const float nx = x + fx * size, ny = y + fy * size;                                // nose
  const float bx = x - fx * size * 0.3f, by = y - fy * size * 0.3f;                  // notch
  const float lx = x - fx * size * 0.8f - rx * size * 0.8f;                          // left
  const float ly = y - fy * size * 0.8f - ry * size * 0.8f;
  const float qx = x - fx * size * 0.8f + rx * size * 0.8f;                          // right
  const float qy = y - fy * size * 0.8f + ry * size * 0.8f;
  const float tris[] = {nx, ny, lx, ly, bx, by, nx, ny, qx, qy, bx, by};
  aa::triangles(tris, 2, color);
}

void drawScope(Arduino_Canvas* g, const Frame& f) {
  const float cx = cfg::kRadarCx, cy = cfg::kRadarCy, R = cfg::kRadarRadius;
  const int16_t pane_w = cfg::kRadarPaneW;

  aa::clip(cfg::kRadarPaneX, 0, cfg::kRadarPaneX + pane_w, cfg::kScreenH);
  g->fillRect(cfg::kRadarPaneX, 0, pane_w, cfg::kScreenH, C.paneBg);
  aa::disc(cx, cy, R + 1, C.scopeBg);

  // Sweep: fading wedges behind the leading edge.
  const float wedge = kSweepTrailDeg / kSweepWedges;
  for (int i = kSweepWedges - 1; i >= 0; --i) {
    const float a0 = f.sweep_deg - (i + 1) * wedge;
    const float a1 = f.sweep_deg - i * wedge + 0.4f;
    const float fade = static_cast<float>(i) / kSweepWedges;
    const uint16_t c = blend(blend(C.scopeBg, C.sweep, 0.45f), C.scopeBg, powf(fade, 0.7f));
    float x0, y0, x1, y1;
    polar(a0, R, &x0, &y0);
    polar(a1, R, &x1, &y1);
    g->fillTriangle(cx, cy, lroundf(x0), lroundf(y0), lroundf(x1), lroundf(y1), c);
  }

  // Grid
  g->drawFastHLine(cx - R, cy, 2 * R, C.ringDim);
  g->drawFastVLine(cx, cy - R, 2 * R, C.ringDim);
  for (int i = 1; i <= 2; ++i) aa::ring(cx, cy, R * i / 3, 1.0f, C.ringDim);
  aa::ring(cx, cy, R * 2 / 3 + R / 3, 1.0f, C.ring);
  aa::ring(cx, cy, R + 1.5f, 1.3f, C.ring);
  for (int a = 0; a < 360; a += 30) {
    float x0, y0, x1, y1;
    polar(a, R - (a % 90 == 0 ? 7 : 4), &x0, &y0);
    polar(a, R + 1, &x1, &y1);
    aa::line(x0, y0, x1, y1, 1.0f, C.ring);
  }

  // Leading sweep edge on top of the grid.
  {
    float x, y;
    polar(f.sweep_deg, R, &x, &y);
    aa::line(cx, cy, x, y, 1.4f, C.sweep);
  }

  // North marker just inside the outer ring.
  g->fillRect(cx - 5, cy - R + 4, 11, 11, C.scopeBg);
  textCenter(kSmall, cx + 1, cy - R + 14, "N", C.text);

  // Home
  aa::line(cx - 3, cy, cx + 3, cy, 1.0f, C.text);
  aa::line(cx, cy - 3, cx, cy + 3, 1.0f, C.text);

  const float px_per_km = R / f.range_km;
  const float r2 = R * R;

  // Position trails: bright and a little wider at the aircraft, fading smoothly
  // with the age of each point (not its index, so nothing jumps when a point is added).
  // In radar mode a point only gets older when the sweep passes over it.
  constexpr float kFadeMs = cfg::kTrailPoints * cfg::kSweepPeriodMs;
  auto strength = [&](uint32_t t_ms, float east, float north) {
    float age = static_cast<float>(f.now_ms - t_ms);
    if (f.radar_motion) {
      const float brg = atan2f(east, north) * 180.0f / 3.14159265f;
      const float since = fmodf(f.sweep_deg - brg + 720.0f, 360.0f) / 360.0f * cfg::kSweepPeriodMs;
      age = age > since ? age - since : 0;  // age when the sweep last passed here
    }
    const float x = 1.0f - age / kFadeMs;
    return x <= 0 ? 0.0f : powf(x, 1.4f);
  };
  // Short flash where the sweep has just passed (fades over a quarter turn).
  auto flash = [&](float east, float north) {
    const float brg = atan2f(east, north) * 180.0f / 3.14159265f;
    const float g = 1.0f - fmodf(f.sweep_deg - brg + 720.0f, 360.0f) / 90.0f;
    return g <= 0 ? 0.0f : g * g;
  };
  for (int t = 0; t < f.trail_count; ++t) {
    const Trail& tr = f.trails[t];
    if (!tr.visible) continue;
    const int n = tr.count + (tr.live_tail && tr.count > 0 ? 1 : 0);
    for (int k = 0; k + 1 < n; ++k) {
      const bool tail = k + 1 == tr.count;  // last piece up to the moving aircraft
      const float x0 = cx + tr.east_km[k] * px_per_km, y0 = cy - tr.north_km[k] * px_per_km;
      const float x1 = cx + (tail ? tr.tail_east_km : tr.east_km[k + 1]) * px_per_km;
      const float y1 = cy - (tail ? tr.tail_north_km : tr.north_km[k + 1]) * px_per_km;
      if ((x0 - cx) * (x0 - cx) + (y0 - cy) * (y0 - cy) > r2) continue;
      if ((x1 - cx) * (x1 - cx) + (y1 - cy) * (y1 - cy) > r2) continue;
      const float e1 = tail ? tr.tail_east_km : tr.east_km[k + 1];
      const float n1 = tail ? tr.tail_north_km : tr.north_km[k + 1];
      const float s0 = strength(tr.t_ms[k], tr.east_km[k], tr.north_km[k]);
      const float s1 = tail ? 1.0f : strength(tr.t_ms[k + 1], e1, n1);
      if (s0 < 0.02f && s1 < 0.02f) continue;
      const float g0 = flash(tr.east_km[k], tr.north_km[k]), g1 = flash(e1, n1);
      aa::lineGradient(x0, y0, x1, y1, 0.6f + (0.9f + 0.4f * g0) * s0,
                       0.6f + (0.9f + 0.4f * g1) * s1, static_cast<uint8_t>((190 + 65 * g0) * s0),
                       static_cast<uint8_t>((190 + 65 * g1) * s1), C.trail, k == 0, k + 2 == n);
    }
  }

  // Aircraft (selected one is drawn last, on top)
  for (int pass = 0; pass < 2; ++pass) {
    for (int i = 0; i < f.count; ++i) {
      const bool sel = i == f.selected;
      if ((pass == 1) != sel) continue;
      const Aircraft& a = f.aircraft[i];
      if (a.hidden) continue;

      if (a.dist_km > f.range_km) {
        // Beyond the outer ring: small dot just inside the rim.
        float x, y;
        polar(a.bearing_deg, R - 4, &x, &y);
        aa::disc(x, y, 1.5f, sel ? C.selected : C.rim);
        continue;
      }

      float x, y;
      polar(a.bearing_deg, a.dist_km * px_per_km, &x, &y);

      if (sel) {
        drawAircraftIcon(x, y, a.track_deg, 6.5f, C.selected);
        // Corner brackets, anti-aliased at the exact (sub-pixel) position so they
        // glide along with the symbol instead of hopping from pixel to pixel.
        const float s = 10.0f, l = 3.5f;
        for (int sx = -1; sx <= 1; sx += 2) {
          for (int sy = -1; sy <= 1; sy += 2) {
            const float ex = x + sx * s, ey = y + sy * s;
            aa::line(ex - sx * l, ey, ex, ey, 1.2f, C.selected);
            aa::line(ex, ey - sy * l, ex, ey, 1.2f, C.selected);
          }
        }
        // Callsign tag, kept inside the pane; also sub-pixel so it moves with the brackets.
        const char* lbl = a.label();
        const int16_t w = tw(kSmall, lbl);
        float tx = x + 14;
        if (tx + w > pane_w - 2) tx = x - 14 - w;
        float ty = y + 4;  // baseline
        if (ty < 11) ty = 11;
        if (ty > cfg::kScreenH - 3) ty = cfg::kScreenH - 3;
        const float rx0 = tx - 2, ry0 = ty - 10, rx1 = tx + w + 2, ry1 = ty + 3;
        const float rect[] = {rx0, ry0, rx1, ry0, rx1, ry1, rx0, ry0, rx1, ry1, rx0, ry1};
        aa::triangles(rect, 2, C.paneBg);
        aa::textAt(kSmall, tx, ty, lbl, C.selected);
      } else {
        // Blips light up as the sweep passes and fade over one rotation.
        float since = fmodf(f.sweep_deg - a.bearing_deg + 720.0f, 360.0f) / 360.0f;
        const float glow = 1.0f - since;
        const uint16_t base = aircraftColor(a);
        const uint16_t c = blend(blend(base, C.scopeBg, C.blipFade), base, glow * glow);
        drawAircraftIcon(x, y, a.track_deg, 4.5f, c);
      }
    }
  }

  // Corner info
  char buf[24];
  fmtRange(f.range_km, f.units, buf, sizeof(buf));
  txt(kSmall, 2, 10, buf, C.textDim);

  const int in_range = countInRange(f.aircraft, f.count, f.range_km);
  snprintf(buf, sizeof(buf), "%d", in_range);
  textRight(kSmall, pane_w - 2, 10, buf, C.textDim);
  drawAircraftIcon(pane_w - 2 - tw(kSmall, buf) - 7, 6, 45, 3.5f, C.textDim);

  const int16_t yb = cfg::kScreenH - 3;
  if (f.auto_cycle) {
    txt(kSmall, 2, yb, "AUTO", C.accent);
  }

  if (!f.wifi_ok) {
    textRight(kSmall, pane_w - 2, yb, "WLAN", C.warn);
  } else if (!f.has_data) {
    textRight(kSmall, pane_w - 2, yb, "...", C.textDim);
  } else if (f.data_age_ms > f.stale_after_ms) {
    snprintf(buf, sizeof(buf), "%lus", static_cast<unsigned long>(f.data_age_ms / 1000));
    textRight(kSmall, pane_w - 2, yb, buf, C.warn);
  } else if (f.key_error_tag != nullptr && f.key_error != 0) {
    snprintf(buf, sizeof(buf), "%s %d", f.key_error_tag, f.key_error);  // next sources are used meanwhile
    textRight(kSmall, pane_w - 2, yb, buf, C.warn);
  } else if (f.source_tag != nullptr) {
    textRight(kSmall, pane_w - 2, yb, f.source_tag, C.textDim);
  }
  aa::noClip();
}

// --- Info pane ---

/** Label above, value (with a small unit after it) below; y = top of the cell. */
void drawCell(int16_t x, int16_t y, int16_t w, const char* label, const char* value,
              const char* unit, uint16_t value_color) {
  txt(kLabel, x, y + 8, label, C.textDim);
  const int16_t unit_w = (unit != nullptr && unit[0]) ? tw(kSmall, unit) + 3 : 0;
  static const aa::Font* const kFonts[] = {&fonts::kB612Bold16, &fonts::kB612Bold14};
  const aa::Font& vf = fitFont(value, w - 2 - unit_w, kFonts, 2);
  char buf[16];
  fit(vf, value, w - 2 - unit_w, buf, sizeof(buf));
  const int16_t end = txt(vf, x, y + 23, buf, value_color);
  if (unit_w > 0) {
    txt(kSmall, end + 3, y + 23, unit, C.textDim);
  }
}

void drawInfo(Arduino_Canvas* g, const Frame& f) {
  const int16_t x0 = cfg::kInfoPaneX, w = cfg::kInfoPaneW;
  const int16_t xr = x0 + w - 4;  // right text edge
  const int16_t xl = x0 + 4;      // left text edge

  g->fillRect(cfg::kRadarPaneW, 0, cfg::kScreenW - cfg::kRadarPaneW, cfg::kScreenH, C.panelBg);
  g->drawFastVLine(cfg::kRadarPaneW, 0, cfg::kScreenH, C.divider);
  aa::clip(x0, 0, cfg::kScreenW, cfg::kScreenH);

  char buf[48];
  char fitted[48];

  if (f.selected < 0 || f.selected >= f.count) {
    const int16_t cx = x0 + w / 2;
    if (!f.wifi_ok) {
      textCenter(kValue, cx, 70, tr("Kein WLAN", "No Wi-Fi"), C.warn);
      textCenter(kSmall, cx, 90, tr("verbinde ...", "connecting ..."), C.textDim);
      textCenter(kSmall, cx, 108, tr("KEY 8 s: Setup", "KEY 8 s: setup"), C.textDim);
    } else if (!f.has_data) {
      textCenter(kValue, cx, 70, tr("Lade Daten", "Loading data"), C.text);
      if (f.http_error != 0) {
        snprintf(buf, sizeof(buf), tr("Fehler HTTP %d", "HTTP error %d"), f.http_error);
        textCenter(kSmall, cx, 90, buf, C.warn);
      } else {
        textCenter(kSmall, cx, 90, "adsb.fi ...", C.textDim);
      }
    } else {
      textCenter(kValue, cx, 70, tr("Kein Verkehr", "No traffic"), C.text);
      fmtRange(f.range_km, f.units, buf, sizeof(buf));
      char line[64];
      snprintf(line, sizeof(line), tr("im Umkreis von %s", "within %s"), buf);
      textCenter(kSmall, cx, 90, line, C.textDim);
      textCenter(kSmall, cx, 108, tr("KEY: Reichweite +", "KEY: range +"), C.textDim);
    }
    aa::noClip();
    return;
  }

  const Aircraft& a = f.aircraft[f.selected];
  const RouteInfo* r = f.route;
  const bool have_route = r != nullptr && r->state == RouteInfo::State::Found;
  const char* unit = "";

  // Header: callsign + index
  snprintf(buf, sizeof(buf), "%d/%d", f.selected + 1, f.count);
  textRight(kSmall, xr, 11, buf, C.textDim);
  const int16_t idx_w = tw(kSmall, buf);

  static const aa::Font* const kTitleFonts[] = {&fonts::kB612Bold26, &fonts::kB612Bold22,
                                                &fonts::kB612Bold18};
  const uint16_t title_color =
      a.isEmergency() ? C.emergency : (a.isMilitary() ? C.military : C.text);
  txt(fitFont(a.label(), w - idx_w - 12, kTitleFonts, 3), xl, 24, a.label(), title_color);

  // Airline / operator line
  const char* operator_name = nullptr;
  uint16_t operator_color = C.textDim;
  if (a.isEmergency()) {
    operator_name = strcmp(a.squawk, "7500") == 0   ? tr("NOTFALL 7500", "HIJACK 7500")
                    : strcmp(a.squawk, "7600") == 0 ? tr("FUNKAUSFALL", "RADIO FAILURE")
                                                    : tr("NOTFALL 7700", "EMERGENCY 7700");
    operator_color = C.emergency;
  } else if (have_route && r->airline[0]) {
    operator_name = r->airline;
  } else if (a.isMilitary()) {
    operator_name = "MIL";
    operator_color = C.military;
  } else if (r != nullptr && r->state == RouteInfo::State::Pending) {
    operator_name = "...";
  } else if (const char* tn = lookup::typeName(a.type)) {
    operator_name = tn;  // e.g. "Cessna 172 Skyhawk" for private flights
  }
  if (operator_name != nullptr) {
    txt(kBody, xl, 42, fit(kBody, operator_name, w - 8, fitted, sizeof(fitted)), operator_color);
  }

  // Route
  const int16_t route_y = 66;
  if (have_route && r->origin_code[0] && r->dest_code[0]) {
    txt(kRoute, xl, route_y, r->origin_code, C.accent);
    textRight(kRoute, xr, route_y, r->dest_code, C.accent);
    // plane arrow centered in the gap between the two codes
    const int16_t gap_l = xl + tw(kRoute, r->origin_code);
    const int16_t gap_r = xr - tw(kRoute, r->dest_code);
    const float mid = (gap_l + gap_r) / 2.0f;
    aa::line(mid - 11, route_y - 8, mid - 3, route_y - 8, 1.0f, C.textDim);
    drawAircraftIcon(mid + 2, route_y - 8, 90, 5.0f, C.text);
    // City names share the row: a short one leaves its space to a long one
    // ("Leipzig" / "East Midlands"), only when both are long each gets half.
    const int16_t avail = (xr - xl) - 8;
    const int16_t wo = tw(kSmall, r->origin_city), wd = tw(kSmall, r->dest_city);
    int16_t mo = avail / 2, md = avail / 2;
    if (wo + wd <= avail) {
      mo = wo;
      md = wd;
    } else if (wo < avail / 2) {
      md = avail - wo;
    } else if (wd < avail / 2) {
      mo = avail - wd;
    }
    txt(kSmall, xl, route_y + 12, fit(kSmall, r->origin_city, mo, fitted, sizeof(fitted)),
        C.textDim);
    textRight(kSmall, xr, route_y + 12, fit(kSmall, r->dest_city, md, fitted, sizeof(fitted)),
              C.textDim);
  } else {
    const char* msg = tr("Route unbekannt", "Route unknown");
    if (a.callsign[0] == '\0') {
      msg = tr("kein Rufzeichen", "no callsign");
    } else if (r == nullptr || r->state == RouteInfo::State::Pending ||
               r->state == RouteInfo::State::None) {
      msg = tr("Route wird geladen", "Loading route");
    }
    txt(kSmall, xl, route_y - 4, msg, C.textDim);
  }

  // Divider on the same row as the radar's horizontal line (kRadarCy).
  g->drawFastHLine(x0 + 3, cfg::kRadarCy, w - 6, C.divider);

  // Data grid: 2 columns x 3 rows.
  const int16_t col_w = (w - 8) / 2;
  const int16_t c1 = xl, c2 = xl + col_w + 2;
  int16_t y = cfg::kRadarCy + 3;

  fmtAltitude(a, f.units, buf, sizeof(buf), &unit);
  const char* alt_label = tr("HÖHE", "ALT");
  drawCell(c1, y, col_w, alt_label, buf, unit, C.text);
  if (a.has_vrate && !a.on_ground && (a.vrate_fpm > 250 || a.vrate_fpm < -250)) {
    // climb / descent arrow next to the label
    const float ax = c1 + tw(kLabel, alt_label) + 7, ay = y + 4.5f;
    if (a.vrate_fpm > 0) {
      const float up[] = {ax - 3.5f, ay + 3, ax + 3.5f, ay + 3, ax, ay - 3};
      aa::triangles(up, 1, C.climb);
    } else {
      const float dn[] = {ax - 3.5f, ay - 3, ax + 3.5f, ay - 3, ax, ay + 3};
      aa::triangles(dn, 1, C.descent);
    }
  }
  fmtSpeed(a, f.units, buf, sizeof(buf), &unit);
  drawCell(c2, y, col_w, tr("TEMPO", "SPEED"), buf, unit, C.text);

  y += 27;
  fmtDistance(a.dist_km, f.units, buf, sizeof(buf), &unit);
  drawCell(c1, y, col_w, tr("ENTFERNUNG", "DISTANCE"), buf, unit, C.text);
  if (a.track_deg >= 0) {
    snprintf(buf, sizeof(buf), "%03d°", static_cast<int>(lroundf(a.track_deg)) % 360);
  } else {
    snprintf(buf, sizeof(buf), "---");
  }
  drawCell(c2, y, col_w, tr("KURS", "TRACK"), buf, nullptr, C.text);

  y += 27;
  drawCell(c1, y, col_w, tr("TYP", "TYPE"), a.type[0] ? a.type : "---", nullptr, C.text);
  if (a.isEmergency()) {
    drawCell(c2, y, col_w, "SQUAWK", a.squawk, nullptr, C.emergency);
  } else {
    drawCell(c2, y, col_w, tr("KENNUNG", "REG"), a.reg[0] ? a.reg : "---", nullptr, C.text);
  }
  aa::noClip();
}

}  // namespace

void setLanguage(Lang lang) { g_lang = lang; }

void setTheme(bool light) { C = light ? kLightPalette : kDarkPalette; }

const char* tr(const char* de, const char* en) { return g_lang == Lang::En ? en : de; }

int countInRange(const Aircraft* list, int count, float range_km) {
  int n = 0;
  for (int i = 0; i < count; ++i) {
    if (list[i].dist_km <= range_km) ++n;
  }
  return n;
}

void drawFrame(Arduino_Canvas* g, const Frame& f) {
  aa::begin(g->getFramebuffer(), g->width(), g->height());
  drawScope(g, f);
  drawInfo(g, f);
}

void drawMessage(Arduino_Canvas* g, const char* title, const char* line1, const char* line2,
                 const char* line3, const char* line4, const char* line5) {
  aa::begin(g->getFramebuffer(), g->width(), g->height());
  g->fillScreen(C.panelBg);
  // little scope as logo
  const float cx = 44, cy = cfg::kScreenH / 2, r = 34;
  aa::disc(cx, cy, r, C.scopeBg);
  for (int i = 11; i >= 0; --i) {
    const float a0 = rad(45 - (i + 1) * 4.0f), a1 = rad(45 - i * 4.0f + 0.5f);
    const uint16_t c = blend(blend(C.scopeBg, C.sweep, 0.45f), C.scopeBg, i / 12.0f);
    g->fillTriangle(cx, cy, lroundf(cx + sinf(a0) * r), lroundf(cy - cosf(a0) * r),
                    lroundf(cx + sinf(a1) * r), lroundf(cy - cosf(a1) * r), c);
  }
  for (int i = 1; i <= 3; ++i) aa::ring(cx, cy, r * i / 3, 1.0f, i == 3 ? C.ring : C.ringDim);
  aa::line(cx, cy, cx + sinf(rad(45)) * r, cy - cosf(rad(45)) * r, 1.4f, C.sweep);
  drawAircraftIcon(cx - 12, cy + 10, 60, 4.5f, C.blip);
  drawAircraftIcon(cx + 8, cy - 18, 200, 4.5f, C.selected);

  const int16_t x = 92;
  txt(fonts::kB612Bold22, x, 40, title, C.text);
  const char* lines[] = {line1, line2, line3, line4, line5};
  // five lines (setup Wi-Fi with password) are set a little closer together
  const int16_t step = line5 != nullptr ? 20 : 22;
  int16_t y = line5 != nullptr ? 62 : 66;
  for (const char* l : lines) {
    if (l != nullptr) {
      // A leading '*' highlights the line (SSID, URL, ...).
      const bool hi = l[0] == '*';
      txt(hi ? fonts::kB612Bold14 : kBody, x, y, hi ? l + 1 : l, hi ? C.accent : C.textDim);
    }
    y += step;
  }
}

}  // namespace ui
