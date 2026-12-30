// ===================================================================================
//  COMPASS screen (13 Dec 2026, item 123), after the GPS box's web page (fairseas-gnss, port 3011):
//  heading-up compass card that turns smoothly under a fixed boat, the true heading at the bow (20 Dec 2026, item 269:
//  true as on Wind, Combo, Auto and Anchor; magnetic small under the title; magnetic only while no variation is known), the rate of turn
//  (YAW) under the stern; the bottom of the ring is cut off and holds two gauges: HEEL (boat seen from astern) and
//  PITCH (boat seen from the side, bow right), each scaled to +-15 degrees (5x), the reading at the masthead.
//  Data: navigation.headingMagnetic, navigation.attitude (roll / pitch) and navigation.rateOfTurn from Signal K
//  (the GPS box via the fairseas-gnss plugin), or NMEA HDM / HDG / ROT over UDP as the fallback.
//  In the file after signalk.ino (z...), so the magnetic variation (skVar) is known here.
// ===================================================================================
const int CC_X = 240, CC_Y = 190, CC_R = 150;          // compass card
const int CC_CUT = CC_Y + 45;                            // ring cut off below this (where the gauges start)
const float GG = 2.2f;                                   // gauge drawing scale (designed in 100-unit boxes like the web page)
const int GH_X = 106, GP_X = 374, GG_Y = 366;            // gauge centres: HEEL left, PITCH right (labels clear of the page dots)
const float GG_X5 = 5.0f;                                // each degree of heel / pitch drawn 5x: 15 deg -> 75 deg on the arc

static float ccH = NAN, ccRoll = NAN, ccPitch = NAN;    // shown values, easing towards the readings (smooth turn)
static float w180(float d) { return fmodf(fmodf(d, 360) + 540, 360) - 180; }
static bool ccHdgOk() { return inst.hdgM.ok(5000); }
float ccVar() { return isnan(skVar) ? 0 : skVar; }   // magnetic -> true; 0 while no variation is known (then all is magnetic)
// still turning / swinging: the loop redraws COMPASS 10x a second while this is true
bool compassMoving() {
  if (ccHdgOk() && (isnan(ccH) || fabsf(w180(inst.hdgM.v - ccH)) > 0.3f)) return true;
  if (inst.roll.ok() && (isnan(ccRoll) || fabsf(inst.roll.v - ccRoll) > 0.2f)) return true;
  if (inst.pitch.ok() && (isnan(ccPitch) || fabsf(inst.pitch.v - ccPitch) > 0.2f)) return true;
  return false;
}
// a reading with the digits centred on x and the degree sign hanging to the right (item 125: centred on the marker)
// item 126: centred on the drawn ink of the digits (getTextBounds offset), and digits + ° printed as one string so the
// ° keeps the font's own spacing (printed apart it overlapped a "1")
static void ccNum(int x, int y, const String &digits, bool deg, uint32_t col) {
  cv->setFont(F_ICOR); int16_t x1, y1; uint16_t w, h;
  cv->getTextBounds(digits.c_str(), 0, 0, &x1, &y1, &w, &h);
  putText(F_ICOR, col, x - x1 - (int)w / 2, y, deg ? digits + "\xC2\xB0" : digits);
}
static void ccEase() {
  const float k = 0.3f;   // a third of the way each frame (10 frames a second): about a second to settle
  if (ccHdgOk()) { if (isnan(ccH)) ccH = inst.hdgM.v; else { float d = w180(inst.hdgM.v - ccH); ccH = fabsf(d) < 0.3f ? inst.hdgM.v : fmodf(ccH + d * k + 360, 360); } }
  if (inst.roll.ok()) { if (isnan(ccRoll)) ccRoll = inst.roll.v; else ccRoll += (inst.roll.v - ccRoll) * (fabsf(inst.roll.v - ccRoll) < 0.2f ? 1 : k); }
  if (inst.pitch.ok()) { if (isnan(ccPitch)) ccPitch = inst.pitch.v; else ccPitch += (inst.pitch.v - ccPitch) * (fabsf(inst.pitch.v - ccPitch) < 0.2f ? 1 : k); }
}

// the boat seen from above, bow up, centred on (cx, cy) (outline of the web page's hull)
static void ccBoat(int cx, int cy, float k, uint32_t fill, uint32_t edge) {
  const float P[][2] = {{0, -56}, {7, -47}, {11.5f, -36}, {14.5f, -22}, {16, -8}, {15.6f, 6}, {15, 19}, {13.8f, 33}, {11.8f, 44}, {9.5f, 52}};   // stern 6 longer (item 125)
  const int N = sizeof P / sizeof P[0];
  float xs[2 * N], ys[2 * N]; int n = 0;
  for (int i = 0; i < N; i++) { xs[n] = cx + P[i][0] * k; ys[n] = cy + P[i][1] * k; n++; }            // starboard side, bow to stern
  for (int i = N - 1; i >= 0; i--) { xs[n] = cx - P[i][0] * k; ys[n] = cy + P[i][1] * k; n++; }       // port side, stern to bow
  poly(xs, ys, n, fill);
  for (int i = 0; i < n; i++) { int j = (i + 1) % n; tline(xs[i], ys[i], xs[j], ys[j], 2, edge); }
  tline(cx, cy - 30 * k, cx, cy + 30 * k, 2, mix(fill, th().bg, 0.6f));
  disc(cx, cy, lroundf(3 * k), th().bg);
}

