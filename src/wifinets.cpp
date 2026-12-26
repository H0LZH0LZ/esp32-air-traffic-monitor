#include "wifinets.h"

#include <Preferences.h>
#include <WiFi.h>
#include <esp_wifi.h>

#include <algorithm>

#include "logbuf.h"

namespace nets {
namespace {

constexpr char kNs[] = "wifinets";
constexpr uint32_t kJoinTimeoutMs = 15000;

struct Net {
  char ssid[33];
  char pass[64];
};
Net s_nets[kMaxNets];
int s_count = 0;

void save() {
  Preferences p;
  if (!p.begin(kNs, false)) return;
  p.clear();
  p.putUChar("n", s_count);
  char k[4];
  for (int i = 0; i < s_count; ++i) {
    snprintf(k, sizeof(k), "s%d", i);
    p.putString(k, s_nets[i].ssid);
    snprintf(k, sizeof(k), "p%d", i);
    p.putString(k, s_nets[i].pass);
  }
  p.end();
}

int find(const char* ssid) {
  for (int i = 0; i < s_count; ++i)
    if (strcmp(s_nets[i].ssid, ssid) == 0) return i;
  return -1;
}

bool join(const char* ssid, const char* pass) {
  WiFi.disconnect(false, false);
  delay(100);
  WiFi.begin(ssid, pass[0] ? pass : nullptr);
  const uint32_t t0 = millis();
  while (millis() - t0 < kJoinTimeoutMs) {
    const wl_status_t st = WiFi.status();
    if (st == WL_CONNECTED) return true;
    if (st == WL_CONNECT_FAILED) break;
    delay(100);
  }
  return WiFi.status() == WL_CONNECTED;
}

}  // namespace

void load() {
  Preferences p;
  s_count = 0;
  if (!p.begin(kNs, true)) return;
  const int n = std::min<int>(p.getUChar("n", 0), kMaxNets);
  char k[4];
  for (int i = 0; i < n; ++i) {
    Net& e = s_nets[s_count];
    snprintf(k, sizeof(k), "s%d", i);
    p.getString(k, e.ssid, sizeof(e.ssid));
    snprintf(k, sizeof(k), "p%d", i);
    p.getString(k, e.pass, sizeof(e.pass));
    if (e.ssid[0]) ++s_count;
  }
  p.end();
}

int count() { return s_count; }
const char* ssid(int i) { return i >= 0 && i < s_count ? s_nets[i].ssid : ""; }

bool add(const char* ssid, const char* pass) {
  const size_t ls = strlen(ssid), lp = strlen(pass);
  if (ls == 0 || ls > 32 || lp > 63 || (lp > 0 && lp < 8)) return false;
  int i = find(ssid);
  if (i < 0) {
    if (s_count >= kMaxNets) return false;
    i = s_count++;
  }
  snprintf(s_nets[i].ssid, sizeof(s_nets[i].ssid), "%s", ssid);
  snprintf(s_nets[i].pass, sizeof(s_nets[i].pass), "%s", pass);
  save();
  logbuf::printf("[wifi] network saved: %s", ssid);
  return true;
}

bool remove(const char* ssid) {
  const int i = find(ssid);
  if (i < 0) return false;
  for (int j = i; j + 1 < s_count; ++j) s_nets[j] = s_nets[j + 1];
  --s_count;
  save();
  logbuf::printf("[wifi] network deleted: %s", ssid);
  return true;
}

bool connectBest() {
  if (WiFi.getMode() != WIFI_STA) WiFi.mode(WIFI_STA);
  if (s_count == 0) {
    // network of earlier firmware (stored by the Wi-Fi chip): take it over once it works
    wifi_config_t c;
    if (esp_wifi_get_config(WIFI_IF_STA, &c) != ESP_OK || c.sta.ssid[0] == 0) return false;
    WiFi.begin();
    const uint32_t t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < kJoinTimeoutMs) delay(100);
    if (WiFi.status() != WL_CONNECTED) return false;
    add(WiFi.SSID().c_str(), WiFi.psk().c_str());
    return true;
  }
  // strongest saved network first; saved networks not seen in the scan are tried last
  // (hidden networks)
  int rssi[kMaxNets];
  for (int i = 0; i < s_count; ++i) rssi[i] = -1000;
  const int n = WiFi.scanNetworks(false, true);
  for (int k = 0; k < n; ++k) {
    const int i = find(WiFi.SSID(k).c_str());
    if (i >= 0) rssi[i] = std::max(rssi[i], static_cast<int>(WiFi.RSSI(k)));
  }
  WiFi.scanDelete();
  int order[kMaxNets];
  for (int i = 0; i < s_count; ++i) order[i] = i;
  std::stable_sort(order, order + s_count, [&](int a, int b) { return rssi[a] > rssi[b]; });
  for (int j = 0; j < s_count; ++j) {
    const Net& e = s_nets[order[j]];
    logbuf::printf("[wifi] joining %s (%d dBm)", e.ssid, rssi[order[j]] > -1000 ? rssi[order[j]] : 0);
    if (join(e.ssid, e.pass)) {
      logbuf::printf("[wifi] connected to %s, IP %s", e.ssid, WiFi.localIP().toString().c_str());
      return true;
    }
    logbuf::printf("[wifi] %s: no connection", e.ssid);
  }
  return false;
}

void eraseAll() {
  s_count = 0;
  save();
  WiFi.disconnect(true, true);
}

}  // namespace nets
