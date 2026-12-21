// ===================================================================================
//  Monitor role: the Engine room screen, fed by the ESP32 sensor boxes (sketch fairseas-sensor).
//  Each box broadcasts on UDP port 1459 every 10 s, and at once when motion starts or stops:
//    $PFSEN,<name>,<uptime s>,<temp C>,<humidity %>,<motion now 0/1>,<motion events in 30 min>,<s since motion|-1>*CS
//    $PFSEH,<name>,<total>,<start>,<t>;<h>;<m>,...   the last 30 minutes (180 samples, one per 10 s, newest first),
//    sent in two packets of 90 (start 0 and 90) so each fits one UDP packet; empty field = no reading
//    $PFSTP,<name>,<id>:<temp C>,...   engine temperature probes (DS18B20, 3 Dec 2026), id = 16 hex digits, every 10 s
//  The box keeps the history, so a display that starts later shows the whole 30 minutes at once.
//  Displays only listen. Up to SENS_MAX boxes (e.g. port and starboard engine room); tap the title to switch.
// ===================================================================================

#define F_MWORD u8g2_font_fub20_tf   // "Detected" / "Quiet" (fits left of the graph)
const int SENS_PORT = 1459, SH_N = 180, SH_PKT = 90, SENS_MAX = 2;   // 180 x 10 s = 30 min
const uint32_t TEMP_COL = 0xf0997b, HUM_COL = 0x85b7eb, MOT_COL = 0xba7517, MOT_NOW = 0xef9f27, MOT_TXT = 0xfac775, MOT_BG = 0x2a1f0a;
const uint32_t SENS_STALE_MS = 30000;   // no packet for 30 s: show "--"

struct SensBox {
  char name[24] = "";
  IPAddress ip; uint32_t last = 0;            // last packet (millis)
  float t = NAN, h = NAN; int mNow = 0, ev = 0, since = -1; uint32_t sinceAt = 0;
  int n = 0; float th[SH_N], hh[SH_N]; uint8_t mh[SH_N];   // history, index 0 = newest
  static const int PR_MAX = 8;
  int pn = 0; char pid[PR_MAX][17]; float pt[PR_MAX]; uint32_t plast = 0;   // temperature probes ($PFSTP)
};
// probe tags (3 Dec 2026, found by warming each probe in a hand): the number written on each probe's tape.
// Probes not listed here show the last 4 digits of their id.
const char *const PROBE_TAGS[][2] = {
  {"28CCA2D3000000C5", "1"}, {"286537D6000000EB", "2"}, {"28A118DA0000002D", "3"}, {"28DDB0D300000056", "4"}};
String probeTag(const char *id) {
  for (auto &t : PROBE_TAGS) if (!strcasecmp(t[0], id)) return String(t[1]);
  return String(id).substring(12);
}
SensBox sbox[SENS_MAX]; int sboxCount = 0, sboxSel = 0;
WiFiUDP sensUdp; bool sensUp = false;

// split p at sep into out[] (in place); returns the number of fields
int sensSplit(char *p, char sep, char **out, int maxOut) {
  int n = 0;
  while (n < maxOut) { out[n++] = p; char *c = strchr(p, sep); if (!c) break; *c = 0; p = c + 1; }
  return n;
}
float sensNum(const char *s) { return (s && *s) ? atof(s) : NAN; }

int sensFind(const char *name, IPAddress ip) {
  for (int i = 0; i < sboxCount; i++) if (!strcmp(sbox[i].name, name)) return i;
  if (sboxCount >= SENS_MAX) return -1;
  SensBox &b = sbox[sboxCount];
  strncpy(b.name, name, sizeof b.name - 1); b.name[sizeof b.name - 1] = 0; b.ip = ip;
  Serial.printf("Sensor box \"%s\" found at %s\n", b.name, ip.toString().c_str());
  return sboxCount++;
}

