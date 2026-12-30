# Air Traffic Monitor

🇩🇪 [Deutsch](README.md) · 🇬🇧 **English**

Live air traffic around your location on the 1.9″ display of the **LilyGO T-Display-S3**:
a radar with a rotating sweep on the left, the data of the selected flight on the right.

![Radar with flight details](docs/readme/radar-metric-en.png)

**[Project page with browser installation](https://h0lzh0lz.github.io/esp32-air-traffic-monitor/?lang=en)** · **[Demo](https://h0lzh0lz.github.io/esp32-air-traffic-monitor/demo/?lang=en)**

> **Status:** tested on the board.

## Features

- **Radar (left, 174×170):** radius 82 pixels over the full display height; three range rings, north up, sweep with afterglow,
  aircraft symbols pointing in the direction of flight (either refreshed when the sweep passes, like a real radar, or moving smoothly),
  position trail, traffic just
  outside the range as a marker at the edge.
  Military in orange, emergency squawk (7500/7600/7700) in red.
- **Anti-aliased drawing:** lines, rings, symbols and text with smooth edges and
  sub-pixel positions; font **B612** (Airbus cockpit font) with umlauts
  and special characters as in “Zürich” or “São Paulo”.
- **Flight details (right):** callsign, airline, route (IATA codes and cities),
  altitude with climb/descent arrow, speed, distance, heading, type, registration.
- **Data:** [adsb.fi](https://adsb.fi) (open API, about every 3 s), on failure automatically
  [adsb.lol](https://adsb.lol) and as a last fallback the [OpenSky Network](https://opensky-network.org),
  route and airline from [adsbdb.com](https://www.adsbdb.com) only for the selected flight; routes found stay
  in flash. Built-in tables for airports (IATA code and city), airlines and aircraft types.
- **Range:** 5 / 10 / 20 / 40 / 80 km, in aviation units 3 / 5 / 10 / 20 / 40 nm.
- **German or English** for the display and the settings page.
- **Auto mode** (on by default): switches to the next aircraft in range every 8 s.
- **Services with access (optional):** for positions airplanes.live (API key), an OpenSky account (client ID/secret)
  and, if you want, Flightradar24; for routes AirLabs, FlightAware AeroAPI and Flightradar24, with a monthly limit.
  All in the setup portal; services entered there are asked before the free sources.
- **Setup from your phone:** Wi-Fi and settings via a captive portal, no code changes.

| Aviation units + auto mode | No traffic | Wi-Fi setup |
|---|---|---|
| ![](docs/readme/radar-aviation.png) | ![](docs/readme/empty.png) | ![](docs/readme/setup.png) |

*(The images are rendered with `tools/preview` from exactly the drawing code of the firmware.)*

## Installation

**Quick start:** two pages for printing, [English](docs/Quick-start.pdf) and [German](docs/Schnellstart.pdf)

- **In the browser (easiest):** open the [project page](https://h0lzh0lz.github.io/esp32-air-traffic-monitor/?lang=en#kap3) in Chrome or Edge on a PC, connect the board, “Install firmware”. When updating, leave the erase box unticked to keep your settings.
- **Arduino IDE:** unpack [AirTrafficMonitor.zip](https://h0lzh0lz.github.io/esp32-air-traffic-monitor/arduino/AirTrafficMonitor.zip), open `AirTrafficMonitor/AirTrafficMonitor.ino`. Install “esp32 by Espressif” in the Boards Manager (checked with 3.3.12) and *GFX Library for Arduino* 1.7.0, *ArduinoJson* 7.4.2 and *WiFiManager* 2.0.17 in the Library Manager. Board *LilyGo T-Display-S3*, *USB CDC On Boot*: *Enabled*, upload. Touch version: first add the line `-DATM_TOUCH=1` to `build_opt.h`.
- **PlatformIO:** clone the repository, then `pio run -t upload`, with touch `pio run -e t-display-s3-touch -t upload`.

Board not detected? Hold `BOOT`, press `RST`, release `BOOT` and try again.

### Set up

1. On first start the device opens the access point **`AirTraffic-Setup`**.
   Connect your phone; the settings page usually opens by itself, otherwise open `http://192.168.4.1`.
2. Under **Wi-Fi** → **Search networks in range**: tap the network, enter the password, **Save network**.
   Up to 8 networks can be stored; the device takes the strongest. Optionally a password for the setup Wi-Fi.
3. Back on your own Wi-Fi, open `http://air-traffic-monitor.local` or the IP address shown and enter location and
   settings. Alternatively hold KEY for 8 s (opens the setup Wi-Fi).
   Several boards on the same network number themselves: the first is called `air-traffic-monitor-1.local`, the second `air-traffic-monitor-2.local`. The first one also answers to `air-traffic-monitor.local`.

**The device's page** is laid out like the project page: live picture of the display, status (data source, errors,
credits left, route usage, Wi-Fi, memory), settings in groups and the log (last 80 messages). Changes are saved
right away. In the home network it can be reached while the device is connected. It has no password; it never
shows access data. Switch off with “Offer this page in the home network”.
[Demo without a device](https://h0lzh0lz.github.io/esp32-air-traffic-monitor/demo/?lang=en): the same page with a simulated display,
BOOT/KEY buttons and “Live” with real aircraft around the location set.

## Operation

The display is used in landscape; the two buttons sit next to the USB-C socket.

| Button | short press | long hold |
|---|---|---|
| **BOOT** (GPIO 0) | next aircraft | 1 s: auto mode on/off |
| **KEY** (GPIO 14) | next range | 3 s: switch light/dark · 8 s: open the settings portal |
| **KEY** 2× short | switch light/dark (a single press waits 0.3 s for this) | |

**Holding KEY while switching on** also opens the portal (e.g. for a new Wi-Fi).

BOOT only steps through the aircraft **within** the range (sorted by distance).
If the selected aircraft no longer appears in the data, the selection jumps to the nearest one.

**Touch version** (T-Display-S3 Touch, separate firmware): tap an aircraft on the radar = select,
tap the right half = next aircraft, tap the range at the top left = next range,
hold 1 s = auto mode on/off, double tap = light/dark. The buttons keep working.

### Settings

| Field | Meaning | Default |
|---|---|---|
| Sprache / Language | German or English for the display and the settings page | German |
| Latitude / longitude | center of the radar in decimal degrees (e.g. from Google Maps) | 50.0379 / 8.5622 (Frankfurt) |
| Units | metric (km, m, km/h) or aviation (nm, ft, kt) | metric |
| Theme | dark, light or automatic (light by day, dark at night; sun position from location and NTP time). KEY 3 s switches directly | dark |
| Motion | radar: the position jumps when the sweep passes over it (new aircraft only appear then) · smooth: aircraft glide continuously, trail up to the symbol | smooth |
| Display | normal or rotated by 180° (USB socket on the other side) | normal |
| Brightness | 10–255 | 200 |
| Minimum altitude | hide aircraft below, in ft (`0` = everything, including on the ground) | 0 |
| Auto mode | on: next aircraft every 8 s · off: only with BOOT | on |
| Offer this page in the home network | on: settings and log at `http://air-traffic-monitor.local` · off: only via the setup Wi-Fi | on |
| Flightradar24: API token | optional; leave empty = unchanged, `-` = delete | empty |
| airplanes.live: API key | optional, as above | empty |
| Flightradar24 for positions | No: token for routes only · Yes: positions too (many credits) | No |
| OpenSky: client ID / client secret | optional, as above (create an API client in your OpenSky account) | empty |
| Query these services every … seconds | interval for services with access (min. 5, OpenSky min. 20) | 30 |
| AirLabs: API key / FlightAware AeroAPI: key | optional, as above; routes only | empty |
| Route requests per month (AirLabs / FlightAware / FR24) | cap per service, `0` = no limit; shows this month's usage | 1000 / 500 / 500 |

### Flightradar24

With a subscription to the official [Flightradar24 API](https://fr24api.flightradar24.com/), enter the API token
in the portal. By default the device uses it like FlightScnr for routes only
(`/api/flight-summary/light`, one request per selected flight). With “Flightradar24 for positions” = yes
the aircraft also come from Flightradar24 first (`/api/live/flight-positions/full`); that costs far more credits.

- The token is only stored in the device and is not shown again in the portal.
- The connection checks the server certificate against the built-in Mozilla root certificates
  (`src/certs/ca_bundle.h`, regenerate with `python3 tools/certs/make_ca_bundle.py`).
- Every query costs credits. For positions the default is one query every 30 s; in between the device moves
  the aircraft along their course. Check the usage in the FR24 customer area.
- With an invalid token or no credits left the radar shows `FR24 401`/`FR24 402` at the bottom right
  and uses the free sources for 10 minutes. As long as FR24 delivers, a grey `FR24` is shown there.

### Data sources and fallback

The device uses the first source that answers:

| # | Source | Interval | Note at the bottom right |
|---|--------|---------|----------------------|
| 1 | Flightradar24 (only with token) | 30 s (adjustable) | `FR24` |
| 2 | airplanes.live `/v2/point/…` (only with API key) | as 1 | `airplanes.live` |
| 3 | OpenSky with account (OAuth2 client, about 4000 queries/day) | as 1, min. 20 s | `OpenSky` |
| 4 | adsb.fi `/api/v3/lat/…/lon/…/dist/…` | 3 s | – |
| 5 | adsb.lol `/v2/point/…/…/…` | 5 s | `adsb.lol` |
| 6 | OpenSky `/api/states/all` (anonymous, about 400 queries/day) | 90 s | `OpenSky` |

Two errors in a row or an HTTP 4xx right away: pause the source for 2 minutes and ask the next one immediately.
HTTP 429: as long as the service asks via `Retry-After` or `X-Rate-Limit-Retry-After-Seconds` (10 s to 24 h), otherwise 10 minutes (OpenSky 30), also for the route services; services with access 10 minutes after 401/402/403, shown in red e.g. `FR24 401`, `APL 403`, `OSKY 401`. After that the source is tried again, so the device returns
to the preferred source by itself. Every switch is logged on the serial console (`[feed] …`).

### Routes

Only for the selected aircraft; the first source with origin and destination wins:

1. route memory in flash (`/routes.txt` on LittleFS, up to 1500 routes, looked up again after 30 days)
2. AirLabs `/api/v9/flight`, then `/api/v9/routes`
3. FlightAware AeroAPI `/flights/search?query=-idents …`
4. Flightradar24 `/api/flight-summary/light` (last 12 hours)
5. adsbdb.com `/v0/callsign/…` (free)
6. built-in tables: airline from the callsign prefix, city for the airport, type name for flights without an airline

The device asks 2 to 4 only when you selected the aircraft with BOOT or by touch (not in auto mode)
and the service's monthly limit is not reached. The counters live in NVS and start again each month.
Airport codes are shown as IATA codes when the table knows the airport (`EDDF` → `FRA`).

The settings are stored in flash (NVS) and are kept after a restart.

## Building it yourself

Requirement: [PlatformIO](https://platformio.org/) (VS Code extension or CLI).

```bash
pio run -t upload                          # build + flash (without touch)
pio run -e t-display-s3-touch -t upload    # touch version
pio device monitor       # serial log at 115200 baud
```

The browser installer on the project page offers both variants; `tools/build-webflash.sh` builds the
images for it (`docs/firmware/air-traffic-monitor.bin` and `air-traffic-monitor-touch.bin`).

If the board is not detected: hold **BOOT**, briefly press **RST**, release BOOT, then upload again.

Libraries used (downloaded by PlatformIO automatically):
[GFX Library for Arduino](https://github.com/moononournation/Arduino_GFX) 1.4.9,
[ArduinoJson](https://arduinojson.org/) 7,
[WiFiManager](https://github.com/tzapu/WiFiManager) 2.0.17.
Platform: espressif32 6.9.0 (Arduino-ESP32 2.0.17).

### Hardware

| | |
|---|---|
| Board | LilyGO T-Display-S3, ESP32-S3R8 (16 MB flash, 8 MB OPI PSRAM), without or with touch |
| Display | 1.9″ IPS, ST7789, 170×320, 8-bit parallel bus (i8080) |
| Pins | D0–D7 = 39, 40, 41, 42, 45, 46, 47, 48 · WR 8 · RD 9 · DC 7 · CS 6 · RST 5 · backlight 38 · power on 15 |
| Buttons | GPIO 0 (BOOT), GPIO 14 (KEY) |
| Touch | CST816 (0x15) or CST328 (0x1A), detected automatically · SDA 18 · SCL 17 · INT 16 · RST 21 |

GPIO 15 is set HIGH at start so the display also gets power on battery.
The image is drawn completely in a buffer in PSRAM and transferred in one piece, so it does not flicker.

### Project structure

```
src/
  main.cpp       setup, main loop, buttons, selection, Wi-Fi portal
  feed.cpp/.h    background task (core 0): queries with fallback FR24 → airplanes.live → OpenSky account → adsb.fi → adsb.lol → OpenSky, routes (AirLabs, FlightAware, FR24, adsbdb), flash cache
  ui.cpp/.h      drawing of radar and info panel (hardware independent)
  model.h        data types, units, geodesy
  settings.*     settings in NVS
  logbuf.cpp/.h  messages for the serial console and the log (last 80)
  webpage.h      the device's page (generated by tools/gen_webpage.py from web/index.html)
  button.h       debounced buttons (short/long)
  touch.cpp/.h   touch controller CST816/CST328 (only with -D ATM_TOUCH=1)
  config.h       pins, layout, timings
  lookup.cpp/.h  airports, airlines and type names from the built-in tables
  data/tables.h  these tables (generated by tools/data/make_tables.py)
  certs/         root certificates for connections with access data (generated by tools/certs)
  aa.cpp/.h      anti-aliased lines, circles, areas and text in the frame buffer
  fonts/         B612 as anti-aliased 4-bit font (generated by tools/fontgen)
web/             the device's page (index.html, font Raleway) and demo layer (demo/)
tools/gen_webpage.py, tools/gen_demo.py   pack the page into the firmware, generate the demo in docs/demo/
tools/preview/   renders the interface on the PC as PNG (--bench measures the drawing time)
tools/fontgen/   converts B612 into the device fonts (pip install freetype-py)
tools/data/      generates src/data/tables.h from mwgg/Airports, OpenFlights and tar1090-db
boards/          PlatformIO board definition (16 MB flash, OPI PSRAM)
```

Adjusting the layout is quickest with the PC preview, without flashing every time: see [tools/preview/README.md](tools/preview/README.md) (German).

### Version

The first digit shows the status: `0` not yet tested on the board, `1` tested, `2` tested and based on someone else’s project. The middle one counts larger changes, the last one smaller ones. It counts by itself: every commit that changes code or web pages raises it by one, pure text and documentation changes do not. For a larger change, set the base version `FIRMWARE_VERSION` in `src/config.h` by hand, for example to `1.3.0`. `python3 tools/version.py` shows the current number. On the device it is listed under “Status” on the settings page and on the display after power-on. To get the new number onto the project page, run `tools/build-webflash.sh` and commit the result.

## Notes

- **Not for safety-critical purposes.** The data comes from free community feeds;
  it can be incomplete, delayed or wrong.
- adsb.fi, adsb.lol (data under ODbL), OpenSky and adsbdb.com are free services. Please do not shorten the query interval
  (adsb.fi publicly allows about 1 request per second).
- According to its terms, the route data from adsbdb.com may only be displayed,
  not redistributed.
- Built-in tables: airports from [mwgg/Airports](https://github.com/mwgg/Airports) (MIT), airlines from
  [OpenFlights](https://openflights.org/data) (ODbL), aircraft types from the Mictronics database via
  [tar1090-db](https://github.com/wiedehopf/tar1090-db) (no license file, used here non-commercially only).

## Origin and licenses

The idea and the data sources come from **[FlightScnr](https://github.com/yashmulgaonkar/FlightScnr)**
by yashmulgaonkar (for the round LilyGO T-Encoder Pro and Waveshare Knob).
This firmware is a lean reimplementation for the rectangular 320×170 display
with two buttons, with or without touch.

[CC BY-NC-SA 4.0](LICENSE). The project builds on FlightScnr (same license).
The font *B612* (Airbus/Polarsys) is under the SIL Open Font License 1.1
(`tools/fontgen/ttf/OFL.txt`), as is *Raleway* for the device's page (`web/font-OFL.txt`).
