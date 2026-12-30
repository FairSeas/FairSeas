// ===================================================================================
//  SPEED and BOAT drawn in parts (17 Dec 2026, item 176): each screen is split in areas, and an area is only drawn
//  again when its own values changed. Also the drawing timers /gfx, /bench and /shot, and allocLists().
//  (Until item 199 this file was zlvgl.ino and also held an LVGL test; the benchmark chose Arduino GFX with smooth
//  drawing, so LVGL was removed.)
// ===================================================================================
uint32_t fkey(uint32_t h, float v) { uint32_t u; memcpy(&u, &v, 4); return (h ^ u) * 16777619u; }
uint32_t skey(const String &s) { uint32_t h = 2166136261u; for (unsigned i = 0; i < s.length(); i++) h = (h ^ (uint8_t)s[i]) * 16777619u; return h; }
uint32_t tkey() { return 2166136261u + cfg.theme; }
ScrPart PT_SPEED[] = {
  {0, 0, 340, 56, speedTitle, []() { return tkey() + cfg.su * 7; }}, {400, 0, 80, 80, speedIcon, []() { return fkey(tkey(), inst.sats.v); }},
  {12, 130, 456, 212, speedNumber, []() { return tkey() ^ skey(speedTxt(sogShown())) ^ cfg.su; }},
  {0, 344, 480, 122, speedTrend, []() { return fkey(fkey(tkey() + histHead * 31 + histCount, histAt(sogHist, 0)), cfg.su * 2 + trendOn()); }},
  {0, 462, 480, 18, pageDots, tkey}};
uint32_t ccLettersKey() { return fkey(tkey(), ccH + ccVar()); }
ScrPart PT_BOAT[] = {
  {66, 16, 348, 222, ccCard, []() { return fkey(fkey(tkey(), ccH + ccVar()), lroundf(inst.hdgM.v + ccVar())); }},
  // letters outside the card's own part: below both ends of the ring (item 408)
  {66, 238, 74, 25, ccLetters, ccLettersKey}, {340, 238, 74, 25, ccLetters, ccLettersKey},
  {0, 0, 180, 64, ccTitle, []() { return fkey(tkey(), lroundf(inst.hdgM.v) + (isnan(skVar) ? 1000 : 0) + (ccDisturbed() ? 2000 : 0)); }}, {410, 0, 70, 70, ccIcon, []() { return fkey(tkey(), ccDisturbed()); }},
  {140, 250, 200, 80, ccYaw, []() { return fkey(tkey(), lroundf(fabsf(inst.rot.v))); }},
  {0, 252, 216, 180, ccHeel, []() { return fkey(tkey(), ccRoll); }}, {264, 252, 216, 180, ccPitchG, []() { return fkey(tkey(), ccPitch); }},
  {0, 462, 480, 18, pageDots, tkey}};

// something over the page, or values missing: the smooth code draws the whole picture instead
bool partsCovered() {
  if (reefPop || brPopShown() || alertsLaneActive() || (alertsBlocking() && (!benchOn || shotAlerts)) || (emuSimActive() && !benchOn) || millis() < toastUntil || instNoData()) return true;
  return page == P_SPEED ? !inst.sog.ok() : !(ccHdgOk() && inst.roll.ok() && inst.pitch.ok() && inst.rot.ok(5000));
}
// the panel strips a changed part touches (the picture may be turned, see buildRotStrip)
void partFlushStart() { flushPart = true; memset(flushRow, 0, sizeof flushRow); }
void partFlushMark(const ScrPart &p) {
  int a = cfg.rot == 270 ? 479 - (p.x + p.w - 1) : cfg.rot == 90 ? p.x : cfg.rot == 180 ? 479 - (p.y + p.h - 1) : p.y;
  int b = a + (cfg.rot == 90 || cfg.rot == 270 ? p.w : p.h) - 1;
  for (int i = max(a, 0) / FLUSH_BAND; i <= min(b, 479) / FLUSH_BAND; i++) flushRow[i] = 1;
}
// smooth drawing of only the parts whose values changed: clear the part, then draw whatever lies in it
bool partsShow() {
  static int lastPage = -1, lastTheme = -1;
  if (gfxMode != GFX_PARTS || !partsPage() || partsCovered()) { lastPage = -1; return false; }
  int k = page == P_COMPASS; ScrPart *p = k ? PT_BOAT : PT_SPEED; int n = k ? sizeof PT_BOAT / sizeof(ScrPart) : sizeof PT_SPEED / sizeof(ScrPart);
  if (k) ccEase();
  bool all = partsStale || lastPage != page || lastTheme != cfg.theme; lastPage = page; lastTheme = cfg.theme; partsStale = false;
  if (!all) partFlushStart();
  uint16_t bg = C(th().bg); if (all) aaBox(0, 0, 480, 480, bg);
  for (int i = 0; i < n; i++) {
    uint32_t q = p[i].key(); bool ch = q != p[i].last; p[i].last = q;
    if (all) { aX0 = p[i].x; aX1 = p[i].x + p[i].w - 1; aY0 = p[i].y; aY1 = p[i].y + p[i].h - 1; p[i].draw(); }
    else if (ch) {
      partFlushMark(p[i]);
      int x0 = p[i].x, x1 = p[i].x + p[i].w - 1, y0 = p[i].y, y1 = p[i].y + p[i].h - 1;
      aX0 = x0; aX1 = x1; aY0 = y0; aY1 = y1; aaBox(x0, y0, p[i].w, p[i].h, bg);
      for (int j = 0; j < n; j++) {
        aX0 = max(x0, p[j].x); aX1 = min(x1, p[j].x + p[j].w - 1); aY0 = max(y0, p[j].y); aY1 = min(y1, p[j].y + p[j].h - 1);
        if (aX1 >= aX0 && aY1 >= aY0) p[j].draw();
      }
    }
    aX0 = aY0 = 0; aX1 = aY1 = 479;
  }
  return true;
}

