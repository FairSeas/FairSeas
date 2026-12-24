// ---------------------------------------------------------------- Adjust anchor location (item 303, 22 Dec 2026)
// Works out where the anchor lies from the boat's own track: at anchor the boat swings along an arc, and the anchor is at
// the centre of that arc. Only sums here, no screen and no Arduino, so the same file is tested on a computer with
// recorded nights. When and how it is shown: watch.ino spotPoll().
//   A point is kept for every 7 m moved (6 to 8 m tested alike, 10 m loses half the suggestions), so a long stop doesn't outweigh the shape. Every half hour a circle is fitted.
//   A spot is suggested once per anchoring, when all of this holds:
//     07:00 to 23:00 on the display's clock, at least 1 h at anchor, 8 points and 60 deg of the circle;
//     the points fit within 3 m (rms) and none is more than 6 m outside; two fits in a row within 5 m;
//     the circle fits the rode (alarm distance less the margin); more than 10 m from the mark.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
#include <algorithm>

const int SP_CAP = 2000, SP_BUF = 400;
const float SP_STEP = 7, SP_DEG = 60, SP_OFF = 3, SP_OUT = 6, SP_SAME = 5, SP_FAR = 10, SP_SLACK = 3;
const int SP_PTS = 8, SP_FITS = 2, SP_FROM = 7, SP_TO = 23;
const uint32_t SP_EVERY = 1800000UL, SP_MIN = 3600000UL;   // ms
enum SpotWhy { SW_OK, SW_NONE, SW_SWING, SW_ROUGH, SW_LONG, SW_NEAR };   // no fit yet / too little swing / no clear circle / bigger than the rode / mark is right

struct SpotFit { float x, y, r, off, deg, seen; int n; };

struct SpotCalc {
  float *px = nullptr, *py = nullptr;   // the track since the drop, metres (SP_CAP)
  float *bx = nullptr, *by = nullptr, *bd = nullptr, *bs = nullptr;   // work space (SP_BUF)
  int n = 0, run = 0, m = 0, n0 = 0, pass = 0, cell = 0; bool busy = false, has = false;
  float e = 0, cx = 0, cy = 0; SpotFit f, g;

  void reset() { n = run = 0; busy = has = false; }
  bool add(float x, float y) {   // true = kept
    if (n && hypotf(x - px[n - 1], y - py[n - 1]) < SP_STEP) return false;
    if (n >= SP_CAP) { if (busy) return false; int k = 0; for (int i = 0; i < n; i += 2) { px[k] = px[i]; py[k] = py[i]; k++; } n = k; }   // days at anchor: every second point
    px[n] = x; py[n] = y; n++; return true;
  }
  float farthest(float x, float y, int cnt) const { float s = 0; for (int i = 0; i < cnt; i++) s = std::max(s, hypotf(px[i] - x, py[i] - y)); return s; }
  // start a fit; the work is done in small steps so the screen and the alarm never wait for it
  bool start() {
    if (busy || n < 5) return false;
    int k = n > 260 ? n / 200 : 1; m = 0;
    for (int i = 0; i < n && m < SP_BUF; i += k) { bx[m] = px[i]; by[m] = py[i]; m++; }
    n0 = n; e = 1e9f; g.x = g.y = g.r = 0; cx = cy = 0; pass = cell = 0; return busy = true;
  }
  // coarse grid of 3 m, then 0.5 m round the best. The radius is the median distance; a point more than 6 m off counts
  // as 6 m, so a few odd points don't pull it. Returns true when the fit is ready in f
  bool step(int cells) {
    if (!busy) return false;
    while (cells-- > 0) {
      const int side = pass ? 17 : 41; const float w = pass ? 4 : 60, st = pass ? 0.5f : 3;
      float x = cx - w + (cell / side) * st, y = cy - w + (cell % side) * st;
      for (int i = 0; i < m; i++) { float dx = bx[i] - x, dy = by[i] - y; bd[i] = bs[i] = sqrtf(dx * dx + dy * dy); }
      std::nth_element(bs, bs + (m >> 1), bs + m); float r = bs[m >> 1];
      if (r >= 8 && r <= 90) {
        float s = 0; for (int i = 0; i < m; i++) { float q = bd[i] - r; q *= q; s += q < 36 ? q : 36; }
        s /= m; if (s < e) { e = s; g.x = x; g.y = y; g.r = r; }
      }
      if (++cell < side * side) continue;
      cell = 0; cx = g.x; cy = g.y;
      if (!pass) { pass = 1; continue; }
      finish(); return true;
    }
    return false;
  }
  void finish() {
    for (int i = 0; i < m; i++) bs[i] = atan2f(bx[i] - g.x, by[i] - g.y) * 57.29578f;
    std::sort(bs, bs + m); float gap = 360 - (bs[m - 1] - bs[0]); for (int i = 1; i < m; i++) gap = std::max(gap, bs[i] - bs[i - 1]);
    g.deg = 360 - gap; g.off = sqrtf(e); g.n = n0; g.seen = farthest(g.x, g.y, n0);
    run = has && hypotf(g.x - f.x, g.y - f.y) <= SP_SAME ? run + 1 : 1;
    f = g; has = true; busy = false;
  }
  // may the fitted spot be suggested? mark (mx, my), reach = the farthest the rode lets the boat get
  SpotWhy judge(float mx, float my, float reach) const {
    if (!has) return SW_NONE;
    if (f.n < SP_PTS || f.deg < SP_DEG) return SW_SWING;
    if (f.off > SP_OFF || f.seen - f.r > SP_OUT || run < SP_FITS) return SW_ROUGH;
    if (f.r > reach || f.seen > reach + SP_SLACK) return SW_LONG;
    return hypotf(f.x - mx, f.y - my) > SP_FAR ? SW_OK : SW_NEAR;
  }
  // is a spot suggested earlier (radius r then) still right for the track so far?
  bool still(float x, float y, float r, float reach) const { float s = farthest(x, y, n); return s - r <= SP_OUT && s <= reach + SP_SLACK; }
};
