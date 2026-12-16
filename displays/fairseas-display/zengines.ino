// ===================================================================================
//  ENGINES screen (Monitor role, 1 Dec 2026, pending-changes.md #6): the two Volvo D1-30s, "calm until it matters".
//  Two engines with PORT / STBD above them: rpm as the number and as a gauge round it (240 degrees over the top, 0 to
//  ENG_RPM_MAX, ticks every 1000 rpm), coolant temperature under the number, and the coolant arc below (cold blue /
//  normal teal / hot red, dot = coolant). The dotted outer ring trembles with the measured vibration.
//  A watch on an engine turns its label and rpm gauge amber (alarm: red); a dashed amber outer ring = vibration.
//  Alarms are the split screen of the unified alerts (zalerts.ino). While the normal vibration is still being learned
//  (fairseas-engine-alerts plugin), the status line says so. Tap an engine: detail page with the four temperatures,
//  bilge water and the vibration lines against their learned normal.
//  Data: Signal K (signalk.ino, eng[0] port / eng[1] starboard), from the engine boxes or the Pi's emulator.
// ===================================================================================
const uint32_t E_TEAL = 0x35c6c0, E_TRACK = 0x1e3a3a, E_OFF = 0x2a343b, E_COLD = 0x7fa6c8, E_HOT = 0xff6b6b;
const char *const ENG_NAME[2] = {"PORT", "STBD"};
int engDetail = -1;   // -1 = both rings, 0 / 1 = detail page of that engine
void engDetailClose() { engDetail = -1; }

bool engRunning(const EngData &e) { return e.rpm.ok(10000) && e.rpm.v > 300; }
bool engAnyData(const EngData &e) { return e.rpm.ok(60000) || e.coolant.ok(60000); }
// "Off" only when the box (or emulator) says so: rpm 0 within 10 s. Otherwise the engine is unknown ("--", no data):
// a gap in the data must never look like a stopped engine (2 Dec 2026 test finding).
bool engKnownOff(const EngData &e) { return e.rpm.ok(10000) && e.rpm.v <= 300; }
String engAgo(uint32_t ms) {   // "just now", "12 min", "2 h 05 min"
  uint32_t m = ms / 60000;
  if (!m) return "just now";
  char b[24]; if (m < 60) snprintf(b, sizeof b, "%lu min ago", (unsigned long)m); else snprintf(b, sizeof b, "%lu h %02lu min ago", (unsigned long)(m / 60), (unsigned long)(m % 60));
  return b;
}
float engGaugeAng(float t) { return 240 - (constrain(t, 40.0f, 110.0f) - 40) / 70 * 120; }   // 40 C lower left .. 110 C lower right
uint32_t engTempCol(float t) { return t < 70 ? E_COLD : t < 90 ? E_TEAL : E_HOT; }
String engRunTime(uint32_t ms) { uint32_t m = ms / 60000; char b[12]; snprintf(b, sizeof b, "%lu:%02lu", (unsigned long)(m / 60), (unsigned long)(m % 60)); return b; }

void engGauge(int cx, int cy, float r0, float r1, const EngData &e, bool dim) {
  float t = e.coolant.ok(30000) ? e.coolant.v : NAN;
  auto D = [&](uint32_t c) { return dim ? mix(c, BG, 0.55f) : c; };
  arcBand(cx, cy, r0, r1, engGaugeAng(70), engGaugeAng(40), D(0x2a3a4a));
  arcBand(cx, cy, r0, r1, engGaugeAng(90), engGaugeAng(70), D(E_TRACK));
  arcBand(cx, cy, r0, r1, engGaugeAng(110), engGaugeAng(90), D(!isnan(t) && t >= 90 ? 0xe24b4a : 0x4a1e1e));
  if (isnan(t) || dim) return;
  float x, y; polarPt(cx, cy, engGaugeAng(t), (r0 + r1) / 2, x, y);
  cv->fillCircle(lroundf(x), lroundf(y), (r1 - r0) * 1.2f, C(BG));
  cv->fillCircle(lroundf(x), lroundf(y), (r1 - r0) * 0.95f, C(engTempCol(t)));
}
void engRing(int cx, int cy, int r, int w, uint32_t col) { for (int i = 0; i < w; i++) cv->drawCircle(cx, cy, r - i, C(col)); }
// rpm gauge (2 Dec 2026: the ring was a status / learning ring and looked like a tachometer at its limit). It sweeps
// 240 degrees over the top, from lower left (0 rpm) to lower right (ENG_RPM_MAX), opposite the coolant arc below;
// ticks every 1000 rpm. Colour = the engine's state: teal normal, amber watch, red alarm.
const float ENG_RPM_MAX = 3200;   // Volvo D1-30 rated speed: check against the engine manual
const float RPM_A0 = 240, RPM_SWEEP = 240;
void engRpmGauge(int cx, int cy, float r0, float r1, float rpm, uint32_t col) {
  arcBand(cx, cy, r0, r1, RPM_A0, RPM_A0 + RPM_SWEEP, E_TRACK);
  float f = constrain(rpm / ENG_RPM_MAX, 0.0f, 1.0f);
  if (f > 0.005f) arcBand(cx, cy, r0, r1, RPM_A0, RPM_A0 + RPM_SWEEP * f, col);
  for (int k = 1000; k < ENG_RPM_MAX; k += 1000) {   // ticks just inside the band
    float a = RPM_A0 + RPM_SWEEP * k / ENG_RPM_MAX, x0, y0, x1, y1;
    polarPt(cx, cy, a, r0 - 2, x0, y0); polarPt(cx, cy, a, r0 - 7, x1, y1); tline(x0, y0, x1, y1, 2, 0x5d6a73);
  }
}

