#!/usr/bin/env python3
"""Build the offline lookup tables in src/data/tables.h.

  - airports: ICAO/IATA code -> IATA code and city
      mwgg/Airports airports.json (MIT licence)
  - airlines: ICAO airline designator (callsign prefix) -> name
      OpenFlights airlines.dat (Open Database License)
  - aircraft types: ICAO type designator -> name
      Mictronics aircraft database via wiedehopf/tar1090-db (non-commercial use)

Usage: python3 tools/data/make_tables.py [--cache DIR]
The downloads are cached in tools/data/.cache (not committed).
"""

from __future__ import annotations

import argparse
import csv
import gzip
import io
import json
import re
import unicodedata
import urllib.request
from collections import Counter, defaultdict
from pathlib import Path

URLS = {
    "airports.json": "https://raw.githubusercontent.com/mwgg/Airports/master/airports.json",
    "airlines.dat": "https://raw.githubusercontent.com/jpatokal/openflights/master/data/airlines.dat",
    "aircraft.csv.gz": "https://raw.githubusercontent.com/wiedehopf/tar1090-db/csv/aircraft.csv.gz",
}

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "src" / "data" / "tables.h"
WEB_OUT = ROOT / "docs" / "data" / "places.json"


def fetch(cache: Path, name: str) -> bytes:
    path = cache / name
    if not path.exists():
        cache.mkdir(parents=True, exist_ok=True)
        print("download", URLS[name])
        req = urllib.request.Request(URLS[name], headers={"User-Agent": "air-traffic-monitor table build"})
        with urllib.request.urlopen(req, timeout=120) as r:
            path.write_bytes(r.read())
    return path.read_bytes()


# Airports that are known by a region rather than by the city in the data set.
CITY_OVERRIDE = {
    "EGNX": "East Midlands",  # listed as Nottingham
}


def display_text(s: str, max_bytes: int) -> str:
    """UTF-8 text the display font can draw (up to U+017F; other letters lose their
    accents), cut to max_bytes without splitting a character."""
    out = []
    for ch in s.strip():
        if ord(ch) < 0x180:
            out.append(ch)
        else:
            base = unicodedata.normalize("NFKD", ch)
            out.append("".join(c for c in base if ord(c) < 128))
    t = re.sub(r"\s+", " ", "".join(out)).strip()
    while len(t.encode()) > max_bytes:
        t = t[:-1]
    return t.rstrip()


def title_type(name: str) -> str:
    """'AIRBUS A-321' -> 'Airbus A-321'; short words (ATR, DHC) stay upper case."""
    words = []
    for w in name.split():
        words.append(w.capitalize() if w.isalpha() and len(w) >= 4 else w)
    return " ".join(words)


class Pool:
    """Zero-terminated strings, de-duplicated, addressed by offset."""

    def __init__(self) -> None:
        self.data = bytearray()
        self.index: dict[str, int] = {}

    def add(self, s: str) -> int:
        if s not in self.index:
            self.index[s] = len(self.data)
            self.data += s.encode() + b"\0"
        return self.index[s]


