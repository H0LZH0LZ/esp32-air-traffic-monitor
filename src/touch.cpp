#if ATM_TOUCH
#include "touch.h"

#include <Arduino.h>
#include <Wire.h>

#include "config.h"

namespace touch {
namespace {

constexpr uint8_t kAddrCst816 = 0x15;
constexpr uint8_t kAddrCst328 = 0x1A;
constexpr uint32_t kPollMs = 20;
constexpr uint32_t kLongMs = 1000;
constexpr uint32_t kReleaseMs = 60;  // no contact this long = finger lifted
constexpr int kMoveTolerance = 24;   // px: more movement than this is no tap
constexpr uint32_t kDoubleMs = 300;  // a second tap within this time = double tap
constexpr int kDoubleDist = 40;      // px: ... and this close to the first

enum class Chip : uint8_t { None, Cst816, Cst328 };

Chip g_chip = Chip::None;
bool g_flipped = false;
uint32_t g_last_poll = 0;
uint32_t g_last_probe = 0;

bool g_down = false;
bool g_long_fired = false;
bool g_moved = false;
uint32_t g_down_ms = 0;
uint32_t g_seen_ms = 0;
int16_t g_x0 = 0, g_y0 = 0;

// A tap is held back for kDoubleMs in case a second one follows.
bool g_pending = false;
uint32_t g_pending_ms = 0;
int16_t g_px = 0, g_py = 0;

bool present(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission() == 0;
}

void probe(uint32_t now) {
  g_last_probe = now;
  if (present(kAddrCst816)) {
    g_chip = Chip::Cst816;
    Serial.println("Touch: CST816 found");
  } else if (present(kAddrCst328)) {
    g_chip = Chip::Cst328;
    Serial.println("Touch: CST328 found");
  }
}

/** Raw panel coordinates (portrait, 170 x 320) of the first finger. */
bool readRaw(int* rx, int* ry) {
  if (g_chip == Chip::Cst816) {
    uint8_t d[7];
    Wire.beginTransmission(kAddrCst816);
    Wire.write(0x00);
    if (Wire.endTransmission(false) != 0) return false;  // asleep when idle: no touch
    if (Wire.requestFrom(kAddrCst816, static_cast<uint8_t>(sizeof(d))) != sizeof(d)) return false;
    Wire.readBytes(d, sizeof(d));
    if ((d[2] & 0x0F) == 0) return false;
    *rx = ((d[3] & 0x0F) << 8) | d[4];
    *ry = ((d[5] & 0x0F) << 8) | d[6];
    return true;
  }
  if (g_chip == Chip::Cst328) {
    uint8_t d[7];
    Wire.beginTransmission(kAddrCst328);
    Wire.write(0xD0);
    Wire.write(0x00);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(kAddrCst328, static_cast<uint8_t>(sizeof(d))) != sizeof(d)) return false;
    Wire.readBytes(d, sizeof(d));
    Wire.beginTransmission(kAddrCst328);  // sync: report consumed
    Wire.write(0xD0);
    Wire.write(0x00);
    Wire.write(0xAB);
    Wire.endTransmission();
    if ((d[5] & 0x0F) == 0) return false;
    *rx = (d[1] << 4) | (d[3] >> 4);
    *ry = (d[2] << 4) | (d[3] & 0x0F);
    return true;
  }
  return false;
}

/** Panel (portrait) to screen (landscape) coordinates for rotation 1 or 3. */
void toScreen(int rx, int ry, int16_t* sx, int16_t* sy) {
  int x, y;
  if (g_flipped) {  // rotation 3 (MY|MV)
    x = ry;
    y = rx;
  } else {  // rotation 1 (MX|MV)
    x = cfg::kScreenW - 1 - ry;
    y = cfg::kScreenH - 1 - rx;
  }
  *sx = static_cast<int16_t>(constrain(x, 0, cfg::kScreenW - 1));
  *sy = static_cast<int16_t>(constrain(y, 0, cfg::kScreenH - 1));
}

}  // namespace

bool begin() {
  pinMode(cfg::kPinTouchRst, OUTPUT);
  digitalWrite(cfg::kPinTouchRst, LOW);
  delay(20);
  digitalWrite(cfg::kPinTouchRst, HIGH);
  delay(80);
  pinMode(cfg::kPinTouchInt, INPUT_PULLUP);
  Wire.begin(cfg::kPinTouchSda, cfg::kPinTouchScl, 400000);
  probe(millis());
  if (g_chip == Chip::None) Serial.println("Touch: no controller found (retrying on touch)");
  return g_chip != Chip::None;
}

void setFlipped(bool flipped) { g_flipped = flipped; }

void reset() {
  g_down = false;
  g_long_fired = false;
  g_pending = false;
}

Gesture poll(uint32_t now) {
  Gesture g;
  if (now - g_last_poll < kPollMs) return g;
  g_last_poll = now;

  if (g_chip == Chip::None) {
    // A sleeping CST816 only answers once touched (INT goes low).
    if (digitalRead(cfg::kPinTouchInt) == LOW || now - g_last_probe > 5000) probe(now);
    return g;
  }

  int rx, ry;
  if (readRaw(&rx, &ry)) {
    int16_t x, y;
    toScreen(rx, ry, &x, &y);
    g_seen_ms = now;
    if (!g_down) {
      g_down = true;
      g_long_fired = false;
      g_moved = false;
      g_down_ms = now;
      g_x0 = x;
      g_y0 = y;
    } else if (abs(x - g_x0) > kMoveTolerance || abs(y - g_y0) > kMoveTolerance) {
      g_moved = true;
    }
    if (!g_long_fired && !g_moved && now - g_down_ms >= kLongMs) {
      g_long_fired = true;
      g_pending = false;
      g.event = Event::Long;
      g.x = g_x0;
      g.y = g_y0;
    }
    return g;
  }

  if (g_down && now - g_seen_ms >= kReleaseMs) {
    g_down = false;
    if (!g_long_fired && !g_moved) {
      if (g_pending && g_down_ms - g_pending_ms <= kDoubleMs &&
          abs(g_x0 - g_px) <= kDoubleDist && abs(g_y0 - g_py) <= kDoubleDist) {
        g_pending = false;
        g.event = Event::DoubleTap;
        g.x = g_px;
        g.y = g_py;
        return g;
      }
      g_pending = true;  // wait whether a second tap follows
      g_pending_ms = now;
      g_px = g_x0;
      g_py = g_y0;
    }
  }

  if (g_pending && !g_down && now - g_pending_ms > kDoubleMs) {
    g_pending = false;
    g.event = Event::Tap;
    g.x = g_px;
    g.y = g_py;
  }
  return g;
}

}  // namespace touch
#endif  // ATM_TOUCH
