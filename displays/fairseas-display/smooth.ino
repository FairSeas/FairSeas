// ===================================================================================
//  Smooth drawing (17 Dec 2026, item 176). Every shape is worked out once, row by row: the inside is a plain fill and
//  only the pixels on its edge get an in-between shade. Nothing goes over the finished picture.
//  Coordinates as before: a whole number is the middle of a pixel.
// ===================================================================================

#pragma GCC push_options
#pragma GCC optimize ("O2")

int aX0 = 0, aX1 = 479, aY0 = 0, aY1 = 479;   // the part of the screen being drawn (inclusive)
static inline uint32_t aaSpread(uint16_t c) { return (c | (uint32_t)c << 16) & 0x07E0F81F; }
static inline void aaPut(uint16_t *p, uint16_t c, uint32_t cs, int a) {   // a = 0 .. 32
  if (a <= 0) return; if (a >= 32) { *p = c; return; }
  uint32_t b = aaSpread(*p); b = (b + (((cs - b) * a) >> 5)) & 0x07E0F81F; *p = b | b >> 16;
}
static inline void aaFill(uint16_t *p, int n, uint16_t c) { while (n-- > 0) *p++ = c; }

// where row y cuts a line of half width R with round ends: x from a to b
static bool aaCapRow(float y, float R, float x0, float y0, float x1, float y1, float ux, float uy, float L, float &a, float &b) {
  a = 1e9f; b = -1e9f;
  float d0 = y - y0, d1 = y - y1;
  if (fabsf(d0) <= R) { float h = sqrtf(R * R - d0 * d0); a = min(a, x0 - h); b = max(b, x0 + h); }
  if (fabsf(d1) <= R) { float h = sqrtf(R * R - d1 * d1); a = min(a, x1 - h); b = max(b, x1 + h); }
  // the straight part: distance from the line within R, and between the two ends
  float lo = -1e9f, hi = 1e9f;
  if (fabsf(uy) < 1e-4f) { if (fabsf(d0) > R) return b >= a; }
  else { float p = (d0 * ux - R) / uy, q = (d0 * ux + R) / uy; lo = min(p, q) + x0; hi = max(p, q) + x0; }
  if (fabsf(ux) < 1e-4f) { float t = d0 * uy; if (t < 0 || t > L) return b >= a; }
  else { float p = -d0 * uy / ux, q = (L - d0 * uy) / ux; lo = max(lo, min(p, q) + x0); hi = min(hi, max(p, q) + x0); }
  if (hi >= lo) { a = min(a, lo); b = max(b, hi); }
  return b >= a;
}
// line of half width r with round ends; both ends in one place = a disc
void aaCapsule(float x0, float y0, float x1, float y1, float r, uint16_t c) {
  uint16_t *fb = cv->getFramebuffer(); if (!fb) return;
  float ux = x1 - x0, uy = y1 - y0, L = sqrtf(ux * ux + uy * uy);
  if (L < 0.01f) { ux = 1; uy = 0; L = 0; } else { ux /= L; uy /= L; }
  uint32_t cs = aaSpread(c); const float Ro = r + 0.5f, Ri = r - 0.5f;
  int ya = max(aY0, (int)ceilf(min(y0, y1) - Ro)), yb = min(aY1, (int)floorf(max(y0, y1) + Ro));
  if (max(x0, x1) + Ro < aX0 || min(x0, x1) - Ro > aX1) return;
  for (int y = ya; y <= yb; y++) {
    float a, b; if (!aaCapRow(y, Ro, x0, y0, x1, y1, ux, uy, L, a, b)) continue;
    int xa = max(aX0, (int)ceilf(a)), xb = min(aX1, (int)floorf(b)); if (xb < xa) continue;
    int sa = xb + 1, sb = xb; float ia, ib;
    if (Ri > 0 && aaCapRow(y, Ri, x0, y0, x1, y1, ux, uy, L, ia, ib)) {
      int p = max(xa, (int)ceilf(ia)), q = min(xb, (int)floorf(ib)); if (q >= p) { sa = p; sb = q; }
    }
    uint16_t *row = fb + y * 480;
    auto edge = [&](int from, int to) {
      for (int x = from; x <= to; x++) {
        float px = x - x0, py = y - y0, t = px * ux + py * uy; t = t < 0 ? 0 : t > L ? L : t;
        float ex = px - t * ux, ey = py - t * uy;
        aaPut(row + x, c, cs, (int)((Ro - sqrtf(ex * ex + ey * ey)) * 32 + 0.5f));
      }
    };
    edge(xa, sa - 1); if (sb >= sa) { aaFill(row + sa, sb - sa + 1, c); edge(sb + 1, xb); }
  }
}
// ring between the radii ri and ro
void aaRing(int cx, int cy, float ri, float ro, uint16_t c) {
  uint16_t *fb = cv->getFramebuffer(); if (!fb) return;
  uint32_t cs = aaSpread(c); const float Ro = ro + 0.5f, Ri = ri - 0.5f;
  int R = (int)floorf(Ro);
  for (int dy = -R; dy <= R; dy++) {
    int y = cy + dy; if (y < aY0 || y > aY1) continue;
    int h = (int)floorf(sqrtf(Ro * Ro - dy * dy));
    int k = Ri > 0 && abs(dy) < Ri ? (int)ceilf(sqrtf(Ri * Ri - dy * dy)) : 0;   // first column outside the hole
    uint16_t *row = fb + y * 480;
    for (int x = k; x <= h; x++) {
      float d = sqrtf((float)(x * x + dy * dy)), v = min(Ro - d, d - Ri);
      int a = v >= 1 ? 32 : (int)(v * 32 + 0.5f); if (a <= 0) continue;
      if (cx + x <= aX1 && cx + x >= aX0) aaPut(row + cx + x, c, cs, a);
      if (x && cx - x >= aX0 && cx - x <= aX1) aaPut(row + cx - x, c, cs, a);
    }
  }
}
// filled shape with any number of corners; the exact share of every pixel it covers (adding up areas along each row)
void aaPoly(const float *xs, const float *ys, int n, uint16_t c) {
  uint16_t *fb = cv->getFramebuffer(); if (!fb) return;
  static float acc[486];
  float mnx = 1e9f, mxx = -1e9f, mny = 1e9f, mxy = -1e9f;
  for (int i = 0; i < n; i++) { mnx = min(mnx, xs[i]); mxx = max(mxx, xs[i]); mny = min(mny, ys[i]); mxy = max(mxy, ys[i]); }
  mnx += 0.5f; mxx += 0.5f; mny += 0.5f; mxy += 0.5f;
  if (mxx <= aX0 || mxy <= aY0 || mnx >= aX1 + 1 || mny >= aY1 + 1) return;
  int xa = max(0, (int)floorf(mnx)), xb = min(479, (int)floorf(mxx)), ya = max(aY0, (int)floorf(mny)), yb = min(aY1, (int)floorf(mxy));
  uint32_t cs = aaSpread(c);
  for (int y = ya; y <= yb; y++) {
    memset(acc + xa, 0, (xb - xa + 4) * sizeof(float));
    for (int i = 0; i < n; i++) {
      int j = i + 1 == n ? 0 : i + 1;
      float X0 = xs[i] + 0.5f, Y0 = ys[i] + 0.5f, X1 = xs[j] + 0.5f, Y1 = ys[j] + 0.5f, dir = 1;
      if (Y0 > Y1) { float t = X0; X0 = X1; X1 = t; t = Y0; Y0 = Y1; Y1 = t; dir = -1; }
      float t0 = max(Y0, (float)y), t1 = min(Y1, (float)y + 1); if (t1 <= t0) continue;
      float k = (X1 - X0) / (Y1 - Y0), d = (t1 - t0) * dir;
      float p = constrain(X0 + (t0 - Y0) * k, 0.0f, 480.0f), q = constrain(X0 + (t1 - Y0) * k, 0.0f, 480.0f);
      float l = min(p, q), r = max(p, q); int li = (int)l, ri = (int)ceilf(r);
      if (ri <= li + 1) { float m = 0.5f * (p + q) - li; acc[li] += d - d * m; acc[li + 1] += d * m; }
      else {
        float s = 1 / (r - l), lf = l - li, a0 = 0.5f * s * (1 - lf) * (1 - lf), rf = r - ri + 1, am = 0.5f * s * rf * rf;
        acc[li] += d * a0;
        if (ri == li + 2) acc[li + 1] += d * (1 - a0 - am);
        else {
          float a1 = s * (1.5f - lf); acc[li + 1] += d * (a1 - a0);
          for (int x = li + 2; x < ri - 1; x++) acc[x] += d * s;
          acc[ri - 1] += d * (1 - (a1 + (ri - li - 3) * s) - am);
        }
        acc[ri] += d * am;
      }
    }
    uint16_t *row = fb + y * 480; float s = 0;
    for (int x = xa; x <= min(xb, aX1); x++) { s += acc[x]; if (x < aX0) continue; float v = fabsf(s); aaPut(row + x, c, cs, v >= 0.985f ? 32 : (int)(v * 32 + 0.5f)); }
  }
}