// HEEL / PITCH gauge: half circle, ticks every 5 deg (0 and 15 longer), "15" at the ends, the boat turning about the
// gauge centre so the mast points at the reading; the reading rides at the masthead
static void ccGauge(int gx, int gy, bool heel, float deg, bool ok, const char *label) {
  uint32_t ring = th().ring, faint = th().ringMinor, boat = th().trend;
  arcBand(gx, gy, 44 * GG - 1.5f, 44 * GG + 1.5f, -90, 90, ring);
  float a = ok ? constrain(heel ? deg : -deg, -17.0f, 17.0f) * GG_X5 : 0;   // screen angle of the mast (+ = clockwise)
  for (int d = -15; d <= 15; d += 5) {
    bool big = d % 15 == 0; float t = d * GG_X5, x0, y0, x1, y1;
    polarPt(gx, gy, t, (big ? 37 : 40) * GG, x0, y0); polarPt(gx, gy, t, 46 * GG, x1, y1);
    tline(x0, y0, x1, y1, big ? 3 : 2, big ? th().cardinal : faint);
    if (d && big && !(ok && (d > 0 ? a > 50 : a < -50))) {   // "15", hidden while the reading sits there
      float lx, ly; polarPt(gx, gy, t, 30 * GG, lx, ly); txt(F_IDS, th().cardinal, lroundf(lx), lroundf(ly) + 7, "15", 1);
    }
  }
  for (float x = gx - 44 * GG; x < gx + 44 * GG; x += 12) boxFill(lroundf(x), gy + lroundf(12 * GG), 6, 1, faint);   // waterline
  if (ok) {
    float r = a * DEG_TO_RAD, c = cosf(r), s = sinf(r);
    auto P = [&](float x, float y, float &ox, float &oy) { ox = gx + (x * c - y * s) * GG; oy = gy + (x * s + y * c) * GG; };
    float h[4][2];   // hull: deck corners, then keel corners (pitch: near-vertical stern left, raked bow right)
    if (heel) { const float H[4][2] = {{-18, 6}, {18, 6}, {12, 16}, {-12, 16}}; memcpy(h, H, sizeof h); }
    else      { const float H[4][2] = {{-23, 5}, {26, 5}, {14, 15}, {-22, 15}}; memcpy(h, H, sizeof h); }
    float X[4], Y[4]; for (int i = 0; i < 4; i++) P(h[i][0], h[i][1], X[i], Y[i]);
    poly(X, Y, 4, boat);
    float mx0, my0, mx1, my1; P(0, heel ? 6 : 5, mx0, my0); P(0, -13.5f, mx1, my1); tline(mx0, my0, mx1, my1, 4, boat);   // masthead 3 px below the lowered number (item 126)
    float nx, ny; polarPt(gx, gy, a, 26 * GG, nx, ny);   // the number at the masthead, upright
    ccNum(lroundf(nx), lroundf(ny) + 24, String((int)lroundf(fabsf(deg))), true, th().num);   // 3 px lower (item 125)
  } else ccNum(gx, gy - lroundf(26 * GG) + 24, "--", false, th().nodata);
  txt(F_ILAB, th().title, gx, gy + lroundf(26 * GG), label, 1);
}

