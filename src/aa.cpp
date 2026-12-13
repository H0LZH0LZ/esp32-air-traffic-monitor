#include "aa.h"

#include <cmath>

namespace aa {

namespace {

uint16_t* g_fb = nullptr;
int g_w = 0, g_h = 0;
int g_cx0 = 0, g_cy0 = 0, g_cx1 = 0, g_cy1 = 0;  // clip

inline float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

inline void put(int x, int y, uint16_t color, float cov, uint8_t alpha) {
  if (cov <= 0.0f) return;
  if (x < g_cx0 || y < g_cy0 || x >= g_cx1 || y >= g_cy1) return;
  const int a = static_cast<int>(cov * alpha + 0.5f);
  if (a <= 0) return;
  uint16_t& p = g_fb[y * g_w + x];
  p = a >= 255 ? color : mix(p, color, static_cast<uint8_t>(a));
}

/** Distance from (px, py) to the segment a-b. */
float segDist(float px, float py, float ax, float ay, float bx, float by) {
  const float vx = bx - ax, vy = by - ay;
  const float wx = px - ax, wy = py - ay;
  const float len2 = vx * vx + vy * vy;
  float t = len2 > 0 ? (wx * vx + wy * vy) / len2 : 0;
  t = clamp01(t);
  const float dx = wx - t * vx, dy = wy - t * vy;
  return sqrtf(dx * dx + dy * dy);
}

/** Decodes one UTF-8 code point and advances s. */
uint32_t nextCp(const char*& s) {
  const uint8_t c = static_cast<uint8_t>(*s++);
  if (c < 0x80) return c;
  int extra = (c >= 0xF0) ? 3 : (c >= 0xE0) ? 2 : (c >= 0xC0) ? 1 : 0;
  uint32_t cp = c & (0x3F >> extra);
  while (extra-- > 0 && (static_cast<uint8_t>(*s) & 0xC0) == 0x80) {
    cp = (cp << 6) | (static_cast<uint8_t>(*s++) & 0x3F);
  }
  return cp;
}

const Glyph* findGlyph(const Font& f, uint32_t cp) {
  int lo = 0, hi = f.count - 1;
  while (lo <= hi) {
    const int mid = (lo + hi) / 2;
    const uint16_t c = f.glyphs[mid].cp;
    if (c == cp) return &f.glyphs[mid];
    if (c < cp) lo = mid + 1; else hi = mid - 1;
  }
  return nullptr;
}

const Glyph* glyphOrFallback(const Font& f, uint32_t cp) {
  const Glyph* g = findGlyph(f, cp);
  return g != nullptr ? g : findGlyph(f, '?');
}

}  // namespace

void begin(uint16_t* fb, int w, int h) {
  g_fb = fb;
  g_w = w;
  g_h = h;
  noClip();
}

void clip(int x0, int y0, int x1, int y1) {
  g_cx0 = x0 < 0 ? 0 : x0;
  g_cy0 = y0 < 0 ? 0 : y0;
  g_cx1 = x1 > g_w ? g_w : x1;
  g_cy1 = y1 > g_h ? g_h : y1;
}

void noClip() { clip(0, 0, g_w, g_h); }

uint16_t mix(uint16_t bg, uint16_t fg, uint8_t alpha) {
  // Blend all three channels at once (classic 565 trick, 5-bit alpha).
  const uint32_t a = (alpha + 4) >> 3;
  const uint32_t b = (bg | (static_cast<uint32_t>(bg) << 16)) & 0x07E0F81F;
  const uint32_t f = (fg | (static_cast<uint32_t>(fg) << 16)) & 0x07E0F81F;
  const uint32_t r = (b + (((f - b) * a) >> 5)) & 0x07E0F81F;
  return static_cast<uint16_t>(r | (r >> 16));
}

void pixel(int x, int y, uint16_t color, uint8_t alpha) { put(x, y, color, 1.0f, alpha); }

void dot(float x, float y, uint16_t color, uint8_t alpha) {
  const int ix = static_cast<int>(floorf(x)), iy = static_cast<int>(floorf(y));
  const float fx = x - ix, fy = y - iy;
  put(ix, iy, color, (1 - fx) * (1 - fy), alpha);
  put(ix + 1, iy, color, fx * (1 - fy), alpha);
  put(ix, iy + 1, color, (1 - fx) * fy, alpha);
  put(ix + 1, iy + 1, color, fx * fy, alpha);
}

void line(float x0, float y0, float x1, float y1, float width, uint16_t color, uint8_t alpha) {
  const float h = width * 0.5f;
  const int bx0 = static_cast<int>(floorf(fminf(x0, x1) - h - 1));
  const int bx1 = static_cast<int>(ceilf(fmaxf(x0, x1) + h + 1));
  const int by0 = static_cast<int>(floorf(fminf(y0, y1) - h - 1));
  const int by1 = static_cast<int>(ceilf(fmaxf(y0, y1) + h + 1));
  for (int y = by0 < g_cy0 ? g_cy0 : by0; y <= by1 && y < g_cy1; ++y) {
    for (int x = bx0 < g_cx0 ? g_cx0 : bx0; x <= bx1 && x < g_cx1; ++x) {
      const float d = segDist(static_cast<float>(x), static_cast<float>(y), x0, y0, x1, y1);
      put(x, y, color, clamp01(h + 0.5f - d), alpha);
    }
  }
}

void lineGradient(float x0, float y0, float x1, float y1, float w0, float w1, uint8_t a0,
                  uint8_t a1, uint16_t color, bool cap0, bool cap1) {
  const float h = fmaxf(w0, w1) * 0.5f;
  const float vx = x1 - x0, vy = y1 - y0;
  const float len2 = vx * vx + vy * vy;
  const int bx0 = static_cast<int>(floorf(fminf(x0, x1) - h - 1));
  const int bx1 = static_cast<int>(ceilf(fmaxf(x0, x1) + h + 1));
  const int by0 = static_cast<int>(floorf(fminf(y0, y1) - h - 1));
  const int by1 = static_cast<int>(ceilf(fmaxf(y0, y1) + h + 1));
  for (int y = by0 < g_cy0 ? g_cy0 : by0; y <= by1 && y < g_cy1; ++y) {
    for (int x = bx0 < g_cx0 ? g_cx0 : bx0; x <= bx1 && x < g_cx1; ++x) {
      const float wx = x - x0, wy = y - y0;
      const float t = len2 > 0 ? (wx * vx + wy * vy) / len2 : 0;
      if ((!cap0 && t < 0) || (!cap1 && t >= 1)) continue;  // belongs to the neighbour
      const float tc = clamp01(t);
      const float dx = wx - tc * vx, dy = wy - tc * vy;
      const float d = sqrtf(dx * dx + dy * dy);
      const float hw = (w0 + (w1 - w0) * tc) * 0.5f;
      const float a = a0 + (a1 - a0) * tc;
      put(x, y, color, clamp01(hw + 0.5f - d), static_cast<uint8_t>(a + 0.5f));
    }
  }
}

void ring(float cx, float cy, float r, float width, uint16_t color, uint8_t alpha) {
  const float h = width * 0.5f;
  const float ro = r + h + 1.0f, ri = r - h - 1.0f;
  const int y0 = static_cast<int>(floorf(cy - ro)), y1 = static_cast<int>(ceilf(cy + ro));
  for (int y = y0 < g_cy0 ? g_cy0 : y0; y <= y1 && y < g_cy1; ++y) {
    const float dy = y - cy;
    if (fabsf(dy) > ro) continue;
    const float xo = sqrtf(ro * ro - dy * dy);
    const float xi = (ri > 0 && fabsf(dy) < ri) ? sqrtf(ri * ri - dy * dy) : 0.0f;
    // Left and right arc spans of this row.
    for (int side = -1; side <= 1; side += 2) {
      const float a = cx + side * xi, b = cx + side * xo;
      const int xa = static_cast<int>(floorf(fminf(a, b))), xb = static_cast<int>(ceilf(fmaxf(a, b)));
      for (int x = xa; x <= xb; ++x) {
        if (side == 1 && xi == 0.0f && x <= cx) continue;  // spans meet in the middle
        const float dx = x - cx;
        const float d = fabsf(sqrtf(dx * dx + dy * dy) - r);
        put(x, y, color, clamp01(h + 0.5f - d), alpha);
      }
    }
  }
}

void disc(float cx, float cy, float r, uint16_t color, uint8_t alpha) {
  const float ro = r + 0.5f, ri = r - 0.5f;
  const int y0 = static_cast<int>(floorf(cy - ro)), y1 = static_cast<int>(ceilf(cy + ro));
  for (int y = y0 < g_cy0 ? g_cy0 : y0; y <= y1 && y < g_cy1; ++y) {
    const float dy = y - cy;
    if (fabsf(dy) > ro) continue;
    const float xo = sqrtf(ro * ro - dy * dy);
    const float xi = fabsf(dy) < ri ? sqrtf(ri * ri - dy * dy) : 0.0f;
    const int xa = static_cast<int>(floorf(cx - xo)), xb = static_cast<int>(ceilf(cx + xo));
    const int ia = static_cast<int>(ceilf(cx - xi)), ib = static_cast<int>(floorf(cx + xi));
    for (int x = xa; x <= xb; ++x) {
      if (x > ia && x < ib) {  // fully inside
        put(x, y, color, 1.0f, alpha);
        continue;
      }
      const float dx = x - cx;
      put(x, y, color, clamp01(r + 0.5f - sqrtf(dx * dx + dy * dy)), alpha);
    }
  }
}

void triangles(const float* xy, int count, uint16_t color, uint8_t alpha) {
  constexpr int kMax = 4;
  if (count < 1) return;
  if (count > kMax) count = kMax;
  // Per triangle: three edges as normalized a*x + b*y + c (> 0 inside).
  float e[kMax][3][3];
  float minx = xy[0], maxx = xy[0], miny = xy[1], maxy = xy[1];
  for (int t = 0; t < count; ++t) {
    const float* p = xy + 6 * t;
    const float area = (p[2] - p[0]) * (p[5] - p[1]) - (p[4] - p[0]) * (p[3] - p[1]);
    const float sgn = area >= 0 ? 1.0f : -1.0f;
    for (int i = 0; i < 3; ++i) {
      const float x0 = p[2 * i], y0 = p[2 * i + 1];
      const float x1 = p[(2 * i + 2) % 6], y1 = p[(2 * i + 3) % 6];
      float ea = -(y1 - y0) * sgn, eb = (x1 - x0) * sgn;
      const float len = sqrtf(ea * ea + eb * eb);
      if (len > 0) {
        ea /= len;
        eb /= len;
      }
      e[t][i][0] = ea;
      e[t][i][1] = eb;
      e[t][i][2] = -(ea * x0 + eb * y0);
      minx = fminf(minx, x0);
      maxx = fmaxf(maxx, x0);
      miny = fminf(miny, y0);
      maxy = fmaxf(maxy, y0);
    }
  }
  const int bx0 = static_cast<int>(floorf(minx)), bx1 = static_cast<int>(ceilf(maxx));
  const int by0 = static_cast<int>(floorf(miny)), by1 = static_cast<int>(ceilf(maxy));
  for (int y = by0 < g_cy0 ? g_cy0 : by0; y <= by1 && y < g_cy1; ++y) {
    for (int x = bx0 < g_cx0 ? g_cx0 : bx0; x <= bx1 && x < g_cx1; ++x) {
      float cov = 0;
      for (int t = 0; t < count; ++t) {
        float d = 1e9f;
        for (int i = 0; i < 3; ++i) {
          d = fminf(d, e[t][i][0] * x + e[t][i][1] * y + e[t][i][2]);
        }
        cov = fmaxf(cov, clamp01(d + 0.5f));
      }
      put(x, y, color, cov, alpha);
    }
  }
}

int text(const Font& f, int x0, int y, const char* s, uint16_t color) {
  int pen = x0 * 16;  // 1/16 px, so rounding errors do not add up
  while (*s) {
    const Glyph* g = glyphOrFallback(f, nextCp(s));
    if (g == nullptr) continue;
    const int x = (pen + 8) >> 4;
    const uint8_t* bm = f.bitmap + g->offset;
    for (int j = 0; j < g->h; ++j) {
      for (int i = 0; i < g->w; ++i) {
        const int k = j * g->w + i;
        const uint8_t b = bm[k >> 1];
        const uint8_t v = (k & 1) ? (b & 0x0F) : (b >> 4);
        if (v) put(x + g->dx + i, y + g->dy + j, color, v / 15.0f, 255);
      }
    }
    pen += g->adv;
  }
  return (pen + 8) >> 4;
}

void textAt(const Font& f, float x0, float y0, const char* s, uint16_t color) {
  const int ix = static_cast<int>(floorf(x0)), iy = static_cast<int>(floorf(y0));
  const float fx = x0 - ix, fy = y0 - iy;
  const float w00 = (1 - fx) * (1 - fy), w10 = fx * (1 - fy), w01 = (1 - fx) * fy, w11 = fx * fy;
  int pen = ix * 16;
  while (*s) {
    const Glyph* g = glyphOrFallback(f, nextCp(s));
    if (g == nullptr) continue;
    const int x = (pen + 8) >> 4;
    const uint8_t* bm = f.bitmap + g->offset;
    // Each output pixel gathers the four source pixels that overlap it.
    for (int j = 0; j <= g->h; ++j) {
      for (int i = 0; i <= g->w; ++i) {
        float cov = 0;
        for (int dj = 0; dj <= 1; ++dj) {
          for (int di = 0; di <= 1; ++di) {
            const int si = i - di, sj = j - dj;
            if (si < 0 || sj < 0 || si >= g->w || sj >= g->h) continue;
            const int k = sj * g->w + si;
            const uint8_t b = bm[k >> 1];
            const uint8_t v = (k & 1) ? (b & 0x0F) : (b >> 4);
            cov += v * (di ? (dj ? w11 : w10) : (dj ? w01 : w00));
          }
        }
        if (cov > 0.2f) put(x + g->dx + i, iy + g->dy + j, color, cov / 15.0f, 255);
      }
    }
    pen += g->adv;
  }
}

int textWidth(const Font& f, const char* s) {
  int w = 0;
  while (*s) {
    const Glyph* g = glyphOrFallback(f, nextCp(s));
    if (g != nullptr) w += g->adv;
  }
  return (w + 8) >> 4;
}

}  // namespace aa