void aaBox(int x, int y, int w, int h, uint16_t c) {
  uint16_t *fb = cv->getFramebuffer(); if (!fb) return;
  int xa = max(x, aX0), xb = min(x + w - 1, aX1), ya = max(y, aY0), yb = min(y + h - 1, aY1); if (xb < xa) return;
  for (int j = ya; j <= yb; j++) {
    uint16_t *p = fb + j * 480 + xa; int n = xb - xa + 1;
    if ((uintptr_t)p & 2) { *p++ = c; n--; }
    uint32_t *q = (uint32_t *)p, cc = c | (uint32_t)c << 16; for (int i = n >> 1; i > 0; i--) *q++ = cc;
    if (n & 1) *(uint16_t *)q = c;
  }
}
// rounded box, filled (th <= 0) or an outline th pixels thick; same pixels as Arduino_GFX's fillRoundRect /
// drawRoundRect, with smooth corners. Corners: a disc or ring cut to the corner square; the rest are plain boxes.
void aaRRect(int x, int y, int w, int h, int r, uint16_t c, int th) {
  if (w <= 0 || h <= 0) return;
  r = max(0, min(r, min(w, h) / 2));
  if (th > 0 && (2 * th >= w || 2 * th >= h)) th = 0;   // thicker than half the box: it is a filled box
  if (th <= 0) { aaBox(x + r, y, w - 2 * r, h, c); aaBox(x, y + r, r, h - 2 * r, c); aaBox(x + w - r, y + r, r, h - 2 * r, c); }
  else { aaBox(x + r, y, w - 2 * r, th, c); aaBox(x + r, y + h - th, w - 2 * r, th, c);
         aaBox(x, y + r, th, h - 2 * r, c); aaBox(x + w - th, y + r, th, h - 2 * r, c); }
  aaCorners(x, y, w, h, r, c, th);
}
// the four rounded corners of such a box (each cut to its corner square)
void aaCorners(int x, int y, int w, int h, int r, uint16_t c, int th) {
  if (r <= 0) return;
  const int sx0 = aX0, sx1 = aX1, sy0 = aY0, sy1 = aY1;
  for (int k = 0; k < 4; k++) {
    int bx = k & 1 ? x + w - r : x, by = k & 2 ? y + h - r : y;              // the corner square
    int cx = k & 1 ? x + w - 1 - r : x + r, cy = k & 2 ? y + h - 1 - r : y + r;   // centre of the corner's circle
    aX0 = max(sx0, bx); aX1 = min(sx1, bx + r - 1); aY0 = max(sy0, by); aY1 = min(sy1, by + r - 1);
    if (aX1 >= aX0 && aY1 >= aY0) {
      if (th <= 0) aaCapsule(cx, cy, cx, cy, r + 0.5f, c); else aaRing(cx, cy, r + 0.5f - th, r + 0.5f, c);
    }
  }
  aX0 = sx0; aX1 = sx1; aY0 = sy0; aY1 = sy1;
}
// ---------------------------------------------------------------- text
const AaFont *aaFontFor(const uint8_t *f) {
  if (f == u8g2_font_logisoso42_tf) return &AF_L42;      // F_ICOR, F_ICRD
  if (f == u8g2_font_fub20_tf) return &AF_FUB20;         // F_ITXT, F_TITLE, F_MWORD
  if (f == u8g2_font_fub17_tf) return &AF_FUB17;         // F_IDL, F_ROW, F_PLACE, F_COND
  if (f == u8g2_font_helvB14_tf) return &AF_HB14;        // F_ILAB, F_IDS
  if (f == u8g2_font_helvR12_tf) return &AF_HR12;        // F_TICK, F_LABR
  if (f == u8g2_font_fub14_tf) return &AF_FUB14;         // F_PRES
  if (f == u8g2_font_helvB10_tn) return &AF_HB10;
  if (f == u8g2_font_helvB10_tf) return &AF_HB10F;       // F_DIAL
  if (f == u8g2_font_helvB12_tf) return &AF_HB12;        // F_LAB
  if (f == u8g2_font_helvR10_tf) return &AF_HR10;        // F_HDR
  if (f == u8g2_font_fur14_tf) return &AF_FUR14;         // F_SUB, F_DATE
  if (f == u8g2_font_fur17_tf) return &AF_FUR17;         // F_ISUB, times
  if (f == u8g2_font_fur20_tf) return &AF_FUR20;         // F_DEG
  if (f == u8g2_font_fur42_tf) return &AF_FUR42;         // F_TEMP
  if (f == u8g2_font_fub25_tf) return &AF_FUB25;
  if (f == u8g2_font_fub35_tf) return &AF_FUB35;         // F_VAL
  if (f == u8g2_font_fub42_tf) return &AF_FUB42;         // F_BIG
  if (f == u8g2_font_logisoso58_tf) return &AF_L58;
  if (f == u8g2_font_logisoso58_tn) return &AF_L58N;     // F_IL, F_TILE
  if (f == u8g2_font_logisoso42_tn) return &AF_L42N;     // F_IM
  if (f == u8g2_font_logisoso34_tn) return &AF_L34N;     // F_IS
  return nullptr;
}
const AaGlyph *aaGlyph(const AaFont *F, int code) {
  if (F->n >= 95 && F->gl[0].code == 32 && F->gl[94].code == 126 && code >= 32 && code < 127) return &F->gl[code - 32];   // all of space .. ~
  for (int i = 0; i < F->n; i++) if (F->gl[i].code == code) return &F->gl[i];
  return nullptr;
}
int aaNext(const char *&p) {   // next letter of a UTF-8 text (up to U+00FF), 0 = end
  uint8_t a = *p; if (!a) return 0; p++;
  if (a < 0x80) return a;
  uint8_t b = *p; if (b) p++; return (a & 3) << 6 | (b & 63);
}
static void aaDrawGlyph(uint16_t *fb, const AaFont *F, const AaGlyph *g, int x, int y, uint16_t c, uint32_t cs) {   // x,y = top left
  if (x > aX1 || x + g->w <= aX0 || y > aY1 || y + g->h <= aY0) return;
  int stride = (g->w + 1) >> 1; const uint8_t *b = F->bits + g->off;
  for (int j = 0; j < g->h; j++, b += stride) {
    int yy = y + j; if (yy < aY0 || yy > aY1) continue;
    uint16_t *row = fb + yy * 480;
    for (int i = 0; i < g->w; i++) {
      int v = i & 1 ? b[i >> 1] & 15 : b[i >> 1] >> 4; if (!v) continue;
      int xx = x + i; if (xx < aX0 || xx > aX1) continue;
      if (v == 15) row[xx] = c; else aaPut(row + xx, c, cs, (v * 34 + 8) >> 4);
    }
  }
}
// text with the cursor at x, baseline y; false = a letter is missing, nothing drawn
bool aaText(const AaFont *F, uint16_t c, int x, int y, const char *s) {
  uint16_t *fb = cv->getFramebuffer(); if (!fb || !F) return false;
  const char *p = s; while (int k = aaNext(p)) if (!aaGlyph(F, k)) return false;
  uint32_t cs = aaSpread(c); p = s;
  while (int k = aaNext(p)) { const AaGlyph *g = aaGlyph(F, k); if (g->w && g->h) aaDrawGlyph(fb, F, g, x + g->x, y - g->h - g->y, c, cs); x += g->dx; }
  return true;
}
// the big digits smaller than they were made (k = 0.5 .. 1): four samples a pixel
void aaTextK(const AaFont *F, float k, uint16_t c, float x, int y, const char *s) {
  uint16_t *fb = cv->getFramebuffer(); if (!fb) return; uint32_t cs = aaSpread(c); const float q = 1 / k;
  while (int ch = aaNext(s)) {
    const AaGlyph *g = aaGlyph(F, ch); if (!g) continue;
    int X = lroundf(x + g->x * k), w = lroundf(g->w * k), h = lroundf(g->h * k), Y = y - h - lroundf(g->y * k), st = (g->w + 1) >> 1;
    const uint8_t *b = F->bits + g->off;
    for (int j = 0; j < h; j++) { int yy = Y + j; if (yy < aY0 || yy > aY1) continue;
      for (int i = 0; i < w; i++) { int xx = X + i, v = 0; if (xx < aX0 || xx > aX1) continue;
        for (int m = 0; m < 4; m++) { int sx = min((int)((i + 0.25f + 0.5f * (m & 1)) * q), g->w - 1), sy = min((int)((j + 0.25f + 0.5f * (m >> 1)) * q), g->h - 1); uint8_t t = b[sy * st + (sx >> 1)]; v += sx & 1 ? t & 15 : t >> 4; }
        if (v) aaPut(fb + yy * 480 + xx, c, cs, v * 32 / 60); } }
    x += g->dx * k;
  }
}
#pragma GCC pop_options

