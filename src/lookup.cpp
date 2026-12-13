#include "lookup.h"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "data/tables.h"

namespace lookup {

namespace {

uint32_t u32(const uint8_t* p) {
  return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

const char* str(uint32_t off) { return reinterpret_cast<const char*>(tables::kStrings + off); }

/** Binary search over fixed-size records whose key starts at byte 0. */
int find(const uint8_t* recs, int count, int size, const char* key, int key_len) {
  int lo = 0, hi = count - 1;
  while (lo <= hi) {
    const int mid = (lo + hi) / 2;
    const int c = memcmp(recs + mid * size, key, key_len);
    if (c == 0) return mid;
    if (c < 0) {
      lo = mid + 1;
    } else {
      hi = mid - 1;
    }
  }
  return -1;
}

void upper(const char* in, char* out, int n) {
  for (int i = 0; i < n; ++i) out[i] = static_cast<char>(toupper(static_cast<unsigned char>(in[i])));
}

}  // namespace

bool airport(const char* code, char* show_code, size_t code_len, char* city, size_t city_len) {
  if (code == nullptr) return false;
  const size_t n = strlen(code);
  int rec = -1;
  char key[4];
  if (n == 4) {
    upper(code, key, 4);
    rec = find(tables::kAirports, tables::kAirportCount, 12, key, 4);
  } else if (n == 3) {
    upper(code, key, 3);
    int lo = 0, hi = tables::kAirportIataCount - 1;
    while (lo <= hi) {
      const int mid = (lo + hi) / 2;
      const uint8_t* ix = tables::kAirportByIata + mid * 2;
      const int r = ix[0] | (ix[1] << 8);
      const int c = memcmp(tables::kAirports + r * 12 + 4, key, 3);
      if (c == 0) {
        rec = r;
        break;
      }
      if (c < 0) {
        lo = mid + 1;
      } else {
        hi = mid - 1;
      }
    }
  }
  if (rec < 0) return false;
  const uint8_t* p = tables::kAirports + rec * 12;
  if (show_code != nullptr && code_len > 3) {
    memcpy(show_code, p + 4, 3);
    show_code[3] = '\0';
  }
  if (city != nullptr && city_len > 0) snprintf(city, city_len, "%s", str(u32(p + 8)));
  return true;
}

const char* airlineForCallsign(const char* cs) {
  // Airline callsigns are the 3-letter ICAO designator followed by the flight number.
  if (cs == nullptr || strlen(cs) < 4) return nullptr;
  for (int i = 0; i < 3; ++i) {
    if (!isalpha(static_cast<unsigned char>(cs[i]))) return nullptr;
  }
  if (!isdigit(static_cast<unsigned char>(cs[3]))) return nullptr;
  char key[3];
  upper(cs, key, 3);
  const int i = find(tables::kAirlines, tables::kAirlineCount, 8, key, 3);
  return i < 0 ? nullptr : str(u32(tables::kAirlines + i * 8 + 4));
}

const char* airlineByIcao(const char* icao) {
  if (icao == nullptr || strlen(icao) != 3) return nullptr;
  char key[3];
  upper(icao, key, 3);
  const int i = find(tables::kAirlines, tables::kAirlineCount, 8, key, 3);
  return i < 0 ? nullptr : str(u32(tables::kAirlines + i * 8 + 4));
}

const char* typeName(const char* type) {
  if (type == nullptr || type[0] == '\0') return nullptr;
  char key[4] = {0, 0, 0, 0};
  for (int i = 0; i < 4 && type[i]; ++i) key[i] = static_cast<char>(toupper(static_cast<unsigned char>(type[i])));
  const int i = find(tables::kTypes, tables::kTypeCount, 8, key, 4);
  return i < 0 ? nullptr : str(u32(tables::kTypes + i * 8 + 4));
}

}  // namespace lookup
