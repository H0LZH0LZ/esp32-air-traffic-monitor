# Air Traffic Monitor

🇩🇪 **Deutsch** · 🇬🇧 [English](README.en.md)

Live-Flugverkehr um deinen Standort auf dem 1,9″-Display des **LilyGO T-Display-S3**:
links ein Radar mit umlaufendem Sweep, rechts die Daten des ausgewählten Flugs.

![Radar mit Flugdetails](docs/readme/radar-metric.png)

**[Projektseite mit Installation im Browser](https://h0lzh0lz.github.io/esp32-air-traffic-monitor/?lang=de)** · **[Demo](https://h0lzh0lz.github.io/esp32-air-traffic-monitor/demo/?lang=de)**

> **Stand:** am Board getestet.

## Funktionen

- **Radar (links, 174×170):** Radius 82 Pixel über die volle Displayhöhe; drei Entfernungsringe, Nord oben, Sweep mit Nachleuchten,
  Flugzeugsymbole in Flugrichtung (wahlweise wie beim echten Radar beim Überstreichen erneuert oder fließend),
  Positionsspur, Verkehr knapp
  außerhalb der Reichweite als Markierung am Rand.
  Militär in Orange, Notfall-Squawk (7500/7600/7700) in Rot.
- **Geglättete Darstellung:** Linien, Ringe, Symbole und Texte mit weichen Kanten und
  Positionen unterhalb eines Pixels; Schrift **B612** (Airbus-Cockpitschrift) mit Umlauten
  und Sonderzeichen wie in „Zürich“ oder „São Paulo“.
- **Flugdetails (rechts):** Rufzeichen, Airline, Route (IATA-Codes und Städte),
  Höhe mit Steig-/Sinkpfeil, Geschwindigkeit, Entfernung, Kurs, Typ, Kennzeichen.
- **Daten:** [adsb.fi](https://adsb.fi) (offene API, etwa alle 3 s), bei Ausfall automatisch
  [adsb.lol](https://adsb.lol) und als letzter Ersatz das [OpenSky Network](https://opensky-network.org),
  Route und Airline von [adsbdb.com](https://www.adsbdb.com) nur für den ausgewählten Flug, gefundene Routen
  bleiben im Flash. Eingebaute Tabellen für Flughäfen (IATA-Code und Stadt), Airlines und Flugzeugtypen.
- **Reichweite:** 5 / 10 / 20 / 40 / 80 km, in Luftfahrt-Einheiten 3 / 5 / 10 / 20 / 40 nm.
- **Deutsch oder Englisch** für Display und Einstellungsseite.
- **Auto-Modus** (ab Werk an): wechselt alle 8 s zum nächsten Flugzeug in Reichweite.
- **Dienste mit Zugang (optional):** für Positionen airplanes.live (API-Schlüssel), OpenSky-Konto (Client-ID/Secret)
  und auf Wunsch Flightradar24; für Routen AirLabs, FlightAware AeroAPI und Flightradar24, mit Monatslimit.
  Alles im Setup-Portal; eingetragene Dienste werden vor den freien Quellen gefragt.
- **Einrichtung über das Handy:** WLAN und Einstellungen über ein Captive-Portal, ohne Code-Änderung.

| Luftfahrt-Einheiten + Auto-Modus | Kein Verkehr | WLAN-Einrichtung |
|---|---|---|
| ![](docs/readme/radar-aviation.png) | ![](docs/readme/empty.png) | ![](docs/readme/setup.png) |

*(Die Bilder sind mit `tools/preview` aus genau dem Zeichencode der Firmware gerendert.)*

## Installation

**Schnellstart:** zwei Seiten zum Ausdrucken, [Deutsch](docs/Schnellstart.pdf) und [Englisch](docs/Quick-start.pdf)

- **Im Browser (am einfachsten):** [Projektseite](https://h0lzh0lz.github.io/esp32-air-traffic-monitor/?lang=de#kap3) in Chrome oder Edge am PC öffnen, Board anschließen, „Firmware installieren“. Bei einem Update das Löschen nicht ankreuzen, dann bleiben die Einstellungen erhalten.
- **Arduino IDE:** [AirTrafficMonitor.zip](https://h0lzh0lz.github.io/esp32-air-traffic-monitor/arduino/AirTrafficMonitor.zip) entpacken, `AirTrafficMonitor/AirTrafficMonitor.ino` öffnen. Im Boardverwalter „esp32 by Espressif“ installieren (geprüft mit 3.3.12), im Bibliotheksverwalter *GFX Library for Arduino* 1.7.0, *ArduinoJson* 7.4.2 und *WiFiManager* 2.0.17. Board *LilyGo T-Display-S3*, *USB CDC On Boot*: *Enabled*, hochladen. Touch-Version: vorher in `build_opt.h` die Zeile `-DATM_TOUCH=1` ergänzen.
- **PlatformIO:** Repository klonen, dann `pio run -t upload`, mit Touch `pio run -e t-display-s3-touch -t upload`.

Board nicht erkannt? `BOOT` halten, `RST` drücken, `BOOT` loslassen und neu versuchen.

### Einrichten

1. Beim ersten Start öffnet das Gerät den Access Point **`AirTraffic-Setup`**.
   Mit dem Handy verbinden; die Einstellungsseite öffnet sich meist von selbst, sonst `http://192.168.4.1` aufrufen.
2. Unter **WLAN** → **Netze in Reichweite suchen**: Netz antippen, Passwort eingeben, **Netz speichern**.
   Bis zu 8 Netze lassen sich speichern; das Gerät nimmt das stärkste. Optional ein Passwort für das Setup-WLAN.
3. Zurück im eigenen WLAN `http://air-traffic-monitor.local` oder die angezeigte IP-Adresse öffnen und
   Standort und Einstellungen eintragen. Alternativ KEY 8 s halten (öffnet das Setup-WLAN).
   Mehrere Boards im selben Netz nummerieren sich selbst: Das erste heißt `air-traffic-monitor-1.local`, das zweite `air-traffic-monitor-2.local`. Auf `air-traffic-monitor.local` hört das erste.

**Die Seite des Geräts** ist aufgebaut wie die Projektseite: Live-Bild des Displays, Status (Datenquelle, Fehler,
Rest-Credits, Routen-Verbrauch, WLAN, Speicher), Einstellungen in Gruppen und Protokoll (letzte 80 Meldungen).
Änderungen werden sofort gespeichert. Im Heimnetz ist sie erreichbar, solange das Gerät verbunden ist.
Sie hat kein Passwort; Zugangsdaten zeigt sie nie an. Abschaltbar mit „Diese Seite im Heimnetz anbieten“.
[Demo ohne Gerät](https://h0lzh0lz.github.io/esp32-air-traffic-monitor/demo/): dieselbe Seite mit simuliertem Display,
Tasten BOOT/KEY und „Live“ mit echten Flugzeugen um den eingestellten Standort.

## Bedienung

Das Display wird quer benutzt; die beiden Tasten sitzen neben der USB-C-Buchse.

| Taste | kurz drücken | lang halten |
|---|---|---|
| **BOOT** (GPIO 0) | nächstes Flugzeug | 1 s: Auto-Modus an/aus |
| **KEY** (GPIO 14) | nächste Reichweite | 3 s: hell/dunkel umschalten · 8 s: Einstellungs-Portal öffnen |
| **KEY** 2× kurz | hell/dunkel umschalten (ein einzelner Druck wartet dafür 0,3 s) | |

**KEY beim Einschalten gedrückt halten** öffnet das Portal ebenfalls (z. B. für ein neues WLAN).

Mit BOOT wird nur durch die Flugzeuge **innerhalb** der Reichweite geblättert (nach Entfernung sortiert).
Taucht das gewählte Flugzeug nicht mehr in den Daten auf, springt die Auswahl zum nächstgelegenen.

**Touch-Version** (T-Display-S3 Touch, eigene Firmware): Flugzeug im Radar antippen = auswählen,
rechte Hälfte antippen = nächstes Flugzeug, Reichweite oben links antippen = nächste Reichweite,
1 s halten = Auto-Modus an/aus, Doppeltipp = hell/dunkel. Die Tasten funktionieren weiter.

### Einstellungen

| Feld | Bedeutung | Standard |
|---|---|---|
| Sprache / Language | Deutsch oder English für Display und Einstellungsseite | Deutsch |
| Breitengrad / Längengrad | Mittelpunkt des Radars in Dezimalgrad (z. B. aus Google Maps) | 50.0379 / 8.5622 (Frankfurt) |
| Einheiten | Metrisch (km, m, km/h) oder Luftfahrt (nm, ft, kt) | Metrisch |
| Design | Dunkel, Hell oder Automatisch (tags hell, nachts dunkel; Sonnenstand aus Standort und NTP-Zeit). KEY 3 s schaltet direkt um | Dunkel |
| Bewegung | Radar: Position springt, wenn der Sweep darüberläuft (neue Flugzeuge erscheinen erst dann) · Fließend: Flugzeuge gleiten durchgehend, Spur bis zum Symbol | Fließend |
| Display | Normal oder um 180° gedreht (USB-Buchse auf der anderen Seite) | Normal |
| Helligkeit | 10–255 | 200 |
| Mindesthöhe | Flugzeuge darunter ausblenden, in ft (`0` = alles, auch am Boden) | 0 |
| Auto-Modus | An: alle 8 s nächstes Flugzeug · Aus: nur mit BOOT | An |
| Diese Seite im Heimnetz anbieten | An: Einstellungen und Protokoll unter `http://air-traffic-monitor.local` · Aus: nur über das Setup-WLAN | An |
| Flightradar24: API-Token | optional; leer lassen = unverändert, `-` = löschen | leer |
| airplanes.live: API-Schlüssel | optional, wie oben | leer |
| Flightradar24 für Positionen | Nein: Token nur für Routen · Ja: auch Positionen (viele Credits) | Nein |
| OpenSky: Client-ID / Client-Secret | optional, wie oben (API-Client im OpenSky-Konto anlegen) | leer |
| Abfrage dieser Dienste alle … Sekunden | Abstand bei Diensten mit Zugang (min. 5, OpenSky min. 20) | 30 |
| AirLabs: API-Schlüssel / FlightAware AeroAPI: Schlüssel | optional, wie oben; nur für Routen | leer |
| Routen-Abfragen pro Monat (AirLabs / FlightAware / FR24) | Obergrenze je Dienst, `0` = unbegrenzt; zeigt den Verbrauch dieses Monats | 1000 / 500 / 500 |

### Flightradar24

Mit einem Abo der offiziellen [Flightradar24-API](https://fr24api.flightradar24.com/) den API-Token
im Portal eintragen. Ab Werk nutzt das Gerät ihn wie FlightScnr nur für Routen
(`/api/flight-summary/light`, eine Abfrage pro ausgewähltem Flug). Mit „Flightradar24 für Positionen“ = Ja
kommen auch die Flugzeuge zuerst von Flightradar24 (`/api/live/flight-positions/full`); das kostet deutlich mehr Credits.

- Der Token wird nur im Gerät gespeichert und im Portal nicht wieder angezeigt.
- Die Verbindung prüft das Server-Zertifikat gegen die eingebauten Mozilla-Stammzertifikate
  (`src/certs/ca_bundle.h`, neu erzeugen mit `python3 tools/certs/make_ca_bundle.py`).
- Jede Abfrage kostet Credits. Für Positionen ist Standard eine Abfrage alle 30 s; dazwischen bewegt das Gerät
  die Flugzeuge entlang ihres Kurses weiter. Verbrauch im FR24-Kundenbereich prüfen.
- Bei ungültigem Token oder leeren Credits zeigt das Radar unten rechts `FR24 401`/`FR24 402`
  und nutzt 10 Minuten lang die freien Quellen. Solange FR24 liefert, steht dort grau `FR24`.

### Datenquellen und Umschaltung

Das Gerät nimmt die erste Quelle, die antwortet:

| # | Quelle | Abstand | Hinweis unten rechts |
|---|--------|---------|----------------------|
| 1 | Flightradar24 (nur mit Token) | 30 s (einstellbar) | `FR24` |
| 2 | airplanes.live `/v2/point/…` (nur mit API-Schlüssel) | wie 1 | `airplanes.live` |
| 3 | OpenSky mit Konto (OAuth2-Client, ca. 4000 Abfragen/Tag) | wie 1, min. 20 s | `OpenSky` |
| 4 | adsb.fi `/api/v3/lat/…/lon/…/dist/…` | 3 s | – |
| 5 | adsb.lol `/v2/point/…/…/…` | 5 s | `adsb.lol` |
| 6 | OpenSky `/api/states/all` (anonym, ca. 400 Abfragen/Tag) | 90 s | `OpenSky` |

Zwei Fehler in Folge oder sofort ein HTTP-4xx: Quelle 2 Minuten aussetzen, sofort die nächste fragen.
HTTP 429: so lange, wie der Dienst per `Retry-After` bzw. `X-Rate-Limit-Retry-After-Seconds` verlangt (10 s bis 24 h), ohne Angabe 10 Minuten (OpenSky 30), auch für die Routen-Dienste; Dienste mit Zugang bei 401/402/403 10 Minuten, Anzeige rot z. B. `FR24 401`, `APL 403`, `OSKY 401`. Danach wird die Quelle wieder versucht, das Gerät kehrt also von
selbst zur bevorzugten Quelle zurück. Jeder Wechsel steht in der seriellen Konsole (`[feed] …`).

### Routen

Nur für das ausgewählte Flugzeug, die erste Quelle mit Start und Ziel gewinnt:

1. Routen-Speicher im Flash (`/routes.txt` auf LittleFS, bis 1500 Routen, nach 30 Tagen neu abgefragt)
2. AirLabs `/api/v9/flight`, dann `/api/v9/routes`
3. FlightAware AeroAPI `/flights/search?query=-idents …`
4. Flightradar24 `/api/flight-summary/light` (letzte 12 Stunden)
5. adsbdb.com `/v0/callsign/…` (kostenlos)
6. eingebaute Tabellen: Airline aus dem Rufzeichen-Präfix, Stadt zum Flughafen, Typname für Flüge ohne Airline

2 bis 4 fragt das Gerät nur, wenn du das Flugzeug mit BOOT oder per Touch ausgewählt hast (nicht im Auto-Modus)
und das Monatslimit des Dienstes nicht erreicht ist. Die Zähler liegen im NVS und beginnen jeden Monat neu.
Flughafen-Codes werden als IATA-Code angezeigt, wenn die Tabelle den Flughafen kennt (`EDDF` → `FRA`).

Die Einstellungen liegen im Flash (NVS) und bleiben nach einem Neustart erhalten.

## Selbst bauen

Voraussetzung: [PlatformIO](https://platformio.org/) (VS Code-Erweiterung oder CLI).

```bash
pio run -t upload                          # bauen + flashen (ohne Touch)
pio run -e t-display-s3-touch -t upload    # Touch-Version
pio device monitor       # serielles Log mit 115200 Baud
```

Der Browser-Installer auf der Projektseite bietet beide Varianten an; `tools/build-webflash.sh` baut die
Images dafür (`docs/firmware/air-traffic-monitor.bin` und `air-traffic-monitor-touch.bin`).

Wird das Board nicht erkannt: **BOOT** halten, **RST** kurz drücken, BOOT loslassen, dann erneut hochladen.

Verwendete Bibliotheken (lädt PlatformIO automatisch):
[GFX Library for Arduino](https://github.com/moononournation/Arduino_GFX) 1.4.9,
[ArduinoJson](https://arduinojson.org/) 7,
[WiFiManager](https://github.com/tzapu/WiFiManager) 2.0.17.
Plattform: espressif32 6.9.0 (Arduino-ESP32 2.0.17).

### Hardware

| | |
|---|---|
| Board | LilyGO T-Display-S3, ESP32-S3R8 (16 MB Flash, 8 MB OPI-PSRAM), ohne Touch oder mit Touch |
| Display | 1,9″ IPS, ST7789, 170×320, 8-Bit-Parallelbus (i8080) |
| Pins | D0–D7 = 39, 40, 41, 42, 45, 46, 47, 48 · WR 8 · RD 9 · DC 7 · CS 6 · RST 5 · Hintergrundlicht 38 · Power-On 15 |
| Tasten | GPIO 0 (BOOT), GPIO 14 (KEY) |
| Touch | CST816 (0x15) oder CST328 (0x1A), automatisch erkannt · SDA 18 · SCL 17 · INT 16 · RST 21 |

GPIO 15 wird beim Start auf HIGH gesetzt, damit das Display auch im Akkubetrieb Strom bekommt.
Das Bild wird komplett in einem Puffer im PSRAM gezeichnet und in einem Stück übertragen, deshalb flackert es nicht.

### Projektstruktur

```
src/
  main.cpp       Setup, Hauptschleife, Tasten, Auswahl, WLAN-Portal
  feed.cpp/.h    Hintergrund-Task (Core 0): Abfrage mit Umschaltung FR24 → airplanes.live → OpenSky-Konto → adsb.fi → adsb.lol → OpenSky, Routen (AirLabs, FlightAware, FR24, adsbdb), Flash-Speicher
  ui.cpp/.h      Zeichnen von Radar und Info-Panel (hardwareunabhängig)
  model.h        Datentypen, Einheiten, Geodäsie
  settings.*     Einstellungen im NVS
  logbuf.cpp/.h  Meldungen für serielle Konsole und Protokoll (letzte 80)
  webpage.h      Seite des Geräts (erzeugt von tools/gen_webpage.py aus web/index.html)
  button.h       Entprellte Tasten (kurz/lang)
  touch.cpp/.h   Touch-Controller CST816/CST328 (nur mit -D ATM_TOUCH=1)
  config.h       Pins, Layout, Zeiten
  lookup.cpp/.h  Flughäfen, Airlines und Typnamen aus den eingebauten Tabellen
  data/tables.h  diese Tabellen (erzeugt von tools/data/make_tables.py)
  certs/         Stammzertifikate für Verbindungen mit Zugangsdaten (erzeugt von tools/certs)
  aa.cpp/.h      Geglättete Linien, Kreise, Flächen und Texte im Bildpuffer
  fonts/         B612 als geglättete 4-Bit-Schrift (erzeugt von tools/fontgen)
web/             Seite des Geräts (index.html, Schrift Raleway) und Demo-Schicht (demo/)
tools/gen_webpage.py, tools/gen_demo.py   Seite in die Firmware packen, Demo in docs/demo/ erzeugen
tools/preview/   Rendert die Oberfläche am PC als PNG (--bench misst die Zeichenzeit)
tools/fontgen/   Wandelt B612 in die Gerätefonts um (pip install freetype-py)
tools/data/      Erzeugt src/data/tables.h aus mwgg/Airports, OpenFlights und tar1090-db
boards/          PlatformIO-Boarddefinition (16 MB Flash, OPI-PSRAM)
```

Layout anpassen geht am schnellsten mit der PC-Vorschau, ohne jedes Mal zu flashen: siehe [tools/preview/README.md](tools/preview/README.md).

### Version

Die erste Stelle zeigt den Stand: `0` noch nicht am Board getestet, `1` getestet, `2` getestet und auf einem fremden Projekt aufgebaut. Die mittlere zählt größere Änderungen, die letzte kleinere. Diese zählt von selbst: Jeder Commit mit einer Änderung an Code oder Webseite erhöht sie um eins, reine Text- und Doku-Änderungen nicht. Für eine größere Änderung setzt man die Grundversion `FIRMWARE_VERSION` in `src/config.h` von Hand, zum Beispiel auf `1.3.0`. `python3 tools/version.py` zeigt die aktuelle Nummer. Auf dem Gerät steht sie unter „Status“ auf der Einstellungsseite und beim Einschalten auf dem Display. Damit die neue Nummer auf der Projektseite ankommt, `tools/build-webflash.sh` ausführen und das Ergebnis mit committen.

## Hinweise

- **Nicht für sicherheitskritische Zwecke.** Die Daten kommen aus freien Community-Feeds;
  sie können unvollständig, verzögert oder falsch sein.
- adsb.fi, adsb.lol (Daten unter ODbL), OpenSky und adsbdb.com sind kostenlose Dienste. Bitte das Abfrageintervall nicht verkürzen
  (adsb.fi erlaubt öffentlich etwa 1 Anfrage pro Sekunde).
- Die Routendaten von adsbdb.com dürfen laut deren Bedingungen nur angezeigt,
  nicht weiterverbreitet werden.
- Eingebaute Tabellen: Flughäfen aus [mwgg/Airports](https://github.com/mwgg/Airports) (MIT), Airlines aus
  [OpenFlights](https://openflights.org/data) (ODbL), Flugzeugtypen aus der Mictronics-Datenbank über
  [tar1090-db](https://github.com/wiedehopf/tar1090-db) (ohne Lizenzdatei, hier nur nicht kommerziell verwendet).

## Herkunft und Lizenzen

Die Idee und die Datenquellen stammen aus **[FlightScnr](https://github.com/yashmulgaonkar/FlightScnr)**
von yashmulgaonkar (für den runden LilyGO T-Encoder Pro bzw. Waveshare Knob).
Diese Firmware ist eine schlanke Neuumsetzung für das rechteckige 320×170-Display
mit zwei Tasten, wahlweise mit oder ohne Touch.

[CC BY-NC-SA 4.0](LICENSE). Das Projekt baut auf FlightScnr auf (gleiche Lizenz).
Die Schrift *B612* (Airbus/Polarsys) steht unter der SIL Open Font License 1.1
(`tools/fontgen/ttf/OFL.txt`), ebenso *Raleway* für die Seite des Geräts (`web/font-OFL.txt`).
