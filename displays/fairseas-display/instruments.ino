// ===================================================================================
//  Instruments: NMEA 0183 over UDP and the Combined / Wind / Speed / Depth screens.
//  Data comes from the Yacht Devices YDWG-02 (a server set to UDP + NMEA 0183, port 1456)
//  or, at home, from displays\tools\nmea-emulator.ps1. The displays only listen.
//  When the Signal K server on the Pi is delivering data (signalk.ino), that is used instead and UDP is the fallback.
// ===================================================================================

#define F_IXL  u8g2_font_logisoso92_tn   // big readouts (digits . - only)
#define F_IL   u8g2_font_logisoso58_tn
#define F_IM   u8g2_font_logisoso42_tn
#define F_IS   u8g2_font_logisoso34_tn
#define F_ICOR u8g2_font_logisoso42_tf   // corner values (has ° and letters)
#define F_ICRD u8g2_font_logisoso42_tf   // card values
#define F_IDL  u8g2_font_fub17_tf        // dial numbers (big rose)
#define F_IDS  u8g2_font_helvB14_tf      // dial numbers (small rose)
#define F_ILAB u8g2_font_helvB14_tf      // labels and units
#define F_ITXT u8g2_font_fub20_tf        // angles, trend words
#define F_ISUB u8g2_font_fur17_tf        // secondary lines

const int NMEA_PORT = 1456;
const uint32_t PORT_COL = 0xe24b4a, STBD_COL = 0x3fb950, TRUE_COL = 0xffd23c, NODATA = 0x56637a;
WiFiUDP nmeaUdp; bool nmeaUp = false;
Inst inst;

