// Minimal Arduino API stub so the UI code + Arduino_GFX canvas build on a PC.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>

#include "Print.h"
#include "pgmspace.h"

typedef bool boolean;
typedef uint8_t byte;

#ifndef PI
#define PI 3.1415926535897932384626433832795
#endif
#define DEG_TO_RAD 0.017453292519943295769236907684886
#define INPUT 0x01
#define OUTPUT 0x03
#define LOW 0
#define HIGH 1
#define MSBFIRST 1
#define SPI_MODE0 0

using std::max;
using std::min;
#ifndef _swap_int16_t
#define _swap_int16_t(a, b) { int16_t t = a; a = b; b = t; }
#endif

inline void delay(unsigned long) {}
inline unsigned long millis() { return 0; }
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}
inline int digitalRead(int) { return HIGH; }
inline void yield() {}
