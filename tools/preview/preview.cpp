// Desktop preview: renders the real UI code (src/ui.cpp) into an Arduino_GFX
// RAM canvas with sample traffic and writes PPM images. See README.md.
#include <Arduino_GFX.h>
#include <canvas/Arduino_Canvas.h>

#include <chrono>
#include <cstring>

#include <cstdio>
#include <vector>

#include "../../src/model.h"
#include "../../src/ui.h"

namespace {

Aircraft make(const char* cs, const char* hex, const char* type, const char* reg, float dist_km,
              float bearing, float track, int alt_ft, float gs_kt, int vrate) {
  Aircraft a;
  snprintf(a.callsign, sizeof(a.callsign), "%s", cs);
  snprintf(a.hex, sizeof(a.hex), "%s", hex);
  snprintf(a.type, sizeof(a.type), "%s", type);
  snprintf(a.reg, sizeof(a.reg), "%s", reg);
  snprintf(a.squawk, sizeof(a.squawk), "1000");
  a.dist_km = dist_km;
  a.bearing_deg = bearing;
  a.track_deg = track;
  a.alt_ft = alt_ft;
  a.has_alt = true;
  a.on_ground = alt_ft == 0;
  a.gs_kt = gs_kt;
  a.vrate_fpm = static_cast<int16_t>(vrate);
  a.has_vrate = true;
  return a;
}

void writePpm(Arduino_Canvas* c, const char* path) {
  FILE* f = fopen(path, "wb");
  if (f == nullptr) return;
  fprintf(f, "P6\n%d %d\n255\n", cfg::kScreenW, cfg::kScreenH);
  const uint16_t* fb = c->getFramebuffer();
  for (int i = 0; i < cfg::kScreenW * cfg::kScreenH; ++i) {
    const uint16_t p = fb[i];
    const uint8_t rgb[3] = {static_cast<uint8_t>(((p >> 11) & 0x1F) * 255 / 31),
                            static_cast<uint8_t>(((p >> 5) & 0x3F) * 255 / 63),
                            static_cast<uint8_t>((p & 0x1F) * 255 / 31)};
    fwrite(rgb, 1, 3, f);
  }
  fclose(f);
  printf("wrote %s\n", path);
}

constexpr uint32_t kNowMs = 100000;

/** Trail behind an aircraft along its reverse track. */
Trail trailFor(const Aircraft& a, float step_km) {
  Trail t;
  snprintf(t.hex, sizeof(t.hex), "%s", a.hex);
  const float r = a.bearing_deg * 3.14159265f / 180.0f;
  const float e = sinf(r) * a.dist_km, n = cosf(r) * a.dist_km;
  const float tr = a.track_deg * 3.14159265f / 180.0f;
  t.count = cfg::kTrailPoints;
  for (int k = 0; k < t.count; ++k) {
    const float back = (t.count - 1 - k) * step_km;
    t.east_km[k] = e - sinf(tr) * back;
    t.north_km[k] = n - cosf(tr) * back;
    t.t_ms[k] = kNowMs - (t.count - 1 - k) * cfg::kSweepPeriodMs;
  }
  return t;
}

}  // namespace

