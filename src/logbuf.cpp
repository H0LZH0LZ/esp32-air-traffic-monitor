#include "logbuf.h"

#include <cstdarg>
#include <cstring>
#include <ctime>

namespace logbuf {
namespace {

constexpr int kLines = 80;
constexpr int kLineLen = 136;
char s_lines[kLines][kLineLen];
int s_next = 0;   // slot for the next line
int s_count = 0;  // lines kept
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;  // feed task and web page run on both cores

}  // namespace

void printf(const char* fmt, ...) {
  char msg[kLineLen - 16];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);
  size_t n = strlen(msg);
  while (n > 0 && (msg[n - 1] == '\n' || msg[n - 1] == '\r')) msg[--n] = '\0';
  Serial.println(msg);

  char stamp[16];
  const time_t now = time(nullptr);
  if (now > 1600000000) {
    struct tm t;
    gmtime_r(&now, &t);
    strftime(stamp, sizeof(stamp), "%H:%M:%S", &t);
  } else {
    snprintf(stamp, sizeof(stamp), "+%lus", static_cast<unsigned long>(millis() / 1000));
  }
  portENTER_CRITICAL(&s_mux);
  snprintf(s_lines[s_next], kLineLen, "%s %s", stamp, msg);
  s_next = (s_next + 1) % kLines;
  if (s_count < kLines) ++s_count;
  portEXIT_CRITICAL(&s_mux);
}

void forEach(void (*out)(const char* line, void* ctx), void* ctx) {
  // Copy first: out() may be slow (network), the critical section must stay short.
  static char copy[kLines][kLineLen];
  int count;
  int next;
  portENTER_CRITICAL(&s_mux);
  memcpy(copy, s_lines, sizeof(copy));
  count = s_count;
  next = s_next;
  portEXIT_CRITICAL(&s_mux);
  for (int i = 1; i <= count; ++i) out(copy[(next - i + kLines) % kLines], ctx);
}

}  // namespace logbuf