// ---------------------------------------------------------------- timing: /gfx?mode=0, 1 or 4 and /bench (login as /screen)
// /gfx?demo=1: made-up moving values while the program runs normally, to measure the real refresh rate; demo=0 ends it
// mode from /gfx or /bench: 0 old, 1 smooth, 4 smooth in parts (2 and 3 were LVGL, removed)
int gfxModeArg() { int m = web.arg("mode").toInt(); return m == GFX_OLD || m == GFX_SMOOTH ? m : GFX_PARTS; }
int demoOn = 0; HistStore demoKeep;
void demoSet(int on) {
  if (on == demoOn) return;
  if (on) { demoKeep = hs; for (int i = 0; i < HN; i++) hs.sog[i] = 5.5f + 1.6f * sinf(i * 0.13f) + 0.5f * sinf(i * 0.71f); histHead = 0; histCount = HN; } else hs = demoKeep;
  demoOn = on; NV *v[] = {&inst.hdgM, &inst.roll, &inst.pitch, &inst.rot, &inst.sog, &inst.sats}; for (NV *p : v) p->demo = on;
}
void demoTick() {
  if (!demoOn) return; float s = millis() / 1000.0f; saverTouch();
  inst.hdgM.force(fmodf(180 + 60 * sinf(s * 0.2f) + 360, 360)); inst.rot.force(12 * cosf(s * 0.2f)); inst.roll.force(8 * sinf(s * 0.9f)); inst.pitch.force(3 * sinf(s * 1.4f));
  inst.sog.force(5.4f + 0.1f * ((int)(s * 2) % 9)); inst.sats.force(12);
}
void handleGfx() {
  if (!web.authenticate("fairseas", otaPw.c_str())) { web.requestAuthentication(); return; }
  if (web.hasArg("demo")) demoSet(web.arg("demo") == "1");
  if (web.hasArg("page")) page = constrain(web.arg("page").toInt() - 1, 0, NPAGES - 1);
  if (web.hasArg("mode")) { gfxMode = gfxModeArg(); live = BenchStat(); }
  if (web.hasArg("theme")) { cfg.theme = constrain(web.arg("theme").toInt(), 0, 2); partsStale = true; }   // not saved
  if (web.hasArg("reset")) live = BenchStat();
  if (web.hasArg("page") || web.hasArg("mode")) { flushForceAll = true; partsStale = true; render(); }
  web.send(200, "application/json", String("{\"mode\":") + gfxMode + ",\"page\":" + (page + 1) + ",\"ms\":" + (millis() - live.t0) + ",\"frames\":" + live.n + ",\"draw_us\":" + (live.n ? live.drawSum / live.n : 0) +
    ",\"draw_max\":" + live.drawMax + ",\"flush_us\":" + (live.n ? live.flushSum / live.n : 0) + ",\"lane\":" + (int)alertsLaneActive() + ",\"over\":" + (int)partsCovered() + ",\"nodata\":" + (int)instNoData() + ",\"rot\":" + cfg.rot +
    ",\"psram\":" + ESP.getFreePsram() + ",\"free_internal\":" + heap_caps_get_free_size(MALLOC_CAP_INTERNAL) + "}");
}
// /bench?mode=&page=4|13&move=0|1&n=50: n redraws with made-up values, the same for every mode. Nothing is sent anywhere:
// the main loop waits meanwhile, and the real values are put back afterwards.
void handleBench() {
  if (!web.authenticate("fairseas", otaPw.c_str())) { web.requestAuthentication(); return; }
  int n = constrain(web.arg("n").toInt(), 1, 200), keepPage = page, keepMode = gfxMode; bool move = web.arg("move") == "1";
  benchHold = true; static Inst ki; static HistStore kh; ki = inst; kh = hs; float kv = skVar; int keepTheme = cfg.theme;
  page = constrain(web.arg("page").toInt() - 1, 0, NPAGES - 1); gfxMode = gfxModeArg();
  if (web.hasArg("theme")) cfg.theme = constrain(web.arg("theme").toInt(), 0, 2);
  for (int i = 0; i < HN; i++) hs.sog[i] = 5.5f + 1.6f * sinf(i * 0.13f) + 0.5f * sinf(i * 0.71f);
  histHead = 0; histCount = HN;
  benchOn = true; partsStale = true; toastUntil = 0; skVar = 4;
  BenchStat b; uint32_t ch0 = 0; static uint32_t all[200];
  for (int i = -3; i < n; i++) {   // three frames to settle, not counted
    float k = move ? i + 3 : 0;
    float h = fmodf(40 + k * 2.3f, 360), ro = move ? 8 * sinf(k * 0.2f) : 6.4f, pt = move ? 3 * sinf(k * 0.31f) : 2.3f;
    inst.hdgM.force(h); inst.roll.force(ro); inst.pitch.force(pt); inst.rot.force(move ? 5 * cosf(k * 0.2f) : 2); inst.sog.force(5.4f + (move ? 0.1f * ((int)k % 9) : 0));
    inst.sats.force(12); inst.lat.force(0); inst.lon.force(0); inst.lastAny = millis();
    ccH = h; ccRoll = ro; ccPitch = pt;
    if (i == 0) ch0 = stripsDone;
    render(); if (i >= 0) { b.add(rDraw, rFlush); all[i] = rDraw + rFlush; }
  }
  std::sort(all, all + n);
  uint32_t strips = stripsDone - ch0, rt = 0, len = 0;
  for (int i = 0; i < 5; i++) { uint32_t t = micros(); len = encodeRle(cv->getFramebuffer()); rt += micros() - t; }
  if (web.arg("pic") == "1") sendScreenRle(cv->getFramebuffer());   // the picture instead of the times
  else web.send(200, "application/json", String("{\"mode\":") + gfxMode + ",\"page\":" + (page + 1) + ",\"move\":" + (int)move + ",\"n\":" + n + ",\"draw_us\":" + (b.drawSum / b.n) + ",\"draw_max\":" + b.drawMax +
    ",\"flush_us\":" + (b.flushSum / b.n) + ",\"flush_max\":" + b.flushMax + ",\"strips\":" + String((float)strips / n, 1) + ",\"min_us\":" + all[0] + ",\"p50_us\":" + all[n / 2] + ",\"p95_us\":" + all[n * 95 / 100] + ",\"p_max_us\":" + all[n - 1] + ",\"rle_us\":" + (rt / 5) + ",\"rle_bytes\":" + len + ",\"free_internal\":" + heap_caps_get_free_size(MALLOC_CAP_INTERNAL) + "}");
  benchOn = false; inst = ki; benchHold = false; hs = kh; skVar = kv; cfg.theme = keepTheme; page = keepPage; gfxMode = keepMode;
  flushForceAll = true; partsStale = true; render();
}

