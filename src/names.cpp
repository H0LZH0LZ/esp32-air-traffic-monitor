#include "names.h"
#include <Preferences.h>
#include <WiFi.h>
#include <mdns.h>
#if __has_include(<esp_mac.h>)
#include <esp_mac.h>
#else
#include <esp_system.h>
#endif

namespace names {
namespace {
constexpr int      MAX_BOARDS = 9;                          // Nummern 1 bis 9
constexpr uint32_t REFRESH_MS = 30000, FORGET_MS = 100000;  // drei Suchen ohne Antwort: Board ist weg
constexpr char     NVS[] = "names", SERVICE[] = "_esp-board", TCP[] = "_tcp";

struct Board { char name[40]; uint32_t ip, seen; uint8_t n; };

portMUX_TYPE  mux = portMUX_INITIALIZER_UNLOCKED;           // schützt alles bis zur Leerzeile
char          baseName[33] = "", ownName[40] = "";
Board         boards[MAX_BOARDS];                           // die anderen mit demselben Namen
int           boardCount = 0;

volatile bool on = true, again = false;
bool          running = false, alias = false;               // nur der Task
char          usedBase[33] = "";                            // Name, unter dem das Board gerade gemeldet ist
uint8_t       number = 0;
uint32_t      aliasIp = 0;

void copyBase(char* out) {
  portENTER_CRITICAL(&mux);
  strlcpy(out, baseName, sizeof baseName);
  portEXIT_CRITICAL(&mux);
}

uint8_t savedNumber() {
  Preferences p;
  if (!p.begin(NVS, true)) return 0;
  const uint8_t n = p.getUChar("n", 0);
  p.end();
  return n;
}

void saveNumber(uint8_t n) {
  Preferences p;
  if (!p.begin(NVS, false)) return;
  p.putUChar("n", n);
  p.end();
}

void setHostname(const char* name) {
  mdns_hostname_set(name);
  mdns_instance_name_set(name);
}

// <Name>.local zusätzlich übernehmen oder abgeben
void setAlias(bool want, uint32_t ip) {
  if (alias && (!want || ip != aliasIp)) { mdns_delegate_hostname_remove(usedBase); alias = false; }
  if (!want || alias) return;
  mdns_ip_addr_t a = {};
  a.addr.type = ESP_IPADDR_TYPE_V4;
  a.addr.u_addr.ip4.addr = ip;
  if (mdns_delegate_hostname_add(usedBase, &a) != ESP_OK) return;
  alias = true;
  aliasIp = ip;
}

// Ist <name>.local frei? Das eigene Board zählt nicht.
bool isFree(const char* name, uint32_t me) {
  esp_ip4_addr_t ip = {};
  return mdns_query_a(name, 1500, &ip) != ESP_OK || ip.addr == 0 || ip.addr == me;
}

void stop() {
  if (!running) return;
  setAlias(false, 0);
  mdns_free();
  running = false;
  portENTER_CRITICAL(&mux);
  ownName[0] = '\0';
  boardCount = 0;
  portEXIT_CRITICAL(&mux);
}

// Eigene Nummer suchen und unter <Name>-<Nummer> melden. avoid: Nummer, die gerade doppelt vergeben war.
bool pick(uint32_t me, uint8_t avoid) {
  if (!running && mdns_init() != ESP_OK) return false;
  setAlias(false, 0);
  mdns_service_remove(SERVICE, TCP);                        // während der Suche nicht mit alter Nummer melden
  copyBase(usedBase);
  uint8_t mac[6] = {};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char name[40];
  snprintf(name, sizeof name, "%s-%02x%02x%02x", usedBase, mac[3], mac[4], mac[5]);   // sicher freier Hilfsname
  setHostname(name);
  vTaskDelay(pdMS_TO_TICKS(200 + esp_random() % 2000));     // zwei Boards gleichzeitig eingeschaltet: nicht gleichzeitig suchen

  const uint8_t saved = savedNumber();
  number = 0;
  for (int k = 0; k <= MAX_BOARDS && !number; k++) {        // zuerst die gespeicherte Nummer, dann 1 bis 9
    const int n = k ? k : saved;
    if (n < 1 || n > MAX_BOARDS || n == avoid) continue;
    char candidate[40];
    snprintf(candidate, sizeof candidate, "%s-%d", usedBase, n);
    if (isFree(candidate, me)) number = uint8_t(n);
  }
  if (number) snprintf(name, sizeof name, "%s-%u", usedBase, unsigned(number));
  setHostname(name);
  char digits[4];
  snprintf(digits, sizeof digits, "%u", unsigned(number));
  mdns_txt_item_t txt[] = {{"n", digits}, {"base", usedBase}};
  if (!running) mdns_service_add(nullptr, "_http", TCP, 80, nullptr, 0);
  running = true;
  if (mdns_service_add(nullptr, SERVICE, TCP, 80, txt, 2) != ESP_OK) return false;
  if (number && number != saved) saveNumber(number);
  portENTER_CRITICAL(&mux);
  strlcpy(ownName, name, sizeof ownName);
  boardCount = 0;
  portEXIT_CRITICAL(&mux);
  Serial.printf("[Name] http://%s.local\n", name);
  return true;
}

void remember(const char* name, uint32_t ip, uint8_t n, uint32_t now) {
  if (!valid(name)) return;                                 // kommt aus dem Netz, also prüfen
  portENTER_CRITICAL(&mux);
  int i = 0;
  while (i < boardCount && boards[i].n != n) i++;
  if (i < MAX_BOARDS) {
    if (i == boardCount) boardCount++;
    strlcpy(boards[i].name, name, sizeof boards[i].name);
    boards[i].ip = ip;
    boards[i].n = n;
    boards[i].seen = now;
  }
  portEXIT_CRITICAL(&mux);
}

// Andere Boards suchen. Rückgabe: eigene Nummer, wenn sie doppelt ist und dieses Board ausweichen muss, sonst 0.
uint8_t refresh(uint32_t me) {
  mdns_result_t* found = nullptr;
  bool clash = false, yield = false;
  const uint32_t now = millis();
  if (mdns_query_ptr(SERVICE, TCP, 2500, 20, &found) == ESP_OK) {
    for (const mdns_result_t* r = found; r; r = r->next) {
      int n = 0;
      bool same = false;
      for (size_t i = 0; i < r->txt_count; i++) {
        if (!r->txt[i].key || !r->txt[i].value) continue;
        if (!strcmp(r->txt[i].key, "n")) n = atoi(r->txt[i].value);
        if (!strcmp(r->txt[i].key, "base")) same = !strcasecmp(r->txt[i].value, usedBase);
      }
      uint32_t ip = 0;
      for (const mdns_ip_addr_t* a = r->addr; a; a = a->next)
        if (a->addr.type == ESP_IPADDR_TYPE_V4) ip = a->addr.u_addr.ip4.addr;
      if (!same || !ip || ip == me || n < 1 || n > MAX_BOARDS || !r->hostname) continue;
      if (n == number) { clash = true; yield |= ntohl(ip) < ntohl(me); continue; }   // die kleinere Adresse behält die Nummer
      remember(r->hostname, ip, uint8_t(n), now);
    }
    mdns_query_results_free(found);
  }
  uint8_t lowest = number ? number : 255;
  portENTER_CRITICAL(&mux);
  for (int i = 0; i < boardCount;) {
    if (now - boards[i].seen > FORGET_MS) { boards[i] = boards[--boardCount]; continue; }
    lowest = min(lowest, boards[i].n);
    i++;
  }
  char own[40];
  strlcpy(own, ownName, sizeof own);
  portEXIT_CRITICAL(&mux);
  if (yield) return number;
  if (clash) setHostname(own);                              // das andere weicht aus; falls mDNS den Namen selbst geändert hat
  const bool first = number && number == lowest;
  if (!first) setAlias(false, 0);
  else if (alias ? me != aliasIp : isFree(usedBase, me)) setAlias(true, me);
  return 0;
}

void task(void*) {
  bool named = false;
  uint32_t last = 0;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(500));
    if (!on) { stop(); named = false; continue; }
    if (WiFi.status() != WL_CONNECTED) { last = 0; continue; }
    const uint32_t me = uint32_t(WiFi.localIP());
    if (!me) continue;
    if (!named || again) { again = false; named = pick(me, 0); last = 0; }
    if (!named || (last && millis() - last < REFRESH_MS)) continue;
    const uint8_t clash = refresh(me);
    last = millis() | 1;
    if (clash) { named = pick(me, clash); last = 0; }
  }
}
}  // namespace

