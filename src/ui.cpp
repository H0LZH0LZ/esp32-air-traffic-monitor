#include "ui.h"

#include <Arduino_GFX.h>

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "fonts/MontserratBold10pt7b.h"
#include "fonts/MontserratBold12pt7b.h"
#include "fonts/MontserratBold14pt7b.h"
#include "fonts/MontserratBold8pt7b.h"
#include "fonts/MontserratBold9pt7b.h"

namespace ui {

namespace {

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

// --- Palette ---
constexpr uint16_t kBlack = rgb(0, 0, 0);
constexpr uint16_t kScopeBg = rgb(2, 14, 5);
constexpr uint16_t kRing = rgb(24, 96, 44);
constexpr uint16_t kRingDim = rgb(14, 58, 27);
constexpr uint16_t kSweep = rgb(70, 255, 120);
constexpr uint16_t kBlip = rgb(120, 255, 150);
constexpr uint16_t kBlipGround = rgb(110, 130, 115);
constexpr uint16_t kSelected = rgb(255, 214, 0);
constexpr uint16_t kMilitary = rgb(255, 120, 60);
constexpr uint16_t kEmergency = rgb(255, 40, 40);
constexpr uint16_t kTrail = rgb(70, 190, 100);
constexpr uint16_t kRim = rgb(60, 150, 80);

constexpr uint16_t kPanelBg = rgb(6, 10, 14);
constexpr uint16_t kDivider = rgb(30, 60, 45);
constexpr uint16_t kText = rgb(240, 245, 240);
constexpr uint16_t kTextDim = rgb(120, 140, 135);
constexpr uint16_t kAccent = rgb(255, 190, 50);
constexpr uint16_t kCyan = rgb(0, 220, 255);
constexpr uint16_t kMagenta = rgb(255, 80, 220);
constexpr uint16_t kWarn = rgb(255, 80, 60);

constexpr float kSweepTrailDeg = 50.0f;
constexpr int kSweepWedges = 25;

uint16_t blend(uint16_t a, uint16_t b, float t) {  // t=0 -> a, t=1 -> b
  if (t <= 0) return a;
  if (t >= 1) return b;
  const int ar = (a >> 11) & 0x1F, ag = (a >> 5) & 0x3F, ab = a & 0x1F;
  const int br = (b >> 11) & 0x1F, bg = (b >> 5) & 0x3F, bb = b & 0x1F;
  const int r = ar + static_cast<int>((br - ar) * t);
  const int g = ag + static_cast<int>((bg - ag) * t);
  const int bl = ab + static_cast<int>((bb - ab) * t);
  return static_cast<uint16_t>((r << 11) | (g << 5) | bl);
}

float rad(float deg) { return deg * 3.14159265f / 180.0f; }

/** Screen point at bearing (0 = north, clockwise) and pixel radius from the scope center. */
void polar(float bearing_deg, float r_px, float* x, float* y) {
  *x = cfg::kRadarCx + sinf(rad(bearing_deg)) * r_px;
  *y = cfg::kRadarCy - cosf(rad(bearing_deg)) * r_px;
}

// --- Text helpers ---

void useFont(Arduino_GFX* g, const GFXfont* f) {
  g->setFont(f);
  g->setTextSize(1);
}

void useSmallFont(Arduino_GFX* g) {
  g->setFont(static_cast<const GFXfont*>(nullptr));
  g->setTextSize(1);
}

int16_t textWidth(Arduino_GFX* g, const char* s) {
  int16_t x1, y1;
  uint16_t w, h;
  g->getTextBounds(s, 0, 50, &x1, &y1, &w, &h);
  // Advance-based width is more stable for alignment than ink bounds.
  return static_cast<int16_t>(w + (x1 > 0 ? x1 : 0));
}

void text(Arduino_GFX* g, int16_t x, int16_t y, const char* s, uint16_t color) {
  g->setTextColor(color);
  g->setCursor(x, y);
  g->print(s);
}

void textRight(Arduino_GFX* g, int16_t right_x, int16_t y, const char* s, uint16_t color) {
  text(g, right_x - textWidth(g, s), y, s, color);
}

void textCenter(Arduino_GFX* g, int16_t cx, int16_t y, const char* s, uint16_t color) {
  text(g, cx - textWidth(g, s) / 2, y, s, color);
}

/**
 * Copy s into buf so it fits max_w with the current font: first drop whole
 * trailing words ("Frankfurt am Main" -> "Frankfurt"), then cut with '.'.
 */
const char* fit(Arduino_GFX* g, const char* s, int16_t max_w, char* buf, size_t buf_len) {
  snprintf(buf, buf_len, "%s", s);
  if (textWidth(g, buf) <= max_w) return buf;
  for (char* sp = strrchr(buf, ' '); sp != nullptr; sp = strrchr(buf, ' ')) {
    *sp = '\0';
    // Also drop trailing lowercase filler words ("Frankfurt am" -> "Frankfurt").
    for (char* w = strrchr(buf, ' '); w != nullptr && islower(static_cast<unsigned char>(w[1]));
         w = strrchr(buf, ' ')) {
      *w = '\0';
    }
    if (sp != buf && textWidth(g, buf) <= max_w) return buf;
  }
  snprintf(buf, buf_len, "%s", s);
  size_t n = strlen(buf);
  while (n > 2 && textWidth(g, buf) > max_w) {
    buf[--n] = '\0';
    while (n > 1 && buf[n - 2] == ' ') buf[--n] = '\0';
    buf[n - 1] = '.';
  }
  return buf;
}

/** Use the largest of the fonts in which s fits max_w. */
void fitFont(Arduino_GFX* g, const char* s, int16_t max_w, const GFXfont* const* fonts, int n) {
  for (int i = 0; i < n; ++i) {
    useFont(g, fonts[i]);
    if (textWidth(g, s) <= max_w) return;
  }
}

// --- Formatting: number and unit separately (unit is drawn small) ---

void fmtAltitude(const Aircraft& a, Units u, char* num, size_t len, const char** unit) {
  *unit = "";
  if (!a.has_alt) {
    snprintf(num, len, "---");
  } else if (a.on_ground) {
    snprintf(num, len, "Boden");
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
  } else {
    snprintf(num, len, "%d", static_cast<int>(lroundf(v)));
  }
}

void fmtRange(float km, Units u, char* buf, size_t len) {
  const float v = u == Units::Aviation ? km / kKmPerNm : km;
  snprintf(buf, len, "%d %s", static_cast<int>(lroundf(v)), u == Units::Aviation ? "nm" : "km");
}

uint16_t aircraftColor(const Aircraft& a) {
  if (a.isEmergency()) return kEmergency;
  if (a.isMilitary()) return kMilitary;
  if (a.on_ground) return kBlipGround;
  return kBlip;
}

// --- Radar pane ---

void drawAircraftIcon(Arduino_GFX* g, float x, float y, float track_deg, float size,
                      uint16_t color) {
  if (track_deg < 0) {
    const int s = static_cast<int>(size * 0.6f);
    g->fillRect(static_cast<int16_t>(x) - s, static_cast<int16_t>(y) - s, 2 * s + 1, 2 * s + 1,
                color);
    return;
  }
  // Arrow-head silhouette pointing along the track.
  const float t = rad(track_deg);
  const float fx = sinf(t), fy = -cosf(t);  // forward
  const float rx = -fy, ry = fx;            // right
  const float nx = x + fx * size, ny = y + fy * size;
  const float lx = x - fx * size * 0.8f - rx * size * 0.8f;
  const float ly = y - fy * size * 0.8f - ry * size * 0.8f;
  const float qx = x - fx * size * 0.8f + rx * size * 0.8f;
  const float qy = y - fy * size * 0.8f + ry * size * 0.8f;
  const float bx = x - fx * size * 0.3f, by = y - fy * size * 0.3f;
  g->fillTriangle(nx, ny, lx, ly, bx, by, color);
  g->fillTriangle(nx, ny, qx, qy, bx, by, color);
}

void drawScope(Arduino_GFX* g, const Frame& f) {
  const int cx = cfg::kRadarCx, cy = cfg::kRadarCy, R = cfg::kRadarRadius;

  g->fillRect(cfg::kRadarPaneX, 0, cfg::kRadarPaneW, cfg::kScreenH, kBlack);
  g->fillCircle(cx, cy, R + 1, kScopeBg);

  // Sweep: fading wedges behind the leading edge.
  const float wedge = kSweepTrailDeg / kSweepWedges;
  for (int i = kSweepWedges - 1; i >= 0; --i) {
    const float a0 = f.sweep_deg - (i + 1) * wedge;
    const float a1 = f.sweep_deg - i * wedge + 0.4f;
    const float fade = static_cast<float>(i) / kSweepWedges;
    const uint16_t c = blend(blend(kScopeBg, kSweep, 0.45f), kScopeBg, powf(fade, 0.7f));
    float x0, y0, x1, y1;
    polar(a0, R, &x0, &y0);
    polar(a1, R, &x1, &y1);
    g->fillTriangle(cx, cy, x0, y0, x1, y1, c);
  }

  // Grid
  for (int i = 1; i <= 3; ++i) {
    g->drawCircle(cx, cy, R * i / 3, i == 3 ? kRing : kRingDim);
  }
  g->drawCircle(cx, cy, R + 1, kRing);
  for (int a = 0; a < 360; a += 30) {
    float x0, y0, x1, y1;
    polar(a, R - (a % 90 == 0 ? 6 : 3), &x0, &y0);
    polar(a, R, &x1, &y1);
    g->drawLine(x0, y0, x1, y1, kRing);
  }
  g->drawFastHLine(cx - R, cy, 2 * R, kRingDim);
  g->drawFastVLine(cx, cy - R, 2 * R, kRingDim);

  // Leading sweep edge on top of the grid.
  {
    float x, y;
    polar(f.sweep_deg, R, &x, &y);
    g->drawLine(cx, cy, x, y, kSweep);
  }

  // North marker
  useSmallFont(g);
  g->fillRect(cx - 4, cy - R - 4, 9, 10, kBlack);
  text(g, cx - 2, cy - R - 3, "N", kText);

  // Home
  g->drawFastHLine(cx - 3, cy, 7, kText);
  g->drawFastVLine(cx, cy - 3, 7, kText);

  const float px_per_km = R / f.range_km;

  // Position trails
  for (int t = 0; t < f.trail_count; ++t) {
    const Trail& tr = f.trails[t];
    for (int k = 0; k + 1 < tr.count; ++k) {  // last point = current position
      const float x = cx + tr.east_km[k] * px_per_km;
      const float y = cy - tr.north_km[k] * px_per_km;
      const float dx = x - cx, dy = y - cy;
      if (dx * dx + dy * dy > static_cast<float>(R * R)) continue;
      const float age = static_cast<float>(tr.count - 1 - k) / cfg::kTrailPoints;
      g->drawPixel(static_cast<int16_t>(x), static_cast<int16_t>(y),
                   blend(kTrail, kScopeBg, age * 0.7f));
    }
  }

  // Aircraft (selected one is drawn last, on top)
  for (int pass = 0; pass < 2; ++pass) {
    for (int i = 0; i < f.count; ++i) {
      const bool sel = i == f.selected;
      if ((pass == 1) != sel) continue;
      const Aircraft& a = f.aircraft[i];

      if (a.dist_km > f.range_km) {
        // Beyond the outer ring: small tick on the rim.
        float x, y;
        polar(a.bearing_deg, R + 4, &x, &y);
        g->fillRect(static_cast<int16_t>(x) - 1, static_cast<int16_t>(y) - 1, 3, 3,
                    sel ? kSelected : kRim);
        continue;
      }

      float x, y;
      polar(a.bearing_deg, a.dist_km * px_per_km, &x, &y);

      if (sel) {
        drawAircraftIcon(g, x, y, a.track_deg, 6.5f, kSelected);
        // Corner brackets
        const int16_t bx = static_cast<int16_t>(x), by = static_cast<int16_t>(y);
        const int s = 10, l = 4;
        for (int sx = -1; sx <= 1; sx += 2) {
          for (int sy = -1; sy <= 1; sy += 2) {
            const int16_t ex = bx + sx * s, ey = by + sy * s;
            g->drawFastHLine(sx < 0 ? ex : ex - l + 1, ey, l, kSelected);
            g->drawFastVLine(ex, sy < 0 ? ey : ey - l + 1, l, kSelected);
          }
        }
        // Callsign tag, kept inside the pane.
        useSmallFont(g);
        const char* lbl = a.label();
        const int16_t w = textWidth(g, lbl);
        int16_t tx = bx + 13;
        if (tx + w > cfg::kRadarPaneW - 2) tx = bx - 13 - w;
        int16_t ty = by - 4;
        if (ty < 2) ty = 2;
        if (ty > cfg::kScreenH - 10) ty = cfg::kScreenH - 10;
        g->fillRect(tx - 1, ty - 1, w + 2, 9, kBlack);
        text(g, tx, ty, lbl, kSelected);
      } else {
        // Blips light up as the sweep passes and fade over one rotation.
        float since = fmodf(f.sweep_deg - a.bearing_deg + 720.0f, 360.0f) / 360.0f;
        const float glow = 1.0f - since;
        const uint16_t base = aircraftColor(a);
        const uint16_t c = blend(blend(base, kScopeBg, 0.5f), base, glow * glow);
        drawAircraftIcon(g, x, y, a.track_deg, 4.5f, c);
      }
    }
  }

  // Corner info
  useSmallFont(g);
  char buf[24];
  fmtRange(f.range_km, f.units, buf, sizeof(buf));
  text(g, 2, 2, buf, kTextDim);

  const int in_range = countInRange(f.aircraft, f.count, f.range_km);
  snprintf(buf, sizeof(buf), "%d", in_range);
  textRight(g, cfg::kRadarPaneW - 2, 2, buf, kTextDim);
  drawAircraftIcon(g, cfg::kRadarPaneW - 2 - textWidth(g, buf) - 7, 5, 45, 3.5f, kTextDim);

  if (f.auto_cycle) {
    text(g, 2, cfg::kScreenH - 9, "AUTO", kAccent);
  }

  if (!f.wifi_ok) {
    textRight(g, cfg::kRadarPaneW - 2, cfg::kScreenH - 9, "WLAN", kWarn);
  } else if (!f.has_data) {
    textRight(g, cfg::kRadarPaneW - 2, cfg::kScreenH - 9, "...", kTextDim);
  } else if (f.data_age_ms > cfg::kStaleAfterMs) {
    snprintf(buf, sizeof(buf), "%lus", static_cast<unsigned long>(f.data_age_ms / 1000));
    textRight(g, cfg::kRadarPaneW - 2, cfg::kScreenH - 9, buf, kWarn);
  }
}

// --- Info pane ---

void drawCell(Arduino_GFX* g, int16_t x, int16_t y, int16_t w, const char* label,
              const char* value, const char* unit, uint16_t value_color) {
  useSmallFont(g);
  text(g, x, y, label, kTextDim);
  const int16_t unit_w = (unit != nullptr && unit[0]) ? textWidth(g, unit) + 2 : 0;
  static const GFXfont* const kFonts[] = {&MontserratBold9pt7b, &MontserratBold8pt7b};
  fitFont(g, value, w - 2 - unit_w, kFonts, 2);
  char buf[16];
  fit(g, value, w - 2 - unit_w, buf, sizeof(buf));
  text(g, x, y + 22, buf, value_color);
  if (unit_w > 0) {
    const int16_t vx = x + textWidth(g, buf) + 2;
    useSmallFont(g);
    text(g, vx, y + 15, unit, kTextDim);
  }
}

void drawInfo(Arduino_GFX* g, const Frame& f) {
  const int16_t x0 = cfg::kInfoPaneX, w = cfg::kInfoPaneW;
  const int16_t xr = x0 + w - 4;  // right text edge
  const int16_t xl = x0 + 5;      // left text edge

  g->fillRect(cfg::kRadarPaneW, 0, cfg::kScreenW - cfg::kRadarPaneW, cfg::kScreenH, kPanelBg);
  g->drawFastVLine(cfg::kRadarPaneW, 0, cfg::kScreenH, kDivider);

  char buf[40];
  char fitted[40];

  if (f.selected < 0 || f.selected >= f.count) {
    useFont(g, &MontserratBold10pt7b);
    const int16_t cx = x0 + w / 2;
    if (!f.wifi_ok) {
      textCenter(g, cx, 66, "Kein WLAN", kWarn);
      useSmallFont(g);
      textCenter(g, cx, 82, "verbinde ...", kTextDim);
      textCenter(g, cx, 100, "KEY 3s: Setup", kTextDim);
    } else if (!f.has_data) {
      textCenter(g, cx, 66, "Lade Daten", kText);
      useSmallFont(g);
      if (f.http_error != 0) {
        snprintf(buf, sizeof(buf), "Fehler HTTP %d", f.http_error);
        textCenter(g, cx, 82, buf, kWarn);
      } else {
        textCenter(g, cx, 82, "adsb.fi ...", kTextDim);
      }
    } else {
      textCenter(g, cx, 66, "Kein Verkehr", kText);
      useSmallFont(g);
      fmtRange(f.range_km, f.units, buf, sizeof(buf));
      char line[64];
      snprintf(line, sizeof(line), "im Umkreis von %s", buf);
      textCenter(g, cx, 82, line, kTextDim);
      textCenter(g, cx, 100, "KEY: Reichweite +", kTextDim);
    }
    return;
  }

  const Aircraft& a = f.aircraft[f.selected];
  const RouteInfo* r = f.route;
  const bool have_route = r != nullptr && r->state == RouteInfo::State::Found;
  const char* unit = "";

  // Header: callsign + index
  useSmallFont(g);
  snprintf(buf, sizeof(buf), "%d/%d", f.selected + 1, f.count);
  textRight(g, xr, 3, buf, kTextDim);
  const int16_t idx_w = textWidth(g, buf);

  static const GFXfont* const kTitleFonts[] = {&MontserratBold14pt7b, &MontserratBold12pt7b,
                                               &MontserratBold10pt7b};
  const uint16_t title_color =
      a.isEmergency() ? kEmergency : (a.isMilitary() ? kMilitary : kText);
  fitFont(g, a.label(), w - idx_w - 12, kTitleFonts, 3);
  text(g, xl, 22, a.label(), title_color);

  // Airline / operator line
  useFont(g, &MontserratBold8pt7b);
  const char* operator_name = nullptr;
  uint16_t operator_color = kTextDim;
  if (a.isEmergency()) {
    operator_name = strcmp(a.squawk, "7500") == 0   ? "NOTFALL 7500"
                    : strcmp(a.squawk, "7600") == 0 ? "FUNKAUSFALL"
                                                    : "NOTFALL 7700";
    operator_color = kEmergency;
  } else if (have_route && r->airline[0]) {
    operator_name = r->airline;
  } else if (a.isMilitary()) {
    operator_name = "MIL";
    operator_color = kMilitary;
  } else if (r != nullptr && r->state == RouteInfo::State::Pending) {
    operator_name = "...";
  }
  if (operator_name != nullptr) {
    text(g, xl, 40, fit(g, operator_name, w - 9, fitted, sizeof(fitted)), operator_color);
  }

  // Route
  const int16_t route_y = 66;
  if (have_route && r->origin_code[0] && r->dest_code[0]) {
    useFont(g, &MontserratBold12pt7b);
    text(g, xl, route_y, r->origin_code, kAccent);
    textRight(g, xr, route_y, r->dest_code, kAccent);
    // plane arrow centered in the gap between the two codes
    const int16_t gap_l = xl + textWidth(g, r->origin_code);
    const int16_t gap_r = xr - textWidth(g, r->dest_code);
    const int16_t mid = (gap_l + gap_r) / 2;
    g->drawFastHLine(mid - 12, route_y - 8, 9, kTextDim);
    drawAircraftIcon(g, mid + 2, route_y - 8, 90, 5.0f, kText);
    useSmallFont(g);
    text(g, xl, route_y + 5, fit(g, r->origin_city, w / 2 - 8, fitted, sizeof(fitted)), kTextDim);
    textRight(g, xr, route_y + 5, fit(g, r->dest_city, w / 2 - 8, fitted, sizeof(fitted)),
              kTextDim);
  } else {
    useSmallFont(g);
    const char* msg = "Route unbekannt";
    if (a.callsign[0] == '\0') {
      msg = "kein Rufzeichen";
    } else if (r == nullptr || r->state == RouteInfo::State::Pending ||
               r->state == RouteInfo::State::None) {
      msg = "Route wird geladen";
    }
    text(g, xl, route_y - 12, msg, kTextDim);
  }

  g->drawFastHLine(x0 + 4, 82, w - 8, kDivider);

  // Data grid: 2 columns x 3 rows. Labels use the CP437 glcd font (\x99 = Ö).
  const int16_t col_w = (w - 8) / 2;
  const int16_t c1 = xl, c2 = xl + col_w + 2;
  int16_t y = 87;

  fmtAltitude(a, f.units, buf, sizeof(buf), &unit);
  drawCell(g, c1, y, col_w, "H\x99HE", buf, unit, kText);
  if (a.has_vrate && !a.on_ground && (a.vrate_fpm > 250 || a.vrate_fpm < -250)) {
    // climb / descent arrow next to the label
    const int16_t ax = c1 + 30, ay = y + 3;
    if (a.vrate_fpm > 0) {
      g->fillTriangle(ax, ay + 4, ax + 6, ay + 4, ax + 3, ay - 1, kCyan);
    } else {
      g->fillTriangle(ax, ay, ax + 6, ay, ax + 3, ay + 5, kMagenta);
    }
  }
  fmtSpeed(a, f.units, buf, sizeof(buf), &unit);
  drawCell(g, c2, y, col_w, "TEMPO", buf, unit, kText);

  y += 27;
  fmtDistance(a.dist_km, f.units, buf, sizeof(buf), &unit);
  drawCell(g, c1, y, col_w, "ENTFERNUNG", buf, unit, kText);
  if (a.track_deg >= 0) {
    snprintf(buf, sizeof(buf), "%03d", static_cast<int>(lroundf(a.track_deg)) % 360);
  } else {
    snprintf(buf, sizeof(buf), "---");
  }
  drawCell(g, c2, y, col_w, "KURS", buf, nullptr, kText);
  if (a.track_deg >= 0) {
    // degree sign (not in the 7-bit font)
    useFont(g, &MontserratBold9pt7b);
    const int16_t dx = c2 + textWidth(g, buf) + 3;
    g->drawCircle(dx, y + 11, 2, kText);
  }

  y += 27;
  drawCell(g, c1, y, col_w, "TYP", a.type[0] ? a.type : "---", nullptr, kText);
  if (a.isEmergency()) {
    drawCell(g, c2, y, col_w, "SQUAWK", a.squawk, nullptr, kEmergency);
  } else {
    drawCell(g, c2, y, col_w, "KENNUNG", a.reg[0] ? a.reg : "---", nullptr, kText);
  }
}

}  // namespace

int countInRange(const Aircraft* list, int count, float range_km) {
  int n = 0;
  for (int i = 0; i < count; ++i) {
    if (list[i].dist_km <= range_km) ++n;
  }
  return n;
}

void drawFrame(Arduino_GFX* g, const Frame& f) {
  drawScope(g, f);
  drawInfo(g, f);
}

void drawMessage(Arduino_GFX* g, const char* title, const char* line1, const char* line2,
                 const char* line3, const char* line4) {
  g->fillScreen(kPanelBg);
  // little scope as logo
  const int cx = 44, cy = cfg::kScreenH / 2, r = 34;
  g->fillCircle(cx, cy, r, kScopeBg);
  for (int i = 1; i <= 3; ++i) g->drawCircle(cx, cy, r * i / 3, i == 3 ? kRing : kRingDim);
  for (int i = 11; i >= 0; --i) {
    const float a0 = rad(45 - (i + 1) * 4.0f), a1 = rad(45 - i * 4.0f + 0.5f);
    const uint16_t c = blend(blend(kScopeBg, kSweep, 0.45f), kScopeBg, i / 12.0f);
    g->fillTriangle(cx, cy, cx + sinf(a0) * r, cy - cosf(a0) * r, cx + sinf(a1) * r,
                    cy - cosf(a1) * r, c);
  }
  g->drawLine(cx, cy, cx + sinf(rad(45)) * r, cy - cosf(rad(45)) * r, kSweep);
  drawAircraftIcon(g, cx - 12, cy + 10, 60, 4.5f, kBlip);
  drawAircraftIcon(g, cx + 8, cy - 18, 200, 4.5f, kSelected);

  const int16_t x = 92;
  useFont(g, &MontserratBold12pt7b);
  text(g, x, 40, title, kText);
  useFont(g, &MontserratBold8pt7b);
  const char* lines[] = {line1, line2, line3, line4};
  int16_t y = 66;
  for (const char* l : lines) {
    if (l != nullptr) {
      // A leading '*' highlights the line (SSID, URL, ...).
      const bool hi = l[0] == '*';
      text(g, x, y, hi ? l + 1 : l, hi ? kAccent : kTextDim);
    }
    y += 22;
  }
}

}  // namespace ui
