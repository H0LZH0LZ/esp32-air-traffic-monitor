#pragma once
// Log lines for the serial console and the log page in the home network.

#include <Arduino.h>

namespace logbuf {

/** Like Serial.printf; the line is also kept for the log page (last kLines lines). */
void printf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

/**
 * Calls out(line) for the kept lines, newest first. Each line starts with the
 * time (UTC once the clock is set, else seconds since start).
 */
void forEach(void (*out)(const char* line, void* ctx), void* ctx);

}  // namespace logbuf