// history for trend lines: one sample every 10 s, last 15 minutes
// 7 Dec 2026: kept over a software restart and an OTA update: it lives in memory the ESP32 leaves alone on those
// (__NOINIT_ATTR), with a magic number and a check sum; after power-on that memory is garbage, the check fails and the
// history starts empty. The restart itself (~15 s) is not marked as a gap.
const int HN = 90;   // 15 minutes of history, one sample every 10 s
struct HistStore { uint32_t magic; int head, count; float stw[HN], sog[HN], dep[HN], tws[HN], aws[HN]; uint32_t sum; };
__NOINIT_ATTR HistStore hs;
float (&stwHist)[HN] = hs.stw, (&sogHist)[HN] = hs.sog, (&depHist)[HN] = hs.dep, (&twsHist)[HN] = hs.tws, (&awsHist)[HN] = hs.aws;
int &histHead = hs.head, &histCount = hs.count;
const uint32_t HIST_MAGIC = 0x46534831;   // "FSH1"
uint32_t histSum() {   // FNV-1a over everything before the sum
  const uint8_t *p = (const uint8_t *)&hs; uint32_t h = 2166136261u;
  for (size_t i = 0; i < offsetof(HistStore, sum); i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}
void histSeal() { hs.sum = histSum(); }
void histRestore() {
  if (hs.magic == HIST_MAGIC && hs.head >= 0 && hs.head < HN && hs.count >= 0 && hs.count <= HN && hs.sum == histSum()) {
    Serial.printf("Trend history kept over the restart: %d points\n", hs.count); return;
  }
  memset(&hs, 0, sizeof hs); hs.magic = HIST_MAGIC; histSeal();
}
float stwMax = NAN, stwSum = 0; uint32_t stwCnt = 0;
bool dAlarmEdit = false; float dAlarmVal = 3.0f; uint32_t dAlarmAt = 0;   // shallow-alarm pop-up on the Depth screen
// autopilot link (SIMULATION for now): commands go as $PFSAC,<cmd>,<seq> by UDP to port 1457 on the host that
// sends us NMEA (the emulator); it answers with $PFSAP,<A|S>,<locked hdg>,<seq>. Later: real pilot via the YDWG.
const int PILOT_PORT = 1457;
IPAddress nmeaSrc; uint32_t apSeqSent = 0, apSeqAck = 0, apCmdAt = 0;

// ---------------------------------------------------------------- NMEA 0183 decoding
float nmeaNum(const char *s) { return (s && *s) ? atof(s) : NAN; }
// NMEA position ddmm.mmmm / dddmm.mmmm + hemisphere -> decimal degrees
// parsed in double: a float only resolves ~0.9 m of latitude, too coarse for the anchor watch (gpsLa / gpsLo keep
// the full precision; inst.lat / inst.lon are the float copies with the time stamp)
double gpsLa = NAN, gpsLo = NAN;
void nmeaPos(double la, char ns, double lo, char ew) {
  if (isnan(la) || isnan(lo) || !ns || !ew) return;
  double dLa = floor(la / 100), dLo = floor(lo / 100);
  double a = dLa + (la - dLa * 100) / 60, o = dLo + (lo - dLo * 100) / 60;
  gpsLa = ns == 'S' ? -a : a; gpsLo = ew == 'W' ? -o : o;
  inst.lat.set(gpsLa); inst.lon.set(gpsLo); posTrack();
}

// ---------------------------------------------------------------- standstill filter for the shown speed (7 Dec 2026)
// A GPS lying still reports 0.1-0.3 kn of speed while its position only wobbles around one spot. So the displays look
// at how far the boat really got: one position a second for the last 30 s. Less than 3 m net from the position 30 s
// ago (0.2 kn) = standing still, show 0.0; more than 5 m (0.3 kn) = moving, show the GPS speed. A GPS speed of 1 kn
// or more always counts as moving (no 30 s wait when leaving). Display only: Signal K, logging and the anchor watch
// keep the raw values.
const int PT_N = 32;
double ptLa[PT_N], ptLo[PT_N]; uint32_t ptT[PT_N]; int ptHead = 0, ptCount = 0; bool ptStill = true;
void posTrack() {
  uint32_t now = millis();
  if (ptCount && now - ptT[(ptHead + PT_N - 1) % PT_N] < 1000) return;   // one sample a second
  ptLa[ptHead] = gpsLa; ptLo[ptHead] = gpsLo; ptT[ptHead] = now; ptHead = (ptHead + 1) % PT_N; if (ptCount < PT_N) ptCount++;
  // oldest sample at least 30 s old (or the oldest there is, once it spans 10 s)
  int best = -1;
  for (int i = 0; i < ptCount; i++) {
    int j = (ptHead + PT_N - 1 - i) % PT_N;
    if (now - ptT[j] > 40000) break;                 // gap in the data: too old to compare with
    best = j; if (now - ptT[j] >= 30000) break;
  }
  // too little track yet (start-up, or after a gap): count as standing still until shown otherwise, so a GPS lying
  // still doesn't flash its 0.1-0.3 kn for the first seconds; 1 kn or more is shown anyway (sogShown)
  if (best < 0 || now - ptT[best] < 10000) { ptStill = true; return; }
  float span = (now - ptT[best]) / 1000.0f;
  float n = (gpsLa - ptLa[best]) * 110540.0, e = (gpsLo - ptLo[best]) * 111320.0 * cos(gpsLa * DEG_TO_RAD);
  float d = hypotf(n, e) * 30.0f / span;              // net metres, scaled to a 30 s window
  if (ptStill && d > 5.0f) ptStill = false; else if (!ptStill && d < 3.0f) ptStill = true;
}
// speed over ground as shown on the screens (and in their trend history)
float sogShown() {
  if (!inst.sog.ok()) return NAN;
  if (inst.sog.v >= 1.0f || !inst.lat.ok() || !ptStill) return inst.sog.v;
  return 0.0f;
}
void nmeaLine(char *s) {
  if (s[0] != '$') return;
  char *star = strchr(s, '*'); if (!star) return;
  uint8_t cs = 0; for (char *p = s + 1; p < star; p++) cs ^= (uint8_t)*p;
  if ((uint8_t)strtol(star + 1, nullptr, 16) != cs) { inst.bad++; return; }
  *star = 0;
  char *f[24]; int n = 0; char *p = s;
  while (n < 24) { f[n++] = p; char *c = strchr(p, ','); if (!c) break; *c = 0; p = c + 1; }
  if (strlen(f[0]) < 6) return;
  const char *ty = f[0] + 3;   // skip "$" + 2-letter talker
  if (skLive() && strcmp(f[0], "$PFSAP")) return;   // Signal K is delivering: it wins; UDP only as fallback (signalk.ino)
  inst.count++; inst.lastAny = millis(); if (!inst.lastAny) inst.lastAny = 1;
  auto fld = [&](int i) -> float { return i < n ? nmeaNum(f[i]) : NAN; };
  auto chr = [&](int i) -> char { return i < n ? f[i][0] : 0; };
  auto dfld = [&](int i) -> double { return (i < n && *f[i]) ? strtod(f[i], nullptr) : NAN; };

  if (!strcmp(ty, "MWV")) {                       // wind angle (0..360 from bow), R/T, speed, unit, status
    if (chr(5) && chr(5) != 'A') return;
    { extern volatile uint32_t skWindOtherAt; skWindOtherAt = millis(); if (!skWindOtherAt) skWindOtherAt = 1; }   // NMEA wind (Raymarine): keeps COMBINED awake
    float a = fld(1), sp = fld(3); char u = chr(4);
    if (u == 'K') sp /= 1.852f; else if (u == 'M') sp *= 1.943844f;
    if (isnan(a) || isnan(sp)) return;
    float sa = a > 180 ? a - 360 : a;
    if (chr(2) == 'R') { inst.awa.set(sa); inst.aws.set(sp); } else if (chr(2) == 'T') { inst.twa.set(sa); inst.tws.set(sp); }
  } else if (!strcmp(ty, "VHW")) {                // heading true, magnetic, speed kts, km/h
    if (!isnan(fld(5))) inst.stw.set(fld(5)); else if (!isnan(fld(7))) inst.stw.set(fld(7) / 1.852f);
    if (!isnan(fld(1))) inst.hdg.set(fld(1));
  } else if (!strcmp(ty, "RMC")) {
    if (chr(2) == 'A') { if (!isnan(fld(7))) inst.sog.set(fld(7)); if (!isnan(fld(8))) inst.cog.set(fld(8)); nmeaPos(dfld(3), chr(4), dfld(5), chr(6)); }
  } else if (!strcmp(ty, "GGA")) {                // time, lat, N/S, lon, E/W, fix quality, satellites used, ...
    if (fld(6) > 0 && !isnan(fld(7))) inst.sats.set(fld(7));
  } else if (!strcmp(ty, "GLL")) {                // lat, N/S, lon, E/W, time, status
    if (!chr(6) || chr(6) == 'A') nmeaPos(dfld(1), chr(2), dfld(3), chr(4));
  } else if (!strcmp(ty, "VTG")) {
    if (!isnan(fld(5))) inst.sog.set(fld(5)); if (!isnan(fld(1))) inst.cog.set(fld(1));
  } else if (!strcmp(ty, "DPT")) {                // depth below transducer, offset (negative = to keel)
    float d = fld(1), o = fld(2);
    if (!isnan(d)) {
      inst.depth.set(d + ((!isnan(o) && o < 0) ? o : 0)); inst.depTrans.set(d);
      if (!isnan(o) && o > 0) inst.depSurf.set(d + o);   // positive: measured to the waterline
    }
  } else if (!strcmp(ty, "DBT")) {
    if (!isnan(fld(3))) { inst.depTrans.set(fld(3)); if (!inst.depth.ok(3000)) inst.depth.set(fld(3)); }
  } else if (!strcmp(ty, "MTW")) {
    if (!isnan(fld(1))) inst.wtemp.set(fld(1));
  } else if (!strcmp(ty, "HDT")) {
    if (!isnan(fld(1))) inst.hdg.set(fld(1));
  } else if (!strcmp(ty, "HDM")) {                // magnetic heading (COMPASS screen, 13 Dec 2026)
    if (!isnan(fld(1))) inst.hdgM.set(fmodf(fld(1) + 360, 360));
  } else if (!strcmp(ty, "ROT")) {                // rate of turn, degrees per minute, - = to port (COMPASS screen)
    if (!isnan(fld(1)) && (!chr(2) || chr(2) == 'A')) inst.rot.set(fld(1) / 60.0f);
  } else if (!strcmp(ty, "HDG")) {                // magnetic + variation; only if no true heading arrives
    float h = fld(1), v = fld(4);
    if (!isnan(h)) inst.hdgM.set(fmodf(h + 360, 360));   // the sensor's magnetic heading for COMPASS
    if (!isnan(h) && !inst.hdg.ok(2500)) { if (!isnan(v)) h += (chr(5) == 'W' ? -v : v); inst.hdg.set(fmodf(h + 360, 360)); }
  } else if (!strcmp(ty, "MWD")) {                // true wind direction + speed
    if (!isnan(fld(1))) inst.twd.set(fld(1)); if (!isnan(fld(5))) inst.tws.set(fld(5));
  } else if (!strcmp(f[0], "$PFSAP")) {           // simulated autopilot state: mode A/S, locked heading, last command seq
    char m = chr(1); bool on = m == 'A' || m == 'W';   // A = heading, W = wind vane (lock = apparent wind angle, + = stbd), S = standby
    if (!skPilotLive()) {   // while Signal K reports the pilot (steering.autopilot.*), its state wins; $PFSAP then only acknowledges
      inst.apAuto.set(m == 'A' ? 1 : m == 'W' ? 2 : 0);
      if (on && !isnan(fld(2))) inst.apLock.set(fld(2)); else inst.apLock.t = 0;
    }
    if (!isnan(fld(3))) apSeqAck = max(apSeqAck, (uint32_t)fld(3));
  }
}
void nmeaPoll() {
  if (!nmeaUp) {
    if (WiFi.status() == WL_CONNECTED) { nmeaUdp.begin(NMEA_PORT); nmeaUp = true; Serial.printf("Listening for NMEA 0183 on UDP port %d\n", NMEA_PORT); }
    return;
  }
  static char buf[1500]; static bool announced = false;
  while (nmeaUdp.parsePacket() > 0) {
    int len = nmeaUdp.read(buf, sizeof buf - 1); if (len <= 0) break; buf[len] = 0;
    nmeaSrc = nmeaUdp.remoteIP();
    char *save = nullptr;
    for (char *ln = strtok_r(buf, "\r\n", &save); ln; ln = strtok_r(nullptr, "\r\n", &save)) nmeaLine(ln);
    if (!announced && inst.count) { announced = true; Serial.printf("NMEA data arriving from %s\n", nmeaUdp.remoteIP().toString().c_str()); }
  }
  // once a second: trip stats; every 10 s: history
  static uint32_t lastSec = 0, lastHist = 0, lastReport = 0;
  if (millis() - lastSec >= 1000) {
    lastSec = millis();
    if (inst.stw.ok()) { stwSum += inst.stw.v; stwCnt++; if (isnan(stwMax) || inst.stw.v > stwMax) stwMax = inst.stw.v; }
  }
  if (millis() - lastHist >= 10000) {
    lastHist = millis();
    stwHist[histHead] = inst.stw.ok() ? inst.stw.v : NAN; sogHist[histHead] = sogShown(); depHist[histHead] = inst.depth.ok() ? inst.depth.v : NAN;
    { float twa, tws; twsHist[histHead] = trueWind(twa, tws) ? tws : NAN; }
    awsHist[histHead] = inst.aws.ok() ? inst.aws.v : NAN;
    histHead = (histHead + 1) % HN; if (histCount < HN) histCount++;
    histSeal();
  }
  if (inst.count && millis() - lastReport >= 300000) {   // every 5 minutes in the log
    lastReport = millis();
    Serial.printf("NMEA: %lu sentences, %lu bad; AWA %.0f AWS %.1f STW %.1f SOG %.1f depth %.1f\n",
      (unsigned long)inst.count, (unsigned long)inst.bad, inst.awa.v, inst.aws.v, inst.stw.v, inst.sog.v, inst.depth.v);
  }
}
bool instNoData() { return !inst.lastAny || millis() - inst.lastAny > 10000; }
long nmeaAgeS() { return inst.lastAny ? (long)((millis() - inst.lastAny) / 1000) : -1; }   // for /info; -1 = none since start-up
float histAt(const float *h, int back) {   // back = 0 newest
  if (back >= histCount) return NAN;
  return h[(histHead - 1 - back + HN * 2) % HN];
}
// true wind: from the gateway if it sends it, otherwise worked out from apparent wind and boat speed
bool trueWind(float &twa, float &tws) {
  if (inst.twa.ok() && inst.tws.ok()) { twa = inst.twa.v; tws = inst.tws.v; return true; }
  if (inst.awa.ok() && inst.aws.ok() && inst.stw.ok()) {
    float a = inst.awa.v * DEG_TO_RAD, ax = inst.aws.v * cosf(a) - inst.stw.v, ay = inst.aws.v * sinf(a);
    twa = atan2f(ay, ax) * RAD_TO_DEG; tws = hypotf(ax, ay); return true;
  }
  return false;
}
float twdNow() {
  float twa, tws;
  if (inst.hdg.ok() && trueWind(twa, tws)) return fmodf(inst.hdg.v + twa + 720, 360);
  return inst.twd.ok() ? inst.twd.v : NAN;
}

// ---------------------------------------------------------------- drawing helpers
void polarPt(int cx, int cy, float d, float r, float &x, float &y) { x = cx + sinf(d * DEG_TO_RAD) * r; y = cy - cosf(d * DEG_TO_RAD) * r; }
void arcBand(int cx, int cy, float r0, float r1, float d0, float d1, uint32_t col) {   // compass degrees, clockwise
  if (aaOn()) {   // one shape: out along the outer edge, back along the inner one
    static float xs[260], ys[260]; int n = constrain((int)(fabsf(d1 - d0) / 3), 2, 125);
    for (int i = 0; i <= n; i++) { float a = d0 + (d1 - d0) * i / n; polarPt(cx, cy, a, r1, xs[i], ys[i]); polarPt(cx, cy, a, r0, xs[2 * n + 1 - i], ys[2 * n + 1 - i]); }
    aaPoly(xs, ys, 2 * n + 2, C(col)); return;
  }
  int steps = max(2, (int)(fabsf(d1 - d0) / 2));
  for (int i = 0; i < steps; i++) {
    float a = d0 + (d1 - d0) * i / steps, b = d0 + (d1 - d0) * (i + 1) / steps + (i < steps - 1 ? 0.3f : 0);
    float x0, y0, x1, y1, x2, y2, x3, y3;
    polarPt(cx, cy, a, r0, x0, y0); polarPt(cx, cy, a, r1, x1, y1); polarPt(cx, cy, b, r1, x2, y2); polarPt(cx, cy, b, r0, x3, y3);
    tri(x0, y0, x1, y1, x2, y2, col); tri(x0, y0, x2, y2, x3, y3, col);
  }
}
String angleTxt(float a) { return String((int)lroundf(fabsf(a))) + "\xC2\xB0 " + (a < 0 ? "P" : "S"); }
uint32_t sideCol(float a) { return a < 0 ? PORT_COL : STBD_COL; }
// number with the decimal part smaller ("12" big + ".4" small); align 0 left / 1 centre / 2 right; "--" when NAN
int splitNum(int x, int y, float v, int dec, const uint8_t *fBig, const uint8_t *fSmall, uint32_t col, int align) {
  if (isnan(v)) { int w = textW(fBig, "--"); txt(fBig, NODATA, align == 1 ? x - w / 2 : align == 2 ? x - w : x, y, "--"); return w; }
  String s = String(v, dec); int dot = s.indexOf('.');
  String a = dot < 0 ? s : s.substring(0, dot), b = dot < 0 ? String("") : s.substring(dot);
  int w = textW(fBig, a) + (b.length() ? 2 + textW(fSmall, b) : 0);
  int x0 = align == 1 ? x - w / 2 : align == 2 ? x - w : x;
  int e = txt(fBig, col, x0, y, a);
  if (b.length()) txt(fSmall, col, e + 2, y, b);
  return w;
}
String numOr(float v, int dec, bool ok) { return ok && !isnan(v) ? String(v, dec) : String("--"); }
void pillMsg(int y, const String &m) {   // red "no data" pill centred across the screen; y = top of the pill
  int w = textW(F_ILAB, m) + 28;
  cv->fillRoundRect(240 - w / 2, y, w, 30, 15, C(0x3a1c1c));
  txt(F_ILAB, 0xff8a80, 240, y + 21, m, 1);
}
void noDataPillAt(int y) {
  if (!instNoData()) return;
  pillMsg(y, inst.lastAny ? "No instrument data" : "No NMEA data yet");   // short: fits between the ring's 90 labels
}
const int NODATA_PILL_Y = 225;   // top of the pill: centred on y 240, the middle of the screen, on every screen
void noDataPill() { noDataPillAt(NODATA_PILL_Y); }
// blue hint pill ("Standby · hold wheel to engage", "Hold the anchor icon to drop anchor"); Night: dim red
void hintPill(int y, const char *m) {
  int w = textW(F_ILAB, m) + 28; bool night = cfg.theme == 2;
  cv->fillRoundRect(240 - w / 2, y, w, 30, 15, C(night ? mix(th().bg, th().title, 0.18f) : 0x1c2a3a));
  txt(F_ILAB, night ? th().title : 0xa9c8ee, 240, y + 21, m, 1);
}
// one value missing while other data still arrives ("--" with no reason was shown before, 2 Dec 2026 test finding)
void noDataPillFor(bool ok, const char *what) { if (instNoData()) noDataPill(); else if (!ok) pillMsg(NODATA_PILL_Y, what); }

// wind rose with close-hauled sectors, boat, true-wind marker and apparent-wind pointer
void windRose(int cx, int cy, int R) {
  cv->fillCircle(cx, cy, R, C(0x101826)); ringW(cx, cy, R, 2, C(LINE));
  float bw = R * 0.06f;
  arcBand(cx, cy, R - 3 - bw, R - 3, -60, -20, PORT_COL);
  arcBand(cx, cy, R - 3 - bw, R - 3, 20, 60, STBD_COL);
  for (int a = 0; a < 360; a += 10) {
    bool maj = a % 30 == 0; float x0, y0, x1, y1;
    polarPt(cx, cy, a, R * (maj ? 0.86f : 0.90f), x0, y0); polarPt(cx, cy, a, R * 0.955f, x1, y1);
    tline(x0, y0, x1, y1, maj ? 3 : 2, maj ? 0xa9b8cb : 0x3a4558);
    if (maj) { float lx, ly; polarPt(cx, cy, a, R * 0.74f, lx, ly);
      txt(R > 170 ? F_IDL : F_IDS, 0xc3cfdf, lroundf(lx), lroundf(ly) + (R > 170 ? 8 : 7), String(a > 180 ? 360 - a : a), 1); }
  }
  // boat outline
  const float hull[][2] = {{0, -0.46f}, {0.07f, -0.30f}, {0.085f, -0.05f}, {0.08f, 0.25f}, {0.07f, 0.44f}, {-0.07f, 0.44f}, {-0.08f, 0.25f}, {-0.085f, -0.05f}, {-0.07f, -0.30f}};
  for (int i = 0; i < 9; i++) { int j = (i + 1) % 9; tline(cx + hull[i][0] * R, cy + hull[i][1] * R, cx + hull[j][0] * R, cy + hull[j][1] * R, 2.5, 0x3a4558); }
  // true wind: hollow yellow triangle on the rim
  float twa, tws;
  if (trueWind(twa, tws)) {
    float tx, ty, lx, ly, rx, ry; polarPt(cx, cy, twa, R * 0.97f, tx, ty); polarPt(cx, cy, twa - 4.5f, R * 0.84f, lx, ly); polarPt(cx, cy, twa + 4.5f, R * 0.84f, rx, ry);
    tline(tx, ty, lx, ly, 2.5, TRUE_COL); tline(lx, ly, rx, ry, 2.5, TRUE_COL); tline(rx, ry, tx, ty, 2.5, TRUE_COL);
  }
  // apparent wind: solid blue pointer
  if (inst.awa.ok()) {
    float a = inst.awa.v, ex, ey, tx, ty, lx, ly, rx, ry;
    polarPt(cx, cy, a, R * 0.66f, ex, ey); tline(cx, cy, ex, ey, max(3.0f, R * 0.03f), BLU);
    polarPt(cx, cy, a, R * 0.95f, tx, ty); polarPt(cx, cy, a - 6, R * 0.68f, lx, ly); polarPt(cx, cy, a + 6, R * 0.68f, rx, ry);
    tri(tx, ty, lx, ly, rx, ry, BLU);
    cv->fillCircle(cx, cy, max(5, (int)(R * 0.045f)), C(BLU));
  }
}

// ---------------------------------------------------------------- screens
bool shallowAlarm() { return cfg.alarmOn && inst.depth.ok() && inst.depth.v < cfg.shallow; }   // only when switched on
bool blinkOn() { return (millis() / 500) % 2 == 0; }
void valueCell(int x, int y, int w, int h, const char *lab, float v, bool ok, const char *unit, bool alarm) {
  if (alarm && blinkOn()) { cv->fillRoundRect(x, y, w, h, 16, C(0xf26b4f)); cv->fillRoundRect(x + 2, y + 2, w - 4, h - 4, 14, C(0x3a1414)); }
  else card(x, y, w, h, 16);
  txt(F_ILAB, alarm ? 0xff8a80 : MUT, x + 14, y + 28, lab);
  splitNum(x + 14, y + 106, ok ? v : NAN, 1, F_IL, F_IS, alarm ? 0xff6b5b : TXT, 0);
  txt(F_ILAB, MUT, x + w - 14, y + 138, unit, 2);
}
void statCard(int x, const char *lab, const String &val, uint32_t col) {
  card(x, 384, 148, 88, 14);
  txt(F_ILAB, MUT, x + 74, 410, lab, 1);
  txt(F_ICRD, col, x + 74, 462, val, 1);
}
// ---- colour schemes for Speed / Wind / Depth: swipe up or down on those screens to cycle
const char *THEME_NAME[] = {"Normal", "Day", "Night"};
const Theme THEMES[3] = {
  // Normal: white on black (the original look)
  {0x0b111c, 0xf2f6fb, 0x8fa0b6, 0x8090a6, 0xc3cfdf, 0x5cb8ff, 0xffd23c,
   0x343c4a, 0x7f8ea3, 0x3a4558, 0xa9b8cb, 0xf2f6fb,
   0x3fb950, 0x56637a, 0xf26b4f, 0x8a2b22, 0x56637a, 0x5cb8ff, 0x3a4558,
   0xe24b4a, 0x3fb950},
  // Day: black on white, for bright sunlight
  {0xffffff, 0x000000, 0x334155, 0x55606f, 0x1f2937, 0x0b5ec4, 0xb8740a,
   0x9aa3b0, 0x5d6878, 0xc5cbd4, 0x374151, 0x000000,
   0x16903a, 0xa3abb7, 0xd42a1e, 0xf0a59c, 0xa3abb7, 0x0b5ec4, 0xc5cbd4,
   0xd42a1e, 0x16903a},
  // Night: dim red on black, to keep night vision
  {0x000000, 0xc81a10, 0x7a1008, 0x6a0e08, 0x961810, 0xa01610, 0xb01a10,
   0x3c0804, 0x5a0c06, 0x2c0603, 0x7a1008, 0xc81a10,
   0xa01610, 0x3c0804, 0xff2a18, 0x5a0c06, 0x3c0804, 0xa01610, 0x2c0603,
   0x7a1008, 0x4a0a05},
};
bool themedPage() { return page == P_AUTO || page == P_COMBINED || page == P_WIND || page == P_SPEED || page == P_DEPTH || page == P_POS || page == P_ANCHOR || page == P_COMPASS; }
// No instrument data (2 Dec 2026): every colour of the theme fades to a dim grey (Night: dim red) by how much it
// stands out from the background, so only the red "No instrument data" pill is lit. Background, "--" and page dots
// keep their colour.
// t = how far c stands out from bg, compared with the theme's big numbers (top = num), so Night (already dim) keeps
// readable dim-red labels; k = how bright the brightest item may stay
uint32_t dimCol(uint32_t c, uint32_t bg, uint32_t top, uint32_t grey, float k) {
  auto lum = [](uint32_t x) { return (((x >> 16) & 255) * 30 + ((x >> 8) & 255) * 59 + (x & 255) * 11) / 100; };
  float full = fabsf((float)lum(top) - (float)lum(bg)); if (full < 1) full = 1;
  float t = min(1.0f, fabsf((float)lum(c) - (float)lum(bg)) / full);
  return mix(bg, grey, 0.15f + t * (k - 0.15f));
}
const Theme &thDim(int i) {
  static Theme d[3]; static bool made = false;
  if (!made) {
    const uint32_t GREY[3] = {0x9aa3b0, 0x5d6878, 0x7a1008};
    const float K[3] = {0.55f, 0.55f, 0.85f};
    for (int k = 0; k < 3; k++) {
      const Theme &s = THEMES[k]; Theme &o = d[k]; uint32_t b = s.bg, g = GREY[k], top = s.num; float kk = K[k];
      o = s;
      uint32_t *f[] = {&o.num, &o.title, &o.tick, &o.minmax, &o.trend, &o.trendWind, &o.ring, &o.ringMid, &o.ringMinor,
                       &o.cardinal, &o.cardinalN, &o.ok, &o.off, &o.alarm, &o.alarmDim, &o.port, &o.stbd};
      for (uint32_t *p : f) *p = dimCol(*p, b, top, g, kk);
    }
    made = true;
  }
  return d[i];
}
bool instDimmed() { return themedPage() && instNoData(); }
const Theme &th() { int i = constrain(cfg.theme, 0, 2); return instDimmed() ? thDim(i) : THEMES[i]; }
// ENGINES and Engine room (2 Dec 2026) are drawn in the dark Normal colours; for Day and Night the finished picture
// goes through a colour table (one lookup per pixel) before the alert lane and the page dots go on:
//   Day: lightness turned over (dark background -> white, white text -> black), hue kept; strong colours (teal,
//        amber, red) kept dark enough to read on white
//   Night: everything dim red by brightness, like the Night instrument theme
bool engThemedPage() { return page == P_ENGINES || page == P_ENGROOM; }
// the red "No instrument data" pill on those screens is drawn after the colour table, so it looks the same as on the
// instrument screens in every theme
int engPillY = -1; String engPillMsg;
void engPill(int y, const String &m) { engPillY = y; engPillMsg = m; }
void engPillDraw() { if (engPillY >= 0) pillMsg(engPillY, engPillMsg); engPillY = -1; }
uint32_t themeMapRGB(uint32_t c, int theme) {
  float r = ((c >> 16) & 255) / 255.0f, g = ((c >> 8) & 255) / 255.0f, b = (c & 255) / 255.0f;
  if (theme == 2) {   // Night: brightness -> red (0xc81a10 at full); the dark background (~0.07) becomes black
    float y = 0.30f * r + 0.59f * g + 0.11f * b; y = constrain((y - 0.08f) / 0.92f * 1.15f, 0.0f, 1.0f);
    return mix(0x000000, 0xc81a10, y);
  }
  float mx = max(r, max(g, b)), mn = min(r, min(g, b)), L = (mx + mn) / 2, d = mx - mn, S = 0, H = 0;
  if (d > 0.0001f) {
    S = L > 0.5f ? d / (2 - mx - mn) : d / (mx + mn);
    H = mx == r ? (g - b) / d + (g < b ? 6 : 0) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4; H /= 6;
  }
  float L2 = min(1.0f, (1 - L) * 1.08f);                 // background (L 0.08) -> white
  if (S > 0.3f && L2 > 0.42f && L > 0.3f) L2 = 0.42f;   // coloured marks stay strong on white
  auto hue = [](float p, float q, float t) { if (t < 0) t += 1; if (t > 1) t -= 1;
    return t < 1 / 6.0f ? p + (q - p) * 6 * t : t < 0.5f ? q : t < 2 / 3.0f ? p + (q - p) * (2 / 3.0f - t) * 6 : p; };
  float q = L2 < 0.5f ? L2 * (1 + S) : L2 + S - L2 * S, p = 2 * L2 - q;
  float R = S < 0.0001f ? L2 : hue(p, q, H + 1 / 3.0f), G = S < 0.0001f ? L2 : hue(p, q, H), B = S < 0.0001f ? L2 : hue(p, q, H - 1 / 3.0f);
  return ((uint32_t)lroundf(R * 255) << 16) | ((uint32_t)lroundf(G * 255) << 8) | (uint32_t)lroundf(B * 255);
}
void themeFilterScreen() {
  int t = constrain(cfg.theme, 0, 2);
  if (!t) return;
  static uint16_t *lut = nullptr; static int lutFor = 0;
  if (!lut) lut = (uint16_t *)heap_caps_malloc(65536 * 2, MALLOC_CAP_SPIRAM);
  if (!lut) return;
  if (lutFor != t) {   // build once per theme change: 565 -> 888 -> mapped -> 565
    for (uint32_t v = 0; v < 65536; v++) {
      uint32_t r = (v >> 11) & 31, g = (v >> 5) & 63, b = v & 31;
      uint32_t rgb = ((r * 255 / 31) << 16) | ((g * 255 / 63) << 8) | (b * 255 / 31);
      lut[v] = C(themeMapRGB(rgb, t));
    }
    lutFor = t;
  }
  uint16_t *fb = cv->getFramebuffer(); if (!fb) return;
  for (int i = 0; i < 480 * 480; i++) fb[i] = lut[fb[i]];
}
uint32_t dotColor(bool on) { if (!themedPage() && !engThemedPage()) return on ? BLU : 0x3a4558; return on ? th().dotOn : th().dotOff; }
void cycleTheme() { cfg.theme = (cfg.theme + 1) % 3; toast(String(THEME_NAME[cfg.theme]) + " colours"); saveConfig(); }

// value text for trend labels: kind 1 = boat speed (speed unit), 2 = wind (wind unit), 3 = depth (m/ft)
String trendFmt(int kind, float v) {
  if (kind == 1) return speedTxt(v);
  if (kind == 2) return windS(v);
  return depthTxt(v);
}
// min / max values written next to their points on a trend line (low = the point drawn lowest on screen)
void trendMinMax(float hiX, float hiY, const String &hiTxt, float loX, float loY, const String &loTxt, int y0, int y1) {
  if (hiTxt == loTxt) return;   // flat line: nothing to label
  auto clampX = [](float x) { return (int)constrain(x, 30.0f, 450.0f); };
  txt(F_TICK, th().minmax, clampX(hiX), max(y0 - 2, (int)hiY - 8), hiTxt, 1);    // above the highest point
  txt(F_TICK, th().minmax, clampX(loX), min(y1 + 14, (int)loY + 20), loTxt, 1);   // below the lowest point
}
// optional gap where a trend would cross a ring (not used: on WIND the ring is drawn over the trend instead, 2 Dec 2026)
int trendRingR = 0;   // ring radius round (240,240); 0 = no ring
bool trendInRing(float x, float y) {
  if (!trendRingR) return false;
  float d = sqrtf((x - 240) * (x - 240) + (y - 240) * (y - 240));
  return d > trendRingR - 52 && d < trendRingR + 6;
}
void trendLine(const float *h, int x0, int x1, int y0, int y1, uint32_t col, bool invert, int fmtKind) {
  if (!trendOn()) return;
  float mn = 1e9, mx = -1e9; int n = 0;
  for (int i = 0; i < histCount; i++) { float v = histAt(h, i); if (!isnan(v)) { mn = min(mn, v); mx = max(mx, v); n++; } }
  if (n < 2) return;
  float vMin = mn, vMax = mx;
  float sp = max(mx - mn, 1.0f), mid = (mx + mn) / 2; mn = mid - sp / 2;
  float px = NAN, py = NAN, hiX = 0, hiY = 1e9, loX = 0, loY = -1e9;
  for (int i = histCount - 1; i >= 0; i--) {
    float v = histAt(h, i); float x = x0 + (float)i / (HN - 1) * (x1 - x0);   // newest on the left (like Engine room)
    if (isnan(v)) { px = NAN; continue; }
    float t = (v - mn) / sp, y = invert ? y0 + t * (y1 - y0) : y1 - t * (y1 - y0);
    if (!isnan(px) && !trendInRing(px, py) && !trendInRing(x, y)) tline(px, py, x, y, 2.5, col);
    if (y < hiY) { hiY = y; hiX = x; } if (y > loY) { loY = y; loX = x; }
    px = x; py = y;
  }
  if (!isnan(px)) { if (aaOn()) { disc(lroundf(px), lroundf(py), 4, col); disc(lroundf(px), lroundf(py), 3, th().num); }
    else { cv->fillCircle(lroundf(px), lroundf(py), 4, C(th().num)); cv->drawCircle(lroundf(px), lroundf(py), 4, C(col)); } }
  if (fmtKind) trendMinMax(hiX, hiY, trendInRing(hiX, hiY) ? String("") : trendFmt(fmtKind, invert ? vMin : vMax),   // no label in the ring's gap
                           loX, loY, trendInRing(loX, loY) ? String("") : trendFmt(fmtKind, invert ? vMax : vMin), y0, y1);
}
// scaled text: U8g2 fonts drawn at a whole-number multiple (the biggest font is 92 px; x2 = 184 px)
// The library measures U8g2 text at size 1 even when scaled, so measure at 1, multiply, and position it ourselves.
int scaledW(const uint8_t *f, int scale, const String &s) { cv->setTextSize(1); return textW(f, s) * scale; }
// Centring uses the visible ink (left offset x1 + ink width), not the advance width: digits such as "1"
// have empty space on their left, which pushed numbers like "11" to the right.
int txtScaled(const uint8_t *f, int scale, uint32_t col, int x, int y, const String &s, int align) {
  cv->setTextSize(1); cv->setFont(f);
  int16_t x1, y1; uint16_t w, h; cv->getTextBounds(s.c_str(), 0, 0, &x1, &y1, &w, &h);
  int inkL = x1 * scale, inkW = w * scale;
  if (align == 1) x -= inkL + inkW / 2; else if (align == 2) x -= inkL + inkW; else if (align == 3) x -= inkL;   // 3 = ink starts at x
  if (f == F_IXL && scale <= 2 && aaOn()) { if (scale == 2) aaText(&AF_BIG2, C(col), x, y, s.c_str()); else aaTextK(&AF_BIG2, 0.5f, C(col), x, y, s.c_str()); return x + inkL + inkW; }
  if (scale == 1) putText(f, col, x, y, s);
  else { cv->setTextColor(C(col)); cv->setTextSize(scale); cv->setCursor(x, y); cv->print(s); cv->setTextSize(1); }
  return x + inkL + inkW;
}
// Fractional zoom (e.g. 1.2x) for the big number fonts: draw at size 1 into a small scratch canvas, then copy
// the ink to the screen with nearest-neighbour scaling. Same arguments and alignment as txtScaled (y = baseline).
Arduino_Canvas *zoomCv = nullptr;
const int ZC_W = 360, ZC_H = 120, ZC_BASE = 104;   // scratch canvas; logisoso92 digits are 92 px above the baseline
int txtZoom(const uint8_t *f, float k, uint32_t col, int x, int y, const String &s, int align) {
  if (fabsf(k - roundf(k)) < 0.01f) return txtScaled(f, (int)roundf(k), col, x, y, s, align);
  if (f == F_IXL && k < 2 && aaOn()) {
    int l, w; inkBoxZ(f, k, s, l, w); int dx = align == 1 ? x - w / 2 : align == 2 ? x - w : x;
    aaTextK(&AF_BIG2, k / 2, C(col), dx - l, y, s.c_str()); return dx + w;
  }
  if (!zoomCv) { zoomCv = new Arduino_Canvas(ZC_W, ZC_H, nullptr); if (!zoomCv->begin(GFX_SKIP_OUTPUT_BEGIN)) { delete zoomCv; zoomCv = nullptr; } }
  if (!zoomCv) return txtScaled(f, 1, col, x, y, s, align);
  zoomCv->fillScreen(0); zoomCv->setFont(f); zoomCv->setTextSize(1);
  int16_t x1, y1; uint16_t w, h; zoomCv->getTextBounds(s.c_str(), 0, ZC_BASE, &x1, &y1, &w, &h);
  int ox = 4 - x1;   // ink starts at x = 4 in the scratch canvas
  zoomCv->setTextColor(0xFFFF); zoomCv->setCursor(ox, ZC_BASE); zoomCv->print(s);
  int sx0 = 4, sy0 = max(0, (int)y1), sw = min((int)w, ZC_W - 4), sh = min((int)h, ZC_H - sy0);
  int dw = lroundf(sw * k), dh = lroundf(sh * k);
  int dx = align == 1 ? x - dw / 2 : align == 2 ? x - dw : x;   // ink-aligned, like txtScaled
  int dy = y - lroundf((ZC_BASE - sy0) * k);                     // keep the baseline at y
  uint16_t *src = zoomCv->getFramebuffer(), *dst = cv->getFramebuffer(), c = C(col);
  for (int j = 0; j < dh; j++) {
    int ty = dy + j; if (ty < 0 || ty >= 480) continue;
    const uint16_t *row = src + (sy0 + (int)(j / k)) * ZC_W + sx0;
    for (int i = 0; i < dw; i++) { int tx = dx + i; if (tx >= 0 && tx < 480 && row[(int)(i / k)]) dst[ty * 480 + tx] = c; }
  }
  return dx + dw;
}
// ink box of s at a fractional zoom (matches txtZoom)
void inkBoxZ(const uint8_t *f, float k, const String &s, int &inkL, int &inkW) {
  cv->setTextSize(1); cv->setFont(f);
  int16_t x1, y1; uint16_t w, h; cv->getTextBounds(s.c_str(), 0, 0, &x1, &y1, &w, &h);
  inkL = lroundf(x1 * k); inkW = lroundf(w * k);
}
// a big centred instrument reading: 2x the largest font if it fits the width, else normal size
// ink left offset and ink width of s in font f at a whole-number scale
void inkBox(const uint8_t *f, int scale, const String &s, int &inkL, int &inkW) {
  cv->setTextSize(1); cv->setFont(f);
  int16_t x1, y1; uint16_t w, h; cv->getTextBounds(s.c_str(), 0, 0, &x1, &y1, &w, &h);
  inkL = x1 * scale; inkW = w * scale;
}
// "7.5": digits pulled in tight around a drawn decimal point (dot size D, gaps G), centred on cx.
// Returns false (draws nothing) when there is no decimal point or it would be wider than maxW.
bool condensedNum(const uint8_t *f, float sc, uint32_t col, int cx, int base, const String &v, int D, int G, int maxW) {
  int dot = v.indexOf('.');
  if (dot <= 0) return false;
  String a = v.substring(0, dot), b = v.substring(dot + 1);
  int aL, aW, bL, bW; inkBoxZ(f, sc, a, aL, aW); inkBoxZ(f, sc, b, bL, bW);
  int total = aW + G + D + G + bW;
  if (total > maxW) return false;
  int x0 = cx - total / 2;
  txtZoom(f, sc, col, x0 + aW, base, a, 2);
  disc(x0 + aW + G + D / 2, base - D / 2, D / 2, col);
  txtZoom(f, sc, col, x0 + aW + G + D + G, base, b, 3);
  return true;
}
void bigReading(const String &v, uint32_t col) {
  if (condensedNum(F_IXL, 2, col, 240, 332, v, 22, 10, 400)) return;   // stays clear of the ring labels
  if (scaledW(F_IXL, 2, v) <= 456) txtScaled(F_IXL, 2, col, 240, 332, v, 1);   // ~184 px digits, centred on (240, 240)
  else txt(F_IXL, col, 240, 286, v, 1);
}
// ---------------------------------------------------------------- Speed and Depth share one layout
// title top left, status icon top right, big centred reading, 15-minute trend along the bottom (newest on the left)
const int TR_X0 = 40, TR_X1 = 440, TR_Y0 = 372, TR_Y1 = 436, TR_LBL_Y = 460;   // trend area + "Log" / "15:00" labels
const int ICON_X = 448, ICON_Y = 36;                                       // top-right status icon (~28 px)
// trend on/off per screen (bit = page number in cfg.trendOff); labels stay, dimmed, so they can be tapped back on
bool trendOn() { return !((cfg.trendOff >> page) & 1); }
// SPEED / DEPTH with something in the alert row at the bottom (item 79, 11 Dec 2026): the log used to sit where the
// alert row is, so an alert (or the shallow alarm's strip) covered it. Now the big reading gets smaller and higher and
// the log moves up between it and the alert row.
bool instCompact() { return alertsLaneActive() && (page == P_SPEED || page == P_DEPTH); }
int trY0() { return instCompact() ? 268 : TR_Y0; }
int trY1() { return instCompact() ? 350 : TR_Y1; }
int trLblY() { return instCompact() ? 382 : TR_LBL_Y; }
void bigReadingC(const String &v, uint32_t col) {
  if (!instCompact()) { bigReading(v, col); return; }
  float k = 1.3f; int l, w; inkBoxZ(F_IXL, k, v, l, w); if (w > 400) { k *= 400.0f / w; }
  txtZoom(F_IXL, k, col, 240, 228, v, 1);   // ~120 px digits, ending above the log
}
void trendLabels() {
  uint32_t c = trendOn() ? th().tick : th().off; int y = trLblY();
  txt(F_TICK, c, 12, y, "Log"); txt(F_TICK, c, 468, y, "15:00", 2);   // out near the edges
}
// tap on "Log" or "15:00" (generous areas in the bottom corners, clear of the page dots)
bool depthPopupOpen() { return dAlarmEdit; }
bool trendLabelHit(int x, int y) { int ly = trLblY(); return y >= ly - 40 && y <= ly + 14 && (x < 120 || x >= 360); }
// how fast the depth changes (m per minute, minus = getting shallower): now against the sample ~1 minute ago
bool depthRate(float &mpm) {
  float old = histAt(depHist, 6); if (!inst.depth.ok() || isnan(old)) return false;
  mpm = inst.depth.v - old; return true;
}
String depthRateTxt() {
  float r; if (!depthRate(r)) return "Depth trend: not known yet";
  float u = hgtV(fabsf(r)); String s = String(u, u < 10 ? 1 : 0) + " " + huName() + "/min";
  if (r <= -0.05f) return "Getting shallower, " + s;
  if (r >= 0.05f) return "Getting deeper, " + s;
  return "Depth steady";
}
void trendToggle() {
  cfg.trendOff ^= 1 << page;
  Serial.printf("Trend on page %d %s\n", page + 1, trendOn() ? "on" : "off");
  render(); saveConfig();
}

// filled rectangle [x0..x1]x[y0..y1] around (cx,cy), rotated by deg
void rotRect(int cx, int cy, float x0, float y0, float x1, float y1, float deg, uint32_t col) {
  float a = deg * DEG_TO_RAD, c = cosf(a), s = sinf(a);
  auto P = [&](float x, float y, float &ox, float &oy) { ox = cx + x * c - y * s; oy = cy + x * s + y * c; };
  float ax, ay, bx, by, qx, qy, dx, dy; P(x0, y0, ax, ay); P(x1, y0, bx, by); P(x1, y1, qx, qy); P(x0, y1, dx, dy);
  float xs[4] = {ax, bx, qx, dx}, ys[4] = {ay, by, qy, dy}; poly(xs, ys, 4, col);
}
// satellite: body with two solar panels, tilted 45 degrees, plus a small dish (same footprint as the bell)
const float ICON_K = 1.55f;   // status icon scale (designed at ~28 px, drawn ~44 px)
// "Hold to" / "engage" in two short lines centred under the top-right icon (AUTO wheel, ANCHOR anchor), hint blue
// (Night: the title red); shown only while it can be engaged (3 Dec 2026: replaces the blue hint pills there)
void holdHint() {
  bool night = cfg.theme == 2; uint32_t c = night ? th().title : 0xa9c8ee;
  int w = max(textW(F_TICK, "Hold to"), textW(F_TICK, "engage")), cx = min(ICON_X, 476 - w / 2);
  txt(F_TICK, c, cx, 84, "Hold to", 1); txt(F_TICK, c, cx, 101, "engage", 1);
}
// sats >= 0: the number of satellites in the fix, dark inside a bigger body, panels moved out (POSITION, 7 Dec 2026)
void satIcon(int cx, int cy, uint32_t col, int sats = -1) {
  const float k = ICON_K, b = sats >= 0 ? 7.5f : 4.5f, pin = sats >= 0 ? 10.5f : 7.5f;   // half body, panel inner edge
  rotRect(cx, cy, -b * k, -b * k, b * k, b * k, -45, col);                // body
  rotRect(cx, cy, -(pin + 7.5f) * k, -4 * k, -pin * k, 4 * k, -45, col);  // left panel
  rotRect(cx, cy, pin * k, -4 * k, (pin + 7.5f) * k, 4 * k, -45, col);    // right panel
  rotRect(cx, cy, -pin * k, -1 * k, pin * k, 1 * k, -45, col);            // boom
  if (sats >= 0) {   // digits centred on the body (helvB10: ~10 px tall), in the background colour
    String s(min(sats, 99)); int w = textW(u8g2_font_helvB10_tn, s);
    putText(u8g2_font_helvB10_tn, th().bg, cx - w / 2, cy + 5, s);
  }
  float a = 45 * DEG_TO_RAD;                                               // dish on the lower-left, pointing down-left
  float dx = cx - cosf(a) * 9 * k, dy = cy + sinf(a) * 9 * k;
  tline(cx - 3 * k, cy + 3 * k, dx, dy, 2.5f, col);
  ring2(lroundf(dx - 2 * k), lroundf(dy + 2 * k), lroundf(3 * k), col);
}

// Speed: GPS speed (SOG) as one big number; satellite icon green while NMEA data arrives. Tap: kts -> mph -> km/h.
void speedTitle() { txt(F_ITXT, th().title, 16, 34, String("SPEED (") + suName() + ")"); }
void speedIcon() { satIcon(ICON_X, ICON_Y, instNoData() ? th().off : th().ok, !instNoData() && inst.sats.ok() ? (int)lroundf(inst.sats.v) : -1); }   // with the satellite count, as on POSITION
void speedNumber() { bool ok = inst.sog.ok(); bigReadingC(ok ? speedTxt(sogShown()) : String("--"), ok ? th().num : th().nodata); }
void speedTrend() {
  // no trend line while the boat has stood still the whole time (every point 0.0, 7 Dec 2026)
  bool moved = false;
  for (int i = 0; i < histCount && !moved; i++) { float v = histAt(sogHist, i); moved = !isnan(v) && v >= 0.05f; }
  if (moved) trendLine(sogHist, TR_X0, TR_X1, trY0(), trY1(), th().trend, false, 1);
  trendLabels();
}
void drawSpeedPage() {
  cv->fillScreen(C(th().bg));
  speedTitle(); speedIcon(); speedNumber(); speedTrend();
  noDataPillFor(inst.sog.ok(), "No speed data");
}
void speedCancelConfirm() { dAlarmEdit = false; reefPopClose(); anchorPopClose(); engDetailClose(); }   // close instrument pop-ups when swiping away
// unit changes only from a tap on the title (top-left), so stray taps elsewhere don't switch units
const Btn B_TITLE{0, 0, 330, 72};
void speedTap(int x, int y) { if (cfg.uLock || !B_TITLE.hit(x, y)) return; cfg.su = (cfg.su + 1) % 3; render(); saveConfig(); }   // kts -> mph -> km/h

// Depth: big depth, logarithmic trend, alarm bell top right (red = on, grey = off).
// Tap anywhere to switch m <-> ft; tap the bell to set the alarm (0 = off, up to 10 m).
const Btn B_DBELL{404, 0, 76, 64};                              // tap area around the bell
const float DA_MAX = 10.0f;                                     // alarm slider 0 (off) .. 10 m
const TapeBox T_DEPTH{56, 188, 368, 72};                        // the sideways slider (item 378): 0.1 m or 0.5 ft steps, 0 = off
const int DP_Y0 = 124, DP_Y1 = 348;                             // the pop-up
const Btn B_DCANCEL{56, 282, 178, 44}, B_DSAVE{246, 282, 178, 44};

String depthTxt(float m) { float v = hgtV(m); return v >= 9.95f ? String((int)lroundf(v)) : String(v, 1); }   // no decimal from 10
String speedTxt(float ms) { float v = spdV(ms); return v >= 9.95f || v < 0.05f ? String((int)lroundf(v)) : String(v, 1); }  // boat speed: no decimal from 10, "0" not "0.0" (item 45)
void bellIconK(int cx, int cy, uint32_t col, float k);
void bellIcon(int cx, int cy, uint32_t col) { bellIconK(cx, cy, col, ICON_K); }   // status-icon size
void bellIconSmall(int cx, int cy, uint32_t col) { bellIconK(cx, cy, col, 0.75f); }   // ~21 px, next to a label
void bellIconK(int cx, int cy, uint32_t col, float k) {   // bell, 28 px design scaled by k
  auto S = [&](float v) { return (int)lroundf(v * k); };
  cv->fillCircle(cx, cy - S(12), S(2), C(col));
  cv->fillCircle(cx, cy - S(3), S(8), C(col));
  cv->fillRect(cx - S(8), cy - S(3), S(8) * 2 + 1, S(9), C(col));
  tri(cx - S(8), cy + S(2), cx - S(13), cy + S(9), cx - S(8), cy + S(9), col); tri(cx + S(8), cy + S(2), cx + S(13), cy + S(9), cx + S(8), cy + S(9), col);
  cv->fillRoundRect(cx - S(13), cy + S(7), S(13) * 2 + 1, S(4), 2, C(col));
  cv->fillCircle(cx, cy + S(13), S(3), C(col));
}
// depth trend on a log scale: shallow water gets most of the height, so small changes near the bottom show clearly
void depthTrend() {
  if (!trendOn()) return;
  float mn = 1e9, mx = -1e9; int n = 0;
  for (int i = 0; i < histCount; i++) { float v = histAt(depHist, i); if (!isnan(v)) { mn = min(mn, v); mx = max(mx, v); n++; } }
  if (!n) return;
  float lo = max(0.3f, (cfg.alarmOn ? min(mn, cfg.shallow) : mn) * 0.8f), hi = max(mx * 1.25f, lo * 3);
  float llo = logf(lo), lhi = logf(hi);
  const int Y0 = trY0(), Y1 = trY1();   // moved up while the alert row is in use (item 79)
  auto Y = [&](float d) { return Y0 + (logf(max(d, lo)) - llo) / (lhi - llo) * (Y1 - Y0); };   // deeper = lower
  if (cfg.alarmOn) {   // alarm depth: dashed line, number at the very right (the newest point is on the left)
    int ay = lroundf(Y(cfg.shallow));
    String a = depthTxt(cfg.shallow); int xe = 468 - textW(F_ILAB, a) - 8;
    txt(F_ILAB, th().alarm, 468, ay + 6, a, 2);
    for (int x = TR_X0; x + 7 <= xe; x += 12) cv->drawFastHLine(x, ay, 7, C(th().alarm)), cv->drawFastHLine(x, ay + 1, 7, C(th().alarm));
  }
  float px = NAN, py = NAN, pv = NAN, hiX = 0, hiY = 1e9, loX = 0, loY = -1e9;
  for (int i = histCount - 1; i >= 0; i--) {
    float v = histAt(depHist, i), x = TR_X0 + (float)i / (HN - 1) * (TR_X1 - TR_X0);   // newest on the left
    if (isnan(v)) { px = NAN; continue; }
    float y = Y(v);
    // item 79: where the log is below the alarm depth, it is drawn thick and red
    bool low = cfg.alarmOn && (v < cfg.shallow || (!isnan(pv) && pv < cfg.shallow));
    if (!isnan(px)) tline(px, py, x, y, low ? 4 : 2.5, low ? th().alarm : th().trend);
    if (y < hiY) { hiY = y; hiX = x; } if (y > loY) { loY = y; loX = x; }
    px = x; py = y; pv = v;
  }
  if (!isnan(px)) { cv->fillCircle(lroundf(px), lroundf(py), 4, C(th().num)); cv->drawCircle(lroundf(px), lroundf(py), 4, C(th().trend)); }
  if (n >= 2) trendMinMax(hiX, hiY, depthTxt(mn), loX, loY, depthTxt(mx), Y0, Y1);   // shallowest above, deepest below
}
float dStep() { return cfg.hu ? 0.5f / 3.28084f : 0.1f; }   // one step, in metres
int depthN() { return lroundf(dAlarmVal / dStep()); }
int depthNMax() { return (int)(DA_MAX / dStep() + 0.01f); }
void drawDepthAlarmPopup() {
  bool on = dAlarmVal > 0.05f; float v = hgtV(dAlarmVal);
  cv->fillRoundRect(40, DP_Y0, 400, DP_Y1 - DP_Y0, 22, C(on ? 0xf26b4f : 0x3a4558));
  cv->fillRoundRect(42, DP_Y0 + 2, 396, DP_Y1 - DP_Y0 - 4, 20, C(0x16202f));
  txt(F_ITXT, TXT, 240, 166, "Shallow alarm", 1);
  TapeLook k = tapeLook(0xff8a80, on); k.ink = TXT; if (!on) k.num = 0x8ea3b8;   // off can still be slid up
  String s = !on ? String("Off") : (v >= 9.95f && fabsf(v - lroundf(v)) < 0.05f ? String((int)lroundf(v)) : String(v, 1)) + " " + huName();
  tapeDraw(T_DEPTH, k, "Depth", s, true, depthN(), 0, depthNMax(), 8, 1, cfg.hu ? 4 : 5);
  button(B_DCANCEL, "Cancel", false); button(B_DSAVE, "OK", true);
}
void drawDepthPage() {
  cv->fillScreen(C(th().bg));
  txt(F_ITXT, th().title, 16, 34, String("DEPTH (") + huName() + ")");
  bool ok = inst.depth.ok(), al = shallowAlarm();
  uint32_t bc = !cfg.alarmOn ? th().off : (al && !blinkOn()) ? th().alarmDim : th().alarm;   // bell: red on, blinking when going off; grey off
  bellIcon(ICON_X, ICON_Y, bc);
  uint32_t dc = !ok ? th().nodata : al ? (blinkOn() ? th().alarm : th().alarmDim) : th().num;
  bigReadingC(ok ? depthTxt(inst.depth.v) : String("--"), dc);
  { float r;   // item 79: getting shallower while the alarm is on: a down arrow beside the number
    if (al && instCompact() && depthRate(r) && r <= -0.05f) tri(418, 196, 446, 196, 432, 222, th().alarm); }
  depthTrend();
  trendLabels();
  noDataPillFor(ok, "No depth data");
  if (dAlarmEdit && millis() - dAlarmAt > 30000) dAlarmEdit = false;   // left open: close without saving
  if (dAlarmEdit) drawDepthAlarmPopup();
}
// slider drag while the pop-up is open (called from loop() for touches that start on the slider)
bool depthSliderZone(int x, int y) { return dAlarmEdit && x >= 40 && x < 440 && y >= DP_Y0 && y < DP_Y1; }   // the whole pop-up: no page swipes from it
void depthSliderTouch() {
  bool ch = false; if (T.down) dAlarmAt = millis();
  if (T_DEPTH.hit(T.sx, T.sy)) {
    int n = depthN(), m = tapeDrag(n, 0, depthNMax(), 8);
    if (m != n) { dAlarmVal = m * dStep(); ch = true; }
  }
  tapeRender(ch);
}
void depthTap(int x, int y) {
  if (dAlarmEdit) {
    dAlarmAt = millis();
    if (B_DSAVE.hit(x, y)) {
      cfg.alarmOn = dAlarmVal > 0.05f ? 1 : 0;
      if (cfg.alarmOn) cfg.shallow = dAlarmVal;   // off keeps the last depth for next time
      dAlarmEdit = false;
      Serial.printf("Shallow alarm %s, %.1f m\n", cfg.alarmOn ? "on" : "off", cfg.shallow);
      toast(cfg.alarmOn ? "Alarm on" : "Alarm off"); saveConfig(); return;
    }
    if (B_DCANCEL.hit(x, y) || !(x >= 40 && x < 440 && y >= DP_Y0 && y < DP_Y1)) { dAlarmEdit = false; render(); }   // Cancel, or tap outside
    return;
  }
  if (B_DBELL.hit(x, y)) { dAlarmVal = cfg.alarmOn ? min(cfg.shallow, DA_MAX) : 0; dAlarmEdit = true; dAlarmAt = millis(); render(); return; }
  if (!cfg.uLock && B_TITLE.hit(x, y)) { cfg.hu ^= 1; render(); saveConfig(); }   // title: m <-> ft (shared with the Sea screen)
}
// ---------------------------------------------------------------- True wind: same layout as Speed and Depth
// TWS as the big centred number inside a north-up compass; a yellow arrow on the ring shows where the
// true wind comes FROM (TWD). Windsock icon green while wind data arrives. Tap: kts -> km/h -> mph -> m/s.
const int CP_R = 204;   // compass ring radius around the screen centre (nearly fills the screen)
void windsockIcon(int cx, int cy, uint32_t col) {   // ~28 px: pole + striped sock blowing to the right
  const float k = ICON_K;
  tline(cx - 12 * k, cy - 13 * k, cx - 12 * k, cy + 14 * k, 3, col);
  uint32_t dim = mix(th().bg, col, 0.45f);
  for (int i = 0; i < 4; i++) {   // four bands, getting smaller, alternating bright/dim
    float x0 = cx + (-11 + i * 6) * k, x1 = x0 + 6 * k, h0 = (8 - i * 1.4f) * k, h1 = (8 - (i + 1) * 1.4f) * k, ym = cy - 5 * k;
    tri(x0, ym - h0 / 2, x1, ym - h1 / 2, x1, ym + h1 / 2, i % 2 ? dim : col);
    tri(x0, ym - h0 / 2, x1, ym + h1 / 2, x0, ym + h0 / 2, i % 2 ? dim : col);
  }
}
// one tick on a ring at screen angle s for bearing/angle b: every 10 = minor, every 30 = mid (wider), every 90 = cardinal
void ringTick(int cx, int cy, int R, float s, int b) {
  bool major = b % 30 == 0;   // 30, 60, 90 ... all drawn like the 90 marker
  float x0, y0, x1, y1; polarPt(cx, cy, s, R - (major ? 18 : 11), x0, y0); polarPt(cx, cy, s, R - 2, x1, y1);
  tline(x0, y0, x1, y1, major ? 4.5f : 2, major ? th().cardinal : th().ringMinor);
}
// N / E / S / W just outside the ring line (the ring is cut out behind the letter), at screen angle s, with the
// cardinal tick line drawn inside the ring under it (8 Dec 2026: letters 6 px further out so the 90 / 180 / 270 / 360
// ticks show; glyphs nudged 1 px left / 1 px down so they sit centred on the tick, measured on Saloon-1)
void ringLetter(int cx, int cy, int R, float s, int b) {
  const char *L[] = {"N", "E", "S", "W"};
  bool big = R > 180; float lx, ly; polarPt(cx, cy, s, R + (big ? 10 : 8), lx, ly);
  disc(lroundf(lx), lroundf(ly), big ? 14 : 12, th().bg);
  txt(big ? F_IDL : F_IDS, b == 0 ? th().cardinalN : th().cardinal, lroundf(lx) - 1, lroundf(ly) + (big ? 9 : 8), L[b / 90], 1);
  ringTick(cx, cy, R, s, b);
}
// extra inward shift (px) for the 90 / 180 / 270 labels, which now have a tick line outside them: the wide number
// would touch the tick where it reads sideways (|sin| of the screen angle s), so it moves in by up to 8 px
float cardLabelIn(float s, int b) { return b % 90 == 0 ? 8 * fabsf(sinf(s * PI / 180)) : 0; }
// CMP view: north-up compass ring, same marks as the HDG card (30, 60, 120 ... inside, N / E / S / W on the ring)
void compassRing(int cx, int cy, int R) {
  uint32_t ring = th().ring;
  ringW(cx, cy, R, 2, C(ring));
  bool big = R > 180;
  for (int b = 0; b < 360; b += 10) {
    if (b % 90 == 0) ringLetter(cx, cy, R, b, b);
    else ringTick(cx, cy, R, b, b);
    if (b % 30 == 0 && b != 0) {   // 30, 60, 90, 120 ... 180 ... 330 (0 left free for N)
      float lx, ly; polarPt(cx, cy, b, R - (big ? 38 : 32) - cardLabelIn(b, b), lx, ly);
      txt(big ? F_IDL : F_IDS, th().cardinal, lroundf(lx), lroundf(ly) + (big ? 8 : 7), String(b), 1); }
  }
}
// wind arrow on a ring, pointing inward from angle a: slim dart, fixed pixel size (same on every ring)
void windArrow(int cx, int cy, int R, float a, uint32_t col) {
  float tx, ty, wx, wy, bx, by, ox, oy;
  polarPt(cx, cy, a, R - 26, tx, ty); polarPt(cx, cy, a, R + 16, wx, wy); polarPt(cx, cy, a, R + 8, bx, by);
  polarPt(cx, cy, a, R + 17, ox, oy);
  float ux = ox - wx, uy = oy - wy, px = -uy * 13, py = ux * 13;   // unit vector outward; half-width 13 px
  tri(tx, ty, wx + px, wy + py, bx, by, col); tri(tx, ty, bx, by, wx - px, wy - py, col);
}
// CMP view of the WIND screen (was the separate "WIND compass" screen): north-up compass ring, true wind direction
// arrow, TWS big, TWS trend
void drawWindCompassView() {
  float twa, tws; bool tw = trueWind(twa, tws); float twd = twdNow();
  trendLine(twsHist, TR_X0, TR_X1, TR_Y0, TR_Y1, th().trendWind, false, 2);   // under the ring, so the 180 label stays readable
  compassRing(240, 240, CP_R);
  if (!isnan(twd)) {   // arrow on the ring pointing inward, from the direction the wind comes from
    windArrow(240, 240, CP_R, twd, th().trendWind);
  }
  bigReading(tw ? windS(tws) : String("--"), tw ? th().num : th().nodata);
  windModeLabel();
  trendLabels();
  noDataPill();
}
void trueWindTap(int x, int y) { if (cfg.uLock || !B_TITLE.hit(x, y)) return; cfg.wu = (cfg.wu + 1) % 4; render(); saveConfig(); }   // kts -> km/h -> mph -> m/s (shared with Weather)

// ---------------------------------------------------------------- Apparent wind: same layout as the others
// AWS as the big centred number inside a boat-relative ring (bow at the top, 0..180 each side, red/green
// close-hauled sectors); an arrow on the ring shows where the apparent wind comes from (AWA).
// Boat icon green while apparent wind arrives. Tap the title: kts -> km/h -> mph -> m/s.
void boatIcon(int cx, int cy, uint32_t col) {   // ~28 px hull seen from above, bow up
  const float k = ICON_K, h[][2] = {{0, -14}, {5, -7}, {6.5f, 2}, {5.5f, 13}, {-5.5f, 13}, {-6.5f, 2}, {-5, -7}};
  for (int i = 0; i < 7; i++) { int j = (i + 1) % 7; tline(cx + h[i][0] * k, cy + h[i][1] * k, cx + h[j][0] * k, cy + h[j][1] * k, 3, col); }
  tri(cx, cy - 14 * k, cx + 5 * k, cy - 7 * k, cx - 5 * k, cy - 7 * k, col);   // solid bow
}
void relRing(int cx, int cy, int R, bool bowFree) {   // bowFree: leave out the 0 tick and label (AUTO puts the heading badge there)
  uint32_t ring = th().ring;
  ringW(cx, cy, R, 2, C(ring));
  // close-hauled sectors: flush with (covering) the ring line, as deep as the 30 / 60 marker lines (ringTick: R-18)
  arcBand(cx, cy, R - 18, R + 1, -60, -20, th().port);
  arcBand(cx, cy, R - 18, R + 1, 20, 60, th().stbd);
  for (int a = bowFree ? 10 : 0; a < 360; a += 10) ringTick(cx, cy, R, a, a);
  // every 30 degrees, 0..180 each side (smaller font on the smaller ring of the combined screen)
  bool big = R > 180;
  const int L[] = {0, 30, 60, 90, 120, 150, 180, 210, 240, 270, 300, 330};
  for (int a : L) { if (bowFree && a == 0) continue; float lx, ly; polarPt(cx, cy, a, R - (big ? 38 : 32), lx, ly);
    txt(big ? F_IDL : F_IDS, a == 0 ? th().cardinalN : th().cardinal, lroundf(lx), lroundf(ly) + (big ? 8 : 7), String(a > 180 ? 360 - a : a), 1); }
}
// title + AWS/TWS label + boat icon shared by the WIND and combined screens; returns whether the main wind is available
// cfg.windTrue: 0 = apparent (AWS big, blue arrow = AWA, yellow tick = TWA); 1 = true (TWS big, yellow arrow = TWA, blue tick = AWA)
// top right: the sail-plan icon (tap: sail-plan pop-up). The AWS/TWS/HDG label sits inside the ring (windModeLabel).
// cfg.hdgView: 0 = wind ring (AWS/TWS by windTrue), 1 = HDG (heading-up card), 2 = CMP (north-up compass, true wind;
// WIND screen only - the Combined screen shows TWS then)
bool hdgOn() { return cfg.hdgView == 1; }
bool cmpOn() { return cfg.hdgView == 2 && page == P_WIND; }
bool windHeader() {
  sailHeaderIcon();
  txt(F_ITXT, th().title, 16, 34, String("WIND (") + wuName() + ")");
  if (hdgOn()) return inst.aws.ok();   // HDG view shows apparent wind on a compass card
  float twa, tws; return cfg.windTrue ? trueWind(twa, tws) : inst.aws.ok();
}
String hdgTxt() { return inst.hdg.ok() ? String((int)lroundf(inst.hdg.v) % 360) : String("--"); }
uint32_t windMainCol() { return cfg.windTrue ? th().trendWind : th().trend; }
float windMainSpeed() { float twa, tws; if (cfg.windTrue) return trueWind(twa, tws) ? tws : NAN; return inst.aws.v; }
// ring + other-wind tick + N badge + main wind arrow
// the boat's heading in a white pill at the bow of a ring (replaces the 0 label)
void headingBadge(int bx, int by) {
  String h = inst.hdg.ok() ? String((int)lroundf(inst.hdg.v) % 360) + "\xC2\xB0" : String("--");
  int w = max(68, textW(F_ITXT, h) + 24);
  bool ok = inst.hdg.ok();   // no heading: a quiet outline-style badge, not a lit one
  cv->fillRoundRect(bx - w / 2, by - 16, w, 32, 16, C(ok ? th().cardinalN : mix(th().bg, th().ringMinor, 0.6f)));
  txt(F_ITXT, ok ? th().bg : th().nodata, bx, by + 9, h, 1);
}
void windMarks(int cx, int cy, int R, bool nBadge);
void windDial(int cx, int cy, int R, bool bowFree) { relRing(cx, cy, R, bowFree); windMarks(cx, cy, R, true); }
// HDG view: heading-up compass card with the apparent wind on it (AWA arrow, TWA tick); the angles are relative
// to the bow, which is up on a heading-up card, so they sit at the same place as on the wind ring
void hdgWindDial(int cx, int cy, int R) {
  compassCard(cx, cy, R, inst.hdg.ok() ? inst.hdg.v : 0, true);
  int keep = cfg.windTrue; cfg.windTrue = 0; windMarks(cx, cy, R, false); cfg.windTrue = keep;
  // no heading (card drawn north-up) and no apparent angle (e.g. WS85 with its mark to north, item 30, 8 Dec 2026):
  // the true wind direction arrow, yellow, as on the CMP view
  if (!inst.hdg.ok() && !inst.awa.ok()) { float twd = twdNow(); if (!isnan(twd)) windArrow(cx, cy, R, twd, th().trendWind); }
}
// other-wind tick, N badge (optional) and the main wind arrow
void windMarks(int cx, int cy, int R, bool nBadge) {
  bool tMode = cfg.windTrue;
  float twa, tws; bool tw = trueWind(twa, tws), aOk = inst.awa.ok();
  float mainA = tMode ? twa : inst.awa.v, tickA = tMode ? inst.awa.v : twa;
  bool mainOk = tMode ? tw : aOk, tickOk = tMode ? aOk : tw;
  uint32_t mainC = windMainCol(), tickC = tMode ? th().trend : th().trendWind;
  if (tickOk) {   // the other wind: short tick just inside the ring
    float x0, y0, x1, y1; polarPt(cx, cy, tickA, R - 28, x0, y0); polarPt(cx, cy, tickA, R - 3, x1, y1);
    tline(x0, y0, x1, y1, 6, tickC);
  }
  if (nBadge && inst.hdg.ok()) {   // north: an "N" badge on the ring, turning with the boat's heading
    float nx, ny; polarPt(cx, cy, -inst.hdg.v, R, nx, ny);
    cv->fillCircle(lroundf(nx), lroundf(ny), 14, C(th().cardinalN));
    txt(F_ILAB, th().bg, lroundf(nx), lroundf(ny) + 7, "N", 1);
  }
  if (mainOk) {   // arrow on the ring pointing inward, from where the wind comes
    windArrow(cx, cy, R, mainA, mainC);
  }
}
void drawWindPage() {
  cv->fillScreen(C(th().bg));
  bool ok = windHeader();
  if (cmpOn()) { drawWindCompassView(); return; }
  // the trend is drawn first and the ring over it: the ring's ticks and numbers stay readable, the trend stays whole
  if (hdgOn()) {   // HDG: heading-up compass card with the apparent wind on it, AWS big in the middle, AWS trend
    trendLine(awsHist, TR_X0, TR_X1, TR_Y0, TR_Y1, th().trend, false, 2);
    hdgWindDial(240, 240, CP_R);
    headingBadge(240, 240 - CP_R);
    bigReading(ok ? windS(inst.aws.v) : String("--"), ok ? th().num : th().nodata);
    windModeLabel();
    trendLabels();
    noDataPillFor(inst.aws.ok(), "No wind data");
    return;
  }
  trendLine(cfg.windTrue ? twsHist : awsHist, TR_X0, TR_X1, TR_Y0, TR_Y1, windMainCol(), false, 2);   // under the ring
  windDial(240, 240, CP_R, inst.hdg.ok());
  if (inst.hdg.ok()) headingBadge(240, 240 - CP_R);   // heading at the bow, like AUTO HDG (the 0 stays when there is no heading)
  bigReading(ok ? windS(windMainSpeed()) : String("--"), ok ? th().num : th().nodata);
  windModeLabel();
  trendLabels();
  noDataPillFor(ok, "No wind data");
}
// tap the title: wind unit (shared with the true-wind screen); tap "AWS"/"TWS" by the boat: switch apparent <-> true
bool windModeHit(int x, int y) { int ly = windLabelY(); return abs(x - 240) <= 60 && y >= ly - 38 && y <= ly + 14; }   // the label in the ring
void windModeToggle() { cfg.windTrue ^= 1; Serial.printf("Wind mode: %s\n", cfg.windTrue ? "TWS" : "AWS"); render(); saveConfig(); }
// WIND screen: AWS -> TWS -> HDG -> CMP -> AWS; Combined: AWS -> TWS -> HDG -> AWS
// (HDG / CMP are kept apart from windTrue, so other screens still show AWS/TWS; CMP keeps windTrue = TWS)
void windViewCycle() {
  if (cfg.hdgView == 2) { cfg.hdgView = 0; cfg.windTrue = 0; }
  else if (cfg.hdgView == 1) { if (page == P_WIND) { cfg.hdgView = 2; cfg.windTrue = 1; } else { cfg.hdgView = 0; cfg.windTrue = 0; } }
  else if (cfg.windTrue) cfg.hdgView = 1;
  else cfg.windTrue = 1;
  Serial.printf("Wind view: %s\n", cfg.hdgView == 2 ? "CMP" : cfg.hdgView ? "HDG" : cfg.windTrue ? "TWS" : "AWS"); render(); saveConfig();
}
void windTap(int x, int y) {
  if (windModeHit(x, y)) { windViewCycle(); return; }
  trueWindTap(x, y);
}

// ---------------------------------------------------------------- Combined (first screen): WIND dial on top, SPEED | DEPTH below
// Same look as the single screens, no trend lines. Taps: title = wind unit, AWS/TWS = wind mode,
// lower left = speed unit, lower right = depth unit (m/ft). Shallow alarm makes the depth blink red.
const int CB_CY = 190, CB_R = 150;               // smaller wind ring, nudged up (same as the AUTO screen)
const int CB_LBL_Y = 334, CB_NUM_Y = 455;         // bottom row: labels, number baselines (106 px digits, clear of the labels)
const float CB_WIND_K = 1.2f, CB_NUM_K = 1.15f;   // zoom of the 92 px font: number in the ring (110 px), bottom row (106 px)
// bottom-row number (Combined, ANCHOR). While the alert lane is up the digits shrink (57 px) and sit above it, so the
// lane never covers them (2 Dec 2026 test finding).
int cbNumY() { return alertsLaneActive() ? 402 : CB_NUM_Y; }
void cbNum(uint32_t col, int cx, const String &s, int maxW = 220, float scale = 1.0f) {   // maxW: column width; scale: smaller digits (ANCHOR)
  bool ln = alertsLaneActive(); float k = (ln ? 0.62f : CB_NUM_K) * scale; int y = cbNumY();
  if (textW(F_IXL, s) * k > maxW) k *= (float)maxW / (textW(F_IXL, s) * k);   // e.g. "330" ft in a narrow column
  if (!condensedNum(F_IXL, k, col, cx, y, s, ln ? 8 : 13, ln ? 4 : 6, maxW)) txtZoom(F_IXL, k, col, cx, y, s, 1);
}
// big number in the smaller ring (Combined, AUTO): 110 px for up to 2 digits, 92 px for 3 (headings) so it clears the ring labels
void ringNumber(const String &s, uint32_t col) {
  int digits = 0; for (char c : s) if (c != '.') digits++;
  if (digits <= 2) txtZoom(F_IXL, CB_WIND_K, col, 240, CB_CY + 55, s, 1);
  else txtScaled(F_IXL, 1, col, 240, CB_CY + 46, s, 1);
}
// AWS / TWS / HDG inside the ring, between the heading badge and the big number (tap to switch), arrow colour
int windLabelY() { return (page == P_COMBINED ? CB_CY - CB_R : 240 - CP_R) + 82; }
void windModeLabel() {
  if (cmpOn()) { txt(F_ITXT, th().trendWind, 240, windLabelY(), "CMP", 1); return; }
  txt(F_ITXT, hdgOn() ? th().num : windMainCol(), 240, windLabelY(), hdgOn() ? "HDG" : cfg.windTrue ? "TWS" : "AWS", 1);
}
void drawCombinedPage() {
  cv->fillScreen(C(th().bg));
  bool ok = windHeader();
  if (hdgOn()) {   // HDG: heading-up compass card with the apparent wind on it, AWS big in the middle
    hdgWindDial(240, CB_CY, CB_R);
    headingBadge(240, CB_CY - CB_R);
    ringNumber(ok ? windS(inst.aws.v) : String("--"), ok ? th().num : th().nodata);
  } else {
    windDial(240, CB_CY, CB_R, inst.hdg.ok());
    if (inst.hdg.ok()) headingBadge(240, CB_CY - CB_R);
    ringNumber(ok ? windS(windMainSpeed()) : String("--"), ok ? th().num : th().nodata);   // 110 px, ink-centred in the ring
  }
  windModeLabel();
  // bottom row
  const int dv0 = CB_CY + CB_R + 22;   // starts clear below the ring's 180 tick and a bottom N / E / S / W letter
  cv->drawFastVLine(240, dv0, cbNumY() - 6 - dv0, C(th().ring));
  txt(F_ILAB, th().title, 16, CB_LBL_Y, String("SPEED (") + suName() + ")");
  txt(F_ILAB, th().title, 464, CB_LBL_Y, String("DEPTH (") + huName() + ")", 2);
  bool sOk = inst.sog.ok();
  cbNum(sOk ? th().num : th().nodata, 122, sOk ? speedTxt(sogShown()) : String("--"));   // condensed "5.9", like the SPEED screen
  bool dOk = inst.depth.ok(), al = shallowAlarm();
  uint32_t dc = !dOk ? th().nodata : al ? (blinkOn() ? th().alarm : th().alarmDim) : th().num;
  cbNum(dc, 358, dOk ? depthTxt(inst.depth.v) : String("--"));   // condensed when shallow in metres ("3.4")
  // shallow alarm bell under the unit "(ft)", beside the top of the depth number
  if (cfg.alarmOn) bellIconSmall(464 - textW(F_ILAB, String("(") + huName() + ")") / 2, CB_LBL_Y + 30, al && !blinkOn() ? th().alarmDim : th().alarm);
  noDataPill();   // y 240 like every screen
}
void combinedTap(int x, int y) {
  if (windModeHit(x, y)) { windViewCycle(); return; }
  if (B_TITLE.hit(x, y)) { trueWindTap(x, y); return; }
  if (!cfg.uLock && y >= CB_LBL_Y - 40) {
    if (x < 240) { cfg.su = (cfg.su + 1) % 3; render(); saveConfig(); }   // kts -> mph -> km/h
    else { cfg.hu ^= 1; render(); saveConfig(); }                           // m <-> ft
  }
}

// ---------------------------------------------------------------- POSITION: GPS position big at the top, SPEED | DEPTH | WIND below
// Position in degrees and decimal minutes (like a chart plotter). Taps on the bottom row: speed unit, m/ft, AWS/TWS.
// 7 Dec 2026: moved down 18 px (was 286 / 392) to sit midway between the divider line and the page dots
const int PS_LBL_Y = 304, PS_NUM_Y = 410;   // bottom row: labels, number baselines (digits at 80%)
// cfg.posFmt: 0 = 56° 12.000' N (degrees + decimal minutes), 1 = 56° 12' 00.0" N (deg min sec), 2 = 56.20000° N (decimal degrees)
// the number part only; the hemisphere letter is drawn in its own column (see drawPositionPage)
String posTxt(float v, bool isLat) {
  char b[40]; float a = fabsf(v);
  if (cfg.posFmt == 2) snprintf(b, sizeof b, isLat ? "%08.5f\xC2\xB0" : "%09.5f\xC2\xB0", a);
  else if (cfg.posFmt == 1) {
    long t = lroundf(a * 36000.0f);          // tenths of a second
    snprintf(b, sizeof b, isLat ? "%02ld\xC2\xB0 %02ld' %04.1f\"" : "%03ld\xC2\xB0 %02ld' %04.1f\"", t / 36000, (t / 600) % 60, (t % 600) / 10.0f);
  } else {
    long t = lroundf(a * 60000.0f);          // thousandths of a minute
    snprintf(b, sizeof b, isLat ? "%02ld\xC2\xB0 %06.3f'" : "%03ld\xC2\xB0 %06.3f'", t / 60000, (t % 60000) / 1000.0f);
  }
  return String(b);
}
String posNoData(bool isLat) {   // dashes in the shape of the chosen format
  if (cfg.posFmt == 2) return isLat ? "--.-----\xC2\xB0" : "---.-----\xC2\xB0";
  if (cfg.posFmt == 1) return isLat ? "--\xC2\xB0 --' --.-\"" : "---\xC2\xB0 --' --.-\"";
  return isLat ? "--\xC2\xB0 --.---'" : "---\xC2\xB0 --.---'";
}
void posColumn(int cx, const String &label, uint32_t lc, const String &v, uint32_t col) {
  txt(F_ILAB, lc, cx, PS_LBL_Y, label, 1);
  // 2 Dec 2026: digits at 80% (74 px) for more air between the three columns
  const float K = 0.8f;
  if (condensedNum(F_IXL, K, col, cx, PS_NUM_Y, v, 9, 4, 140)) return;
  if (textW(F_IXL, v) * K <= 140) txtZoom(F_IXL, K, col, cx, PS_NUM_Y, v, 1);
  else txtScaled(F_IL, 1, col, cx, PS_NUM_Y, v, 1);   // e.g. "123" ft: smaller font
}
void drawPositionPage() {
  cv->fillScreen(C(th().bg));
  txt(F_ITXT, th().title, 16, 34, "POSITION");
  bool pOk = inst.lat.ok() && inst.lon.ok();
  satIcon(ICON_X, ICON_Y, pOk ? th().ok : th().off, pOk && inst.sats.ok() ? (int)lroundf(inst.sats.v) : -1);
  uint32_t pc = pOk ? th().num : th().nodata;
  // lat above lon; degrees, minutes and seconds each in their own right-aligned column (7 Dec 2026: the font's narrow "1"
  // made "122° 14'" shorter than "47° 44'", so aligning only the whole string let the columns drift), N/S and E/W in a
  // column after it; the block is centred on the screen. Decimal degrees: whole degrees and ".xxxxx°" are the columns.
  { String la = pOk ? posTxt(inst.lat.v, true) : posNoData(true), lo = pOk ? posTxt(inst.lon.v, false) : posNoData(false);
    String hLa = pOk && inst.lat.v < 0 ? "S" : "N", hLo = pOk && inst.lon.v < 0 ? "W" : "E";
    String pa[2][3], *pp[2] = { pa[0], pa[1] }; int n = 0;
    for (int r = 0; r < 2; r++) {   // split into columns at the spaces (or before the '.' for decimal degrees)
      String s = r ? lo : la; int k = 0;
      while (s.length() && k < 3) {
        int cut = cfg.posFmt == 2 ? (k == 0 ? s.indexOf('.') : -1) : s.indexOf(' ');
        if (cut < 0 || k == 2) { pp[r][k++] = s; break; }
        pp[r][k++] = s.substring(0, cut); s = s.substring(cfg.posFmt == 2 ? cut : cut + 1);
      }
      n = max(n, k);
    }
    int sp = cfg.posFmt == 2 ? 0 : max(8, textW(F_ICOR, "0 0") - 2 * textW(F_ICOR, "0"));
    // right edge of the drawn ink (not the box width): glyphs like "1" have a wide left bearing, so aligning on the
    // box width alone still lets the columns drift by a few pixels
    auto inkR = [](const String &s) { int16_t x1, y1; uint16_t w, h; cv->setFont(F_ICOR); cv->getTextBounds(s.c_str(), 0, 0, &x1, &y1, &w, &h); return (int)x1 + (int)w; };
    auto put = [&](const String &s, int xr, int y, bool left) {
      putText(F_ICOR, pc, left ? xr : xr - inkR(s), y, s); };
    int wc[3] = { 0, 0, 0 }, wB = 0;
    for (int c = 0; c < n; c++) { wc[c] = max(inkR(pa[0][c]), inkR(pa[1][c])); wB += wc[c] + (c ? sp : 0); }
    // "LAT" / "LON" in front, in the label font of SPEED / DEPTH, centred on the digits' height (7 Dec 2026)
    int wL = max(textW(F_ILAB, "LAT"), textW(F_ILAB, "LON")), lgap = 14;
    int wH = textW(F_ICOR, "W"), gap = 16, x0 = 240 - (wL + lgap + wB + gap + wH) / 2, xr = x0 + wL + lgap;
    txt(F_ILAB, th().title, x0, 132 - 14, "LAT"); txt(F_ILAB, th().title, x0, 196 - 14, "LON");
    for (int c = 0; c < n; c++) {
      // decimal degrees: whole degrees right-aligned, ".xxxxx°" starts right after them so the points line up
      bool frac = cfg.posFmt == 2 && c == 1;
      int xs = xr + (c ? sp : 0); xr = xs + wc[c];
      put(pa[0][c], frac ? xs : xr, 132, frac); put(pa[1][c], frac ? xs : xr, 196, frac);
    }
    txt(F_ICOR, pc, xr + gap, 132, hLa); txt(F_ICOR, pc, xr + gap, 196, hLo); }
  cv->drawFastHLine(24, 238, 432, C(th().ring));
  cv->drawFastVLine(160, PS_LBL_Y - 30, PS_NUM_Y - PS_LBL_Y + 30, C(th().ring)); cv->drawFastVLine(320, PS_LBL_Y - 30, PS_NUM_Y - PS_LBL_Y + 30, C(th().ring));
  bool wOk = !isnan(windMainSpeed()) && (cfg.windTrue || inst.aws.ok());
  posColumn(80, String(cfg.windTrue ? "TWS" : "AWS") + " (" + wuName() + ")", windMainCol(), wOk ? windS(windMainSpeed()) : String("--"), wOk ? th().num : th().nodata);
  bool sOk = inst.sog.ok();
  posColumn(240, String("SPEED (") + suName() + ")", th().title, sOk ? speedTxt(sogShown()) : String("--"), sOk ? th().num : th().nodata);
  bool dOk = inst.depth.ok(), al = shallowAlarm();
  uint32_t dc = !dOk ? th().nodata : al ? (blinkOn() ? th().alarm : th().alarmDim) : th().num;
  String dl = String("DEPTH (") + huName() + ")";
  posColumn(400, dl, th().title, dOk ? depthTxt(inst.depth.v) : String("--"), dc);
  // shallow-alarm bell beside the title, as on ANCHOR (2 Dec 2026: it was missing here)
  if (cfg.alarmOn) bellIconSmall(400 + textW(F_ILAB, dl) / 2 + 14, PS_LBL_Y + 1, al && !blinkOn() ? th().alarmDim : th().alarm);
  noDataPill();
}
void positionTap(int x, int y) {
  if (!cfg.uLock && y >= 72 && y < 230) { cfg.posFmt = (cfg.posFmt + 1) % 3; render(); saveConfig(); return; }   // position: next format
  if (y < 240) return;
  if (x < 160) windModeToggle();                                          // AWS <-> TWS
  else if (cfg.uLock) return;
  else if (x < 320) { cfg.su = (cfg.su + 1) % 3; render(); saveConfig(); }   // kts -> mph -> km/h
  else { cfg.hu ^= 1; render(); saveConfig(); }                          // m <-> ft
}

// ---------------------------------------------------------------- AUTO (first screen): autopilot
// Same wind ring as the combined screen; actual heading in a badge at the bow, locked heading big in the middle,
// tack buttons beside the ring, -10 -1 +1 +10 along the bottom. Wheel icon green while the pilot holds a heading.
// Controls: hold the wheel ~1 s = engage (AUTO, locks the current heading) / standby; hold a Tack button ~1 s = tack
// (only in AUTO); tap -10/-1/+1/+10 = change the locked heading (only in AUTO). The big number only changes when the
// pilot reports the new locked heading; no answer within 2 s shows "No response from pilot".
// Pilot link is the SIMULATION (emulator) for now, see pilotSend().
const Btn B_TACKP{8, 262, 96, 68}, B_TACKS{376, 262, 96, 68};   // "Tack" + "hold 1 s" inside (3 Dec 2026)
const int AP_BW = 108, AP_GAP = 8, AP_X0 = (480 - 4 * AP_BW - 3 * AP_GAP) / 2, AP_BY = 356, AP_BH = 92;
// while the alert lane is up (bottom 414..468) the -10..+10 buttons get shorter so the lane fits under them
Btn apBtn(int i) { return Btn{AP_X0 + i * (AP_BW + AP_GAP), AP_BY, AP_BW, alertsLaneActive() ? 52 : AP_BH}; }
void wheelIcon(int cx, int cy, uint32_t col) {   // ~52 px ship's wheel: rim, hub, 3 spokes, 8 handles
  const float k = ICON_K * 1.2f, r = 10.5f * k;   // a bit larger than the other status icons: its thin rim reads smaller
  ringW(cx, cy, lroundf(r), 3, C(col));
  cv->fillCircle(cx, cy, lroundf(3 * k), C(col));
  for (int a = 0; a < 360; a += 120) { float x, y; polarPt(cx, cy, a, r, x, y); tline(cx, cy, x, y, 2.5f, col); }
  for (int a = 0; a < 360; a += 45) { float x0, y0, x1, y1; polarPt(cx, cy, a, r, x0, y0); polarPt(cx, cy, a, r + 3.5f * k, x1, y1); tline(x0, y0, x1, y1, 3.5f, col); }
}
void apButton(const Btn &b, uint32_t edge, uint32_t fill, uint32_t col, const String &lab, const uint8_t *f, int dir, const char *sub = nullptr) {
  if (fill != th().bg) cv->fillRoundRect(b.x, b.y, b.w, b.h, 12, C(fill));
  else alRRect(b.x, b.y, b.w, b.h, 12, edge, 2);
  int tw = textW(f, lab), cy = b.y + b.h / 2;
  if (sub) { txt(F_TICK, mix(th().bg, col, 0.8f), b.x + b.w / 2, b.y + b.h - 10, sub, 1); cy -= 9; }   // small second line
  if (dir == 0) { txtScaled(f, 1, col, b.x + b.w / 2, cy + 21, lab, 1); return; }   // +-1 / +-10 (logisoso42: ~42 px digits)
  int gap = 8, tri_w = 12, total = tri_w + gap + tw, x0 = b.x + (b.w - total) / 2;   // tack: small triangle + word
  if (dir < 0) { tri(x0, cy, x0 + tri_w, cy - 9, x0 + tri_w, cy + 9, col); txt(f, col, x0 + tri_w + gap, cy + 8, lab); }
  else { txt(f, col, x0, cy + 8, lab); int tx = x0 + tw + gap; tri(tx + tri_w, cy, tx, cy - 9, tx, cy + 9, col); }
}
bool pilotPresent() { return inst.apAuto.ok(); }
bool pilotAuto() { return pilotPresent() && inst.apAuto.v > 0.5f; }   // engaged (HDG or WIND)
// screen mode: while engaged it follows the pilot (2 = wind vane); in standby it is the chosen view (cfg.apView 0 WIND / 1 HDG)
bool apWindView() { return pilotAuto() ? inst.apAuto.v > 1.5f : cfg.apView == 0; }
bool pilotNoReply() { return apSeqSent > apSeqAck && millis() - apCmdAt > 2000; }
// Tack rules, as Raymarine Evolution / Axiom do it: a tack always goes THROUGH the wind (never a gybe), only when
// sailing upwind, so only the button that turns the boat into the wind is active (dir -1 = turn to port, +1 = starboard).
// WIND mode: the pilot mirrors the locked wind angle. HDG mode: the pilot's "Auto Turn" (Raymarine default 90 deg).
// HDG without wind data: both directions allowed (nothing to check against).
const char *tackBlock(int dir) {   // nullptr = allowed, else the reason
  if (!pilotAuto()) return "Engage the pilot first";
  if (!inst.awa.ok()) return apWindView() ? "No wind data" : nullptr;
  if (fabsf(inst.awa.v) >= 90) return "Tack only when sailing upwind";
  if ((inst.awa.v > 0 ? 1 : -1) != dir) return "Tack turns through the wind: use the other side";
  return nullptr;
}
// 1 = wheel (engage/standby), 2 = tack port, 3 = tack starboard, 4 = title (WIND/HDG), 0 = none
int autoHoldTarget(int x, int y) { return (x >= 396 && y < 106) ? 1 : B_TACKP.hit(x, y) ? 2 : B_TACKS.hit(x, y) ? 3 : B_TITLE.hit(x, y) ? 4 : 0; }
bool autoHoldShowing() { return page == P_AUTO && T.down && !T.held && autoHoldTarget(T.sx, T.sy) &&
                                abs(T.lx - T.sx) < 15 && abs(T.ly - T.sy) < 15; }
void pilotSend(const char *cmd) {
  if (!pilotPresent()) { toast("No autopilot data"); return; }
  String body = String("PFSAC,") + cmd + "," + String(++apSeqSent);
  uint8_t cs = 0; for (char c : body) cs ^= (uint8_t)c;
  char tail[8]; snprintf(tail, sizeof tail, "*%02X\r\n", cs);
  String line = "$" + body + tail;
  nmeaUdp.beginPacket(nmeaSrc, PILOT_PORT); nmeaUdp.write((const uint8_t *)line.c_str(), line.length()); nmeaUdp.endPacket();
  apCmdAt = millis();
  Serial.printf("AUTO: sent %s (seq %lu) to %s\n", cmd, (unsigned long)apSeqSent, nmeaSrc.toString().c_str());
}
// HDG mode ring: compass card turning with the boat (heading at the top), N/E/S/W + every 30 degrees,
// locked-heading marker (white arrow) on the rim
// eastWest: also write 90 and 270 inside the ring (WIND / Combined HDG view; AUTO keeps them off, by the Tack buttons)
void compassCard(int cx, int cy, int R, float hdg, bool eastWest) {
  uint32_t ring = th().ring;
  ringW(cx, cy, R, 2, C(ring));
  for (int b = 0; b < 360; b += 10) {
    float s = b - hdg; float d = fmodf(s + 540, 360) - 180;   // screen angle, -180..180 from the top
    if (fabsf(d) < 14) continue;                               // keep the bow badge clear
    bool card = b % 90 == 0, mid = b % 30 == 0;
    if (card) { if (fabsf(d) >= 18) ringLetter(cx, cy, R, s, b); }   // N / E / S / W on the ring
    else ringTick(cx, cy, R, s, b);
    if (mid && fabsf(d) >= 18 && (!card || (eastWest && b != 0))) {   // with eastWest: 90, 180, 270 labelled too
      bool big = R > 180;   // bigger labels on the full-size WIND screen ring, like relRing
      float lx, ly; polarPt(cx, cy, s, R - (big ? 38 : 32) - cardLabelIn(s, b), lx, ly);
      txt(big ? F_IDL : F_IDS, th().cardinal, lroundf(lx), lroundf(ly) + (big ? 8 : 7), String(b), 1);
    }
  }
}
void drawAutoPage() {
  cv->fillScreen(C(th().bg));
  bool wind = apWindView();
  txt(F_ITXT, th().title, 16, 34, wind ? "AUTO WIND" : "AUTO HDG");
  bool act = pilotAuto(), locked = inst.apLock.ok() && act, hOk = inst.hdg.ok();
  wheelIcon(ICON_X, ICON_Y, locked ? th().ok : th().off);
  int hold = autoHoldShowing() ? autoHoldTarget(T.sx, T.sy) : 0;
  float hp = hold ? min(1.0f, (millis() - T.t0) / 900.0f) : 0;   // hold progress (the hold fires at 900 ms)
  if (wind) {   // the wind vane steers by APPARENT wind, so the main arrow is always AWA here (whatever the WIND screen shows)
    int keep = cfg.windTrue; cfg.windTrue = 0; windDial(240, CB_CY, CB_R, true); cfg.windTrue = keep;
  }
  else {
    compassCard(240, CB_CY, CB_R, hOk ? inst.hdg.v : 0, false);
    if (locked && hOk) {   // locked heading: white triangle just inside the ring, pointing out (visible below the badge when on course)
      float a = inst.apLock.v - inst.hdg.v, tx, ty, lx, ly, rx, ry;
      polarPt(240, CB_CY, a, CB_R - 20, tx, ty); polarPt(240, CB_CY, a - 6, CB_R - 40, lx, ly); polarPt(240, CB_CY, a + 6, CB_R - 40, rx, ry);
      tri(tx, ty, lx, ly, rx, ry, th().num);
    }
  }
  if (wind && locked) {   // wind vane: locked apparent wind angle, short white tick inside the ring
    float x0, y0, x1, y1; polarPt(240, CB_CY, inst.apLock.v, CB_R - 30, x0, y0); polarPt(240, CB_CY, inst.apLock.v, CB_R - 16, x1, y1);
    tline(x0, y0, x1, y1, 5, th().num);
  }
  headingBadge(240, CB_CY - CB_R);   // actual heading at the bow (where the 0 was)
  // engage / standby hold: a wide ring around the big number, well clear of the finger on the wheel
  if (hold == 1) {
    cv->drawCircle(240, CB_CY, 104, C(th().ringMinor));
    arcBand(240, CB_CY, 97, 111, 0, 360 * hp, act ? th().off : th().ok);   // 14 px wide, between the (bigger) digits and the ring labels
  }
  // big number: HDG = locked heading; WIND = locked apparent wind angle (red port / green starboard).
  // Not engaged: the actual heading / wind angle in grey.
  String bigS = "--"; uint32_t bc = th().nodata;
  if (wind) {
    float a = locked ? inst.apLock.v : (inst.awa.ok() ? inst.awa.v : NAN);
    if (!isnan(a)) { bigS = String((int)lroundf(fabsf(a))); if (locked) bc = a < 0 ? th().port : th().stbd; }
  } else {
    float hv = locked ? inst.apLock.v : (hOk ? inst.hdg.v : NAN);
    if (!isnan(hv)) { bigS = String((int)lroundf(hv) % 360); if (locked) bc = th().num; }
  }
  if (bigS == "--") ringNumber(bigS, bc);
  else {   // degrees (3 Dec 2026): a ring-shaped degree sign after the digits; 3 digits one size down (78 px) so the
           // number and the sign clear the ring's labels; 2 digits stay centred with the sign hanging right
    bool three = bigS.length() >= 3; float k = three ? 0.85f : CB_WIND_K, H = 92 * k;
    int w = lroundf(textW(F_IXL, bigS) * k), r = lroundf(H * 0.09f), t = max(3, (int)lroundf(H * 0.05f)), gap = lroundf(H * 0.06f);
    int base = three ? CB_CY + 39 : CB_CY + 55, cx = three ? 240 - (gap + 2 * r) / 2 : 240;
    txtZoom(F_IXL, k, bc, cx, base, bigS, 1);
    int dx = cx + w / 2 + gap + r, dy = lroundf(base - H + r);
    ringW(dx, dy, r, t, C(bc));
  }
  // tack beside the ring, adjust row along the bottom
  // buttons are faded unless the pilot is engaged (they only work in AUTO)
  uint32_t pc = act ? th().port : mix(th().bg, th().port, 0.35f), sc = act ? th().stbd : mix(th().bg, th().stbd, 0.35f);
  uint32_t pf = mix(th().bg, th().port, act ? 0.22f : 0.10f), sf = mix(th().bg, th().stbd, act ? 0.22f : 0.10f);
  bool tpOk = !tackBlock(-1), tsOk = !tackBlock(1);   // only the tack through the wind is lit
  uint32_t tpc = tpOk ? th().port : mix(th().bg, th().port, 0.35f), tsc = tsOk ? th().stbd : mix(th().bg, th().stbd, 0.35f);
  if (hold == 2 && tpOk) cv->fillRoundRect(B_TACKP.x, B_TACKP.y, lroundf(B_TACKP.w * hp), B_TACKP.h, 12, C(mix(th().bg, th().port, 0.4f)));
  if (hold == 3 && tsOk) cv->fillRoundRect(B_TACKS.x + B_TACKS.w - lroundf(B_TACKS.w * hp), B_TACKS.y, lroundf(B_TACKS.w * hp), B_TACKS.h, 12, C(mix(th().bg, th().stbd, 0.4f)));
  apButton(B_TACKP, tpc, th().bg, tpc, "Tack", F_ITXT, -1, "hold 1 s");
  apButton(B_TACKS, tsc, th().bg, tsc, "Tack", F_ITXT, 1, "hold 1 s");
  const char *L[] = {"-10", "-1", "+1", "+10"};
  for (int i = 0; i < 4; i++) apButton(apBtn(i), 0, i < 2 ? pf : sf, i < 2 ? pc : sc, L[i], F_ICOR, 0);
  if (instNoData()) noDataPill();   // y 240 like every screen
  // problems: the red pill, in the middle like every screen (7 Dec 2026: was y 300, by the ring's 150 labels)
  else if (!pilotPresent()) pillMsg(NODATA_PILL_Y, "No autopilot data");
  else if (pilotNoReply()) pillMsg(NODATA_PILL_Y, "No response from pilot");
  else if (!act) holdHint();   // "Hold / to engage" under the wheel; nothing to disengage
}
// press and hold on AUTO (called from loop() when the hold fires); returns true if it was for this screen
bool autoHold(int x, int y) {
  int t = autoHoldTarget(x, y);
  if (t == 1) { if (!pilotPresent()) { toast("No autopilot data"); return true; }
    pilotSend(pilotAuto() ? "STBY" : apWindView() ? "WIND" : "AUTO"); render(); return true; }   // engage in the mode shown
  if (t == 4) {   // title: switch WIND <-> HDG (while engaged this switches the pilot itself, so it needs the hold)
    bool toWind = !apWindView(); cfg.apView = toWind ? 0 : 1; saveConfig();
    if (pilotAuto()) pilotSend(toWind ? "WIND" : "AUTO");
    render(); return true;
  }
  if (t == 2 || t == 3) {
    const char *why = tackBlock(t == 2 ? -1 : 1);
    if (why) { toast(why); return true; }
    pilotSend(t == 2 ? "TACKP" : "TACKS"); render(); return true;
  }
  for (int i = 0; i < 4; i++) if (apBtn(i).hit(x, y)) return true;   // a long press on +-1/10 does nothing (not "start screen")
  return false;
}
void autoTap(int x, int y) {
  if (autoHoldTarget(x, y) == 1) { toast(pilotAuto() ? "Hold the wheel for standby" : "Hold the wheel to engage"); return; }
  if (autoHoldTarget(x, y) == 4) {   // title tap: in standby just switch the view; engaged, the pilot mode changes only by a hold
    if (pilotAuto()) { toast(apWindView() ? "Hold to switch pilot to HDG" : "Hold to switch pilot to WIND"); return; }
    cfg.apView ^= 1; render(); saveConfig(); return;
  }
  if (autoHoldTarget(x, y)) { const char *why = tackBlock(autoHoldTarget(x, y) == 2 ? -1 : 1); toast(why ? why : "Hold to tack"); return; }
  const char *L[] = {"-10", "-1", "+1", "+10"};
  for (int i = 0; i < 4; i++) if (apBtn(i).hit(x, y)) {
    if (!pilotPresent()) { toast("No autopilot data"); return; }
    if (!pilotAuto()) { toast("Pilot in standby"); return; }
    pilotSend(L[i]); render(); return;
  }
}