bool sensLine(char *s, IPAddress ip) {
  bool hist = !strncmp(s, "$PFSEH,", 7), probes = !strncmp(s, "$PFSTP,", 7);
  if (!hist && !probes && strncmp(s, "$PFSEN,", 7)) return false;
  char *star = strrchr(s, '*'); if (!star) return false;
  uint8_t cs = 0; for (char *p = s + 1; p < star; p++) cs ^= (uint8_t)*p;
  if ((uint8_t)strtol(star + 1, nullptr, 16) != cs) return false;
  *star = 0;
  char *f[SH_PKT + 5]; int n = sensSplit(s + 7, ',', f, SH_PKT + 5);
  if (n < 2 || !*f[0]) return false;
  int i = sensFind(f[0], ip); if (i < 0) return false;
  SensBox &b = sbox[i];
  b.ip = ip; b.last = millis(); if (!b.last) b.last = 1;
  if (probes) {   // <id>:<temp C>, sorted by tag so each probe keeps its tile
    int k = 0;
    for (int j = 1; j < n && k < SensBox::PR_MAX; j++) {
      char *c = strchr(f[j], ':'); if (!c || c - f[j] != 16) continue;
      *c = 0; strlcpy(b.pid[k], f[j], 17); b.pt[k] = sensNum(c + 1); k++;
    }
    for (int a = 1; a < k; a++) for (int z = a; z > 0 && strcmp(probeTag(b.pid[z - 1]).c_str(), probeTag(b.pid[z]).c_str()) > 0; z--) {
      char tid[17]; strlcpy(tid, b.pid[z], 17); strlcpy(b.pid[z], b.pid[z - 1], 17); strlcpy(b.pid[z - 1], tid, 17);
      float tt = b.pt[z]; b.pt[z] = b.pt[z - 1]; b.pt[z - 1] = tt;
    }
    b.pn = k; b.plast = b.last;
    return true;
  }
  if (!hist) {
    if (n < 7) return false;
    b.t = sensNum(f[2]); b.h = sensNum(f[3]);
    b.mNow = atoi(f[4]) ? 1 : 0; b.ev = atoi(f[5]); b.since = atoi(f[6]); b.sinceAt = b.last;
  } else {
    if (n < 3) return false;
    bool oldFmt = strchr(f[2], ';') != nullptr;   // boxes from before 27 Nov evening: no <start>, one packet of 90
    int first = oldFmt ? 2 : 3;
    int total = min(atoi(f[1]), SH_N), start = oldFmt ? 0 : max(0, atoi(f[2]));
    int k = 0;
    for (; k + first < n && start + k < total; k++) {
      char *g[3]; int m = sensSplit(f[first + k], ';', g, 3); int j = start + k;
      b.th[j] = m > 0 ? sensNum(g[0]) : NAN; b.hh[j] = m > 1 ? sensNum(g[1]) : NAN; b.mh[j] = m > 2 ? atoi(g[2]) : 0;
    }
    // only as far as this packet filled: a redraw between the two packets drew the unfilled samples as 0.0
    // (3 Dec 2026, "0.0-21.6" on the graph axis); the second packet (start 90) then extends it
    if (start == 0) b.n = k; else if (b.n >= start) b.n = start + k;
  }
  return true;
}

// from loop(): read what the boxes sent; true = something new (redraw)
bool monitorPoll() {
  if (!sensUp) {
    if (WiFi.status() == WL_CONNECTED) { sensUdp.begin(SENS_PORT); sensUp = true; Serial.printf("Listening for sensor boxes on UDP port %d\n", SENS_PORT); }
    return false;
  }
  static char buf[1600]; bool got = false;
  while (sensUdp.parsePacket() > 0) {
    int len = sensUdp.read(buf, sizeof buf - 1); if (len <= 0) break; buf[len] = 0;
    IPAddress ip = sensUdp.remoteIP(); char *save = nullptr;
    for (char *ln = strtok_r(buf, "\r\n", &save); ln; ln = strtok_r(nullptr, "\r\n", &save)) if (sensLine(ln, ip)) got = true;
  }
  return got;
}

// ---------------------------------------------------------------- drawing
const int SB_X = 8, SB_W = 464, SB_H = 124, SB_GX0 = 150, SB_GX1 = 456;   // blocks; graph x range (Now on the left)
// blocks 134 px apart; 116 while the alert lane is up, so the MOTION block ends above it (2 Dec 2026 test finding)
int sbY(int i) { return 56 + i * (alertsLaneActive() ? 116 : SB_H + 10); }
bool sensFresh(int i) { return sbox[i].last && millis() - sbox[i].last < SENS_STALE_MS; }
bool sensMotionActive(int i) {   // motion now, or within the last 30 s
  const SensBox &b = sbox[i];
  if (!sensFresh(i)) return false;
  if (b.mNow) return true;
  return b.since >= 0 && b.since + (int)((millis() - b.sinceAt) / 1000) < 30;
}
float sensConvT(float c) { return tConv(c); }