// no engine data at all, or it stopped coming (no engine running and neither reports "off"): the screen fades to
// grey and only the "No instrument data" pill is lit (as on the instrument screens, 2 Dec 2026)
bool engStale() {
  const EngData &p = eng[0], &s = eng[1];
  bool anyData = engAnyData(p) || engAnyData(s), anyRun = engRunning(p) || engRunning(s);
  return !anyData || (!anyRun && !engKnownOff(p) && !engKnownOff(s));
}
const uint32_t ENG_DIM = 0x38424f;   // titles and labels while there is no data

void engBlock(int i, int cx) {
  const EngData &e = eng[i]; int side = i ? 1 : -1, cy = 215;
  bool run = engRunning(e), any = engAnyData(e), stale = engStale();
  int lt = alertsFor(side, 1), lv = alertsFor(side, 2), la = alertsFor(side, 0);
  uint32_t lc = la >= AL_ALARM ? A_RED : la >= AL_WATCH ? A_AMB : stale ? ENG_DIM : MUT;
  txt(F_ROW, lc, cx, 122, ENG_NAME[i], 1);
  if (stale) {   // no data: faint rings only, no "--" (the pill in the middle says it)
    engRing(cx, cy, 77, 6, mix(BG, E_OFF, 0.6f));
    arcBand(cx, cy, 94, 102, engGaugeAng(110), engGaugeAng(40), mix(BG, E_OFF, 0.6f));
    return;
  }
  if (!run) {
    engRing(cx, cy, 77, 6, E_OFF);
    engGauge(cx, cy, 94, 102, e, true);
    bool off = engKnownOff(e);
    txt(F_TITLE, 0x5d6a73, cx, cy + 8, off ? "Off" : "--", 1);
    if (off && e.coolant.ok(30000) && e.coolant.v > 45) txt(F_SUB, 0x5d6a73, cx, cy + 40, String((int)lroundf(e.coolant.v)) + "\xC2\xB0", 1);
    else if (!off && any && !stale) txt(F_SUB, A_AMB_D, cx, cy + 40, "no data", 1);   // one engine silent, the other fine
    return;
  }
  // rpm gauge in the engine's state colour (learning progress: the status line under the rings)
  engRpmGauge(cx, cy, 71, 78, e.rpm.v, la >= AL_ALARM ? A_RED : la >= AL_WATCH ? A_AMB : E_TEAL);
  (void)lt;
  // outer ring: dashed amber = vibration watch; else dotted teal that trembles with the vibration
  if (lv >= AL_WATCH) { for (int a = 0; a < 360; a += 10) { float x0, y0, x1, y1; polarPt(cx, cy, a, 86, x0, y0); polarPt(cx, cy, a + 5, 86, x1, y1); tline(x0, y0, x1, y1, 3, lv >= AL_ALARM ? A_RED : A_AMB); } }
  else {
    float j = e.rms.ok(30000) ? constrain(e.rms.v * 2.5f, 0.3f, 4.0f) : 0.3f;
    for (int a = 0; a < 360; a += 12) { float x, y; polarPt(cx, cy, a, 86 + (random(-100, 101) / 100.0f) * j, x, y); cv->fillCircle(lroundf(x), lroundf(y), 1, C(mix(BG, E_TEAL, 0.6f))); }
  }
  engGauge(cx, cy, 94, 102, e, false);
  txt(F_VAL, TXT, cx, cy + 12, String((int)lroundf(e.rpm.v / 10) * 10), 1);
  if (e.coolant.ok(30000)) {
    float t = e.coolant.v; String s = String((int)lroundf(t)) + "\xC2\xB0";
    if (t < 70) s += " warming";
    txt(F_SUB, t < 70 ? E_COLD : t >= 90 ? E_HOT : 0x9fb0ba, cx, cy + 44, s, 1);
  }
}
// small engine for the other half of a split-screen alarm (zalerts.ino)
void engMini(int i, int cx, int cy) {
  const EngData &e = eng[i]; bool run = engRunning(e);
  txt(F_ROW, MUT, cx, cy - 92, ENG_NAME[i], 1);
  int ls = alertsFor(i ? 1 : -1, 0);
  if (run) engRpmGauge(cx, cy, 55, 61, e.rpm.v, ls >= AL_ALARM ? A_RED : ls >= AL_WATCH ? A_AMB : E_TEAL);
  else engRing(cx, cy, 60, 5, E_OFF);
  engGauge(cx, cy, 74, 80, e, !run);
  if (run) {
    txt(u8g2_font_fub25_tf, TXT, cx, cy + 8, String((int)lroundf(e.rpm.v / 10) * 10), 1);
    if (e.coolant.ok(30000)) txt(F_SUB, 0x9fb0ba, cx, cy + 34, String((int)lroundf(e.coolant.v)) + "\xC2\xB0", 1);
  } else txt(F_TITLE, 0x5d6a73, cx, cy + 8, engKnownOff(e) ? "Off" : "--", 1);
  int l = alertsFor(i ? 1 : -1, 0);
  txt(F_SUB, l >= AL_WATCH ? A_AMB : MUT, cx, cy + 122, l >= AL_ALARM ? "alarm" : l >= AL_WATCH ? "watch" : run ? "normal" : engKnownOff(e) ? "off" : "no data", 1);
}