bool valid(const String& name) {
  const size_t n = name.length();
  if (n < 1 || n > 39 || name[0] == '-' || name[n - 1] == '-') return false;
  for (size_t i = 0; i < n; i++) {
    const char c = name[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')) return false;
  }
  return true;
}

void begin(const char* fallback) {
  Preferences p;
  String b;
  uint8_t n = 0;
  if (p.begin(NVS, true)) { b = p.getString("base", ""); n = p.getUChar("n", 0); p.end(); }
  if (!valid(b) || b.length() > 32) b = fallback;
  strlcpy(baseName, b.c_str(), sizeof baseName);
  // Gerätename im Router, bei einer schon bekannten Nummer gleich mit ihr
  WiFi.setHostname(n ? (b + "-" + String(n)).c_str() : b.c_str());
  xTaskCreatePinnedToCore(task, "names", 6144, nullptr, 1, nullptr, 0);
}

void enable(bool want) { on = want; }

bool set(const String& name) {
  String b = name;
  b.trim();
  b.toLowerCase();
  if (!valid(b) || b.length() > 32) return false;
  if (b == base()) return true;
  Preferences p;
  if (p.begin(NVS, false)) { p.putString("base", b); p.remove("n"); p.end(); }   // unter neuem Namen wieder ab 1
  portENTER_CRITICAL(&mux);
  strlcpy(baseName, b.c_str(), sizeof baseName);
  ownName[0] = '\0';
  boardCount = 0;
  portEXIT_CRITICAL(&mux);
  again = true;
  return true;
}

void erase() {
  Preferences p;
  if (p.begin(NVS, false)) { p.clear(); p.end(); }
}

String base() { char b[sizeof baseName]; copyBase(b); return b; }

String host() {
  char h[sizeof ownName];
  portENTER_CRITICAL(&mux);
  strlcpy(h, ownName[0] ? ownName : baseName, sizeof h);
  portEXIT_CRITICAL(&mux);
  return h;
}

String json() {
  Board list[MAX_BOARDS];
  portENTER_CRITICAL(&mux);
  const int count = boardCount;
  memcpy(list, boards, sizeof(Board) * count);
  portEXIT_CRITICAL(&mux);
  String j = "\"base\":\"" + base() + "\",\"host\":\"" + host() + "\",\"boards\":[";
  bool comma = false;
  for (int n = 1; n <= MAX_BOARDS; n++)                     // nach Nummer
    for (int i = 0; i < count; i++) {
      if (list[i].n != n) continue;
      j += String(comma ? "," : "") + "[\"" + list[i].name + "\",\"" + IPAddress(list[i].ip).toString() + "\"]";
      comma = true;
    }
  return j + "]";
}
}  // namespace names