void sensAxis(int y, const String &mid) {
  txt(F_TICK, MUT, SB_GX0, y + 114, "Now");
  txt(F_TICK, MUT, (SB_GX0 + SB_GX1) / 2, y + 114, mid, 1);
  txt(F_TICK, MUT, SB_GX1, y + 114, "30:00", 2);
}
// card title in the Weather / Sea style ("WAVES (m)"): bold name, regular unit, a little higher than label()
void sensLabel(int y, const char *name, const String &unit, uint32_t col) {
  int e = txt(F_LAB, col, 22, y + 24, name);
  if (unit.length()) txt(F_LABR, col, e + 4, y + 24, unit);
}
void sensDashes(int y) { for (int x = SB_GX0; x < SB_GX1; x += 8) cv->drawFastHLine(x, y, 4, C(0x243040)); }

// value block: kind 0 = temperature, 1 = humidity
void sensValueBlock(int i, int kind) {
  const SensBox &b = sbox[i]; int y = sbY(kind);
  bool fresh = sensFresh(i);
  uint32_t col = kind ? HUM_COL : TEMP_COL;
  auto conv = [&](float v) { return kind ? v : sensConvT(v); };
  sensLabel(y, kind ? "HUMIDITY" : "TEMPERATURE", kind ? String("(%)") : "(" + tuLabel() + ")", MUT);   // like WAVES (m)
  float now = kind ? b.h : b.t;
  String v = (fresh && !isnan(now)) ? String((int)lroundf(conv(now))) : String("--");   // whole degrees / percent
  txt(F_IL, TXT, 22, y + 92, v);
  // history: newest first
  const float *hist = kind ? b.hh : b.th;
  float mn = 1e9, mx = -1e9, newest = NAN, oldest = NAN; int cnt = 0;
  for (int k = 0; k < b.n; k++) { float x = hist[k]; if (isnan(x)) continue; x = conv(x); mn = min(mn, x); mx = max(mx, x); cnt++; if (isnan(newest)) newest = x; oldest = x; }
  // change over the window
  if (cnt >= 2) {
    float d = newest - oldest, thr = kind ? 1.0f : 0.2f;
    if (fabsf(d) < thr) txt(F_SUB, SUBT, 24, y + 116, "steady");   // change over the graph's span (axis Now .. 30:00)
    else {
      if (d > 0) upTri(31, y + 114, col); else dnTri(31, y + 114, col);
      txt(F_SUB, col, 44, y + 116, String(fabsf(d), 1));
    }
  }
  int gy0 = y + 34, gy1 = y + 92;   // below the card title, which can reach over the graph's left end
  sensDashes((gy0 + gy1) / 2);
  if (cnt >= 2) {
    float minSpan = kind ? 2.0f : (cfg.tu ? 1.0f : 0.5f);
    float sp = max(mx - mn, minSpan), lo = (mx + mn) / 2 - sp / 2;
    float px = NAN, py = NAN, dx = NAN, dy = NAN;
    for (int k = 0; k < b.n; k++) {
      float x = SB_GX0 + (float)k / (SH_N - 1) * (SB_GX1 - SB_GX0);
      if (isnan(hist[k])) { px = NAN; continue; }
      float yy = gy1 - (conv(hist[k]) - lo) / sp * (gy1 - gy0);
      if (!isnan(px)) tline(px, py, x, yy, 2.5, col);
      if (isnan(dx)) { dx = x; dy = yy; }
      px = x; py = yy;
    }
    if (!isnan(dx)) { cv->fillCircle(lroundf(dx), lroundf(dy), 4, C(TXT)); cv->drawCircle(lroundf(dx), lroundf(dy), 4, C(col)); }
    sensAxis(y, String(mn, 1) + "-" + String(mx, 1));
  } else sensAxis(y, "collecting");
}

