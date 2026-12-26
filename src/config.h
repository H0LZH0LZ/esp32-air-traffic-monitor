#pragma once

#include <cstdint>

#define FIRMWARE_VERSION "1.0.1"
// Grundversion, die letzte Stelle zählt der Bau selbst hoch: tools/version.py
#ifdef BUILD_VERSION
#define VERSION_TEXT_(x) #x
#define VERSION_TEXT(x) VERSION_TEXT_(x)
#undef FIRMWARE_VERSION
#define FIRMWARE_VERSION VERSION_TEXT(BUILD_VERSION)
#endif

/**
 * LilyGO T-Display-S3 (ESP32-S3R8, 16 MB flash, 8 MB OPI PSRAM)
 * 1.9" ST7789 IPS, 170x320, 8-bit parallel (i8080) bus, two buttons.
 * Pin map from the LilyGO T-Display-S3 reference design.
 */
namespace cfg {

// --- Power / backlight ---
constexpr int kPinPowerOn = 15;  // must be HIGH for the LCD when on battery
constexpr int kPinBacklight = 38;
constexpr int kPinBatteryAdc = 4;

// --- LCD 8-bit parallel bus ---
constexpr int kPinLcdD0 = 39;
constexpr int kPinLcdD1 = 40;
constexpr int kPinLcdD2 = 41;
constexpr int kPinLcdD3 = 42;
constexpr int kPinLcdD4 = 45;
constexpr int kPinLcdD5 = 46;
constexpr int kPinLcdD6 = 47;
constexpr int kPinLcdD7 = 48;
constexpr int kPinLcdWr = 8;
constexpr int kPinLcdRd = 9;
constexpr int kPinLcdDc = 7;
constexpr int kPinLcdCs = 6;
constexpr int kPinLcdRst = 5;

// Panel is 170x320 in portrait; the 170-px axis sits at column offset 35.
constexpr int kPanelNativeW = 170;
constexpr int kPanelNativeH = 320;
constexpr int kPanelColOffset = 35;

// --- Buttons (active LOW) ---
constexpr int kPinButtonA = 0;   // BOOT button
constexpr int kPinButtonB = 14;  // KEY button

// Touch controller (T-Display-S3 Touch only).
constexpr int kPinTouchSda = 18;
constexpr int kPinTouchScl = 17;
constexpr int kPinTouchInt = 16;
constexpr int kPinTouchRst = 21;

// --- Screen layout (landscape) ---
constexpr int kScreenW = 320;
constexpr int kScreenH = 170;

/** Left pane: radar scope; the outer ring fits the full panel height. */
constexpr int kRadarPaneX = 0;
constexpr int kRadarPaneW = 174;
constexpr int kRadarCx = kRadarPaneX + kRadarPaneW / 2;
constexpr int kRadarCy = kScreenH / 2;
constexpr int kRadarRadius = 82;  // outer ring = selected range

/** Right pane: details of the selected flight. */
constexpr int kInfoPaneX = 176;
constexpr int kInfoPaneW = kScreenW - kInfoPaneX;

// --- Timing ---
constexpr uint32_t kAdsbPollIntervalMs = 3000;  // adsb.fi public limit ~1 req/s
constexpr uint32_t kLolPollIntervalMs = 5000;   // adsb.lol (fallback 1)
// OpenSky (fallback 2): anonymous clients get about 400 requests per day.
constexpr uint32_t kOpenSkyPollIntervalMs = 90000;
// A source that failed twice in a row (or answered 4xx) is skipped for a while;
// afterwards the device goes back to the source higher up in the order.
constexpr uint32_t kSourceRetryMs = 2 * 60 * 1000;
constexpr uint32_t kSourceLimitMs = 10 * 60 * 1000;      // after HTTP 429
constexpr uint32_t kOpenSkyLimitMs = 30 * 60 * 1000;     // OpenSky after HTTP 429
constexpr uint32_t kHttpTimeoutMs = 8000;
constexpr uint32_t kSweepPeriodMs = 4000;
constexpr uint32_t kFrameIntervalMs = 33;
constexpr uint32_t kStaleAfterMs = 30000;  // show "no data" warning after this
constexpr uint32_t kAutoCycleMs = 8000;    // auto-cycle dwell per aircraft

// Flightradar24 (optional, needs an API token from fr24api.flightradar24.com).
// Every query costs credits of the FR24 plan, so it is polled much less often;
// aircraft are moved along their track between queries.
constexpr uint16_t kFr24DefaultPollS = 30;
constexpr uint16_t kFr24MinPollS = 5;
constexpr uint32_t kFr24BlockMs = 10 * 60 * 1000;  // after 401/402/403: next sources for 10 min
// Route lookups (AirLabs, FlightAware, FR24 flight summary): only for aircraft
// selected by hand, at most this many per month and service (0 = no limit).
constexpr uint16_t kAirLabsDefaultLimit = 1000;   // AirLabs free plan: 1000 requests/month
constexpr uint16_t kFlightAwareDefaultLimit = 500;
constexpr uint16_t kFr24RouteDefaultLimit = 500;
constexpr int kRouteFlashCacheSize = 1500;       // routes kept in flash (LittleFS)
constexpr uint32_t kRouteFlashMaxAgeS = 30UL * 24 * 3600;  // older entries are looked up again
// OpenSky with an account: about 4000 credits per day, so not more often than this.
constexpr uint32_t kOpenSkyAcctMinPollMs = 20000;
constexpr uint32_t kMaxExtrapolateMs = 120000;      // dead reckoning limit

// --- Limits ---
constexpr int kMaxAircraft = 80;
constexpr int kTrailPoints = 12;
constexpr int kRouteCacheSize = 48;

// --- Wi-Fi portal ---
constexpr char kPortalApName[] = "AirTraffic-Setup";
// Name in the home network: http://air-traffic-monitor.local (mDNS)
constexpr char kHostname[] = "air-traffic-monitor";
constexpr uint32_t kPortalTimeoutSec = 300;

/** Factory default center: Frankfurt (EDDF). Changed in the setup portal. */
constexpr double kDefaultLat = 50.0379;
constexpr double kDefaultLon = 8.5622;

}  // namespace cfg