// ---------------------------------------------------------------- which drawing code, and the shared helpers
bool partsPage() { return (page == P_SPEED || page == P_COMPASS) && !settingsModal(); }   // screens split in parts (zparts.ino)
bool aaOn() { return gfxMode != GFX_OLD; }   // smooth drawing on every screen
void SCanvas::fillCircle(int16_t x, int16_t y, int16_t r, uint16_t c) {
  if (aaOn()) aaCapsule(x, y, x, y, r + 0.5f, c); else Arduino_Canvas::fillCircle(x, y, r, c);
}
void SCanvas::drawCircle(int16_t x, int16_t y, int16_t r, uint16_t c) {
  if (aaOn()) aaRing(x, y, r - 0.5f, r + 0.5f, c); else Arduino_Canvas::drawCircle(x, y, r, c);
}
void SCanvas::fillTriangle(int16_t x0, int16_t y0, int16_t x1, int16_t y1, int16_t x2, int16_t y2, uint16_t c) {
  if (aaOn()) { float xs[3] = {(float)x0, (float)x1, (float)x2}, ys[3] = {(float)y0, (float)y1, (float)y2}; aaPoly(xs, ys, 3, c); }
  else Arduino_Canvas::fillTriangle(x0, y0, x1, y1, x2, y2, c);
}
void SCanvas::fillRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t c) {
  if (aaOn()) aaRRect(x, y, w, h, r, c, 0); else Arduino_Canvas::fillRoundRect(x, y, w, h, r, c);
}
void SCanvas::drawRoundRect(int16_t x, int16_t y, int16_t w, int16_t h, int16_t r, uint16_t c) {
  if (aaOn()) aaRRect(x, y, w, h, r, c, 1); else Arduino_Canvas::drawRoundRect(x, y, w, h, r, c);
}
void poly(const float *xs, const float *ys, int n, uint32_t col) {
  if (aaOn()) aaPoly(xs, ys, n, C(col));
  else for (int i = 1; i + 1 < n; i++) tri(xs[0], ys[0], xs[i], ys[i], xs[i + 1], ys[i + 1], col);
}
void disc(int x, int y, int r, uint32_t col) {
  if (aaOn()) aaCapsule(x, y, x, y, r + 0.5f, C(col)); else cv->fillCircle(x, y, r, C(col));
}
void ring2(int x, int y, int r, uint32_t col) {   // ring 2 pixels wide, r = outer radius
  if (aaOn()) aaRing(x, y, r - 1.5f, r + 0.5f, C(col));
  else { cv->drawCircle(x, y, r, C(col)); cv->drawCircle(x, y, r - 1, C(col)); }
}
void boxFill(int x, int y, int w, int h, uint32_t col) { if (aaOn()) aaBox(x, y, w, h, C(col)); else cv->fillRect(x, y, w, h, C(col)); }
void putText(const uint8_t *f, uint32_t col, int x, int y, const String &s) {   // cursor at x, baseline y
  if (aaOn() && f == F_IXL) { aaTextK(&AF_BIG2, 0.5f, C(col), x, y, s.c_str()); return; }   // the big digits, made at 2x
  if (aaOn() && aaText(aaFontFor(f), C(col), x, y, s.c_str())) return;
  cv->setFont(f); cv->setTextColor(C(col)); cv->setCursor(x, y); cv->print(s);
}

// ring w pixels wide, r = outer radius: one smooth ring, or the old stack of 1-pixel circles. Stacked smooth circles
// would leave a speckled band where their soft edges overlap, so thick rings come here.
void ringW(int cx, int cy, int r, int w, uint16_t c) {
  if (aaOn()) aaRing(cx, cy, r + 0.5f - w, r + 0.5f, c);
  else for (int i = 0; i < w; i++) cv->Arduino_Canvas::drawCircle(cx, cy, r - i, c);
}
// one pixel at coverage a (0..1), inside the part being drawn: for shapes worked out pixel by pixel
void aaPix(int x, int y, uint16_t c, float a) {
  if (a <= 0 || x < aX0 || x > aX1 || y < aY0 || y > aY1) return;
  uint16_t *fb = cv->getFramebuffer(); if (!fb) return;
  aaPut(fb + y * 480 + x, c, aaSpread(c), a >= 1 ? 32 : (int)(a * 32 + 0.5f));
}
float aaClamp1(float v) { return v <= 0 ? 0 : v >= 1 ? 1 : v; }   // not static: used by the screens before this file