// /shot?page=&theme=&nodata=1: the same moment drawn twice, old drawing then smooth (mode 4), as two packed pictures:
// [length, 4 bytes][picture][length][picture]. Nothing changes between them: the main loop waits meanwhile.
// nodata=1 draws the instrument screens as if nothing had arrived; alert=1..4 adds made-up alerts (marked SIM, only
// drawn, then forgotten). rode=N[&depth=M] draws the Anchor alarm pop-up as at anchor (ask=1: right after the drop) with N m of rode just set and M m of
// water (item 390): only drawn, no anchor is set or sent. Otherwise saver, alerts and toasts are left out.
void handleShot() {
  if (!web.authenticate("fairseas", otaPw.c_str())) { web.requestAuthentication(); return; }
  int keepPage = page, keepMode = gfxMode, keepTheme = cfg.theme; bool nd = web.arg("nodata") == "1";
  static Inst ki; static EngData ke[2]; ki = inst; ke[0] = eng[0]; ke[1] = eng[1];
  if (web.hasArg("page")) page = constrain(web.arg("page").toInt() - 1, 0, NPAGES - 1);
  if (web.hasArg("theme")) cfg.theme = constrain(web.arg("theme").toInt(), 0, 2);
  bool keepHold = benchHold; benchHold = true; benchOn = true; toastUntil = 0;   // live data waits until both are drawn
  if (nd) { inst = Inst(); eng[0] = EngData(); eng[1] = EngData(); }
  int al = constrain(web.arg("alert").toInt(), 0, 4); static Alert *kAL = nullptr; static AlMem *kM = nullptr; int kn = nAL, kmn = nALM;
  if (!kAL) { kAL = (Alert *)ps_malloc(NAL * sizeof(Alert)); kM = (AlMem *)ps_malloc(NALM * sizeof(AlMem)); }   // in PSRAM: internal RAM is for Wi-Fi
  if (!kAL || !kM) al = 0;   // alert=1 watch, 2 alarm, 3 emergency, 4 all three
  if (al) { memcpy(kAL, AL, NAL * sizeof(Alert)); memcpy(kM, ALM, NALM * sizeof(AlMem)); nAL = 0; shotAlerts = true;
    for (int l = (al == 4 ? 1 : al); l <= (al == 4 ? 3 : al); l++) {   // made-up, marked SIM; only drawn, never sent or sounded
      Alert &t = AL[nAL++]; memset(&t, 0, sizeof t); snprintf(t.key, sizeof t.key, "test.preview%d", l); t.src = AS_SK; t.emu = true; t.since = t.seen = millis();
      t.lvl = l == 1 ? AL_WATCH : l == 2 ? AL_ALARM : AL_EMERG;
      strlcpy(t.title, l == 3 ? "Test emergency" : l == 2 ? "Test alarm: bilge high" : "Test watch: battery low", sizeof t.title);
      strlcpy(t.cause, "Drawing test", sizeof t.cause); strlcpy(t.big, l == 2 ? "12 cm" : "11.9 V", sizeof t.big);
      strlcpy(t.detail, "preview only, nothing sent", sizeof t.detail); strlcpy(t.act1, "Nothing to do", sizeof t.act1); } }
  float rode = constrain(web.arg("rode").toFloat(), 0.0f, 100.0f), kRad = anPopRad; int kOn = cfg.anchorOn, kAhead = anPopAhead, kHu = cfg.hu; bool kPop = anPop, kAsk = anAsk; float kAx = ax.depth;
  if (rode > 0) {
    page = P_ANCHOR; cfg.anchorOn = 1; cfg.hu = 0; anPop = true; anAsk = web.arg("ask") == "1"; anPopAhead = lroundf(rode);
    ax.depth = NAN; inst.depth.force(web.hasArg("depth") ? web.arg("depth").toFloat() : NAN); inst.depth.demo = true;
    float z = anchorAlarmAt(rode); if (!isnan(z)) anPopRad = z;
  }
  uint8_t *a = nullptr; uint32_t la = 0, lb = 0;
  for (int m = 0; m < 2; m++) {
    gfxMode = m ? GFX_PARTS : GFX_OLD; flushForceAll = true; partsStale = true; render();
    uint32_t n = encodeRle(cv->getFramebuffer());
    if (!m) { la = n; a = n ? (uint8_t *)ps_malloc(n) : nullptr; if (a) memcpy(a, rleBuf, n); } else lb = n;
  }
  if (rode > 0) { cfg.anchorOn = kOn; cfg.hu = kHu; anPop = kPop; anAsk = kAsk; anPopAhead = kAhead; anPopRad = kRad; ax.depth = kAx; inst = ki; }
  if (nd) { inst = ki; eng[0] = ke[0]; eng[1] = ke[1]; }
  if (al) { memcpy(AL, kAL, NAL * sizeof(Alert)); nAL = kn; memcpy(ALM, kM, NALM * sizeof(AlMem)); nALM = kmn; shotAlerts = false; }   // as if it never was
  benchOn = false; benchHold = keepHold; cfg.theme = keepTheme; page = keepPage; gfxMode = keepMode;
  if (!a || !lb) { free(a); web.send(500, "text/plain", "No memory\n"); flushForceAll = true; partsStale = true; render(); return; }
  web.sendHeader("Cache-Control", "no-store"); web.setContentLength(8 + la + lb); web.send(200, "application/octet-stream", "");
  WiFiClient c = web.client();
  auto put = [&](const uint8_t *p, uint32_t n) { for (uint32_t o = 0; o < n && c.connected(); ) { size_t k = c.write(p + o, min((uint32_t)9600, n - o)); if (!k) break; o += k; } };
  put((const uint8_t *)&la, 4); put(a, la); put((const uint8_t *)&lb, 4); put(rleBuf, lb);
  free(a); flushForceAll = true; partsStale = true; render();
}