// ---------------------------------------------------------------- detail page
const char *const VIB_NAME[NVIB] = {"Propeller", "Half order", "Rpm 1\xC3\x97", "Firing", "High band"};
void drawEngineDetail(int i) {
  const EngData &e = eng[i]; bool run = engRunning(e);
  txt(F_TITLE, MUT, 16, 34, String(ENG_NAME[i]) + " ENGINE");
  button(B_RIGHT, "Back", false);
  bool off = engKnownOff(e);
  int x = txt(F_VAL, run ? TXT : 0x5d6a73, 24, 104, run ? String((int)lroundf(e.rpm.v / 10) * 10) : String(off ? "Off" : "--"));
  String s = run ? String("rpm \xC2\xB7 ") + (e.inGear ? "in gear" : "neutral") + (e.startedAt ? " \xC2\xB7 running " + engRunTime(millis() - e.startedAt) : String(""))
                 : !off ? String("no data from the engine box") : String(e.stoppedAt ? "stopped " + engAgo(millis() - e.stoppedAt) : "");
  txt(F_SUB, MUT, x + 12, 104, s);
  auto T = [&](const NV &v) { return v.ok(30000) ? String((int)lroundf(v.v)) + "\xC2\xB0" : String("--"); };
  txt(F_SUB, MUT, 24, 146, "Exhaust"); txt(F_ROW, TXT, 216, 146, T(e.exhaust), 2);
  txt(F_SUB, MUT, 252, 146, "Coolant"); txt(F_ROW, TXT, 456, 146, T(e.coolant), 2);
  txt(F_SUB, MUT, 24, 178, "Saildrive"); txt(F_ROW, TXT, 216, 178, T(e.drive), 2);
  txt(F_SUB, MUT, 252, 178, "Alternator"); txt(F_ROW, TXT, 456, 178, T(e.alt), 2);
  txt(F_SUB, MUT, 24, 210, "Bilge water");
  txt(F_ROW, e.bilge.ok(60000) && e.bilge.v >= 2 ? A_AMB : TXT, 216, 210, e.bilge.ok(60000) ? (e.bilge.v < 0.5f ? String("dry") : String(e.bilge.v, 1) + " cm") : String("--"), 2);
  cv->drawFastHLine(24, 226, 432, C(LINE));
  float lr = e.learned.ok(60000) ? e.learned.v : NAN;
  String h = !isnan(lr) && lr < 0.999f ? "VIBRATION \xC2\xB7 LEARNING NORMAL " + String((int)lroundf(lr * 100)) + "%"
           : run ? "VIBRATION vs NORMAL AT " + String((int)lroundf(e.rpm.v / 100) * 100) + " RPM" : String("VIBRATION");
  txt(F_ILAB, MUT, 24, 254, h);
  for (int k = 0; k < NVIB; k++) {
    int c = 284 + k * 28;
    txt(F_SUB, 0xc9d3d9, 24, c + 6, VIB_NAME[k]);
    cv->fillRoundRect(150, c - 8, 260, 16, 4, C(0x1a2329));
    cv->fillRect(237, c - 8, 86, 16, C(E_TRACK));   // normal: +-4 dB
    if (run && e.score[k].ok(30000)) {
      float sc = e.score[k].v, a = fabsf(sc);
      int px = 280 + lroundf(constrain(sc, -12.0f, 12.0f) / 12 * 126);
      cv->fillCircle(px, c, 7, C(a < 6 ? E_TEAL : a < 12 ? A_AMB : A_RED));
      int r = (int)lroundf(sc);   // sign from the rounded value: "0 dB", not "+0 dB"
      txt(F_ILAB, a < 6 ? MUT : a < 12 ? A_AMB : A_RED, 456, c + 6, (r > 0 ? "+" : "") + String(r) + " dB", 2);
    } else txt(F_ILAB, 0x5d6a73, 456, c + 6, run ? "learning" : "--", 2);
  }
}

