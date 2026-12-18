// Smooth drawing test (17 Dec 2026, item 176): types for smooth.ino, smooth_fonts.h and zparts.ino
#pragma once
#include <Arduino.h>
struct AaGlyph { uint8_t code, w, h; int8_t x, y; uint8_t dx; uint32_t off; };   // box above the baseline, like U8g2
struct AaFont { const uint8_t *bits; const AaGlyph *gl; uint16_t n; };            // 16 shades, two pixels a byte
enum { GFX_OLD = 0, GFX_SMOOTH = 1, GFX_PARTS = 4 };   // old drawing; smooth, whole picture; smooth, only what changed (2 and 3 were the LVGL test, removed item 199)
struct BenchStat { uint32_t t0 = millis(), n = 0, drawSum = 0, drawMax = 0, flushSum = 0, flushMax = 0;
  void add(uint32_t d, uint32_t f) { n++; drawSum += d; flushSum += f; if (d > drawMax) drawMax = d; if (f > flushMax) flushMax = f; } };
struct ScrPart { int x, y, w, h; void (*draw)(); uint32_t (*key)(); uint32_t last; };   // a part of a screen: drawn again when its key changes
// The screen's canvas. With smooth drawing on, its circles, rings, triangles and rounded boxes come out smooth
// (smooth.ino); off, everything goes to Arduino_GFX as before. Calls go through `cv`, so these hide the library's own.
#include <Arduino_GFX_Library.h>
class SCanvas : public Arduino_Canvas {
public:
  using Arduino_Canvas::Arduino_Canvas;
  void fillCircle(int16_t x, int16_t y, int16_t r, uint16_t c);
  void drawCircle(int16_t x, int16_t y, int16_t r, uint16_t c);
  void fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2, uint16_t c);
  void fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t c);
  void drawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t c);
};
// n items in the external memory (PSRAM), with the start values a normal variable gets (zparts.ino allocLists)
#include <new>
template <class T> T *psNew(int n) {
  T *a = (T *)ps_malloc(n * sizeof(T)); if (!a) a = (T *)malloc(n * sizeof(T));   // no PSRAM: internal, as before
  for (int i = 0; i < n; i++) new (&a[i]) T();
  return a;
}
// Signal K notifications that did not fit the table (signalk.ino, item 191), shown in /info
extern volatile uint32_t skNoteDropped;