def c_bytes(name: str, data: bytes) -> str:
    lines = [f"constexpr uint8_t {name}[] = {{"]
    for i in range(0, len(data), 24):
        lines.append("  " + ",".join(str(b) for b in data[i:i + 24]) + ",")
    lines.append("};")
    return "\n".join(lines)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--cache", type=Path, default=Path(__file__).resolve().parent / ".cache")
    args = ap.parse_args()

    # --- airports: only those with an IATA code (scheduled traffic)
    airports = json.loads(fetch(args.cache, "airports.json"))
    ap_rows = []
    for a in airports.values():
        icao, iata = (a.get("icao") or "").upper(), (a.get("iata") or "").upper()
        if re.fullmatch(r"[A-Z0-9]{4}", icao) and re.fullmatch(r"[A-Z]{3}", iata):
            city = CITY_OVERRIDE.get(icao) or a.get("city") or a.get("name") or ""
            # "Frankfurt-am-Main" -> "Frankfurt am Main" (hyphen next to a lower-case word)
            city = re.sub(r"(?<=[A-Za-z])-(am|an|im|on|upon)-", r" \1 ", city)
            city = display_text(city, 23)
            ap_rows.append((icao, iata, city))
    ap_rows.sort()
    # duplicate IATA codes: keep the first in ICAO order
    seen = set()
    pool = Pool()
    ap_bin = bytearray()
    by_iata = []
    for i, (icao, iata, city) in enumerate(ap_rows):
        off = pool.add(city)
        ap_bin += icao.encode() + iata.encode() + bytes([0]) + off.to_bytes(4, "little")
        if iata not in seen:
            seen.add(iata)
            by_iata.append((iata, i))
    by_iata.sort()
    iata_bin = bytearray()
    for _, i in by_iata:
        iata_bin += i.to_bytes(2, "little")

    # --- airlines: ICAO designator -> name, active ones win
    al = {}
    text = fetch(args.cache, "airlines.dat").decode("utf-8", "replace")
    for row in csv.reader(io.StringIO(text)):
        if len(row) < 8:
            continue
        name, icao, active = row[1], row[4].upper(), row[7] == "Y"
        if not re.fullmatch(r"[A-Z]{3}", icao) or name in ("", "\\N"):
            continue
        if icao not in al or (active and not al[icao][1]):
            al[icao] = (display_text(name, 31), active)
    al_bin = bytearray()
    for icao in sorted(al):
        al_bin += icao.encode() + bytes([0]) + pool.add(al[icao][0]).to_bytes(4, "little")

    # --- aircraft types: most common long name per designator
    names: dict[str, Counter] = defaultdict(Counter)
    with gzip.open(io.BytesIO(fetch(args.cache, "aircraft.csv.gz")), "rt", encoding="utf-8", errors="replace") as f:
        for line in f:
            p = line.rstrip("\n").split(";")
            if len(p) > 4 and re.fullmatch(r"[A-Z0-9]{2,4}", p[2]) and p[2] != "ZZZZ" and p[4].strip():
                names[p[2]][p[4].strip()] += 1
    ty_bin = bytearray()
    for t in sorted(names):
        name = display_text(title_type(names[t].most_common(1)[0][0]), 31)
        ty_bin += t.ljust(4, "\0").encode() + pool.add(name).to_bytes(4, "little")

    out = f"""// Generated by tools/data/make_tables.py, do not edit.
// Sources: mwgg/Airports (MIT), OpenFlights airlines (ODbL 1.0),
// Mictronics aircraft database via tar1090-db (non-commercial use).
#pragma once
#include <cstdint>

namespace tables {{

// 12 bytes each, sorted by ICAO: icao[4] iata[3] pad city_offset(u32 LE)
constexpr int kAirportCount = {len(ap_rows)};
{c_bytes("kAirports", bytes(ap_bin))}
// record indexes (u16 LE) sorted by IATA code
constexpr int kAirportIataCount = {len(by_iata)};
{c_bytes("kAirportByIata", bytes(iata_bin))}

// 8 bytes each, sorted: icao[3] pad name_offset(u32 LE)
constexpr int kAirlineCount = {len(al)};
{c_bytes("kAirlines", bytes(al_bin))}

// 8 bytes each, sorted: type[4] (zero padded) name_offset(u32 LE)
constexpr int kTypeCount = {len(names)};
{c_bytes("kTypes", bytes(ty_bin))}

// zero-terminated UTF-8 strings
{c_bytes("kStrings", bytes(pool.data))}

}}  // namespace tables
"""
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_text(out)

    # Same airports and airlines for the live demo on the project page: the
    # route services there return codes only. {"ap": {ICAO: [IATA, city]},
    # "al": {ICAO: name}}; IATA codes are looked up by searching the values.
    web = {"ap": {icao: [iata, city] for icao, iata, city in ap_rows},
           "al": {k: v[0] for k, v in sorted(al.items())}}
    WEB_OUT.parent.mkdir(parents=True, exist_ok=True)
    WEB_OUT.write_text(json.dumps(web, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")
    print(f"{OUT}: {len(ap_rows)} airports, {len(al)} airlines, {len(names)} types, "
          f"{len(pool.data)} bytes of text")


if __name__ == "__main__":
    main()