// probes on this box (fresh): the screen then has a compact MOTION section and the PROBES strip under it
bool sensProbesOn(int i) { return sensFresh(i) && sbox[i].pn > 0 && millis() - sbox[i].plast < SENS_STALE_MS; }
const int SB_MOT_H = 66;   // compact MOTION section height
int sbProbeY() { return sbY(2) + SB_MOT_H + 6; }
// compact MOTION (with probes): "MOTION ......... 0 in 30 min" on one line, "Quiet" / "Detected" beside the bars
void sensMotionCompact(int i) {
  const SensBox &b = sbox[i]; int y = sbY(2);
  bool act = sensMotionActive(i);
  sensLabel(y, "MOTION", "", MUT);
  txt(F_TICK, act ? MOT_TXT : MUT, SB_GX1, y + 24, String(b.ev) + " in 30 min", 2);
  txt(F_MWORD, act ? MOT_TXT : TXT, 22, y + 60, act ? String("Detected") : String("Quiet"));
  int gy0 = y + 34, gy1 = y + 60;
  cv->drawFastHLine(SB_GX0, gy1, SB_GX1 - SB_GX0, C(0x3a4654));
  float step = (float)(SB_GX1 - SB_GX0) / (SH_N - 1);
  for (int k = 0; k < b.n; k++) {
    if (!b.mh[k]) continue;
    int x0 = SB_GX0 + (int)lroundf(k * step), w = max(3, (int)ceilf(step) + 1);
    cv->fillRect(x0, gy0, min(w, SB_GX1 - x0), gy1 - gy0, C((k == 0 && act) ? MOT_NOW : MOT_COL));
  }
}
// PROBES strip (3 Dec 2026): up to 4 tiles, tag number over the reading (one decimal, C / F like TEMPERATURE)
void sensProbes(int i) {
  const SensBox &b = sbox[i]; int y = sbProbeY();
  int n = min(b.pn, 4), tw = 448 / 4;
  for (int k = 0; k < n; k++) {
    int cx = 16 + tw * k + tw / 2;
    txt(F_LAB, MUT, cx, y + 16, "PROBE " + probeTag(b.pid[k]), 1);
    float v = b.pt[k];
    if (isnan(v)) { txt(F_ITXT, SUBT, cx, y + 48, "--", 1); }
    else {   // reading with its unit beside it (°C / °F, tap to switch like TEMPERATURE)
      String s = String(sensConvT(v), 1), u = tuLabel(); int w = textW(F_ITXT, s) + 4 + textW(F_LABR, u), x0 = cx - w / 2;
      int e = txt(F_ITXT, TXT, x0, y + 48, s); txt(F_LABR, MUT, e + 4, y + 48, u);
    }
    if (k) cv->drawFastVLine(16 + tw * k, y + 4, 44, C(0x343c4a));
  }
}

void sensMotionBlock(int i) {
  if (sensProbesOn(i)) { sensMotionCompact(i); return; }
  const SensBox &b = sbox[i]; int y = sbY(2);
  bool fresh = sensFresh(i), act = sensMotionActive(i);
  sensLabel(y, "MOTION", "", MUT);   // no background change: "Detected" and the newest bar turn orange
  txt(F_MWORD, act ? MOT_TXT : TXT, 22, y + 76, !fresh ? String("--") : act ? String("Detected") : String("Quiet"));
  if (fresh) txt(F_SUB, act ? MOT_TXT : SUBT, 24, y + 116, String(b.ev) + " in 30 min");
  int gy0 = y + 34, gy1 = y + 92;
  cv->drawFastHLine(SB_GX0, gy1, SB_GX1 - SB_GX0, C(0x3a4654));
  float step = (float)(SB_GX1 - SB_GX0) / (SH_N - 1);
  for (int k = 0; k < b.n; k++) {
    if (!b.mh[k]) continue;
    int x0 = SB_GX0 + (int)lroundf(k * step), w = max(3, (int)ceilf(step) + 1);
    cv->fillRect(x0, gy0, min(w, SB_GX1 - x0), gy1 - gy0, C((k == 0 && act) ? MOT_NOW : MOT_COL));
  }
  sensAxis(y, "each bar = motion");
}

