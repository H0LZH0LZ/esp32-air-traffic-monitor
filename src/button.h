#pragma once

#include <Arduino.h>

/**
 * Debounced active-LOW push button.
 *
 * Short fires on release. Long fires once the button has been held for long_ms
 * (while still held). With very_long_ms set, VeryLong fires on keeping it held
 * that long, after Long.
 */
class Button {
 public:
  enum class Event : uint8_t { None, Short, Long, VeryLong };

  Button(int pin, uint32_t long_ms, uint32_t very_long_ms = 0)
      : pin_(pin), long_ms_(long_ms), very_long_ms_(very_long_ms) {}

  void begin() { pinMode(pin_, INPUT_PULLUP); }

  /** Ignore the current press (e.g. one that started before a blocking screen). */
  void reset() {
    down_ = digitalRead(pin_) == LOW;
    long_fired_ = down_;  // swallow the release of a press already in progress
    very_long_fired_ = down_;
    changed_ms_ = millis();
  }

  Event poll(uint32_t now) {
    const bool pressed = digitalRead(pin_) == LOW;
    if (pressed != down_) {
      if (now - changed_ms_ < kDebounceMs) return Event::None;
      down_ = pressed;
      changed_ms_ = now;
      if (pressed) {
        long_fired_ = false;
        very_long_fired_ = false;
        return Event::None;
      }
      // released
      if (!long_fired_) return Event::Short;
      return Event::None;
    }
    if (down_ && !long_fired_ && now - changed_ms_ >= long_ms_) {
      long_fired_ = true;
      return Event::Long;
    }
    if (down_ && very_long_ms_ > 0 && long_fired_ && !very_long_fired_ &&
        now - changed_ms_ >= very_long_ms_) {
      very_long_fired_ = true;
      return Event::VeryLong;
    }
    return Event::None;
  }

 private:
  static constexpr uint32_t kDebounceMs = 30;
  int pin_;
  uint32_t long_ms_;
  uint32_t very_long_ms_;
  bool down_ = false;
  bool long_fired_ = false;
  bool very_long_fired_ = false;
  uint32_t changed_ms_ = 0;
};
