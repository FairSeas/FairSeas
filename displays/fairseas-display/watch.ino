// ===================================================================================
//  Anchor watch: the ANCHOR screen (Monitor role) and the anchor alarm.
//  Hold the anchor icon about 1 s: drop the anchor at the bow (the GPS position, and from there ahead to the bow when a
//  heading is known), or raise it. Then "How much rode is out?": the rode sets the alarm distance and never moves the
//  mark (20 Dec 2026). Tap the plot: pop-up with the zone and the rode (sliders). The anchor state is
//  saved, so it survives a restart, and shared with the other displays (sync.ino).
//  Boats close by come from the Pi (sync.ino): drawn on the plot, the closing one with its distance.
//  Alarm: the boat more than the radius from the anchor for 5 s in a row; it clears after 10 s back inside.
//  It covers any screen on displays with the Monitor role; "Mute 2 min" hides it for 2 minutes (it comes back while
//  the boat is still outside). GPS comes from NMEA RMC/GLL on UDP 1456 (at home: nmea-emulator.ps1 -Anchor [-Drag 20]).
//  (File named watch.ino so it comes after instruments.ino, whose fonts and helpers it uses.)
// ===================================================================================

const int AN_TRK = 360;                                     // track: one point every 10 s, last hour
const uint32_t AN_OUT_MS = 5000, AN_IN_MS = 10000, AN_MUTE = 120000, AN_GPS_MAX = 10000;
double *anTrkLa = nullptr, *anTrkLo = nullptr;   // track (AN_TRK, external memory: allocLists)
int anTrkHead = 0, anTrkN = 0;
bool anAlarm = false; uint32_t anOutSince = 0, anInSince = 0, anMuteUntil = 0, anAlarmAt = 0; time_t anAlarmClock = 0;
// GPS lost while the anchor is down (item 63): gpsOk() goes false after 10 s without a fix; 5 s more -> alarm.
// Clears as soon as the GPS is back. Shares the anchor alarm's mute.
const uint32_t AN_NOGPS_MS = 5000;
bool anGpsLost = false; uint32_t anNoGpsSince = 0;
bool anPop = false; float anPopRad = 40; int anPopAhead = 0; uint32_t anPopAt = 0;
float anDist = NAN, anBrg = NAN;                            // boat -> anchor, metres / degrees true

void anchorTrackReset() { anTrkHead = anTrkN = 0; }
// "Adjust anchor location" (item 303): the sums are in anchor_spot.h, the rest in spotPoll() below
SpotCalc spc; bool spOn = false; double spLa = 0, spLo = 0, spLa0 = 0, spLo0 = 0; float spR = 0;   // spOn: a spot waits for Move / Keep
uint32_t spT0 = 0, spNext = 0; SpotWhy spWhy = SW_NONE; int spAns = 0;   // spAns: how the last one ended, 0 withdrawn, 2 kept, 3 moved
const uint32_t SPOT_C = 0xb58cff;   // the suggested spot's own colour
// "Adjust anchor" in the pop-up (items 374, 375): a best guess at any time (anchor_guess.h), moved by hand, then Move or Keep
SpotGuess gu; const int GU_KEEP = 48; GuessObs guOb[GU_KEEP + 1]; int guN = 0, guCnt = 0; float guE = 0, guNo = 0, guHs = 0, guHc = 0; uint32_t guT = 0, guLast = 0;
bool adjOn = false, adjWait = false, adjHand = false, adjDrag = false; double adjLa = 0, adjLo = 0; int adjKind = 0;   // kind: 0 nothing to go on, 1 rough, 2 best guess, 3 good fit
uint32_t adjAt = 0, adjMs = 0; float adjRng = 0, adjK = 1, adjRot = 0, adjPx = 0, adjPy = 0, adjX0 = 0, adjY0 = 0; int adjCy = 190;   // as last drawn