// Big lists live in the external memory (PSRAM): internal RAM is kept for Wi-Fi and the secure weather download.
// The ESP32 package doesn't allow fixed variables there, so they are made here, first thing in setup().
void allocLists() {
  AL = psNew<Alert>(NAL); ALM = psNew<AlMem>(NALM); skNotes = psNew<Alert>(SK_NOTES); MSG = psNew<Msg>(NMSG);
  anTrkLa = psNew<double>(AN_TRK); anTrkLo = psNew<double>(AN_TRK);
  spc.px = psNew<float>(SP_CAP); spc.py = psNew<float>(SP_CAP); spc.bx = psNew<float>(SP_BUF); spc.by = psNew<float>(SP_BUF); spc.bd = psNew<float>(SP_BUF); spc.bs = psNew<float>(SP_BUF);
  gu.T = psNew<float>(GU_R * GU_D); gu.w = psNew<float>(GU_CELLS);
}

// ---------------------------------------------------------------- the sideways slider (items 377, 378, 25 Dec 2026)
// The number stays in the middle and the scale moves with the finger: left = more, right = less (item 380), from anywhere on it.
// Values are whole steps (n); px = pixels per step, tick = steps per mark, major = steps per long mark.
// Used by the Anchor alarm (Zone, Rode), the Shallow alarm and the brightness (Settings, and holding any screen).
TapeLook tapeLook(uint32_t col, bool on) { return TapeLook{0x18243a, on ? col : 0x33415c, on ? (uint32_t)TXT : (uint32_t)MUT, on ? col : (uint32_t)MUT, 0x8ea3b8, 0x4a5a75}; }
void tapeDraw(const TapeBox &b, const TapeLook &k, const String &label, const String &val, bool scale, int n, int lo, int hi, int px, int tick, int major) {
  cv->fillRoundRect(b.x, b.y, b.w, b.h, 12, C(k.edge)); cv->fillRoundRect(b.x + 2, b.y + 2, b.w - 4, b.h - 4, 10, C(k.bg));
  int cx = b.x + b.w / 2, by = b.y + b.h - 4;
  if (scale) {
    int side = (b.w / 2 - 12) / px, a = max(lo, n - side), z = min(hi, n + side);
    for (int i = a; i <= z; i++) {
      if (i % tick) continue;
      bool m = i % major == 0; int x = cx + (i - n) * px, h = m ? 13 : 7;   // higher values to the right
      cv->fillRect(x - 1, by - h, 2, h, C(m ? k.major : k.minor));
    }
    tri(cx - 7, by - 9, cx + 7, by - 9, cx, by + 1, k.num);
  }
  txt(F_SUB, k.ink, b.x + 14, b.y + 34, label);
  txt(u8g2_font_logisoso42_tf, k.num, cx, b.y + 50, val, 1);
}
// the step the finger is at now. The same number back = nothing changed.
int tapeDrag(int cur, int lo, int hi, int px) {
  static uint32_t key = 0; static float from = 0;   // one touch: the step it started on
  if (!T.down) return cur;
  if (key != T.t0) { key = T.t0; from = cur; }
  float d = (float)(T.sx - T.lx) / px, r = from + d;   // left = more: the scale moves with the finger
  if (r < lo) { from = lo - d; r = lo; } else if (r > hi) { from = hi - d; r = hi; }   // at an end: turning back works at once
  return fabsf(r - cur) < 0.6f ? cur : constrain((int)lroundf(r), lo, hi);   // a little slack: no flicker between two steps
}
// redraw while sliding, at most 20x a second, and always the last value
void tapeRender(bool changed) {
  static bool dirty = false; static uint32_t last = 0;
  if (changed) dirty = true;
  if (dirty && (!T.down || millis() - last > 50)) { dirty = false; render(); last = millis(); }
}
