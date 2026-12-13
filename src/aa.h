#pragma once

#include <cstddef>
#include <cstdint>

#ifdef ARDUINO
#include <pgmspace.h>
#endif
#ifndef PROGMEM
#define PROGMEM
#endif

/**
 * Anti-aliased drawing straight into an RGB565 framebuffer (the RAM canvas).
 * Shapes get soft edges by blending with what is already there; positions are
 * floats, so objects move smoothly instead of jumping from pixel to pixel.
 * Pixel (x, y) has its center at (x, y).
 */
namespace aa {

/** One glyph of a 4-bit anti-aliased bitmap font (see tools/fontgen). */
struct Glyph {
  uint16_t cp;      // Unicode code point
  uint32_t offset;  // into Font::bitmap, two pixels per byte (high nibble first)
  uint8_t w, h;
  int8_t dx, dy;    // bitmap top-left relative to pen position on the baseline
  uint16_t adv;     // pen advance in 1/16 px
};

struct Font {
  const uint8_t* bitmap;
  const Glyph* glyphs;  // sorted by code point
  uint16_t count;
  uint8_t ascent, descent;
};

/** Target framebuffer (row-major, w x h) and the clip rectangle [x0, x1) x [y0, y1). */
void begin(uint16_t* fb, int w, int h);
void clip(int x0, int y0, int x1, int y1);
void noClip();

uint16_t mix(uint16_t bg, uint16_t fg, uint8_t alpha);  // alpha 0..255

void pixel(int x, int y, uint16_t color, uint8_t alpha = 255);
/** Fractional dot (bilinear splat), e.g. for trail points. */
void dot(float x, float y, uint16_t color, uint8_t alpha = 255);

/** Line with round caps; width in pixels. */
void line(float x0, float y0, float x1, float y1, float width, uint16_t color,
          uint8_t alpha = 255);
/**
 * Line whose width and opacity change linearly from (w0, a0) at the start to
 * (w1, a1) at the end. Without cap0 / cap1 that end is cut off square, so
 * consecutive segments of a polyline do not blend twice where they meet.
 */
void lineGradient(float x0, float y0, float x1, float y1, float w0, float w1, uint8_t a0,
                  uint8_t a1, uint16_t color, bool cap0, bool cap1);
/** Circle outline of radius r. */
void ring(float cx, float cy, float r, float width, uint16_t color, uint8_t alpha = 255);
/** Filled circle. */
void disc(float cx, float cy, float r, uint16_t color, uint8_t alpha = 255);
/**
 * Filled union of triangles (xy = 6 floats per triangle). Edge coverage is
 * computed analytically, so shared inner edges leave no seams.
 */
void triangles(const float* xy, int count, uint16_t color, uint8_t alpha = 255);

/** UTF-8 text; y is the baseline. Returns the pen position after the text. */
int text(const Font& f, int x, int y, const char* s, uint16_t color);
int textWidth(const Font& f, const char* s);
/**
 * Text at a sub-pixel position (bilinear), for labels that move with a symbol.
 * A little softer than text(), so only use it where smooth movement matters.
 */
void textAt(const Font& f, float x, float y, const char* s, uint16_t color);

}  // namespace aa