// the page in parts, so only the parts that changed are drawn again (item 176)
bool ccDisturbed() { return ccHdgOk() && inst.magBad.ok(15000) && inst.magBad.v > 0.5f; }   // the box measures far more or less field than the earth's: the heading may be wrong
uint32_t ccWarnCol() { return cfg.theme == 1 ? 0xb8740a : cfg.theme == 2 ? th().num : 0xffb347; }   // amber; Night: bright red
void ccTitle() {
  txt(F_ITXT, th().title, 16, 34, "BOAT");   // renamed from COMPASS (item 124)
  if (ccDisturbed()) txt(F_TICK, ccWarnCol(), 16, 58, "Disturbed");
  else if (ccHdgOk()) txt(F_TICK, th().tick, 16, 58, isnan(skVar) ? String("Magnetic") : "Mag " + String((int)lroundf(fmodf(inst.hdgM.v + 720, 360)) % 360) + "\xC2\xB0");
}
void ccIcon() {   // a compass: green = heading good, amber = magnet or metal near, gray = no compass data
  uint32_t c = !ccHdgOk() ? th().off : ccDisturbed() ? ccWarnCol() : th().ok; const float cx = ICON_X, cy = ICON_Y, a = 35 * DEG_TO_RAD, dx = sinf(a), dy = -cosf(a);
  arcBand(cx, cy, 18, 21.5f, 0, 360, c);
  for (int e = 1; e >= -1; e -= 2) {   // the needle: the north half full, the south half dimmer
    float X[3] = {cx + e * dx * 14, cx - dy * 5, cx + dy * 5}, Y[3] = {cy + e * dy * 14, cy + dx * 5, cy - dx * 5};
    poly(X, Y, 3, e > 0 ? c : mix(th().bg, c, 0.5f));
  }
}
void ccLetters() {
  // N, E, S, W (item 408), drawn after the ring, always on it: the boat points at the heading, without a marker
  // (item 411). Beside the ends of the ring there is room for them below the cut; for that they have parts of their own in zparts.ino
  bool hOk = ccHdgOk(); float h = hOk && !isnan(ccH) ? fmodf(ccH + ccVar() + 720, 360) : 0;
  for (int i = 3; i >= 0; i--) {
    float s = i * 90 - h, lx, ly; polarPt(CC_X, CC_Y, s, CC_R, lx, ly);
    if (ly <= CC_CUT + 12) cardLetter(CC_X, CC_Y, CC_R, s, i);   // centred on the ring, like the wind screens (item 449)
  }
}
// the card: ring, ticks, N / E / S / W on the ring, 30 / 60 ... inside; clear at the top for the heading number
void ccCard() {
  bool hOk = ccHdgOk(); float h = hOk && !isnan(ccH) ? fmodf(ccH + ccVar() + 720, 360) : 0;   // the card turns with the true heading
  ring2(CC_X, CC_Y, CC_R, th().ring);
  for (int b = 0; b < 360; b += 10) {
    float s = b - h, d = w180(s), px, py; polarPt(CC_X, CC_Y, s, CC_R, px, py);
    if (py > CC_CUT) continue;                                   // the cut-off part of the ring
    bool card = b % 90 == 0;
    if (card) cardBar(CC_X, CC_Y, CC_R, s, 18); else ringTick(CC_X, CC_Y, CC_R, s, b);   // a bar inside each letter, clear of the heading number
    if (b % 30 == 0 && !card && fabsf(d) >= 40) {
      float lx, ly; polarPt(CC_X, CC_Y, s, CC_R - 38, lx, ly);
      if (ly < CC_CUT - 12) txt(F_IDL, th().cardinal, lroundf(lx), lroundf(ly) + 8, String(b), 1);
    }
  }
  boxFill(0, CC_CUT + 1, 480, 120, th().bg);                   // ring cut off below the boat
  ccLetters();
  ccBoat(CC_X, CC_Y - 8, 1.0f, hOk ? th().trend : th().off, hOk ? mix(th().trend, th().num, 0.6f) : th().off);   // 8 px up: equal gaps to the heading and yaw numbers (item 127)
  ccNum(CC_X, CC_Y - 84, hOk ? String((int)lroundf(fmodf(inst.hdgM.v + ccVar() + 720, 360)) % 360) : String("--"), hOk, hOk ? th().num : th().nodata);   // 3 px lower, digits centred over the bow (item 125)
}
void ccYaw() {   // yaw under the stern
  bool rOk = inst.rot.ok(5000); float yaw = rOk ? inst.rot.v : 0;
  String yv = rOk ? String((int)lroundf(fabsf(yaw))) : String("--");
  int yw = textW(F_ICOR, yv) + 4 + textW(F_ITXT, "\xC2\xB0/s"), yx = CC_X - yw / 2;
  int e = txt(F_ICOR, rOk ? th().num : th().nodata, yx, CC_Y + 108, yv);
  txt(F_ITXT, rOk ? th().num : th().nodata, e + 4, CC_Y + 108, "\xC2\xB0/s");
  txt(F_ILAB, th().title, CC_X, CC_Y + 134, "YAW", 1);   // no PORT / STBD (item 124)
}
void ccHeel() { ccGauge(GH_X, GG_Y, true, inst.roll.ok() ? ccRoll : NAN, inst.roll.ok() && !isnan(ccRoll), "HEEL"); }
void ccPitchG() { ccGauge(GP_X, GG_Y, false, inst.pitch.ok() ? ccPitch : NAN, inst.pitch.ok() && !isnan(ccPitch), "PITCH"); }
void drawCompassPage() {
  ccEase();
  cv->fillScreen(C(th().bg));
  ccCard(); ccTitle(); ccIcon(); ccYaw(); ccHeel(); ccPitchG();
  if (instNoData()) noDataPill();
  else if (!ccHdgOk()) pillMsg(NODATA_PILL_Y, "No compass data");
}
