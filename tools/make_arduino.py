#!/usr/bin/env python3
"""Baut den Sketch für die Arduino IDE: ZIP zum Herunterladen von der Projektseite.

    python3 tools/make_arduino.py [Ausgabeordner]          Standard: build/arduino
    python3 tools/make_arduino.py --libs                   Bibliotheken für arduino-cli, eine je Zeile

Die Arduino IDE baut neben dem Sketch nur den Unterordner src/ mit. Darum liegt der Quellcode aus src/ im ZIP
unverändert in src/, und AirTrafficMonitor.ino enthält nur die Anleitung. setup() und loop() stehen in src/main.cpp.
Gleicher Stand ergibt Byte für Byte das gleiche ZIP.
"""
import re
import sys
import zipfile
from pathlib import Path

from version import version

ROOT = Path(__file__).resolve().parent.parent
NAME = "AirTrafficMonitor"
TITLE = "Air Traffic Monitor"
SOURCE = ROOT / "src"
CORE = "3.3.12"   # esp32 by Espressif, damit wird geprüft
LIBS = ["GFX Library for Arduino@1.7.0", "ArduinoJson@7.4.2", "WiFiManager@2.0.17"]
# Gleiche Aufteilung wie bei PlatformIO und im Browser (default_16MB.csv), gespeicherte Einstellungen bleiben beim Wechsel erhalten
PARTITIONS = """# Name,   Type, SubType, Offset,  Size, Flags
nvs,      data, nvs,     0x9000,  0x5000,
otadata,  data, ota,     0xe000,  0x2000,
app0,     app,  ota_0,   0x10000, 0x640000,
app1,     app,  ota_1,   0x650000,0x640000,
spiffs,   data, spiffs,  0xc90000,0x360000,
coredump, data, coredump,0xFF0000,0x10000,
"""


def sketch():
    libs = "\n".join(f"//      {lib.replace('@', ', Version ')}" for lib in LIBS)
    return f"""// {TITLE} für das LILYGO T-Display-S3, Version {version()}
// https://github.com/H0LZH0LZ/esp32-air-traffic-monitor
//
// Arduino IDE 2.x:
//   1. Boardverwalter / Boards Manager: "esp32 by Espressif" installieren (geprüft mit {CORE})
//   2. Bibliotheksverwalter / Library Manager:
{libs}
//   3. Board: "LilyGo T-Display-S3", USB CDC On Boot: "Enabled"
//   4. Hochladen / Upload. Board nicht erkannt: BOOT halten, RST drücken, BOOT loslassen
//   Touch-Version des Boards / touch version: in build_opt.h die Zeile -DATM_TOUCH=1 ergänzen / add the line
//
// Der Code liegt in src/, setup() und loop() in src/main.cpp. / The code is in src/.
"""


def files():
    out = {f"{NAME}.ino": sketch(), "partitions.csv": PARTITIONS, "LICENSE": (ROOT / "LICENSE").read_text(encoding="utf-8")}
    out["build_opt.h"] = "-DWM_NODEBUG\n"
    for path in sorted(SOURCE.rglob("*")):
        if not path.is_file() or path.name.startswith("."):
            continue
        name, text = path.relative_to(SOURCE).as_posix(), path.read_text(encoding="utf-8")
        if name == "config.h":   # ohne Git kennt die Arduino IDE die gezählte Version nicht
            text, n = re.subn(r'(define FIRMWARE_VERSION )"[^"]+"', rf'\g<1>"{version()}"', text, count=1)
            assert n == 1, name
        if name.endswith(".ino"):
            name, text = "main.cpp", "#include <Arduino.h>\n" + text
        out["src/" + name] = text
    assert "src/main.cpp" in out and "src/webpage.h" in out, "src/webpage.h fehlt, erst das Bauskript laufen lassen"
    return out


def main():
    if sys.argv[1:] == ["--libs"]:
        print("\n".join(LIBS))
        return
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "build/arduino"
    out.mkdir(parents=True, exist_ok=True)
    target = out / f"{NAME}.zip"
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for name, text in files().items():
            info = zipfile.ZipInfo(f"{NAME}/{name}", date_time=(2026, 1, 1, 0, 0, 0))
            info.compress_type, info.external_attr = zipfile.ZIP_DEFLATED, 0o644 << 16
            z.writestr(info, text)
    print(f"{target}: Version {version()}, {target.stat().st_size // 1024} KB")


if __name__ == "__main__":
    main()
