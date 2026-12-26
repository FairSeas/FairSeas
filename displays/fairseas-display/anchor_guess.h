// ---------------------------------------------------------------- best guess for the anchor (item 374, 25 Dec 2026)
// For the Adjust button on the ANCHOR screen: always gives a spot, also with little swing, and says how sure it is.
// The skipper sees it, can move it by hand, and answers Move or Keep; it is never used by itself.
// Every spot on a grid within the rode of the first position is tried with every distance the rode allows, against
//   the track: on the circle likely, inside it (slack chain) possible, outside it only as a GPS jump;
//   the bow: with enough wind from ahead it points at the anchor. Without a compass this part is left out.
// The guess is the spot with the best chance that the anchor is within 10 m; conf is that chance.
// Only sums here, no screen and no Arduino, so the same file is tested on a computer with recorded stays.
#pragma once
#include <math.h>
#include <stdint.h>
#include <algorithm>

const int GU_PTS = 120, GU_OBS = 24, GU_R = 16, GU_D = 300, GU_G = 21, GU_CELLS = (2 * GU_G + 1) * (2 * GU_G + 1), GU_NB = 5;
const float GU_NEAR = 10;   // metres: "right" means within this
struct GuessObs { float x, y, h, sig; };   // boat position (m), direction to the anchor and how sure it is (deg)

struct SpotGuess {
  float *T = nullptr, *w = nullptr;   // work space: GU_R * GU_D and GU_CELLS
  float bx[GU_PTS], by[GU_PTS], R[GU_R], pr[GU_R], HT[80]; GuessObs ob[GU_OBS];
  int m = 0, no = 0, cell = 0; float S = 2; bool busy = false;
  float x = 0, y = 0, conf = 0;   // the result

  // px, py: the kept track, n points; (cx, cy): the boat now; reach: the farthest the rode lets the boat get
  void start(const float *px, const float *py, int n, float cx, float cy, const GuessObs *o, int cnt, float reach) {
    m = 0; int u = std::min(n, GU_PTS - 1);
    for (int i = 0; i < u; i++) { int k = u < 2 ? 0 : (int)((int64_t)i * (n - 1) / (u - 1)); bx[m] = px[k]; by[m] = py[k]; m++; }
    bx[m] = cx; by[m] = cy; m++;
    no = std::min(cnt, GU_OBS); for (int i = 0; i < no; i++) ob[i] = o[cnt <= GU_OBS || no < 2 ? i : i * (cnt - 1) / (no - 1)];
    reach = std::max(reach, 12.0f); S = std::max(2.0f, (reach + 3) / GU_G);
    for (int j = 0; j < GU_R; j++) {
      R[j] = 10 + j * (reach + 4 - 10) / (GU_R - 1); float q = R[j] / reach;
      pr[j] = q < 0.7f ? -(0.7f - q) * (0.7f - q) / (2 * 0.15f * 0.15f) : R[j] > reach ? -(R[j] - reach) * (R[j] - reach) / (2 * 2.5f * 2.5f) : 0;
      for (int q2 = 0; q2 < GU_D; q2++) {
        float d = q2 * 0.5f, e = (d - R[j]) / (d > R[j] ? 2 : 10);
        T[j * GU_D + q2] = 0.3f * logf(0.8f * expf(-e * e / 2) / (12 * 1.2533f) + (d < R[j] ? 0.17f * 2 * d / (R[j] * R[j]) : 0) + 0.03f / 60);
      }
    }
    for (int i = 0; i < 80; i++) { float e = i * 0.05f; HT[i] = 0.5f * logf(0.95f * expf(-e * e / 2) + 0.0025f); }
    cell = 0; busy = true;
  }
  bool step(int cells) {   // true = ready; in small steps, so the screen and the alarm never wait
    if (!busy) return false;
    const int side = 2 * GU_G + 1;
    for (; cells-- > 0 && cell < GU_CELLS; cell++) {
      int a = cell / side - GU_G, b = cell % side - GU_G; w[cell] = -1e9f;
      if (a * a + b * b > GU_G * GU_G || (a * a + b * b) * S * S > guSq(R[GU_R - 1])) continue;
      float gx = bx[0] + a * S, gy = by[0] + b * S, L[GU_R];
      for (int j = 0; j < GU_R; j++) L[j] = pr[j];
      for (int i = 0; i < m; i++) {
        float dx = bx[i] - gx, dy = by[i] - gy; int q = std::min(GU_D - 1, (int)(sqrtf(dx * dx + dy * dy) * 2 + 0.5f));
        const float *t = T + q; for (int j = 0; j < GU_R; j++, t += GU_D) L[j] += *t;
      }
      float mx = L[0]; for (int j = 1; j < GU_R; j++) mx = std::max(mx, L[j]);
      float s = 0; for (int j = 0; j < GU_R; j++) if (L[j] > mx - 12) s += expf(L[j] - mx);
      float h = 0;
      if (no) {   // one compass error for all of them, 5 deg typical
        float A[GU_NB] = {0};
        for (int i = 0; i < no; i++) {
          float d = ob[i].h - atan2f(gx - ob[i].x, gy - ob[i].y) * 57.29578f; d = fmodf(d + 900, 360) - 180;
          for (int k = 0; k < GU_NB; k++) A[k] += HT[std::min(79, (int)(fabsf(d - (k - GU_NB / 2) * 5) / ob[i].sig * 20))];
        }
        h = -1e9f; for (int k = 0; k < GU_NB; k++) { float e = k - GU_NB / 2; h = std::max(h, A[k] - e * e / 2); }
      }
      w[cell] = mx + logf(s) + h;
    }
    if (cell < GU_CELLS) return false;
    finish(); busy = false; return true;
  }
  static float guSq(float v) { return v * v; }
  void finish() {
    const int side = 2 * GU_G + 1; float mx = *std::max_element(w, w + GU_CELLS), sum = 0;
    for (int i = 0; i < GU_CELLS; i++) { w[i] = w[i] > mx - 14 ? expf(w[i] - mx) : 0; sum += w[i]; }
    int n = (int)(GU_NEAR / S); float best = -1, bc = 0, bd = 0;
    for (int a = 0; a < side; a++) for (int b = 0; b < side; b++) {
      float s = 0, sx = 0, sy = 0;
      for (int i = std::max(0, a - n); i <= std::min(side - 1, a + n); i++) for (int j = std::max(0, b - n); j <= std::min(side - 1, b + n); j++) {
        if (guSq((i - a) * S) + guSq((j - b) * S) > GU_NEAR * GU_NEAR) continue;
        float v = w[i * side + j]; s += v; sx += v * (i - GU_G) * S; sy += v * (j - GU_G) * S;
      }
      if (s > best) { best = s; bc = s > 0 ? sx / s : 0; bd = s > 0 ? sy / s : 0; }
    }
    x = bx[0] + bc; y = by[0] + bd; conf = sum > 0 ? best / sum : 0;
  }
};