void anchorAlarmClear() { anAlarm = false; anOutSince = anInSince = 0; anGpsLost = false; anNoGpsSince = 0; }
bool anAsk = false; float anLastRode = 24.384f;   // anAsk: the pop-up as it opens right after a drop (item 391: one pop-up instead of two)
void anchorPopClose() { anPop = anAsk = false; }
// Chain as a straight, tight line from the anchor up to the bow: the farthest the boat can get. Same sums as the plugin
// on the Pi (geometry.js). Depth from the waterline; without any depth the water counts as 0 m: the longest reach
// (item 389: the plain "depth" is below the keel and gave too much scope)
float waterDepth() {
  if (inst.depth.demo) return inst.depth.v;   // pictures with made-up values
  auto now = [](const NV &n) { return n.ok() ? n.v : NAN; };
  return depthFromSurface(now(inst.depSurf), now(inst.depTrans), now(inst.depth), skS2T, skT2K, skDraft);
}
float anchorDepth() { return axOk(10000) && !isnan(ax.depth) ? ax.depth : waterDepth(); }
bool draftMissing() { return isnan(anchorDepth()) && inst.depth.ok(); }   // a depth, but only below the keel, and no draft
float anchorReach(float rode) {   // GPS to anchor; NAN = the rode can't reach the bottom
  float d = anchorDepth(), h = (isnan(d) ? 0 : d) + cfg.aBow;
  return rode > h ? sqrtf(rode * rode - h * h) + cfg.aGps : NAN;
}
// The zone is the rode + 20%, and never less than 5 m beyond the farthest the boat can get (item 390, 26 Dec 2026; it was the reach + the margin set on the Pi). NAN = the rode can't reach the bottom
const float AN_ZONE_K = 1.2f, AN_ZONE_MIN = 5.0f;
float anchorAlarmAt(float rode) { float r = anchorReach(rode); return isnan(r) ? NAN : constrain(roundf(max(rode * AN_ZONE_K, r + AN_ZONE_MIN)), 10.0f, 150.0f); }
bool boatAlarmOn() { return cfg.anchorOn && ax.alNo && axOk(20000); }
String dir8(float b) { const char *P8[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"}; return P8[(int)lroundf(fmodf(b + 360, 360) / 45) % 8]; }
bool gpsOk() { return inst.lat.ok(AN_GPS_MAX) && inst.lon.ok(AN_GPS_MAX); }

// the anchor itself (cfg.aAhead is now only the last rode length entered in the pop-up; the rode and the track
// centre move aLat / aLon directly)
void anchorPos(double &la, double &lo) { la = cfg.aLat; lo = cfg.aLon; }
// a point m metres from (la, lo) towards bearing b (degrees true)
void offsetPos(double la, double lo, float m, float b, double &ola, double &olo) {
  double h = b * DEG_TO_RAD;
  ola = la + m * cos(h) / 110540.0; olo = lo + m * sin(h) / (111320.0 * cos(la * DEG_TO_RAD));
}
void anchorMoveTo(double la, double lo) {
  double oLa, oLo; anchorPos(oLa, oLo);
  cfg.aLat = la; cfg.aLon = lo; anchorAlarmClear(); spOff(); saveConfig();
  Serial.printf("Anchor moved %.0f m\n", hypot((la - oLa) * 110540.0, (lo - oLo) * 111320.0 * cos(la * DEG_TO_RAD)));
}
const int AN_SHOW = 180;   // track drawn: last 30 min
int anTrkRecent() { return min(anTrkN, AN_SHOW); }
// the rode out (pop-ups, /setup?rode=N): it sets the alarm distance, the mark stays where the anchor went down
bool anchorSetRode(float m) {
  if (!cfg.anchorOn) return false;
  m = constrain(m, 0.0f, 100.6f); float r = anchorAlarmAt(m);
  if (m > 0 && cfg.aFrom) { if (isnan(r)) return false; cfg.aRad = r; }
  cfg.aRode = m; cfg.aAhead = min(100, (int)lroundf(m)); if (m > 0) anLastRode = m;
  Serial.printf("Rode %.1f m, alarm at %.0f m\n", cfg.aRode, cfg.aRad); saveConfig(); return true;
}
// the pop-ups step the rode by 5 in the shown unit (m or ft)
float rodeUnitToM(int u) { return cfg.hu ? u / 3.28084f : (float)u; }
int rodeMToUnit(float m) { return 5 * (int)lroundf(hgtV(m) / 5); }
// position relative to the anchor in metres (x east, y north)
void anchorXY(double la, double lo, float &x, float &y) {
  double aLa, aLo; anchorPos(aLa, aLo);
  y = (la - aLa) * 110540.0; x = (lo - aLo) * 111320.0 * cos(aLa * DEG_TO_RAD);
}
float bestHeading() {   // heading for the drop: compass, else course over ground while moving
  if (inst.hdg.ok()) return inst.hdg.v;
  if (inst.cog.ok() && inst.sog.ok() && inst.sog.v > 0.5f) return inst.cog.v;
  return NAN;
}

// from loop(): distance, track, alarm
// ---------------------------------------------------------------- current (ANCHOR screen arrow)
// Water over ground = (SOG, COG) minus (STW along the heading), one sample a second, averaged as a vector over a minute.
// At anchor the boat hardly moves, so this is about the water passing the hull, bow to stern. A paddle wheel only reads
// the flow along the hull, so a current from the side reads low: this is a lower estimate.
const int CUR_N = 60;
float curE[CUR_N], curN[CUR_N], curOff[CUR_N]; int curHead = 0, curCnt = 0;
void currentSample() {
  static uint32_t last = 0; if (millis() - last < 1000) return; last = millis();
  if (!inst.stw.ok() || !inst.hdg.ok()) { curCnt = 0; return; }   // no flow or no heading: start again
  float h = inst.hdg.v * DEG_TO_RAD, sog = inst.sog.ok() ? inst.sog.v : 0, cog = inst.cog.ok() ? inst.cog.v * DEG_TO_RAD : 0;
  curE[curHead] = sog * sinf(cog) - inst.stw.v * sinf(h);
  curN[curHead] = sog * cosf(cog) - inst.stw.v * cosf(h);
  float twd = twdNow();   // how far the bow is off the wind (0 = head to wind)
  curOff[curHead] = isnan(twd) ? NAN : fabsf(fmodf(inst.hdg.v - twd + 540, 360) - 180);
  curHead = (curHead + 1) % CUR_N; if (curCnt < CUR_N) curCnt++;
}
// true when a current of 0.3 kn or more, over the last minute, is what holds the boat (bow more than 30 deg off the wind)
bool currentHolds(float &setT, float &drift) {
  if (curCnt < CUR_N) return false;
  float se = 0, sn = 0, so = 0; int no = 0;
  for (int i = 0; i < CUR_N; i++) { se += curE[i]; sn += curN[i]; if (!isnan(curOff[i])) { so += curOff[i]; no++; } }
  se /= CUR_N; sn /= CUR_N; drift = hypotf(se, sn); setT = fmodf(atan2f(se, sn) * RAD_TO_DEG + 360, 360);
  return drift >= 0.3f && no > CUR_N / 2 && so / no > 30;
}

void anchorUpdate() {
  static uint32_t lastTrk = 0, lastRun = 0;
  if (millis() - lastRun < 250) return;
  lastRun = millis();
  currentSample();
  // track: one point every 10 s whenever there is GPS, also under way (2 Dec 2026: the ANCHOR screen shows the sailing
  // track when no anchor is down); dropping the anchor starts it afresh (the swing track and Auto use it)
  if (gpsOk() && (millis() - lastTrk >= 10000 || !anTrkN)) {
    lastTrk = millis();
    anTrkLa[anTrkHead] = gpsLa; anTrkLo[anTrkHead] = gpsLo;
    anTrkHead = (anTrkHead + 1) % AN_TRK; if (anTrkN < AN_TRK) anTrkN++;
  }
  anchorPiCheck();
  if (!cfg.anchorOn) { anDist = anBrg = NAN; if (anAlarm) anchorAlarmClear(); return; }
  if (!gpsOk()) {   // no GPS: keep the drag alarm as it is, and raise the GPS-lost alarm after AN_NOGPS_MS more
    anDist = anBrg = NAN; anOutSince = anInSince = 0;
    uint32_t t = millis() | 1;
    if (!anNoGpsSince) anNoGpsSince = t;
    if (!anGpsLost && t - anNoGpsSince >= AN_NOGPS_MS) {
      anGpsLost = true; anMuteUntil = 0;
      Serial.println("ANCHOR ALARM: GPS lost while at anchor"); render();
    }
    return;
  }
  if (anGpsLost) { anGpsLost = false; Serial.println("Anchor GPS alarm cleared: GPS back"); render(); }
  anNoGpsSince = 0;
  float x, y; anchorXY(gpsLa, gpsLo, x, y);
  anDist = hypotf(x, y); anBrg = fmodf(atan2f(-x, -y) * RAD_TO_DEG + 360, 360);   // from the boat to the anchor
  uint32_t now = millis(); if (!now) now = 1;
  if (anDist > cfg.aRad) {
    anInSince = 0; if (!anOutSince) anOutSince = now;
    if (!anAlarm && now - anOutSince >= AN_OUT_MS) {
      anAlarm = true; anAlarmAt = now; anAlarmClock = time(nullptr); anMuteUntil = 0;
      Serial.printf("ANCHOR ALARM: %.0f m from the anchor (limit %.0f m)\n", anDist, cfg.aRad);
      render();
    }
  } else {
    anOutSince = 0; if (!anInSince) anInSince = now;
    if (anAlarm && now - anInSince >= AN_IN_MS) { anAlarm = false; Serial.println("Anchor alarm cleared: back inside"); render(); }
  }
  spotPoll();   // where the anchor really is, from the swing
}
// ---- Adjust anchor location (item 303, 22 Dec 2026): the track of this anchoring shows where the anchor really is.
// The mark never moves by itself: the spot is shown on the ANCHOR screen and waits for Move or Keep. New ones only from
// 07:00 to 23:00, so in the evening rather than in the middle of the night; never while the drag alarm is on. One that
// waits is taken back when the drag alarm comes on or when the later track no longer fits it.
uint32_t spotMs() { return millis(); }
int spotHour() { time_t t = time(nullptr); if (t < 1700000000) return -1; struct tm lt; localtime_r(&t, &lt); return lt.tm_hour; }   // -1 = clock not set yet
void spOff() { if (spOn) { spOn = false; spAns = 0; Serial.println("Anchor spot: suggestion taken back"); } }
void spotReset() { adjOff(); guN = guCnt = 0; guT = 0; spOff(); spc.reset(); spT0 = 0; spWhy = SW_NONE; cfg.aSpot = 0; }   // a new anchoring
void spotRel(double la, double lo, float &x, float &y) { y = (la - spLa0) * 110540.0; x = (lo - spLo0) * 111320.0 * cos(spLa0 * DEG_TO_RAD); }
float spotReach() { return cfg.aRad - cfg.aMarg; }
void spotJudge() {
  float x, y; if (spOn) { spotRel(spLa, spLo, x, y); if (!spc.still(x, y, spR, spotReach())) { spOff(); render(); } return; }
  spotRel(cfg.aLat, cfg.aLon, x, y); spWhy = spc.judge(x, y, spotReach()); int h = spotHour();
  Serial.printf("Anchor spot: %d points, %.0f deg, misfit %.1f m, radius %.0f m, verdict %d\n", spc.f.n, spc.f.deg, spc.f.off, spc.f.r, (int)spWhy);
  if (spWhy != SW_OK || cfg.aSpot || anDragOn() || anNoGpsOn() || h < SP_FROM || h >= SP_TO || spotMs() - spT0 < SP_MIN) return;
  spLa = spLa0 + spc.f.y / 110540.0; spLo = spLo0 + spc.f.x / (111320.0 * cos(spLa0 * DEG_TO_RAD)); spR = spc.f.r; spOn = true;
  syncSendSpot(1, spLa, spLo, spR, cfg.aLat, cfg.aLon); Serial.println("Anchor spot: suggested"); render();
}
void spotPoll() {   // from anchorUpdate(), with the anchor down and a GPS position
  if (!spc.bs || !wantsMonitor()) return;
  uint32_t now = spotMs();
  if (!spT0) { spT0 = now | 1; spNext = spT0 + SP_EVERY; spLa0 = gpsLa; spLo0 = gpsLo; }
  float x, y; spotRel(gpsLa, gpsLo, x, y); spc.add(x, y);
  if (anDragOn()) { if (spOn) { spOff(); render(); } spc.run = 0; }
  if (!spc.busy && (int32_t)(now - spNext) >= 0) { spNext += SP_EVERY; if (!cfg.aSpot && !spc.start()) spWhy = SW_SWING; }
  if (spc.step(40)) spotJudge();   // about 8 ms of work a time, a fit takes some 12 s
  guSample(now);
}
// at 22:00 with nothing suggested: say that the mark couldn't be checked, silently
bool spotUnsure() { return cfg.anchorOn && !spOn && !cfg.aSpot && spT0 && spotMs() - spT0 >= SP_MIN && spotHour() == SP_TO - 1 && (spWhy == SW_SWING || spWhy == SW_ROUGH) && !anDragOn(); }
void spotAnswer(bool move) {
  if (!spOn) return;
  double la = spLa, lo = spLo, mLa = cfg.aLat, mLo = cfg.aLon;
  if (move) {
    if (anDragOn() || !gpsOk()) return;
    float a, b, x, y; anchorXY(gpsLa, gpsLo, a, b); anchorXY(la, lo, x, y);
    if (hypotf(a - x, b - y) > cfg.aRad) { toast("The boat is outside that circle"); return; }
  }
  spOn = false; spAns = move ? 3 : 2; cfg.aSpot = 1;
  if (move) anchorMoveTo(la, lo); else saveConfig();
  syncSendSpot(spAns, la, lo, spR, mLa, mLo); Serial.printf("Anchor spot: %s\n", move ? "moved" : "kept"); render();
}
void spotFromSync(int st, double la, double lo, float r, double mLa, double mLo) {   // suggested or answered on another display
  if (!cfg.anchorOn) return;
  if (st == 1) {
    if (spOn || cfg.aSpot || anDragOn() || !wantsMonitor() || fabs(mLa - cfg.aLat) > 1e-6 || fabs(mLo - cfg.aLon) > 1e-6) return;
    spLa = la; spLo = lo; spR = r; spOn = true; render();
  } else if ((st == 2 || st == 3) && !cfg.aSpot) { if (spOn) { spOn = false; spAns = st; } cfg.aSpot = 1; saveConfig(); render(); }
}
String spotText() { return !cfg.anchorOn ? "off" : spOn ? "suggested" : cfg.aSpot ? "answered" : spWhy == SW_SWING ? "too little swing" : spWhy == SW_ROUGH ? "no clear circle" : spWhy == SW_LONG ? "circle too large" : spWhy == SW_NEAR ? "mark is right" : spWhy == SW_OK ? "waits" : "no fit yet"; }
// ---- Adjust (items 374, 375, 25 Dec 2026): the button in the Anchor alarm pop-up. Always gives a purple circle: a best guess from the
// swing, the rode and the bow, or the mark itself when there is nothing to go on. It can be dragged. The
// mark in use, and its alarm, stay as they are until Move. Not during any alarm; closes by itself after a minute.
// Which way the anchor lies: the heading, as 10-minute averages, with wind from ahead (6 kts, within 15 deg of the bow).
// Never the wind direction alone: a wind sensor turns with the boat, so without a compass it can't tell.
void guSample(uint32_t now) {
  if (now - guLast < 10000) return; guLast = now;
  if (!guT) guT = now | 1;
  float a = NAN, s = NAN, h = NAN; if (!trueWind(a, s) && inst.awa.ok() && inst.aws.ok()) { a = inst.awa.v; s = inst.aws.v; }   // at anchor apparent ~ true
  if (inst.hdg.ok() && !isnan(a) && s >= 5.8f && fabsf(fmodf(a + 900, 360) - 180) <= 15) h = inst.hdg.v;
  if (inst.sog.ok() && inst.sog.v > 2) h = NAN;   // under way: not lying to the anchor
  if (!isnan(h)) {
    if (!guCnt) guE = guNo = guHs = guHc = 0;
    float x, y; spotRel(gpsLa, gpsLo, x, y); guE += x; guNo += y; guHs += sinf(h * DEG_TO_RAD); guHc += cosf(h * DEG_TO_RAD); guCnt++;
  }
  if (now - guT < 600000UL) return;
  guT = now | 1; if (guCnt >= 12) { if (guN >= GU_KEEP) { int k = 0; for (int i = 0; i < guN; i += 2) guOb[k++] = guOb[i]; guN = k; } guOb[guN++] = guObs(); }
  guCnt = 0;
}
GuessObs guObs() { return GuessObs{guE / guCnt, guNo / guCnt, atan2f(guHs, guHc) * 57.29578f, guCnt < 12 ? 20.0f : 12.0f}; }
bool adjCan() { return cfg.anchorOn && page == P_ANCHOR && !settingsModal() && gpsOk() && !anDragOn() && !anAlarm && !anNoGpsOn() && !alAnyAlarm(); }
void adjOff() { adjOn = adjWait = adjHand = adjDrag = false; gu.busy = false; }
void adjStart() {
  if (!cfg.anchorOn) { toast("Drop the anchor first"); return; }
  if (adjOn || adjWait) return;
  if (!adjCan() || !gu.w || !gu.T || !spT0 || !spc.n) { toast(gpsOk() ? "Not possible now" : "No GPS position"); return; }
  int n = guN; if (guCnt >= (guN ? 6 : 3)) guOb[n++] = guObs();   // the last minutes count too (one spare place)
  float x, y, r = cfg.aRode > 0 ? anchorReach(cfg.aRode) : NAN; if (isnan(r)) r = spotReach();
  spotRel(gpsLa, gpsLo, x, y); gu.start(spc.px, spc.py, spc.n, x, y, guOb, n, r);
  anPop = anAsk = false; adjWait = true; adjAt = adjMs = millis(); render();
}
void adjShow() {   // the guess is ready
  adjWait = false; adjMs = millis() - adjMs; if (!adjCan()) { render(); return; }
  adjKind = !gu.no && gu.conf < 0.6f ? 0 : gu.no && gu.conf >= 0.7f ? 3 : gu.conf >= 0.3f ? 2 : 1;   // without a direction a weak guess is often on the wrong side
  if (!adjKind) anchorPos(adjLa, adjLo);
  else { adjLa = spLa0 + gu.y / 110540.0; adjLo = spLo0 + gu.x / (111320.0 * cos(spLa0 * DEG_TO_RAD)); }
  adjOpen(); Serial.printf("Anchor adjust: %s\n", adjText().c_str()); render();
}
float adjDist() { float x, y; anchorXY(adjLa, adjLo, x, y); return hypotf(x, y); }
void adjOpen() { adjOn = true; adjHand = adjDrag = false; adjAt = millis(); adjRng = max(cfg.aRad, adjDist() * 1.1f); }   // zoomed out when it lies outside the circle
// 0 = fine, 1 = part of the track would be outside the new circle, 2 = the boat itself
int adjOut() {
  float gx, gy, x, y; anchorXY(adjLa, adjLo, gx, gy); anchorXY(gpsLa, gpsLo, x, y); if (hypotf(x - gx, y - gy) > cfg.aRad) return 2;
  spotRel(adjLa, adjLo, x, y); int n = 0; for (int i = 0; i < spc.n; i++) if (hypotf(spc.px[i] - x, spc.py[i] - y) > cfg.aRad && ++n > 1) return 1;   // one alone: a GPS jump
  return 0;
}
void adjAnswer(bool move) {
  if (!adjOn) return;
  if (move) {
    if (!adjCan()) { toast("Not possible now"); return; }
    if (adjOut() == 2) { toast("The boat is outside that circle"); adjAt = millis(); return; }
    double mLa = cfg.aLat, mLo = cfg.aLon; bool sp = spOn;   // a suggestion waiting on the displays is answered with it
    adjOff(); spOn = false; if (sp) { spAns = 3; cfg.aSpot = 1; }
    anchorMoveTo(adjLa, adjLo); if (sp) syncSendSpot(3, adjLa, adjLo, spR, mLa, mLo);
    Serial.println("Anchor adjust: moved"); toast("Anchor mark moved");
  } else { adjOff(); if (spOn) spotAnswer(false); }
  render();
}
// from loop(), every time round: dragging the purple anchor, and closing. Returns the gesture that is left for the others
int adjTouch(int g) {
  if ((adjOn || adjWait) && (!adjCan() || (adjOn && !T.down && millis() - adjAt > 60000UL))) { adjOff(); render(); return g; }
  if (adjWait && gu.step(40)) adjShow();   // about a second for all of it
  if (adjWait && millis() - adjAt > 20000UL) { adjOff(); toast("Not possible now"); return g; }
  bool see = page == P_ANCHOR && (adjOn || (spOn && adjCan())) && !anPop && !anAsk;
  if (!see) return g;
  if (T.down && !adjDrag && T.sy < 330 && hypotf(T.sx - adjPx, T.sy - adjPy) < 38 && hypotf(T.lx - T.sx, T.ly - T.sy) > 6) {
    if (!adjOn) { adjLa = spLa; adjLo = spLo; adjKind = 3; adjOpen(); render(); }   // the automatic suggestion can be moved too
    adjDrag = true; adjX0 = adjPx; adjY0 = adjPy;
  }
  if (adjDrag) {
    static uint32_t last = 0; adjAt = millis();
    if (!T.down || millis() - last > 70) {
      float px = constrain(adjX0 + T.lx - T.sx, 24.0f, 456.0f), py = constrain(adjY0 + T.ly - T.sy, 56.0f, 318.0f);
      float x = (px - 240) / adjK, y = (adjCy - py) / adjK, d = hypotf(x, y); if (d > adjRng) { x *= adjRng / d; y *= adjRng / d; }
      float c = cosf(adjRot * DEG_TO_RAD), s = sinf(adjRot * DEG_TO_RAD); double la, lo; anchorPos(la, lo);
      double nLa = la + (y * c - x * s) / 110540.0, nLo = lo + (x * c + y * s) / (111320.0 * cos(la * DEG_TO_RAD));
      if (nLa != adjLa || nLo != adjLo) { adjLa = nLa; adjLo = nLo; adjHand = true; last = millis(); render(); }
    }
    if (!T.down) adjDrag = false;
    return 0;
  }
  if (!adjOn) return g;
  if (T.down) adjAt = millis();
  return g == 3 || (g == 4 && anchorHoldTarget(T.sx, T.sy)) ? g : 0;   // taps, and raising the anchor
}
String adjText() {
  if (adjWait) return "working";
  if (!adjOn) return "off";
  String s = adjHand ? "by hand" : adjKind == 3 ? "good fit" : adjKind == 2 ? "best guess" : adjKind == 1 ? "rough guess" : "no guess";
  s += ", chance " + String(gu.conf, 2) + ", " + String(adjDist(), 0) + " m from the mark, " + String(gu.no) + " directions, " + String((unsigned)adjMs) + " ms"; return s;
}
// ---- the Pi as the main anchor watch (item 74). The heartbeat ($PFSAW, sync.ino) gives the Pi's verdict; while it
// comes (within AN_PI_ALIVE_MS) and matches this display's anchor, that verdict is what shows and sounds; otherwise
// this display's own check (anAlarm / anGpsLost, which always keeps running). No usable heartbeat for AN_PI_LOST_MS
// with the anchor down -> "Pi not responding" in the alert lane (zalerts.ino); the watch carries on here.
const uint32_t AN_PI_ALIVE_MS = 6000, AN_PI_LOST_MS = 20000;
bool anPiLost = false; uint32_t anPiOkAt = 0, anOnAt = 0;
bool anPiUsed() { return cfg.anchorOn && piAwAt && (int32_t)(millis() - piAwAt) < (int32_t)AN_PI_ALIVE_MS && piAwMatch; }
bool anDragOn() { return anPiUsed() ? piAwDrag : anAlarm; }
bool anNoGpsOn() { return anPiUsed() ? piAwNoGps : anGpsLost; }
const char *anWatchMode() { return !cfg.anchorOn ? "off" : anPiUsed() ? "pi" : anPiLost ? "local, pi lost" : "local"; }
void anchorPiAlarmRose(bool drag, bool noGps) {   // a new alarm from the Pi sounds again, like a new local one
  anMuteUntil = 0;
  Serial.printf("ANCHOR ALARM from the Pi: %s\n", drag ? "outside the circle" : "GPS lost"); render();
}
void anchorPiCheck() {
  static bool wasOn = false; static uint32_t upAt = 0, prevAt = 0;
  if (cfg.anchorOn && !wasOn) anOnAt = millis() | 1;
  wasOn = cfg.anchorOn;
  // the 20 s grace starts at this check's first run with the network up, and again after the loop was held up for
  // more than 2 s (start-up: weather / Signal K connecting): the heartbeats waiting in the UDP buffer are read just
  // after this, so a held-up loop must not count as a silent Pi
  bool stalled = prevAt && millis() - prevAt > 2000; prevAt = millis() | 1;
  if (!syncUp) upAt = 0; else if (!upAt || stalled) upAt = millis() | 1;
  if (anPiUsed()) anPiOkAt = millis() | 1;
  bool lost = false;
  if (cfg.anchorOn && !anPiUsed() && upAt) {
    uint32_t last = anOnAt;
    if ((int32_t)(upAt - last) > 0) last = upAt;
    if (anPiOkAt && (int32_t)(anPiOkAt - last) > 0) last = anPiOkAt;
    lost = (int32_t)(millis() - last) >= (int32_t)AN_PI_LOST_MS;   // signed: "| 1" can put last 1 ms ahead of now
  }
  if (lost != anPiLost) {
    anPiLost = lost;
    if (lost) Serial.printf("Anchor watch: Pi not responding, watching here (up %lus, net %lus, hb %lds ago, match %d)\n",
                            (unsigned long)(millis() / 1000), (unsigned long)((millis() - upAt) / 1000),
                            piAwAt ? (long)((millis() - piAwAt) / 1000) : -1L, (int)piAwMatch);
    else Serial.println("Anchor watch: Pi back");
    render();
  }
}
// how the boat moves now (item 78): from the track point ~2 min back to the GPS position now. false = no fix / no track
bool anchorDrift(float &kn, float &brg) {
  if (!gpsOk() || anTrkN < 4) return false;
  int back = min(anTrkN, 12);   // 12 points = 2 minutes (one every 10 s)
  int i = (anTrkHead - back + AN_TRK) % AN_TRK;
  double la0 = anTrkLa[i], lo0 = anTrkLo[i];
  float n = (gpsLa - la0) * 110540.0, e = (gpsLo - lo0) * 111320.0 * cos(la0 * DEG_TO_RAD);
  float secs = back * 10.0f; kn = hypotf(e, n) / secs * 1.943844f;
  brg = fmodf(atan2f(e, n) * RAD_TO_DEG + 360, 360);
  return true;
}
String anchorDriftTxt() {
  float kn, b; if (!anchorDrift(kn, b)) return gpsOk() ? String("Track starting") : String("No GPS now");
  if (kn < 0.1f) return "Not moving now";
  return String("Drifting ") + dir8(b) + ", " + String(kn, 1) + " kn";
}
bool anchorAlarmShowing() {
  return anDragOn() && wantsMonitor() && !settingsModal() && !(anMuteUntil && (int32_t)(millis() - anMuteUntil) < 0);
}

// ---------------------------------------------------------------- drawing
void anchorIcon(int cx, int cy, uint32_t col, float k) {   // ~44 px at k = ICON_K: ring, shank, stock, arms
  auto S = [&](float v) { return v * k; };
  ringW(cx, cy - lroundf(S(11)), lroundf(S(3)), 2, C(col));
  tline(cx, cy - S(8), cx, cy + S(13), 3, col);
  tline(cx - S(7), cy - S(4), cx + S(7), cy - S(4), 3, col);
  float px = 0, py = 0;
  for (int a = 115; a <= 245; a += 10) {   // the arms: an arc under the shank (polarPt: 180 = straight down)
    float x, y; polarPt(cx, cy + S(1), a, S(12), x, y);
    if (a > 115) tline(px, py, x, y, 3, col);
    px = x; py = y;
  }
  tri(cx - S(12), cy + S(1), cx - S(13), cy + S(6), cx - S(8), cy + S(4), col);   // flukes
  tri(cx + S(12), cy + S(1), cx + S(13), cy + S(6), cx + S(8), cy + S(4), col);
}
int anchorHoldTarget(int x, int y) { return (x >= 396 && y < 106) ? 1 : 0; }   // the icon and its "Hold / to engage"
bool anchorHoldShowing() { return page == P_ANCHOR && !anPop && !anAsk && T.down && !T.held && anchorHoldTarget(T.sx, T.sy) &&
                                  abs(T.lx - T.sx) < 15 && abs(T.ly - T.sy) < 15; }
String mTxt(float m) { return isnan(m) ? String("--") : String((int)lroundf(m)); }

void anchorBoat(float bx, float by, float hdg, uint32_t col) {   // boat at screen (bx, by): hull if the heading is known, else a dot
  if (isnan(hdg)) { cv->fillCircle(lroundf(bx), lroundf(by), 9, C(col)); cv->drawCircle(lroundf(bx), lroundf(by), 10, C(TXT)); return; }
  const float h[][2] = {{0, -18}, {6, -8}, {7.5f, 3}, {6, 15}, {-6, 15}, {-7.5f, 3}, {-6, -8}};
  float a = hdg * DEG_TO_RAD, c = cosf(a), s = sinf(a);
  auto P = [&](int i, float &x, float &y) { x = bx + h[i][0] * c - h[i][1] * s; y = by + h[i][0] * s + h[i][1] * c; };
  float x0, y0; P(0, x0, y0);
  for (int i = 1; i < 6; i++) { float x1, y1, x2, y2; P(i, x1, y1); P(i + 1, x2, y2); tri(x0, y0, x1, y1, x2, y2, col); }
}
void nearHull(float px, float py, float hdg, float k, uint32_t col, bool hollow) {   // another boat: k = size against the own boat's symbol
  if (isnan(hdg)) { if (hollow) cv->drawCircle(lroundf(px), lroundf(py), max(4, (int)(8 * k)), C(col)); else cv->fillCircle(lroundf(px), lroundf(py), max(4, (int)(8 * k)), C(col)); return; }
  const float h[][2] = {{0, -18}, {6, -8}, {7.5f, 3}, {6, 15}, {-6, 15}, {-7.5f, 3}, {-6, -8}};
  float a = hdg * DEG_TO_RAD, c = cosf(a) * k, s = sinf(a) * k, X[7], Y[7];
  for (int i = 0; i < 7; i++) { X[i] = px + h[i][0] * c - h[i][1] * s; Y[i] = py + h[i][0] * s + h[i][1] * c; }
  if (hollow) { for (int i = 0; i < 7; i++) tline(X[i], Y[i], X[(i + 1) % 7], Y[(i + 1) % 7], 1.5f, col); return; }
  for (int i = 1; i < 6; i++) tri(X[0], Y[0], X[i], Y[i], X[i + 1], Y[i + 1], col);
}
String radTxt(float m) { return String((int)lroundf(hgtV(m))); }   // alarm radius / distances in the depth unit (m or ft)
void drawAnchorPopup();
// Same layout as the Combined screen: the dashed alarm circle fills the 150 px ring at (240, CB_CY) with only N on it and
// the radius written on it; distance on the rode; the true wind speed beside the wind arrow; bottom row DEPTH | SCOPE |
// RODE in the POSITION digits. Normal / Day / Night
// colours like the instrument screens (swipe up / down).
// Plot orientation (the true bearing at the top of the screen). Wind-up at first: the boat normally lies downwind of the
// anchor, so in the lower half. If it drifts more than 60 deg away from straight below the anchor (current stronger than
// the wind, a wind shift), the plot turns once so the recent swing (last 5 minutes) lies straight below the anchor again;
// the wind arrow then floats round the ring. It only turns on such a drift, not with every yaw, so the track stays still.
float anRot = NAN; double anRotLa = NAN, anRotLo = NAN;
// scope = rode / (depth + bow height), since 20 Dec 2026 (was rode / depth); the bow height comes from the Pi's setup
const int AN_COL_W = 112;           // widest number in each of the three bottom columns (160 px wide), clear of the dividers
const float AN_NUM_SCALE = 0.8f / 1.15f;   // bottom-row digits as big as on POSITION (74 px; Combined: 106 px)
const float AN_SCOPE_SCALE = 0.85f; // scope a bit smaller again (its column is under the alarm circle)
const int AN_LBL_Y = CB_LBL_Y + 22; // column titles, centred, below the alarm circle (the circle ends at y 340)
const int AN_SCOPE_LBL_DY = 14;     // SCOPE title lower, clear of the circle and its "S" (which reaches y ~353); its digits are smaller
// "5:1" in the bottom-row digits (the big font has no colon: two dots); sc = rode per depth, NaN = "--"
void scopeNum(uint32_t col, int cx, float sc) {
  bool ln = alertsLaneActive();
  int y = cbNumY() + (ln ? 6 : 0);   // with the lane up: 6 px lower, under the lowered SCOPE title (still above the lane)
  if (isnan(sc)) { cbNum(col, cx, "--", AN_COL_W, AN_NUM_SCALE * AN_SCOPE_SCALE); return; }   // dashes sit low: no clash
  int n = constrain((int)floorf(sc), 1, 99);   // rounded down: never shows more scope than there is
  float k = (ln ? 0.62f : CB_NUM_K) * AN_NUM_SCALE * AN_SCOPE_SCALE; int dot = ln ? 6 : 8, gap = ln ? 5 : 7;
  int l1, w1, l2, w2; inkBoxZ(F_IXL, k, "1", l1, w1); inkBoxZ(F_IXL, k, String(n), l2, w2);
  int total = w1 + gap + dot + gap + w2;
  if (total > AN_COL_W) { float f = (float)AN_COL_W / total; k *= f; dot = max(5, (int)lroundf(dot * f)); gap = max(4, (int)lroundf(gap * f));
    inkBoxZ(F_IXL, k, "1", l1, w1); inkBoxZ(F_IXL, k, String(n), l2, w2); total = w1 + gap + dot + gap + w2; }
  // "6:1" (2 Dec 2026): rode first, as it is usually said and written
  int x0 = cx - total / 2, h = lroundf(92 * k);
  txtZoom(F_IXL, k, col, x0 + w2, y, String(n), 2);
  int dx = x0 + w2 + gap + dot / 2;
  cv->fillCircle(dx, y - h * 0.28f, dot / 2, C(col)); cv->fillCircle(dx, y - h * 0.72f, dot / 2, C(col));
  txtZoom(F_IXL, k, col, x0 + w2 + gap + dot + gap, y, "1", 3);
}
float anchorPlotRot(float twd) {
  if (!cfg.anchorOn || !gpsOk()) return isnan(twd) ? 0 : twd;
  if (!(anRotLa == cfg.aLat) || !(anRotLo == cfg.aLon)) { anRot = NAN; anRotLa = cfg.aLat; anRotLo = cfg.aLon; }   // anchor dropped / moved
  if (isnan(anRot)) anRot = isnan(twd) ? 0 : twd;
  if (adjOn) return anRot;   // the picture doesn't turn under the finger (item 374)
  float e, n; anchorXY(gpsLa, gpsLo, e, n); float d = hypotf(e, n);
  if (d < 3) return anRot;   // too close to the anchor to tell
  auto dev = [](float b, float rot) { return fmodf(b - (rot + 180) + 720 + 180, 360) - 180; };   // from straight down
  float b = atan2f(e, n) * RAD_TO_DEG;
  if (fabsf(dev(b, anRot)) <= 60) return anRot;
  float sx = e / d, sy = n / d; int nT = min(anTrkRecent(), 30);   // 30 points = 5 minutes
  for (int j = 0; j < nT; j++) {
    int i = (anTrkHead - 1 - j + AN_TRK) % AN_TRK; float x, y; anchorXY(anTrkLa[i], anTrkLo[i], x, y);
    float dd = hypotf(x, y); if (dd > 3) { sx += x / dd; sy += y / dd; }
  }
  float m = atan2f(sx, sy) * RAD_TO_DEG;
  anRot = fmodf(m + 180 + 720, 360);
  if (fabsf(dev(b, anRot)) > 60) anRot = fmodf(b + 180 + 720, 360);   // the swing is all over: just put the boat below
  Serial.printf("Anchor plot turned: boat lies %.0f deg from the anchor, top of the screen now %.0f deg\n", fmodf(b + 360, 360), anRot);
  return anRot;
}
void drawAnchorPage() {
  const int cx = 240, cy = CB_CY, R = CB_R;
  cv->fillScreen(C(th().bg));
  bool on = cfg.anchorOn, gps = gpsOk();
  // Zoom (pop-up button): the alarm circle 35% bigger, spreading left, right and off the top; it moves up so the gap
  // below it (to the top of the bottom-row digits) equals the gap at the sides. The wind arrow keeps its place.
  const int R2 = cfg.aZoom ? lroundf(R * 1.35f) : R;
  const int ay = cfg.aZoom ? (CB_NUM_Y - 106) - (240 - R2) - R2 : cy;   // anchor (circle centre) y
  // boat-down plot: wind-up at first, turned when the boat drifts out of the lower half (anchorPlotRot()); N and the wind
  // arrow float on the ring like on the Combined heading card; north-up when there is no wind data and no anchor
  float twd = twdNow(), rot = anchorPlotRot(twd), cr = cosf(rot * DEG_TO_RAD), sr = sinf(rot * DEG_TO_RAD);
  float wA = isnan(twd) ? NAN : fmodf(twd - rot + 720, 360);   // where the wind comes from on the screen
  // no anchor down (2 Dec 2026): the sailing track of the last 30 min round the boat in the middle; the circle is then a
  // range ring (50 m .. 10 nm, the smallest that holds the track) instead of the alarm radius
  const bool sail = !on && gps;
  auto XY = [&](double la, double lo, float &x, float &y) {
    float e, n;
    if (sail) { n = (la - gpsLa) * 110540.0; e = (lo - gpsLo) * 111320.0 * cos(gpsLa * DEG_TO_RAD); }
    else anchorXY(la, lo, e, n);
    x = e * cr - n * sr; y = e * sr + n * cr; };
  // the dashed alarm circle IS the ring (no compass ticks) and always keeps its size: the boat, the rode and the track
  // are drawn to its scale; anything beyond the circle is squeezed into a band just outside it (up to R + 16 px)
  float bx = NAN, by = NAN;
  if (on && gps) XY(gpsLa, gpsLo, bx, by);
  if (sail) bx = by = 0;   // the boat is the middle
  const int nTrk = anTrkRecent();   // swing / sailing track: the last 30 minutes
  float rng = cfg.aRad;   // metres the circle stands for
  if (sail) {
    // 3 Dec 2026: under way the ring is set by the speed: radius = SOG / 2 nm (30 min of sailing reaches the ring),
    // rounded up to a step, so a GPS jump can't blow up the scale; a step down only once 10 % below it (no flicker).
    // Under 1 kt (drifting, slow motoring) the old rule: the smallest step that holds the last 30 min of track.
    const float ST[] = {50, 100, 200, 500, 926, 1852, 3704, 5556, 9260, 18520};   // m, then 0.5, 1, 2, 3, 5, 10 nm
    const int NS = sizeof ST / sizeof ST[0];
    static int lastI = -1;
    float want;
    if (inst.sog.ok() && inst.sog.v >= 1.0f) want = inst.sog.v * 0.5f * 1852.0f;
    else { want = 0; for (int j = 0; j < nTrk; j++) { int i = (anTrkHead - nTrk + j + AN_TRK) % AN_TRK; float x, y; XY(anTrkLa[i], anTrkLo[i], x, y); want = max(want, hypotf(x, y)); } }
    int si = NS - 1; for (int i = 0; i < NS; i++) if (want <= ST[i]) { si = i; break; }
    if (lastI > si && lastI < NS && want > ST[si] * 0.9f) si = lastI;
    lastI = si; rng = ST[si];
  }
  // boats close by, from the Pi. One that comes closer: zoom out until it fits, as for a drag
  const int nNear = on && gps ? nearCount() : 0; bool boatFit = false;
  // drag alarm (item 78): zoom out so the anchor, the circle, the boat and its whole track fit (the alarm circle is then
  // drawn smaller inside); otherwise the circle keeps its size and anything beyond it is squeezed into a band outside
  const bool dragFit = on && anDragOn();
  if (dragFit) {
    float m = !isnan(bx) ? hypotf(bx, by) : 0;
    for (int j = 0; j < nTrk; j++) { int i = (anTrkHead - nTrk + j + AN_TRK) % AN_TRK; float x, y; XY(anTrkLa[i], anTrkLo[i], x, y); m = max(m, hypotf(x, y)); }
    if (m * 1.15f > rng) rng = m * 1.15f;
  }
  for (int i = 0; i < nNear; i++) if (nearB[i].st == 2 && boatAlarmOn()) { float x, y; XY(nearB[i].la, nearB[i].lo, x, y); float m = hypotf(x, y) * 1.1f; if (m > rng) { rng = m; boatFit = true; } }
  if (on && adjOn && adjRng > rng) { rng = adjRng; boatFit = true; }
  const float k = (float)R2 / rng;   // px per metre inside the circle
  auto SP = [&](float x, float y, float &px, float &py) {   // metres (wind-up) -> screen
    float d = hypotf(x, y), r = d * k;
    if (d > rng) r = R2 + 16.0f * (1 - expf(-(d - rng) / (0.5f * rng)));
    float f = d > 0.01f ? r / d : 0; px = cx + x * f; py = ay - y * f;
  };
  int rr = R2;
  const int ringR = dragFit || boatFit ? max(12, (int)lroundf(cfg.aRad * k)) : R2;   // the dashed alarm circle (smaller when zoomed out)
  uint32_t ringC = on ? th().alarm : th().off;
  for (int a = 0; a < 360; a += 8) { float x0, y0, x1, y1; polarPt(cx, ay, a, ringR, x0, y0); polarPt(cx, ay, a + 5, ringR, x1, y1); tline(x0, y0, x1, y1, 2.5f, ringC); }
  // drop hint: "Hold to" / "engage" under the anchor icon (3 Dec 2026, same as AUTO's wheel; nothing to raise)
  const bool hintOn = !on && gps && !instNoData();
  float nA = fmodf(360 - rot, 360);   // where north is on the screen
  // is ring letter c (0 N, 1 E, 2 S, 3 W) drawn? left out only under the title (top left), under the status icon (top
  // right) or off the screen (used by the letters below and by the wind label, item 59)
  auto cardShown = [&](int c) {
    float px, py; polarPt(cx, ay, nA + c * 90, R2, px, py);
    int x = lroundf(px), y = lroundf(py);
    return !(y < 14 || x < 14 || x > 466 || (y < 50 && x < 200) || (y < (hintOn ? 108 : 70) && x > ICON_X - 36));
  };
  // would a label of width w beside an arrow at screen angle a (on circle ccy / crr, side sd = +-1) touch a drawn ring
  // letter? (items 59 / 60: wind speed and current drift labels move to the other side of their arrow then)
  auto labelHitsLetter = [&](float a, int ccy, int crr, float sd, int w) {
    float x0, y0; polarPt(cx, ccy, a + sd * 17, crr - 8, x0, y0);
    for (int c = 0; c < 4; c++) {
      if (!cardShown(c)) continue;
      float px, py; polarPt(cx, ay, nA + c * 90, R2, px, py);
      float nx = constrain(px, x0 - w / 2.0f, x0 + w / 2.0f), ny = constrain(py, y0 - 14, y0 + 14);   // nearest box point
      if (hypotf(px - nx, py - ny) < 17) return true;   // letter disc 13-14 px + a little air
    }
    return false;
  };
  // wind arrow from where the wind comes from (the top until the plot turns): upper half on the ring as before (zoomed:
  // where it always was); lower half just inside the alarm circle, clear of the bottom row and of a boat beyond the circle
  // current (teal), only when the current holds the boat (currentHolds()); worked out first so the wind's label can
  // sit on the side away from it
  float cSet, cDrift; bool curOn = on && currentHolds(cSet, cDrift);
  float cA = curOn ? fmodf(cSet + 180 - rot + 720, 360) : NAN;   // where the water comes from on the screen
  // wind arrow with the true wind speed beside it, like the current's drift (2 Dec 2026: TWS moved up from the bottom row)
  float twaW, twsW; bool twsOk = trueWind(twaW, twsW); if (!twsOk && inst.aws.ok()) { twsW = inst.aws.v; twsOk = true; }   // at anchor AWS ~ TWS
  // where an arrow at screen angle a sits (item 69, 9 Dec 2026): on the alarm circle all the way round; only near the
  // bottom, where its outer end (R + 17 px, 13 px half-width) would reach the bottom-row labels, it slides inward just
  // enough (was: the whole lower half 18 px inside, so it jumped off the circle at the sides)
  auto arrowRing = [&](float a, int &ccy, int &crr) {
    bool low = a > 90 && a < 270;
    if (!low) { ccy = cy; crr = R; return; }
    ccy = ay; crr = rr;
    const float yLim = CB_LBL_Y + 2;   // lowest the arrow may reach (top of the bottom-row labels)
    float c = cosf(a * DEG_TO_RAD), s = fabsf(sinf(a * DEG_TO_RAD));
    if (c < -0.01f) { float rMax = (yLim - ay - 13 * s) / -c - 17; if (rMax < crr) crr = max(40, (int)lroundf(rMax)); }
  };
  auto windMark = [&]() {
    if (isnan(wA)) return;
    int wcy, wrr; arrowRing(wA, wcy, wrr);
    windArrow(cx, wcy, wrr, wA, th().trendWind);
  };
  auto windLabel = [&]() {   // drawn after N / E / S / W, so a letter never covers the speed
    if (isnan(wA) || !twsOk) return;
    int wcy, wrr; arrowRing(wA, wcy, wrr);
    float side = (isnan(cA) || fmodf(wA - cA + 540, 360) - 180 >= 0) ? 1 : -1;
    String s = windS(twsW) + " " + wuName(); float lx, ly;
    int w = textW(F_ILAB, s) + 14;
    // 9 Dec 2026 (item 59): if the label would touch a ring letter (N / E / S / W) on that side and the other side is
    // clear, it goes to the other side of the arrow
    if (labelHitsLetter(wA, wcy, wrr, side, w) && !labelHitsLetter(wA, wcy, wrr, -side, w)) side = -side;
    polarPt(cx, wcy, wA + side * 17, wrr - 8, lx, ly);
    cv->fillRoundRect(lroundf(lx) - w / 2, lroundf(ly) - 14, w, 28, 14, C(th().bg));
    txt(F_ILAB, th().trendWind, lroundf(lx), lroundf(ly) + 7, s, 1);
  };
  windMark();
  // current arrow (teal): drawn like the wind arrow, from where the water comes, pointing the way it flows, with the
  // drift in the speed unit just inside it
  auto curMark = [&]() {
    if (!curOn) return;
    const uint32_t CUR_C = 0x35c6c0;
    float a = cA;
    int ccy, crr; arrowRing(a, ccy, crr);
    windArrow(cx, ccy, crr, a, CUR_C);
    // the drift beside the arrow, on the side away from the wind arrow (clear of the anchor and the rode)
    float side = (isnan(wA) || fmodf(a - wA + 540, 360) - 180 >= 0) ? 1 : -1;
    // in the wind's unit, like the wind speed beside its arrow (2 Dec 2026)
    String s = String(cDrift * WU_F[cfg.wu], 1) + " " + wuName(); float lx, ly;
    int w = textW(F_ILAB, s) + 14;
    if (labelHitsLetter(a, ccy, crr, side, w) && !labelHitsLetter(a, ccy, crr, -side, w)) side = -side;   // item 60
    polarPt(cx, ccy, a + side * 17, crr - 8, lx, ly);
    cv->fillRoundRect(lroundf(lx) - w / 2, lroundf(ly) - 14, w, 28, 14, C(th().bg));
    txt(F_ILAB, CUR_C, lroundf(lx), lroundf(ly) + 7, s, 1);
  };
  curMark();
  // alarm radius written on the circle (left, well above the WIND label; right when N is there), breaking the dashes
  { float la = 250, best = -1;   // of the spots on the sides of the circle, the one furthest from what else is on it
    const float cand[] = {250, 110, 230, 130, 270, 90, 210, 150};   // not the top (title, icon) or bottom (the boat)
    auto away = [](float a, float b) { float d = fabsf(fmodf(a - b + 720, 360)); return min(d, 360 - d); };
    for (float a : cand) { float m = 360; for (int c = 0; c < 4; c++) m = min(m, away(a, nA + c * 90));
      // also clear of the wind and current arrows and their speed labels, which take about 25 deg each side
      // (2 Dec 2026: "180 ft" under "18 kts")
      if (!isnan(wA)) m = min(m, away(a, wA) - 25);
      if (!isnan(cA)) m = min(m, away(a, cA) - 25);
      if (m > best + 3) { best = m; la = a; } }
    String s = !sail ? radTxt(cfg.aRad) + " " + huName()                       // alarm radius
             : rng < 900 ? radTxt(rng) + " " + huName()                          // sailing: the range ring
             : String(rng / 1852.0f, rng < 1852 ? 1 : 0) + " nm";
    float lx, ly; polarPt(cx, ay, la, ringR, lx, ly);
    int w = textW(F_ILAB, s) + 16;
    cv->fillRoundRect(lroundf(lx) - w / 2, lroundf(ly) - 15, w, 30, 15, C(th().bg));
    txt(F_ILAB, ringC, lroundf(lx), lroundf(ly) + 8, s, 1); }
  if (on && spT0 && spc.n > 1) {   // the whole stay, thin and dim: the arc shows where the anchor is (item 303)
    float lx = NAN, ly = NAN; double cl = 111320.0 * cos(spLa0 * DEG_TO_RAD); uint32_t c = mix(th().bg, th().trend, spOn ? 0.7f : 0.38f);
    for (int j = 0; j < spc.n; j++) {
      float x, y, px, py; XY(spLa0 + spc.py[j] / 110540.0, spLo0 + spc.px[j] / cl, x, y); SP(x, y, px, py);
      if (!isnan(lx)) { float d = hypotf(px - lx, py - ly); if (d < 2) continue; if (d < 90) tline(lx, ly, px, py, 1.5f, c); }
      lx = px; ly = py;
    }
  }
  if (on || sail) {
    { float lx = NAN, ly = NAN; bool lOut = false;   // swing / sailing track: a solid line, oldest dimmer, newest full colour (no line across a jump)
      // drag alarm (item 78): the part outside the alarm circle is the drag line, thick and red
      const int jump = dragFit ? 80 : 40;
      for (int j = 0; j < nTrk; j++) {
        int i = (anTrkHead - nTrk + j + AN_TRK) % AN_TRK; float x, y; XY(anTrkLa[i], anTrkLo[i], x, y);
        float px, py; SP(x, y, px, py);
        bool out = dragFit && hypotf(x, y) > cfg.aRad;
        uint32_t c = out && lOut ? th().alarm : mix(th().bg, th().trend, 0.45f + 0.55f * j / max(1, nTrk - 1));
        if (!isnan(lx) && hypotf(px - lx, py - ly) < jump) tline(lx, ly, px, py, out && lOut ? 4.5f : 3, c);
        else cv->fillCircle(lroundf(px), lroundf(py), 2, C(c));
        lx = px; ly = py; lOut = out;
      }
      if (!isnan(lx) && !isnan(bx)) {   // join the newest point to the boat
        float px, py; SP(bx, by, px, py);
        bool red = dragFit && lOut && hypotf(bx, by) > cfg.aRad;
        if (hypotf(px - lx, py - ly) < jump) tline(lx, ly, px, py, red ? 4.5f : 3, red ? th().alarm : th().trend);
      } }
  }
  if (on) {   // rode, anchor and distance only with the anchor down
    float bpx = cx, bpy = ay; if (!isnan(bx)) SP(bx, by, bpx, bpy);
    if (!isnan(bx)) tline(cx, ay, bpx, bpy, 2, th().ringMinor);   // the rode
    anchorIcon(cx, ay, th().num, 1.0f);
    if (!isnan(bx) && hypotf(bpx - cx, bpy - ay) > 56) {   // distance anchor -> boat on the middle of the rode (when there's room)
      String s = radTxt(hypotf(bx, by)); int mx = lroundf((cx + bpx) / 2), my = lroundf((ay + bpy) / 2);
      int w = textW(F_ILAB, s) + 14;
      cv->fillRoundRect(mx - w / 2, my - 14, w, 28, 14, C(th().bg));
      txt(F_ILAB, th().num, mx, my + 7, s, 1);
    }
  }
  if (on && (spOn || adjOn)) {   // the suggested spot (or the one being adjusted) and its circle; the mark in use stays as it is until Move
    float gx, gy, px, py; XY(adjOn ? adjLa : spLa, adjOn ? adjLo : spLo, gx, gy); SP(gx, gy, px, py);
    adjPx = px; adjPy = py; adjK = k; adjRot = rot; adjCy = ay;   // for the finger (adjTouch)
    for (int a = 0; a < 360; a += 9) { float x0, y0, x1, y1; polarPt(lroundf(px), lroundf(py), a, cfg.aRad * k, x0, y0); polarPt(lroundf(px), lroundf(py), a + 5, cfg.aRad * k, x1, y1); if (max(y0, y1) < AN_LBL_Y - 17) tline(x0, y0, x1, y1, 3, SPOT_C); }
    if (adjOn) { arcBand(lroundf(px), lroundf(py), 29, 32, 0, 360, SPOT_C); }   // a handle for the finger
    tline(cx, ay, px, py, 2, SPOT_C); anchorIcon(lroundf(px), lroundf(py), SPOT_C, 1.0f);
  }
  for (int i = nNear - 1; i >= 0; i--) {   // boats close by, the nearest last; beyond the circle in the band outside it, like the own boat
    const NearBoat &b = nearB[i]; float x, y, px, py; XY(b.la, b.lo, x, y); SP(x, y, px, py);
    bool in = hypotf(x, y) <= rng, close_ = b.st == 2; uint32_t c = close_ ? th().alarm : b.st == 1 ? th().trendWind : b.st >= 3 ? th().nodata : th().ok;
    if (close_ && !isnan(bx)) {   // a dotted line from it to the own boat
      float ox, oy; SP(bx, by, ox, oy); float l = hypotf(ox - px, oy - py);
      for (float d = 20; d < l - 20; d += 12) cv->fillCircle(lroundf(px + (ox - px) * d / l), lroundf(py + (oy - py) * d / l), 2, C(c));
    }
    nearHull(px, py, isnan(b.hdg) ? NAN : b.hdg - rot, in ? constrain(b.len * k / 33.0f, close_ ? 0.8f : 0.5f, 2.0f) : 0.5f, c, b.st >= 3);
    if ((close_ || b.st == 1) && in) {
      String s = radTxt(b.gap) + " " + huName(); int w = textW(F_ILAB, s) + 14; float lx = px + (px > 240 ? -1 : 1) * (w / 2 + 16);
      cv->fillRoundRect(lroundf(lx) - w / 2, lroundf(py) - 14, w, 28, 14, C(th().bg)); txt(F_ILAB, c, lroundf(lx), lroundf(py) + 7, s, 1);
    }
  }
  // the boat: drawn last (below), on top of everything else on the screen
  // drop / raise hold: the same wide ring as engaging AUTO (track circle + 14 px band filling clockwise)
  if (anchorHoldShowing()) {
    float hp = min(1.0f, (millis() - T.t0) / 900.0f);
    cv->drawCircle(cx, ay, 104, C(th().ringMinor));
    arcBand(cx, ay, 97, 111, 0, 360 * hp, on ? th().off : th().ok);
  }
  // title and status icon on top of a zoomed circle
  if (cfg.aZoom) { cv->fillRect(0, 0, 200, 46, C(th().bg)); cv->fillRect(ICON_X - 36, 0, 480 - (ICON_X - 36), hintOn ? 108 : 64, C(th().bg)); }
  txt(F_ITXT, th().title, 16, 34, "ANCHOR");
  anchorIcon(ICON_X, ICON_Y, on ? (anDragOn() || anNoGpsOn() ? th().alarm : th().ok) : th().off, ICON_K);
  if (hintOn) holdHint();
  if (cfg.aZoom) { windMark(); curMark(); }   // keep the arrows above the dashes
  // N / E / S / W on the alarm circle (zoomed, so one may be off the screen): N the white badge of the Combined screen,
  // E / S / W as the ring letters; left out where they'd fall under the title / icon or off the screen
  for (int c = 0; c < 4; c++) {
    float px, py; polarPt(cx, ay, nA + c * 90, rr, px, py);
    int x = lroundf(px), y = lroundf(py);
    if (!cardShown(c)) continue;   // under the title / status icon or off the screen
    if (c == 0) { cv->fillCircle(x, y, 14, C(th().cardinalN)); txt(F_ILAB, th().bg, x, y + 7, "N", 1); }
    else { const char *L[] = {"", "E", "S", "W"}; cv->fillCircle(x, y, 13, C(th().bg)); txt(F_IDS, th().cardinal, x, y + 7, L[c], 1); }
  }
  windLabel();
  // bottom row, three columns (2 Dec 2026): RODE (the length entered in the pop-up, m / ft) | SCOPE (rode / depth,
  // "6:1", rounded down) | DEPTH with the shallow-alarm bell. Titles centred over their columns, below the alarm
  // circle; SCOPE's a little lower, clear of the circle. Tap RODE or DEPTH: m <-> ft. TWS is at the wind arrow.
  const int dv0 = AN_LBL_Y + 8;
  cv->drawFastVLine(160, dv0, cbNumY() - 6 - dv0, C(th().ring)); cv->drawFastVLine(320, dv0, cbNumY() - 6 - dv0, C(th().ring));
  // RODE left, DEPTH right: reads like the scope between them (rode 6 : depth 1)
  float rode = on && cfg.aRode > 0 ? cfg.aRode : NAN, aDep = anchorDepth();   // metres; no chain counter: what was entered
  bool dOk = inst.depth.ok(), al = shallowAlarm();
  txt(F_ILAB, th().title, 80, AN_LBL_Y, String("RODE (") + huName() + ")", 1);
  cbNum(isnan(rode) ? th().nodata : th().num, 80, isnan(rode) ? String("--") : String((int)lroundf(hgtV(rode))), AN_COL_W, AN_NUM_SCALE);
  txt(F_ILAB, th().title, 240, AN_LBL_Y + AN_SCOPE_LBL_DY, "SCOPE", 1);
  { float sc = !isnan(rode) && !isnan(aDep) ? rode / (aDep + cfg.aBow) : NAN;
    uint32_t c = isnan(sc) ? th().nodata : sc < 3 ? th().alarm : th().num;   // under 3:1: red, too short for most holding
    scopeNum(c, 240, sc); }
  String dl = String("DEPTH (") + huName() + ")";
  txt(F_ILAB, th().title, 400, AN_LBL_Y, dl, 1);
  uint32_t dc = !dOk ? th().nodata : al ? (blinkOn() ? th().alarm : th().alarmDim) : th().num;
  cbNum(dc, 400, dOk ? depthTxt(inst.depth.v) : String("--"), AN_COL_W, AN_NUM_SCALE);
  if (draftMissing() && !isnan(rode) && !alertsLaneActive()) txt(F_IDS, th().title, 386, AN_LBL_Y + 20, "draft not set", 1);
  if (!isnan(aDep) && !isnan(rode) && !alertsLaneActive()) txt(F_IDS, th().title, 386, AN_LBL_Y + 20, depthTxt(aDep) + " + " + String(hgtV(cfg.aBow), 1) + " bow", 1);   // what the scope is worked out with (item 294)
  if (cfg.alarmOn) bellIconSmall(400 + textW(F_ILAB, dl) / 2 + 14, AN_LBL_Y + 1, al && !blinkOn() ? th().alarmDim : th().alarm);   // beside the title
  // notices in the pill style of the other screens, in the ring below the anchor
  if (instNoData()) noDataPill();   // nothing arriving at all: same words and place (y 240) as the other screens
  else if (!gps) pillMsg(NODATA_PILL_Y, inst.lat.t ? "No GPS position" : "Waiting for GPS");
  { float bh = inst.hdg.ok() ? inst.hdg.v - rot : NAN;   // the boat, top layer
    if (on && !isnan(bx)) {
      float px, py; SP(bx, by, px, py); anchorBoat(px, py, bh, anDragOn() ? th().alarm : th().trend);
      float kn, b;   // drag alarm (item 78): which way the boat is moving now, an arrow from the boat
      if (dragFit && anchorDrift(kn, b) && kn >= 0.1f) {
        float e = sinf(b * DEG_TO_RAD), n = cosf(b * DEG_TO_RAD), dx = e * cr - n * sr, dy = -(e * sr + n * cr);
        float x1 = px + dx * 22, y1 = py + dy * 22, x2 = px + dx * 46, y2 = py + dy * 46;
        tline(x1, y1, x2, y2, 4, 0xff9b9b);
        tri(x2 + dx * 12, y2 + dy * 12, x2 - dy * 9, y2 + dx * 9, x2 + dy * 9, y2 - dx * 9, 0xff9b9b);
      }
    }
    else if (!on && gps) anchorBoat(cx, ay, bh, th().trend); }   // not anchored: the boat in the middle
  if (anPop) drawAnchorPopup();
}

// ---------------------------------------------------------------- after the drop: how much rode is out? (20 Dec 2026)
int rodeMax() { return cfg.hu ? 330 : 100; }

// ---------------------------------------------------------------- radius / nudge pop-up (same look as the shallow alarm)
const int AP_Y0 = 60, AP_Y1 = 420;
const TapeBox T_RODE{56, 114, 368, 72}, T_ZONE{56, 198, 368, 72};   // Rode on top (item 390)
// rows: Rode and Zone (sideways sliders, 1 m or 5 ft steps, item 377) / [Adjust anchor] [Zoom view] (on = blue: 35% bigger circle) / Cancel OK.
// Rode: the zone below follows it, rode + 20% (20 Dec 2026; it no longer moves the anchor). Adjust anchor
// (item 375, was "Auto") saves what was changed here, then shows a best guess that can be dragged.
const Btn B_ADJ{56, 288, 178, 44}, B_ZOOM{246, 288, 178, 44};
const Btn B_ACANCEL{56, 352, 178, 44}, B_ASAVE{246, 352, 178, 44};
bool anPopRodeSet = false; int anPopZoom = 0;
// right after the drop: the last rode is filled in and the zone goes with it, so OK is enough when it is right. Later: the
// anchor stays down, the alarm distance as it was
void anchorAskOpen() {
  anPop = anAsk = true; anPopAhead = constrain(rodeMToUnit(anLastRode), 5, rodeMax()); anPopRodeSet = true; anPopRad = cfg.aRad; anPopZoom = cfg.aZoom; anPopAt = millis();
  float r = anchorAlarmAt(rodeUnitToM(anPopAhead)); if (cfg.aFrom && !isnan(r)) anPopRad = r;
}
void drawAnchorScope() {   // after the drop, in place of Adjust anchor / Zoom view: what the rode means here
  float m = rodeUnitToM(anPopAhead), d = anchorDepth();
  if (isnan(anchorReach(m))) txt(F_PRES, 0xff8a80, 240, 306, "Shorter than the depth", 1);
  else txt(F_PRES, TXT, 240, 306, isnan(d) ? String("Scope not known") : "Scope " + String((int)floorf(m / (d + cfg.aBow))) + ":1", 1);
  txt(F_SUB, SUBT, 240, 332, isnan(d) ? String(draftMissing() ? "Set the draft in Signal K" : "No depth now") : "Depth " + depthTxt(d) + " + " + String(hgtV(cfg.aBow), 1) + " " + huName() + " bow", 1);
}
// radius slider range in the shown unit: 10..150 m, or 35..490 ft
int radLo() { return cfg.hu ? 35 : 10; }
int radHi() { return cfg.hu ? 490 : 150; }
int anStep() { return cfg.hu ? 5 : 1; }   // one step of both sliders, in the shown unit
int zoneN() { return constrain((int)lroundf(hgtV(anPopRad) / anStep()), radLo() / anStep(), radHi() / anStep()); }
int rodeN() { return constrain((int)lroundf((float)(anPopAhead ? anPopAhead : rodeMToUnit(anLastRode)) / anStep()), 5 / anStep(), rodeMax() / anStep()); }
void drawAnchorPopup() {
  cv->fillRoundRect(40, AP_Y0, 400, AP_Y1 - AP_Y0, 22, C(0xf26b4f));
  cv->fillRoundRect(42, AP_Y0 + 2, 396, AP_Y1 - AP_Y0 - 4, 20, C(0x16202f));
  txt(F_ITXT, TXT, 240, 100, anAsk ? "Anchor down" : "Anchor alarm", 1);
  bool nOk = cfg.anchorOn, aOk = nOk && !anDragOn() && !anAlarm; int st = anStep();
  tapeDraw(T_ZONE, tapeLook(0xff8a80, true), "Zone", radTxt(anPopRad) + " " + huName(), true, zoneN(), radLo() / st, radHi() / st, 8, 1, 5);
  tapeDraw(T_RODE, tapeLook(BLU, nOk), "Rode", nOk && anPopAhead > 0 ? String(anPopAhead) + " " + huName() : String("--"), nOk, rodeN(), 5 / st, rodeMax() / st, 8, 1, 5);
  if (anAsk) drawAnchorScope();
  else {
  cv->fillRoundRect(B_ADJ.x, B_ADJ.y, B_ADJ.w, B_ADJ.h, 12, C(aOk ? SPOT_C : BTN_LINE)); cv->fillRoundRect(B_ADJ.x + 2, B_ADJ.y + 2, B_ADJ.w - 4, B_ADJ.h - 4, 10, C(aOk ? 0x241a3d : BTN_BG));
  txt(F_PRES, aOk ? TXT : MUT, B_ADJ.x + B_ADJ.w / 2, B_ADJ.y + 29, "Adjust anchor", 1);
  button(B_ZOOM, "Zoom view", anPopZoom != 0);
  }
  button(B_ACANCEL, anAsk ? "Later" : "Cancel", false); button(B_ASAVE, "OK", true);
}
bool anchorSliderZone(int x, int y) { return anPop && x >= 40 && x < 440 && y >= AP_Y0 && y < AP_Y1; }   // the whole pop-up: no page swipes from it
void anchorSliderTouch() {   // from loop() for touches that start in the pop-up
  int st = anStep(); bool ch = false;
  if (T.down) anPopAt = millis();
  if (T_ZONE.hit(T.sx, T.sy)) {
    int n = zoneN(), m = tapeDrag(n, radLo() / st, radHi() / st, 8);
    if (m != n) { anPopRad = rodeUnitToM(m * st); ch = true; }
  } else if (T_RODE.hit(T.sx, T.sy) && cfg.anchorOn) {
    int n = rodeN(), m = tapeDrag(n, 5 / st, rodeMax() / st, 8);
    if (m != n) {
      anPopAhead = m * st; anPopRodeSet = true; ch = true;
      float r = anchorAlarmAt(rodeUnitToM(anPopAhead)); if (cfg.aFrom && !isnan(r)) anPopRad = r;   // the zone follows
    }
  }
  tapeRender(ch);
}
bool anchorPopSave() {   // false = not saved, the pop-up stays
  bool ch = fabsf(anPopRad - cfg.aRad) > 0.01f || anPopRodeSet || anPopZoom != cfg.aZoom;
  if (anPopRodeSet && !anchorSetRode(rodeUnitToM(anPopAhead))) { toast("Shorter than the depth"); return false; }
  cfg.aRad = anPopRad; cfg.aZoom = anPopZoom; anPop = anAsk = false;   // what the slider shows counts, also when it was moved after the rode
  if (anPopRodeSet) toast("Rode " + String(anPopAhead) + " " + huName() + " \xC2\xB7 alarm " + radTxt(cfg.aRad) + " " + huName());
  if (ch) { saveConfig(); Serial.printf("Anchor alarm %.1f m, rode %d m, zoom %d%%\n", cfg.aRad, cfg.aAhead, cfg.aZoom); }
  return true;
}
void anchorTap(int x, int y) {
  if (anPop) {
    anPopAt = millis();
    if (B_ASAVE.hit(x, y)) { if (anchorPopSave()) render(); return; }
    if (anAsk && !B_ACANCEL.hit(x, y)) return;   // after the drop only Later and OK close it, not a tap beside it
    if (B_ADJ.hit(x, y)) {   // what was changed here counts for the guess too (the rode)
      if (!cfg.anchorOn) { toast("Drop the anchor first"); return; }
      if (anchorPopSave()) adjStart();
      return;
    }
    if (B_ZOOM.hit(x, y)) { anPopZoom = anPopZoom ? 0 : 35; render(); return; }
    if (T_RODE.hit(x, y) && !cfg.anchorOn) { toast("Drop the anchor first"); return; }
    if (B_ACANCEL.hit(x, y) || !(x >= 40 && x < 440 && y >= AP_Y0 && y < AP_Y1)) { anPop = anAsk = false; render(); }
    return;
  }
  if (adjOn) return;   // only Move / Keep and dragging (item 374)
  if (anchorHoldTarget(x, y)) { toast(cfg.anchorOn ? "Hold the anchor to raise it" : "Hold the anchor to drop it"); return; }
  if (!cfg.uLock && y >= CB_LBL_Y - 40 && (x < 160 || x >= 320)) { cfg.hu ^= 1; render(); saveConfig(); return; }   // RODE / DEPTH: m <-> ft
  if (y >= CB_LBL_Y - 40) return;   // SCOPE: nothing to switch
  if (y >= 84) {   // the plot: radius / rode / auto pop-up
    anPop = true; anAsk = false; anPopRad = cfg.aRad; anPopAhead = cfg.aRode > 0 ? (int)lroundf(hgtV(cfg.aRode)) : 0; anPopRodeSet = false; anPopZoom = cfg.aZoom; anPopAt = millis(); render(); }
}
// drop / raise (from a hold on the icon, or /setup?anchor=drop|up)
bool anchorDrop() {
  if (!gpsOk()) { toast("No GPS position"); return false; }
  cfg.aLat = gpsLa; cfg.aLon = gpsLo; cfg.aHdg = bestHeading(); cfg.anchorOn = 1;
  if (inst.hdg.ok() && cfg.aGps > 0) offsetPos(gpsLa, gpsLo, cfg.aGps, inst.hdg.v, cfg.aLat, cfg.aLon);   // the anchor goes down at the bow
  if (cfg.aRode > 0) anLastRode = cfg.aRode;
  cfg.aRode = 0; cfg.aAhead = 0;   // not known yet: the question below. The alarm distance stays as it was until then
  anchorTrackReset(); anchorAlarmClear(); spotReset();
  Serial.printf("Anchor down, alarm %.0f m%s\n", cfg.aRad, inst.hdg.ok() ? "" : " (no heading: mark at the GPS)");
  toast("Anchor down \xC2\xB7 alarm " + radTxt(cfg.aRad) + " " + huName()); saveConfig(); return true;
}
void anchorRaise() {
  cfg.anchorOn = 0; anchorAlarmClear(); anchorPopClose(); adjOff(); spOff();   // the track goes on (sailing track on this screen)
  Serial.println("Anchor up"); toast("Anchor up"); saveConfig();
}
bool anchorHold(int x, int y) {
  if (anPop || anAsk) return true;   // no "start screen" from a long press in the pop-up
  if (!anchorHoldTarget(x, y)) return false;
  if (cfg.anchorOn) anchorRaise(); else if (anchorDrop()) anchorAskOpen();
  render(); return true;
}

// ---------------------------------------------------------------- the alarm over any screen
const Btn B_AMUTE{56, 384, 172, 62}, B_ASHOW{252, 384, 172, 62};
void drawAnchorAlarm() {
  bool blink = (millis() / 500) % 2 == 0;
  cv->fillScreen(C(blink ? 0xf26b4f : 0x8a2b22));
  cv->fillRoundRect(6, 6, 468, 468, 14, C(0x3a1414));
  // the basics only: what (ANCHOR ALARM), how far from the anchor, and the two buttons
  anchorIcon(240, 100, 0xff8a80, 2.2f);
  txt(F_ITXT, 0xff8a80, 240, 182, "ANCHOR ALARM", 1);
  txt(F_IXL, 0xffffff, 240, 318, isnan(anDist) ? String("--") : radTxt(anDist), 1);
  txt(F_SUB, 0xf7c1c1, 240, 350, gpsOk() ? String(huName()) + " from anchor" : String("No GPS: last known distance"), 1);
  cv->fillRoundRect(B_AMUTE.x, B_AMUTE.y, B_AMUTE.w, B_AMUTE.h, 12, C(0xff8a80));
  cv->fillRoundRect(B_AMUTE.x + 2, B_AMUTE.y + 2, B_AMUTE.w - 4, B_AMUTE.h - 4, 10, C(0x5a2020));
  txt(F_PRES, 0xffffff, B_AMUTE.x + B_AMUTE.w / 2, B_AMUTE.y + 39, "Mute 2 min", 1);
  cv->fillRoundRect(B_ASHOW.x, B_ASHOW.y, B_ASHOW.w, B_ASHOW.h, 12, C(0xff8a80));
  txt(F_PRES, 0x3a1414, B_ASHOW.x + B_ASHOW.w / 2, B_ASHOW.y + 39, "Show anchor", 1);
}
void anchorAlarmTap(int x, int y) {
  if (B_AMUTE.hit(x, y)) { anMuteUntil = (millis() + AN_MUTE) | 1; Serial.println("Anchor alarm muted 2 min"); render(); }
  else if (B_ASHOW.hit(x, y)) { anMuteUntil = (millis() + AN_MUTE) | 1; speedCancelConfirm(); page = P_ANCHOR; render(); }
}