int main(int argc, char** argv) {
  const char* out_dir = argc > 1 ? argv[1] : ".";
  Arduino_Canvas canvas(cfg::kScreenW, cfg::kScreenH, nullptr);
  canvas.begin(GFX_SKIP_OUTPUT_BEGIN);

  std::vector<Aircraft> list = {
      make("DLH4AB", "3c6444", "A321", "D-AIDA", 4.2f, 300, 70, 6200, 245, 1800),
      make("CFG1KT", "3c66b3", "A320", "D-AICA", 7.8f, 135, 250, 11500, 290, -1200),
      make("UAE45", "896180", "A388", "A6-EUB", 12.5f, 40, 200, 34000, 470, 0),
      make("RYR8PD", "4ca8e1", "B738", "EI-DCL", 15.9f, 220, 30, 23000, 410, 2200),
      make("EWG7MJ", "3c5ef2", "A20N", "D-AENA", 18.0f, 80, 275, 9000, 270, -900),
      make("DLH9GH", "3c4b26", "A359", "D-AIXP", 26.0f, 330, 150, 37000, 480, 0),
  };
  std::sort(list.begin(), list.end(),
            [](const Aircraft& x, const Aircraft& y) { return x.dist_km < y.dist_km; });

  std::vector<Trail> trails;
  for (const auto& a : list) trails.push_back(trailFor(a, 0.35f));

  RouteInfo route;
  route.state = RouteInfo::State::Found;
  snprintf(route.callsign, sizeof(route.callsign), "DLH4AB");
  snprintf(route.airline, sizeof(route.airline), "Lufthansa");
  snprintf(route.origin_code, sizeof(route.origin_code), "FRA");
  snprintf(route.dest_code, sizeof(route.dest_code), "JFK");
  snprintf(route.origin_city, sizeof(route.origin_city), "Frankfurt am Main");
  snprintf(route.dest_city, sizeof(route.dest_city), "New York");

  ui::Frame f;
  f.aircraft = list.data();
  f.count = static_cast<int>(list.size());
  f.selected = 0;
  f.route = &route;
  f.now_ms = kNowMs;
  f.trails = trails.data();
  f.trail_count = static_cast<int>(trails.size());
  f.units = Units::Metric;
  f.range_km = 20;
  f.sweep_deg = 75;
  f.wifi_ok = true;
  f.has_data = true;

  if (argc > 2 && strcmp(argv[2], "--bench") == 0) {
    // Worst case: 80 aircraft with full trails, time per frame on the PC.
    std::vector<Aircraft> many;
    std::vector<Trail> many_trails;
    for (int i = 0; i < cfg::kMaxAircraft; ++i) {
      many.push_back(make("BENCH1", "3c0000", "A320", "D-AAAA", 1.0f + (i % 19), i * 37 % 360,
                          i * 53 % 360, 10000, 300, 0));
      many_trails.push_back(trailFor(many.back(), 0.35f));
    }
    ui::Frame b = f;
    b.aircraft = many.data();
    b.count = static_cast<int>(many.size());
    b.trails = many_trails.data();
    b.trail_count = static_cast<int>(many_trails.size());
    const int n = 300;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < n; ++i) {
      b.sweep_deg = i * 3.0f;
      ui::drawFrame(&canvas, b);
    }
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - t0).count() / n;
    printf("%.3f ms per frame (%d aircraft)\n", ms, b.count);
    return 0;
  }

  char path[512];
  ui::setLanguage(Lang::En);
  ui::drawFrame(&canvas, f);
  snprintf(path, sizeof(path), "%s/preview_metric_en.ppm", out_dir);
  writePpm(&canvas, path);
  ui::setLanguage(Lang::De);

  ui::drawFrame(&canvas, f);
  snprintf(path, sizeof(path), "%s/preview_metric.ppm", out_dir);
  writePpm(&canvas, path);

  ui::setTheme(true);  // light colour scheme
  ui::drawFrame(&canvas, f);
  snprintf(path, sizeof(path), "%s/preview_metric_light.ppm", out_dir);
  writePpm(&canvas, path);
  ui::setTheme(false);

  // Aviation units, other selection without known route.
  RouteInfo route2;
  route2.state = RouteInfo::State::Found;
  snprintf(route2.airline, sizeof(route2.airline), "Emirates");
  snprintf(route2.origin_code, sizeof(route2.origin_code), "DXB");
  snprintf(route2.dest_code, sizeof(route2.dest_code), "FRA");
  snprintf(route2.origin_city, sizeof(route2.origin_city), "Dubai");
  snprintf(route2.dest_city, sizeof(route2.dest_city), "Frankfurt am Main");
  f.units = Units::Aviation;
  f.range_km = rangeKm(Units::Aviation, 2);
  f.selected = 2;
  f.route = &route2;
  f.sweep_deg = 230;
  f.auto_cycle = true;
  ui::drawFrame(&canvas, f);
  snprintf(path, sizeof(path), "%s/preview_aviation.ppm", out_dir);
  writePpm(&canvas, path);

  // Empty sky
  f.count = 0;
  f.selected = -1;
  f.trail_count = 0;
  f.auto_cycle = false;
  ui::drawFrame(&canvas, f);
  snprintf(path, sizeof(path), "%s/preview_empty.ppm", out_dir);
  writePpm(&canvas, path);

  ui::drawMessage(&canvas, "WLAN Setup", "Mit WLAN verbinden:", "*AirTraffic-Setup",
                  "Dann im Browser:", "*192.168.4.1");
  snprintf(path, sizeof(path), "%s/preview_setup.ppm", out_dir);
  writePpm(&canvas, path);

  ui::drawMessage(&canvas, "Verbunden", "*FRITZ!Box 7590 XY", "*http://192.168.178.123",
                  "*air-traffic-monitor.local");
  snprintf(path, sizeof(path), "%s/preview_connected.ppm", out_dir);
  writePpm(&canvas, path);
  return 0;
}