// ---------------------------------------------------------------- page
void drawEnginesPage() {
  if (engDetail >= 0) { drawEngineDetail(engDetail); return; }
  bool stale = engStale();
  txt(F_TITLE, stale ? ENG_DIM : MUT, 16, 34, "ENGINES");
  engineIcon(ICON_X, ICON_Y, stale ? ENG_DIM : ENG_OK);   // status icon like every screen: green = the engines report, dim = no data
  engBlock(0, 130); engBlock(1, 350);
  const EngData &p = eng[0], &s = eng[1];
  bool anyRun = engRunning(p) || engRunning(s);
  String l1, l2;
  // no engine data (none yet, or it stopped coming): only the red pill, in the middle of the screen as on ANCHOR;
  // never guess "off" or "dry" from a gap
  if (stale) { engPill(NODATA_PILL_Y, "No instrument data"); return; }
  if (anyRun) {
    float lr = 1, lh = 0, tgt = 0;
    for (int i = 0; i < 2; i++) if (engRunning(eng[i]) && eng[i].learned.ok(60000) && eng[i].learned.v < lr) {
      lr = eng[i].learned.v; lh = eng[i].learnedH.ok(60000) ? eng[i].learnedH.v : 0; tgt = lr > 0.001f ? lh / lr : 0; }
    if (lr < 0.999f) {
      l1 = "Learning normal \xC2\xB7 " + String(lh, lh < 10 ? 1 : 0) + (tgt > 0 ? " of " + String(tgt, tgt < 1 ? 2 : 0) : String("")) + " h";
      l2 = "Temperature and water alarms already active";
    } else {
      uint32_t st = 0; for (int i = 0; i < 2; i++) if (engRunning(eng[i]) && eng[i].startedAt && (!st || eng[i].startedAt < st)) st = eng[i].startedAt;
      bool al = alertsFor(-1, 0) || alertsFor(1, 0);
      l1 = al ? "Running" : "All normal";
      if (st && millis() - st >= 60000) l1 += (al ? " " : " \xC2\xB7 running ") + engRunTime(millis() - st);
    }
  } else {
    uint32_t st = max(p.stoppedAt, s.stoppedAt);
    bool bp = p.bilge.ok(60000), bs = s.bilge.ok(60000);   // "dry" only from fresh readings
    float b = max(bp ? p.bilge.v : 0.0f, bs ? s.bilge.v : 0.0f);
    l1 = st ? "Last run " + engAgo(millis() - st) : String("Engines off");
    l1 += b >= 0.5f ? " \xC2\xB7 bilge water " + String(b, 1) + " cm" : bp && bs ? String(" \xC2\xB7 bilges dry") : bp || bs ? String(" \xC2\xB7 one bilge: no data") : String(" \xC2\xB7 bilge: no data");
  }
  txt(F_SUB, SUBT, 240, 368, l1, 1);
  if (l2.length()) txt(F_ILAB, MUT, 240, 394, l2, 1);
}
void enginesTap(int x, int y) {
  if (engDetail >= 0) { if (B_RIGHT.hit(x, y)) { engDetail = -1; render(); } return; }
  if (y >= 90 && y <= 340) { engDetail = x < 240 ? 0 : 1; render(); }
}
