#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

class __FlashStringHelper;

/** Tiny String stand-in (only what Arduino_GFX's headers touch). */
class String {
 public:
  String(const char* s = "") { snprintf(buf_, sizeof(buf_), "%s", s ? s : ""); }
  unsigned int length() const { return static_cast<unsigned int>(strlen(buf_)); }
  const char* c_str() const { return buf_; }

 private:
  char buf_[128];
};

class Print {
 public:
  virtual ~Print() = default;
  virtual size_t write(uint8_t) = 0;
  virtual size_t write(const uint8_t* buf, size_t n) {
    size_t r = 0;
    while (n--) r += write(*buf++);
    return r;
  }
  size_t write(const char* s) { return s ? write(reinterpret_cast<const uint8_t*>(s), strlen(s)) : 0; }
  size_t print(const char* s) { return write(s); }
  size_t print(char c) { return write(static_cast<uint8_t>(c)); }
  size_t print(int v) { char b[16]; snprintf(b, sizeof(b), "%d", v); return write(b); }
  size_t println(const char* s) { return print(s) + print("\n"); }
};