// status icon top right (in place of the clock, like the anchor on ANCHOR and the wheel on AUTO): an engine block,
// green = the sensor box is reporting, grey = no data from the box
void engineIconK(int cx, int cy, uint32_t col, float k, uint32_t bg);
void engineIcon(int cx, int cy, uint32_t col) { engineIconK(cx, cy, col, ICON_K, BG); }   // header size
void engineIconK(int cx, int cy, uint32_t col, float k, uint32_t bg) {   // designed in a 28 px box (-14..14), drawn at k
  auto R = [&](float x0, float y0, float x1, float y1) {
    int a = lroundf(cx + x0 * k), b = lroundf(cy + y0 * k);
    cv->fillRect(a, b, lroundf(cx + x1 * k) - a, lroundf(cy + y1 * k) - b, C(col));
  };
  R(-2, -12, 3, -10.5f); R(-0.5f, -10.5f, 1.5f, -8);   // oil filler cap
  R(-6, -8, 8, -5.5f);                                  // valve cover
  R(-8, -5.5f, 9, 9);                                   // block
  R(-12, -1, -8, 1.5f); R(-14, -3.5f, -11.5f, 6);       // intake side
  R(9, 0, 11, 3); R(11, -3, 14, 8);                     // exhaust / fan side
  cv->fillRect(lroundf(cx - 4 * k), lroundf(cy - 1 * k), lroundf(9 * k), lroundf(1.5f * k), C(bg));   // two cut lines on the
  cv->fillRect(lroundf(cx - 4 * k), lroundf(cy + 3 * k), lroundf(9 * k), lroundf(1.5f * k), C(bg));   // block (cylinders)
}
// drawn in the Normal theme's colours; Day / Night come from themeFilterScreen() (instruments.ino) after drawing
const uint32_t ENG_OK = 0x3fb950, ENG_OFF = 0x56637a;
void engineHeader(const String &place, uint32_t iconCol, bool dim = false) {   // title as on the other screens; box name beside it (tap to switch)
  int e = txt(F_TITLE, dim ? 0x38424f : MUT, 16, 34, "ENGINE");   // dim: no data, only the red pill stays lit
  if (place.length()) txt(F_PLACE, HSUB, e + 14, 34, fitText(F_PLACE, place, ICON_X - 36 - (e + 14)));
  engineIcon(ICON_X, ICON_Y, iconCol);
}
void drawEngineRoomPage() {
  // header like the other screens: title as on SPEED (upper case, title grey), status icon top right
  if (!sboxCount) {
    engineHeader("", 0x38424f, true);
    engPill(NODATA_PILL_Y, "No instrument data");   // same pill and place (y 240) as every screen, nothing else
    return;
  }
  sboxSel = constrain(sboxSel, 0, sboxCount - 1);
  int i = sboxSel;
  // fixed title; with more than one box, the box's name sits beside it like the place name on SEA (tap to switch)
  engineHeader(sboxCount > 1 ? String(sbox[i].name) : String(""),
               sensFresh(i) ? ENG_OK : ENG_OFF);
  // no boxes round the three sections: thin lines between them, as on POSITION
  if (!alertsLaneActive()) { cv->drawFastHLine(24, sbY(1) - 5, 432, C(0x343c4a)); cv->drawFastHLine(24, sbY(2) - 5, 432, C(0x343c4a)); }
  sensValueBlock(i, 0);
  sensValueBlock(i, 1);
  sensMotionBlock(i);
  if (sensProbesOn(i)) { cv->drawFastHLine(24, sbProbeY() - 4, 432, C(0x343c4a)); sensProbes(i); }
  if (!sensFresh(i)) engPill(NODATA_PILL_Y, "No instrument data");   // same pill and words as the other screens, between the first two cards
}

void engineRoomTap(int x, int y) {
  if (y < 50 && sboxCount > 1) { sboxSel = (sboxSel + 1) % sboxCount; render(); return; }   // title: next box
  bool onProbes = sensProbesOn(sboxSel) && y >= sbProbeY() - 4 && y < sbProbeY() + 56;
  if (!cfg.uLock && ((y >= sbY(0) && y < sbY(0) + SB_H) || onProbes)) { cfg.tu ^= 1; saveConfig(); render(); }   // temperature / probes: C <-> F
}
