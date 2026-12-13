#pragma once
// Touch input for the T-Display-S3 Touch (only built with -D ATM_TOUCH=1).
//
// The board ships with one of two Hynitron controllers on I2C (SDA 18, SCL 17,
// INT 16, RST 21): CST816 (self-capacitive, 0x15, current boards) or CST328
// (mutual, 0x1A, early boards). Both are detected automatically.
#include <stdint.h>

namespace touch {

enum class Event : uint8_t { None, Tap, DoubleTap, Long };

struct Gesture {
  Event event = Event::None;
  int16_t x = 0;  // screen coordinates (landscape, 320 x 170), where the finger went down
  int16_t y = 0;
};

/** Init I2C and probe the controller. Returns false if none answered (retried later). */
bool begin();

/** Set to true when the display is turned by 180 degrees (settings "flip"). */
void setFlipped(bool flipped);

/** Poll the controller (rate-limited internally); call every loop. */
Gesture poll(uint32_t now);

/** Forget a press in progress, e.g. after the setup portal. */
void reset();

}  // namespace touch
