// ===================================================================================
//  Settings: Wi-Fi network and weather location.
//  Saved in NVS flash with Preferences (namespace "fairseas"), so they survive
//  power-off and re-flashing. Arduino IDE appends this tab after fairseas-display.ino.
// ===================================================================================

Preferences prefs;
Config lastSaved; String lastRecent;   // what's in flash now, so saveConfig() writes only changes
// page bit masks saved before 27 Nov 2026 had WIND compass as bit 3: drop it and move the later bits down one
int dropBit3(int m) { return (m & 7) | ((m >> 1) & ~7); }

void loadConfig() {
  prefs.begin("fairseas", true);   // read-only; missing keys fall back to the factory defaults
  cfg.ssid  = prefs.getString("ssid", DEF_SSID);
  cfg.pass  = prefs.getString("pass", DEF_PASS);
  cfg.place = prefs.getString("place", DEF_PLACE);
  cfg.lat   = prefs.getFloat("lat", DEF_LAT);
  cfg.lon   = prefs.getFloat("lon", DEF_LON);
  cfg.tzoff = prefs.getInt("tz", DEF_TZOFF);
  cfg.bright = constrain(prefs.getInt("bright", 100), 5, 100);
  cfg.uLock = prefs.getInt("uLock", 0) & 1;
  cfg.tu = prefs.getInt("tu", 0) & 1; cfg.wu = constrain(prefs.getInt("wu", 0), 0, 3);
  cfg.ru = prefs.getInt("ru", 0) & 1; cfg.vu = constrain(prefs.getInt("vu", 0), 0, 2); cfg.hu = prefs.getInt("hu", 0) & 1;   // visibility km / nm / mi
  cfg.su = constrain(prefs.getInt("su", 0), 0, 3);   // boat speed kts / mph / km/h / m/s
  // start screen: key "startpg4" since the POSITION screen came in after DEPTH (screens from Forecast on moved up one);
  // "startpg3" (AUTO became screen 1) and older keys are migrated
  cfg.startPage = prefs.getInt("startpg4", -1);
  if (cfg.startPage < 0) {
    int s3 = prefs.getInt("startpg3", -1);
    if (s3 < 0) {
      int o = prefs.getInt("startpg2", -1);
      if (o < 0) { o = prefs.getInt("startpg", 6); o = o == 2 ? 3 : o == 3 ? 4 : o == 4 ? 2 : o; }   // oldest order -> "startpg2" order
      s3 = o + 1;
    }
    cfg.startPage = s3 >= 6 ? s3 + 1 : s3;
  }
  // "startpg5" since the Engine room screen came in before Settings (Settings moved from 10 to 11)
  { int s5 = prefs.getInt("startpg5", -1); if (s5 >= 0) cfg.startPage = s5; else if (cfg.startPage >= 10) cfg.startPage++; }
  // "startpg6" since WIND compass (screen 4) became the CMP view of WIND: it maps to WIND, later screens move down one
  { int s6 = prefs.getInt("startpg6", -1);
    if (s6 >= 0) cfg.startPage = s6; else if (cfg.startPage == 3) cfg.startPage = 2; else if (cfg.startPage > 3) cfg.startPage--; }
  // "startpg7" since ANCHOR came in after ENGINE (Settings moved from 10 to 11)
  { int s7 = prefs.getInt("startpg7", -1); if (s7 >= 0) cfg.startPage = s7; else if (cfg.startPage >= 10) cfg.startPage++; }
  // "startpg8" since COMPASS (13 Dec 2026, item 123) came in as screen 13 (Settings moved from 12 to 13)
  { int s8 = prefs.getInt("startpg8", -1); if (s8 >= 0) cfg.startPage = s8; else if (cfg.startPage >= 12) cfg.startPage++; }
  cfg.shallow = prefs.getFloat("shallow", 3.0f);        // shallow-alarm depth in metres (kept even while the alarm is off)
  cfg.alarmOn = prefs.getInt("alarmOn", 1) ? 1 : 0;
  if (!(cfg.shallow > 0.05f)) { cfg.shallow = 3.0f; cfg.alarmOn = 0; }   // safety: never "on" at 0 or with a bad value
  cfg.theme = constrain(prefs.getInt("theme", 0), 0, 2);
  cfg.shot = prefs.getInt("shot", 1) ? 1 : 0;
  cfg.trendOff = prefs.getInt("trendOff3", -1);          // bit = page; "trendOff3" since WIND compass was folded into WIND
  if (cfg.trendOff < 0) {
    int t2 = prefs.getInt("trendOff2", -1);              // "trendOff2" since pages moved up one
    if (t2 < 0) t2 = prefs.getInt("trendOff", 0) << 1;
    cfg.trendOff = dropBit3(t2);
  }
  cfg.windTrue = prefs.getInt("windTrue", 0) ? 1 : 0;
  cfg.posFmt = constrain(prefs.getInt("posFmt", 0), 0, 2);
  cfg.hdgView = constrain(prefs.getInt("hdgView", 0), 0, 2);
  cfg.reefOn = prefs.getInt("reefOn", 1) ? 1 : 0;
  // roles: bits since 27 Nov 2026 (key "roles"); the older single "role" (0 all, 1 navigation, 2 weather, 3 monitor) is migrated
  cfg.roles = prefs.getInt("roles", 0) & R_ALL;
  if (!cfg.roles) { const int OLD[] = {R_ALL, R_NAV, R_WX, R_MON}; cfg.roles = OLD[constrain(prefs.getInt("role", 0), 0, 3)]; }
  // "pagemask2" since the Engine room screen (bit 10) came in: older masks get it switched on
  // "pagemask3" since WIND compass (bit 3) was folded into WIND: later bits move down one
  cfg.pageMask = prefs.getInt("pagemask3", -1);
  if (cfg.pageMask < 0) {
    int m2 = prefs.getInt("pagemask2", -1);
    if (m2 < 0) m2 = prefs.getInt("pagemask", 0x3FF) | (1 << 10);   // Engine room was bit 10 then
    cfg.pageMask = dropBit3(m2);
  }
  // "pagemask4" since ANCHOR (bit 10) came in after ENGINE: switched on for older masks (the Monitor role still decides)
  { int m4 = prefs.getInt("pagemask4", -1); cfg.pageMask = m4 >= 0 ? m4 : ((cfg.pageMask & 0x3FF) | (1 << 10)); }
  // "pagemask5" since ENGINES (bit 11) came in, 1 Dec 2026: switched on for older masks (the Monitor role still decides)
  { int m5 = prefs.getInt("pagemask5", -1); cfg.pageMask = m5 >= 0 ? m5 : ((cfg.pageMask & 0x7FF) | (1 << 11)); }
  // "pagemask6" since COMPASS (bit 12) came in, 13 Dec 2026: switched on for older masks (the Navigate role still decides)
  { int m6 = prefs.getInt("pagemask6", -1); cfg.pageMask = m6 >= 0 ? m6 : ((cfg.pageMask & 0xFFF) | (1 << 12)); }
  cfg.anchorOn = prefs.getInt("anchorOn", 0) ? 1 : 0;
  cfg.aLat = prefs.getDouble("aLat", NAN); cfg.aLon = prefs.getDouble("aLon", NAN);
  if (isnan(cfg.aLat) || isnan(cfg.aLon)) cfg.anchorOn = 0;
  { float r = prefs.getFloat("aRadF", NAN); cfg.aRad = constrain(isnan(r) ? (float)prefs.getInt("aRad", 40) : r, 10.0f, 150.0f); }   // float since the ft steps
  cfg.aZoom = prefs.getInt("aZoom", 0) ? 35 : 0;   // on / off (35%)
  cfg.aAhead = constrain(prefs.getInt("aAhead", 0), 0, 100);
  cfg.aRode = prefs.getFloat("aRode", NAN); if (isnan(cfg.aRode) || lroundf(cfg.aRode) != cfg.aAhead) cfg.aRode = cfg.aAhead;
  cfg.aBow = prefs.getFloat("aBow", 1.524f); cfg.aGps = prefs.getFloat("aGps", 1.829f); cfg.aMarg = prefs.getFloat("aMarg", 4.572f); cfg.aFrom = prefs.getInt("aFrom", 1) ? 1 : 0;
  cfg.aHdg = prefs.getFloat("aHdg", NAN); cfg.aSpot = prefs.getInt("aSpot", 0) ? 1 : 0;
  cfg.dname = prefs.getString("dname", "");
  cfg.sail = constrain(prefs.getInt("sail", 0), 0, 5);
  cfg.apView = prefs.getInt("apView", 0) ? 1 : 0;
  cfg.skHost = prefs.getString("skhost", "boatpi.local");
  { int r = prefs.getInt("rot", 0); cfg.rot = (r == 90 || r == 180 || r == 270) ? r : 0; }
  String rec = prefs.getString("recent", "");
  prefs.end();
  parseRecents(rec);
  if (!recentCount()) addRecent(cfg.place, cfg.lat, cfg.lon);   // start the list with the current place
  lastSaved = cfg; lastRecent = rec;
}
// saveConfig() only marks the settings as changed; they are written 3 s after the last change (saveConfigPoll(), from
// loop()), so quick taps (AWS -> TWS -> HDG, unit cycling) make one flash write instead of several.
uint32_t saveDue = 0;
void saveConfig() { saveDue = (millis() + 3000) | 1; }
void saveConfigPoll() { if (saveDue && (int32_t)(millis() - saveDue) >= 0) { saveDue = 0; saveConfigNow(); } }
// Writes only the settings that changed (fewer flash writes), then resyncs the display:
// a flash write pauses PSRAM access, which can leave the RGB picture shifted with noise.
void saveConfigNow() {
  String rec = recentsRaw(); int n = 0;
  prefs.begin("fairseas", false);
  if (cfg.ssid != lastSaved.ssid)   { prefs.putString("ssid", cfg.ssid); n++; }
  if (cfg.pass != lastSaved.pass)   { prefs.putString("pass", cfg.pass); n++; }
  if (cfg.place != lastSaved.place) { prefs.putString("place", cfg.place); n++; }
  if (cfg.lat != lastSaved.lat)     { prefs.putFloat("lat", cfg.lat); n++; }
  if (cfg.lon != lastSaved.lon)     { prefs.putFloat("lon", cfg.lon); n++; }
  if (cfg.tzoff != lastSaved.tzoff) { prefs.putInt("tz", cfg.tzoff); n++; }
  if (cfg.bright != lastSaved.bright) { prefs.putInt("bright", cfg.bright); n++; }
  if (cfg.uLock != lastSaved.uLock) { prefs.putInt("uLock", cfg.uLock); n++; }
  if (cfg.tu != lastSaved.tu) { prefs.putInt("tu", cfg.tu); n++; }
  if (cfg.wu != lastSaved.wu) { prefs.putInt("wu", cfg.wu); n++; }
  if (cfg.ru != lastSaved.ru) { prefs.putInt("ru", cfg.ru); n++; }
  if (cfg.vu != lastSaved.vu) { prefs.putInt("vu", cfg.vu); n++; }
  if (cfg.hu != lastSaved.hu) { prefs.putInt("hu", cfg.hu); n++; }
  if (cfg.su != lastSaved.su) { prefs.putInt("su", cfg.su); n++; }
  if (cfg.startPage != lastSaved.startPage) { prefs.putInt("startpg8", cfg.startPage); n++; }
  if (cfg.shallow != lastSaved.shallow) { prefs.putFloat("shallow", cfg.shallow); n++; }
  if (cfg.alarmOn != lastSaved.alarmOn) { prefs.putInt("alarmOn", cfg.alarmOn); n++; }
  if (cfg.theme != lastSaved.theme) { prefs.putInt("theme", cfg.theme); n++; }
  if (cfg.shot != lastSaved.shot) { prefs.putInt("shot", cfg.shot); n++; }
  if (cfg.trendOff != lastSaved.trendOff) { prefs.putInt("trendOff3", cfg.trendOff); n++; }
  if (cfg.windTrue != lastSaved.windTrue) { prefs.putInt("windTrue", cfg.windTrue); n++; }
  if (cfg.posFmt != lastSaved.posFmt) { prefs.putInt("posFmt", cfg.posFmt); n++; }
  if (cfg.hdgView != lastSaved.hdgView) { prefs.putInt("hdgView", cfg.hdgView); n++; }
  if (cfg.reefOn != lastSaved.reefOn) { prefs.putInt("reefOn", cfg.reefOn); n++; }
  if (cfg.roles != lastSaved.roles) { prefs.putInt("roles", cfg.roles); n++; }
  if (cfg.pageMask != lastSaved.pageMask) { prefs.putInt("pagemask6", cfg.pageMask); n++; }
  if (cfg.dname != lastSaved.dname) { prefs.putString("dname", cfg.dname); n++; }
  if (cfg.sail != lastSaved.sail) { prefs.putInt("sail", cfg.sail); n++; }
  if (cfg.apView != lastSaved.apView) { prefs.putInt("apView", cfg.apView); n++; }
  if (cfg.skHost != lastSaved.skHost) { prefs.putString("skhost", cfg.skHost); n++; }
  if (cfg.rot != lastSaved.rot) { prefs.putInt("rot", cfg.rot); n++; }
  if (cfg.anchorOn != lastSaved.anchorOn) { prefs.putInt("anchorOn", cfg.anchorOn); n++; }
  if (!(cfg.aLat == lastSaved.aLat) || !(cfg.aLon == lastSaved.aLon)) { prefs.putDouble("aLat", cfg.aLat); prefs.putDouble("aLon", cfg.aLon); n++; }
  if (cfg.aRad != lastSaved.aRad) { prefs.putFloat("aRadF", cfg.aRad); n++; }
  if (cfg.aZoom != lastSaved.aZoom) { prefs.putInt("aZoom", cfg.aZoom); n++; }
  if (cfg.aAhead != lastSaved.aAhead) { prefs.putInt("aAhead", cfg.aAhead); n++; }
  if (cfg.aRode != lastSaved.aRode) { prefs.putFloat("aRode", cfg.aRode); n++; }
  if (cfg.aBow != lastSaved.aBow) { prefs.putFloat("aBow", cfg.aBow); n++; }
  if (cfg.aGps != lastSaved.aGps) { prefs.putFloat("aGps", cfg.aGps); n++; }
  if (cfg.aMarg != lastSaved.aMarg) { prefs.putFloat("aMarg", cfg.aMarg); n++; }
  if (cfg.aSpot != lastSaved.aSpot) { prefs.putInt("aSpot", cfg.aSpot); n++; }
  if (cfg.aFrom != lastSaved.aFrom) { prefs.putInt("aFrom", cfg.aFrom); n++; }
  if (!(cfg.aHdg == lastSaved.aHdg) && !(isnan(cfg.aHdg) && isnan(lastSaved.aHdg))) { prefs.putFloat("aHdg", cfg.aHdg); n++; }
  if (rec != lastRecent) { prefs.putString("recent", rec); n++; }
  prefs.end();
  lastSaved = cfg; lastRecent = rec;
  if (n) {
    panelResyncSoon();   // full panel reset ~150 ms later (the flash write can leave the picture shifted)
    Serial.printf("Saved %d setting(s); place \"%s\"; display resynced\n", n, cfg.place.c_str());
  }
}

// ---------------------------------------------------------------- state
enum { M_NONE, M_WIFI_LIST, M_KEYBOARD, M_LOC_LIST, M_BUSY };   // Display setup and Emulator became tabs of SETTINGS (item 271)
int modal = M_NONE;
String busyMsg;

struct Net { String ssid; int rssi; bool open; };
Net nets[30]; int nNets = 0, netOff = 0; String listMsg;
const int NET_ROWS = 7;

struct Place { String name, region; float lat, lon; };
Place places[6]; int nPlaces = 0; String lastQuery;
bool listRecent = false;   // the place list shows previous locations instead of search results

// ---------------------------------------------------------------- previous locations (newest first, kept in NVS)
const int NREC = 6;
Place recents[NREC]; int nRecent = 0;
int recentCount() { return nRecent; }
String recentsRaw() {   // "name\tlat\tlon\n" per place
  String s; for (int i = 0; i < nRecent; i++) s += recents[i].name + "\t" + String(recents[i].lat, 4) + "\t" + String(recents[i].lon, 4) + "\n";
  return s;
}
void parseRecents(const String &s) {
  nRecent = 0; int start = 0;
  while (start < (int)s.length() && nRecent < NREC) {
    int nl = s.indexOf('\n', start); if (nl < 0) nl = s.length();
    String line = s.substring(start, nl); start = nl + 1;
    int t1 = line.indexOf('\t'), t2 = line.indexOf('\t', t1 + 1); if (t1 <= 0 || t2 < 0) continue;
    Place &p = recents[nRecent++]; p.name = line.substring(0, t1); p.region = "";
    p.lat = line.substring(t1 + 1, t2).toFloat(); p.lon = line.substring(t2 + 1).toFloat();
  }
}
void addRecent(const String &name, float lat, float lon) {   // move to the front, no duplicates
  int k = 0; while (k < nRecent && recents[k].name != name) k++;
  if (k == nRecent) k = min(nRecent, NREC - 1); else nRecent--;
  for (int i = k; i > 0; i--) recents[i] = recents[i - 1];
  recents[0] = {name, "", lat, lon}; nRecent = min(nRecent + 1, NREC);
}

int kbPurpose = 0;          // 0 = Wi-Fi password, 1 = place search
String kbText, kbMsg, kbSsid; bool kbMsgErr = false;
int kbLayer = 0;            // 0 letters, 1 numbers/symbols, 2 more symbols
bool kbShift = false, kbShow = false;

bool settingsModal() { return modal != M_NONE; }
// true while a Wi-Fi password is being typed: touch positions must not be logged (the log is readable over Wi-Fi)
bool privateInput() { return modal == M_KEYBOARD && kbPurpose == 0; }

// ---------------------------------------------------------------- small UI parts
const uint32_t BTN_BG = 0x1d2738, BTN_LINE = 0x34405a, KEY_BG = 0x253045, KEY_SPECIAL = 0x1a2232;
void button(const Btn &b, const String &label, bool primary) {
  if (primary) cv->fillRoundRect(b.x, b.y, b.w, b.h, 12, C(BLU));
  else { cv->fillRoundRect(b.x, b.y, b.w, b.h, 12, C(BTN_LINE)); cv->fillRoundRect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, 11, C(BTN_BG)); }
  txt(F_PRES, primary ? 0x06121f : TXT, b.x + b.w / 2, b.y + b.h / 2 + 7, label, 1);
}
// Every screen: title top left (as SPEED / SETTINGS / ...), Back top right; a second button sits left of Back.
const Btn B_RIGHT{372, 15, 92, 42}, B_BACK = B_RIGHT, B_HDR2{272, 15, 92, 42};
void modalHeader(const String &title, bool back, const char *right = nullptr) {
  String t = title; t.toUpperCase();
  int lim = right ? B_HDR2.x : back ? B_BACK.x : 472;
  txt(F_TITLE, MUT, 16, 34, fitText(F_TITLE, t, lim - 28));
  if (back) button(B_BACK, "Back", false);
  if (right) button(B_HDR2, right, false);
}
void signalBars(int x, int y, int rssi) {   // 4 bars, bottom-left at (x,y)
  int lvl = rssi > -55 ? 4 : rssi > -65 ? 3 : rssi > -75 ? 2 : 1;
  for (int i = 0; i < 4; i++) cv->fillRoundRect(x + i * 7, y - 6 - i * 5, 5, 6 + i * 5, 1, C(i < lvl ? TXT : 0x3a4558));
}
void lockIcon(int x, int y) {   // padlock, top-left at (x,y), 14x16
  ringW(x + 7, y + 6, 5, 2, C(SUBT));
  cv->fillRect(x + 1, y + 6, 13, 3, C(PANEL));
  cv->drawFastVLine(x + 2, y + 6, 3, C(SUBT)); cv->drawFastVLine(x + 3, y + 6, 3, C(SUBT));
  cv->drawFastVLine(x + 11, y + 6, 3, C(SUBT)); cv->drawFastVLine(x + 12, y + 6, 3, C(SUBT));
  cv->fillRoundRect(x, y + 8, 15, 10, 2, C(SUBT));
}

// ---------------------------------------------------------------- SETTINGS (item 271, 20 Dec 2026): one screen, icon rail of tabs
// SETTINGS title top left as on every screen, a gear icon top right; a rail of six tabs on the left (Display, Screens,
// Units, Alarms, Connect, Emulate) and the chosen tab's rows in the panel beside it. Replaces the old Settings page,
// Display setup and Emulator pages. Wi-Fi list, keyboard and place search stay as their own pages (modal).
int setTab = 0;   // 0 Display, 1 Screens, 2 Units, 3 Alarms, 4 Connect, 5 Emulate
// Rotation (13 Dec 2026, item 135): each tap turns 90° clockwise, then a Keep / Turn back box turns it back by itself
// after 10 s unless Keep is tapped (a wrong turn can't lock anyone out)
const Btn B_ROT_KEEP{64, 270, 160, 50}, B_ROT_BACK{256, 270, 160, 50};
uint32_t rotAskAt = 0; int rotPrev = 0;
enum { I_PENCIL, I_SUN, I_CONTRAST, I_ROTATE, I_HOME, I_INFO, I_GAUGE, I_WAVES, I_THERMO, I_DROP, I_EYE, I_PIN, I_HAND,
       I_BELL, I_RULER, I_SAIL, I_ANCHOR, I_WIFI, I_SERVER, I_BROADCAST, I_ENGINE, I_LOCK, I_FLASK, I_WIND, I_CURRENT,
       I_ALERT, I_CLOCK, I_DISPLAY, I_GRID, I_DEPTH };
const char *const TAB_NAME[6] = {"Display", "Screens", "Units", "Alarms", "Connect", "Emulate"};
const int TAB_ICON[6] = {I_DISPLAY, I_GRID, I_RULER, I_BELL, I_WIFI, I_FLASK};
const uint32_t SET_LINE = 0x24304a, SET_AMBER = 0xffb347, SET_GREEN = 0x3fbf6a, SET_DIM = 0x56637a;
const int RAIL_X = 6, RAIL_W = 78, RAIL_Y0 = 52, RAIL_P = 67, RAIL_H = 62;   // rail buttons
const int SP_X = 90, SP_Y = 52, SP_W = 384, SP_H = 400;          // panel
const int SET_L = 102, SET_R = 462;                            // panel inner left / right edge
Btn tabBtn(int i) { return Btn{RAIL_X, RAIL_Y0 + i * RAIL_P, RAIL_W, RAIL_H}; }

// small line icons (~20 px at k = 1) for the rows and the rail
void rIcon(int id, int cx, int cy, uint32_t col, float k) {
  auto S = [&](float v) { return v * k; };
  int lw = max(2, (int)lroundf(2 * k));
  switch (id) {
    case I_PENCIL: tline(cx - S(7), cy + S(7), cx + S(6), cy - S(6), S(4), col); tri(cx - S(10), cy + S(10), cx - S(9), cy + S(5), cx - S(5), cy + S(9), col); break;
    case I_SUN: disc(cx, cy, lroundf(S(4)), col);
      for (int a = 0; a < 360; a += 45) { float x0, y0, x1, y1; polarPt(cx, cy, a, S(7), x0, y0); polarPt(cx, cy, a, S(10), x1, y1); tline(x0, y0, x1, y1, lw, col); } break;
    case I_CONTRAST: ringW(cx, cy, lroundf(S(9)), lw, C(col));
      for (int dx = -(int)S(8); dx <= 0; dx++) { int h = (int)sqrtf(max(0.0f, S(8) * S(8) - dx * dx)); cv->drawFastVLine(cx + dx, cy - h, 2 * h, C(col)); } break;
    case I_ROTATE: case I_CLOCK: {
      if (id == I_CLOCK) { ringW(cx, cy, lroundf(S(9)), lw, C(col)); tline(cx, cy, cx, cy - S(6), lw, col); tline(cx, cy, cx + S(4), cy + S(2), lw, col); break; }
      for (int a = -60; a < 200; a += 10) { float r1 = a * DEG_TO_RAD, r2 = (a + 10) * DEG_TO_RAD; tline(cx + S(8) * cosf(r1), cy + S(8) * sinf(r1), cx + S(8) * cosf(r2), cy + S(8) * sinf(r2), lw, col); }
      float e = 210 * DEG_TO_RAD, ex = cx + S(8) * cosf(e), ey = cy + S(8) * sinf(e);
      tri(ex - S(5), ey + S(1), ex + S(5), ey + S(1), ex, ey - S(6), col); break; }
    case I_HOME: tri(cx - S(10), cy - S(1), cx, cy - S(10), cx + S(10), cy - S(1), col);
      tline(cx - S(6), cy - S(1), cx - S(6), cy + S(8), lw, col); tline(cx + S(6), cy - S(1), cx + S(6), cy + S(8), lw, col); tline(cx - S(6), cy + S(8), cx + S(6), cy + S(8), lw, col); break;
    case I_INFO: ringW(cx, cy, lroundf(S(9)), lw, C(col)); disc(cx, cy - S(4), max(1, (int)lroundf(S(1.5f))), col); tline(cx, cy - S(1), cx, cy + S(5), S(2.5f), col); break;
    case I_GAUGE: for (int a = -110; a < 110; a += 10) { float x0, y0, x1, y1; polarPt(cx, cy + S(3), a, S(9), x0, y0); polarPt(cx, cy + S(3), a + 10, S(9), x1, y1); tline(x0, y0, x1, y1, lw, col); }
      tline(cx, cy + S(3), cx + S(5), cy - S(3), lw, col); disc(cx, cy + S(3), max(1, (int)lroundf(S(2))), col); break;
    case I_WAVES: case I_WIND: case I_CURRENT:
      if (id == I_WIND) { tline(cx - S(9), cy - S(5), cx + S(4), cy - S(5), lw, col); tline(cx - S(9), cy, cx + S(8), cy, lw, col); tline(cx - S(9), cy + S(5), cx + S(2), cy + S(5), lw, col); break; }
      if (id == I_CURRENT) { for (int r = -1; r <= 1; r += 2) { tline(cx - S(9), cy + r * S(4), cx + S(4), cy + r * S(4), lw, col); tri(cx + S(10), cy + r * S(4), cx + S(3), cy + r * S(4) - S(4), cx + S(3), cy + r * S(4) + S(4), col); } break; }
      for (int r = -1; r <= 1; r += 2) { float px = cx - S(10), py = cy + r * S(4);
        for (int i = 1; i <= 10; i++) { float x = cx - S(10) + S(2) * i, y = cy + r * S(4) - sinf(i * PI / 5) * S(2.5f); tline(px, py, x, y, lw, col); px = x; py = y; } } break;
    case I_THERMO: tline(cx, cy - S(9), cx, cy + S(3), S(4), col); disc(cx, cy + S(6), lroundf(S(4)), col); break;
    case I_DROP: tri(cx, cy - S(10), cx - S(6), cy + S(1), cx + S(6), cy + S(1), col); disc(cx, cy + S(3), lroundf(S(6)), col); break;
    case I_EYE: { float px = cx - S(10), py = cy, qx = px, qy = py;
      for (int i = 1; i <= 10; i++) { float t = i / 10.0f, x = cx - S(10) + S(20) * t, h = sinf(t * PI) * S(6); tline(px, py, x, cy - h, lw, col); tline(qx, qy, x, cy + h, lw, col); px = x; py = cy - h; qx = x; qy = cy + h; }
      disc(cx, cy, lroundf(S(3)), col); break; }
    case I_PIN: ringW(cx, cy - lroundf(S(3)), lroundf(S(6)), lroundf(S(3)), C(col)); tri(cx - S(5), cy, cx + S(5), cy, cx, cy + S(10), col); break;
    case I_HAND: disc(cx, cy - lroundf(S(1)), lroundf(S(3)), col); ringW(cx, cy - lroundf(S(1)), lroundf(S(8)), lw, C(col)); tline(cx, cy + S(3), cx, cy + S(10), lw, col); break;
    case I_BELL: bellIconK(cx, cy, col, 0.72f * k); break;
    case I_RULER: cv->drawRoundRect(cx - S(11), cy - S(5), S(22), S(10), 2, C(col)); cv->drawRoundRect(cx - S(11) + 1, cy - S(5) + 1, S(22) - 2, S(10) - 2, 2, C(col));
      for (int i = -2; i <= 2; i++) cv->drawFastVLine(cx + i * S(4), cy - S(5), S(i % 2 ? 3 : 5), C(col)); break;
    case I_SAIL: sailIcon(cx, cy, lroundf(S(24)), 0, false, col); break;
    case I_ANCHOR: anchorIcon(cx, cy, col, 0.62f * k); break;
    case I_WIFI: disc(cx, cy + S(7), max(2, (int)lroundf(S(2))), col);
      for (int r = 1; r <= 3; r++) for (int a = -45; a < 45; a += 9) { float x0, y0, x1, y1; polarPt(cx, cy + S(7), a, S(4.5f * r), x0, y0); polarPt(cx, cy + S(7), a + 9, S(4.5f * r), x1, y1); tline(x0, y0, x1, y1, lw, col); } break;
    case I_SERVER: for (int r = -1; r <= 1; r += 2) { cv->drawRoundRect(cx - S(10), cy + (r < 0 ? -S(9) : S(1)), S(20), S(8), 2, C(col)); cv->drawRoundRect(cx - S(10) + 1, cy + (r < 0 ? -S(9) : S(1)) + 1, S(20) - 2, S(8) - 2, 2, C(col)); disc(cx + S(5), cy + (r < 0 ? -S(5) : S(5)), 1, col); } break;
    case I_BROADCAST: disc(cx, cy, lroundf(S(2.5f)), col);
      for (int r = 1; r <= 2; r++) for (int s = -1; s <= 1; s += 2) for (int a = -40; a < 40; a += 10) { float x0, y0, x1, y1; polarPt(cx, cy, 90 * s + a, S(5.5f * r), x0, y0); polarPt(cx, cy, 90 * s + a + 10, S(5.5f * r), x1, y1); tline(x0, y0, x1, y1, lw, col); } break;
    case I_ENGINE: engineIconK(cx, cy, col, 0.72f * k, PANEL); break;
    case I_LOCK: ringW(cx, cy - lroundf(S(3)), lroundf(S(6)), lw, C(col)); cv->fillRoundRect(cx - S(8), cy - S(2), S(16), S(11), 2, C(col)); break;
    case I_FLASK: cv->fillRect(cx - S(2), cy - S(10), S(4), S(7), C(col)); cv->fillRect(cx - S(4), cy - S(11), S(8), S(2), C(col));
      tri(cx - S(2), cy - S(4), cx + S(2), cy - S(4), cx + S(10), cy + S(10), col); tri(cx - S(2), cy - S(4), cx + S(10), cy + S(10), cx - S(10), cy + S(10), col); break;
    case I_ALERT: tri(cx, cy - S(10), cx - S(10), cy + S(8), cx + S(10), cy + S(8), col); tline(cx, cy - S(3), cx, cy + S(2), lw, PANEL); disc(cx, cy + S(5), 1, PANEL); break;
    case I_DISPLAY: for (int i = 0; i < 2; i++) cv->drawRoundRect(cx - S(12) + i, cy - S(9) + i, S(24) - 2 * i, S(15) - 2 * i, 3, C(col));
      tline(cx, cy + S(6), cx, cy + S(9), lw, col); tline(cx - S(6), cy + S(10), cx + S(6), cy + S(10), lw, col); break;
    case I_DEPTH: { float px = cx - S(10), py = cy - S(8);   // wave on top, arrow down, the bottom
      for (int i = 1; i <= 10; i++) { float x = cx - S(10) + S(2) * i, y = cy - S(8) - sinf(i * PI / 5) * S(2); tline(px, py, x, y, lw, col); px = x; py = y; }
      tline(cx, cy - S(4), cx, cy + S(4), lw, col); tri(cx - S(4), cy + S(3), cx + S(4), cy + S(3), cx, cy + S(8), col);
      tline(cx - S(10), cy + S(10), cx + S(10), cy + S(10), lw, col); break; }
    case I_GRID: for (int i = 0; i < 4; i++) cv->fillRoundRect(cx - S(10) + (i % 2) * S(11), cy - S(10) + (i / 2) * S(11), S(9), S(9), 2, C(col)); break;
  }
}
void gearIcon(int cx, int cy, uint32_t col) {   // the screen's own icon, top right, where other screens have theirs
  for (int a = 0; a < 360; a += 45) { float x0, y0, x1, y1; polarPt(cx, cy, a, 10, x0, y0); polarPt(cx, cy, a, 15, x1, y1); tline(x0, y0, x1, y1, 6, col); }
  ringW(cx, cy, 12, 6, C(col));
  cv->fillCircle(cx, cy, 4, C(BG));
}

// row parts: label with icon (and an optional second line), segmented choice, small button
void rowLabel(int top, int icon, const String &lab, const String &sub, bool en = true) {
  int cy = top + 25; rIcon(icon, SET_L + 10, cy, en ? MUT : SET_DIM, 1);
  if (sub.length()) { txt(F_PRES, en ? TXT : SET_DIM, SET_L + 30, cy - 3, lab); txt(F_TICK, en ? SUBT : SET_DIM, SET_L + 30, cy + 15, sub); }
  else txt(F_PRES, en ? TXT : SET_DIM, SET_L + 30, cy + 6, lab);
}
void rowSep(int y) { cv->drawFastHLine(SET_L - 4, y, SET_R - SET_L + 8, C(SET_LINE)); }
int segPiece(const char *l, bool small) { return textW(small ? F_TICK : F_PRES, l) + (small ? 16 : 22); }
int segStart(const char *const *l, int n, bool small) { int w = 0; for (int i = 0; i < n; i++) w += segPiece(l[i], small) + 4; return SET_R - (w - 4); }
const int SEG_REST = 99;   // sel: every choice but the first is on (both engines)
void seg(int cy, const char *const *l, int n, int sel, bool en, uint32_t onCol, bool small = false) {
  int x = segStart(l, n, small), h = small ? 26 : 34;
  for (int i = 0; i < n; i++) {
    int w = segPiece(l[i], small); bool on = (i == sel || (sel == SEG_REST && i > 0)) && en;
    cv->fillRoundRect(x, cy - h / 2, w, h, 9, C(on ? onCol : BTN_BG));
    if (!on) cv->drawRoundRect(x, cy - h / 2, w, h, 9, C(BTN_LINE));
    txt(small ? F_TICK : F_PRES, on ? 0x06121f : en ? SUBT : SET_DIM, x + w / 2, cy + (small ? 5 : 6), l[i], 1);
    x += w + 4;
  }
}
int segHit(int cy, const char *const *l, int n, int x, int y, bool small = false) {
  if (abs(y - cy) > (small ? 16 : 22)) return -1;
  int x0 = segStart(l, n, small);
  for (int i = 0; i < n; i++) { int w = segPiece(l[i], small); if (x >= x0 - 2 && x < x0 + w + 2) return i; x0 += w + 4; }
  return -1;
}
Btn smallBtn(int top, int w = 104) { return Btn{SET_R - w, top + 8, w, 34}; }
void smallButton(int top, const String &l, bool en = true, int w = 104) {
  Btn b = smallBtn(top, w);
  cv->fillRoundRect(b.x, b.y, b.w, b.h, 9, C(BTN_LINE)); cv->fillRoundRect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, 8, C(BTN_BG));
  txt(F_PRES, en ? TXT : SET_DIM, b.x + b.w / 2, b.y + 24, l, 1);
}

// ---- tab 0: Display
const int D_NAME = 56, D_BRIGHT = 106, D_COLORS = 206, D_ROT = 256, D_START = 306, D_VER = 402;
const int BR_X0 = SET_L + 30, BR_X1 = SET_R - 40, BR_Y = D_BRIGHT + 58;
const char *const COLOR_NAME[3] = {"Normal", "Day", "Night"};
int pctToDuty(int p) { return max(3, (int)lroundf(255 * powf(p / 100.0f, 1.8f))); }   // roughly even steps to the eye
void setBacklight(int pct) { ledcWrite(PIN_BL, pctToDuty(constrain(pct, 5, 100))); }
void brightBar(int x0, int x1, int cy, int th, uint32_t track, uint32_t fill, uint32_t knob, uint32_t sun) {   // suns at both ends
  int sx = x0 - 18, bx = x1 + 22;
  disc(sx, cy, 4, mix(track, sun, 0.6f));
  for (int a = 0; a < 360; a += 45) { float a0, b0, a1, b1; polarPt(sx, cy, a, 6, a0, b0); polarPt(sx, cy, a, 8, a1, b1); tline(a0, b0, a1, b1, 2, mix(track, sun, 0.6f)); }
  disc(bx, cy, 7, sun);
  for (int a = 0; a < 360; a += 45) { float a0, b0, a1, b1; polarPt(bx, cy, a, 10, a0, b0); polarPt(bx, cy, a, 14, a1, b1); tline(a0, b0, a1, b1, 2.5f, sun); }
  int kx = x0 + (cfg.bright - 5) * (x1 - x0) / 95;
  cv->fillRoundRect(x0, cy - th / 2, x1 - x0, th, th / 2, C(track));
  cv->fillRoundRect(x0, cy - th / 2, max(th, kx - x0), th, th / 2, C(fill));
  cv->fillCircle(kx, cy, th + 5, C(knob));
}
String startName() { return cfg.startPage >= 0 && cfg.startPage < NSCREENS ? String(PAGE_NAME[cfg.startPage]) : String("SETTINGS"); }
void drawTabDisplay() {
  rowLabel(D_NAME, I_PENCIL, "Name", "");
  txt(F_ROW, cfg.dname.length() ? TXT : MUT, SET_R - 116, D_NAME + 32, fitText(F_ROW, cfg.dname.length() ? cfg.dname : String("Not set"), 150), 2);
  smallButton(D_NAME, "Change"); rowSep(D_BRIGHT);
  rIcon(I_SUN, SET_L + 10, D_BRIGHT + 22, MUT, 0.9f); txt(F_PRES, TXT, SET_L + 30, D_BRIGHT + 28, "Brightness");
  txt(F_PRES, TXT, SET_R, D_BRIGHT + 28, String(cfg.bright) + "%", 2);
  brightBar(BR_X0, BR_X1, BR_Y, 10, 0x2a3448, BLU, 0xffffff, 0xffc93c);
  txt(F_TICK, SUBT, SET_L + 30, D_BRIGHT + 90, "Hold any screen for this bar"); rowSep(D_COLORS);
  rowLabel(D_COLORS, I_CONTRAST, "Colors", ""); seg(D_COLORS + 25, COLOR_NAME, 3, cfg.theme, true, BLU); rowSep(D_ROT);
  rowLabel(D_ROT, I_ROTATE, "Rotation", ""); smallButton(D_ROT, String(cfg.rot) + "\xC2\xB0"); rowSep(D_START);
  rowLabel(D_START, I_HOME, "Start screen", ""); smallButton(D_START, startName(), true, 150);
  rowSep(D_VER);
  uint32_t up = millis() / 60000;
  String v = String(FW_VERSION) + " \xC2\xB7 up " + (up < 60 ? String(up) + " min" : String(up / 60) + " h") + " \xC2\xB7 " + String((unsigned)resetBad) + " restarts";
  rowLabel(D_VER, I_INFO, "Version", ""); txt(F_TICK, SUBT, SET_R, D_VER + 31, fitText(F_TICK, v, 250), 2);
}
bool brightnessZone(int x, int y) { return page == P_SETTINGS && setTab == 0 && !settingsModal() && x >= SET_L && x <= SET_R && y >= BR_Y - 26 && y <= BR_Y + 26; }
bool brDirty = false; uint32_t brLastDraw = 0;
void brightnessTouch(bool down, int x) {   // called from loop() while a touch that started on the bar is active
  if (down) {
    int pct = constrain(5 + (x - BR_X0) * 95 / (BR_X1 - BR_X0), 5, 100);
    if (pct != cfg.bright) { cfg.bright = pct; setBacklight(pct); brDirty = true; }
    if (brDirty && millis() - brLastDraw > 50) { render(); brLastDraw = millis(); }
  } else if (brDirty) { brDirty = false; render(); saveConfig(); }   // finger lifted: show the final value and save once
}
void tabDisplayTap(int x, int y) {
  if (smallBtn(D_NAME).hit(x, y)) { openKeyboard(2, cfg.dname); return; }
  int c = segHit(D_COLORS + 25, COLOR_NAME, 3, x, y);
  if (c >= 0 && c != cfg.theme) { cfg.theme = c; Serial.printf("Colours: %s\n", COLOR_NAME[c]); saveConfig(); render(); return; }
  if (smallBtn(D_ROT).hit(x, y)) { rotPrev = cfg.rot; cfg.rot = (cfg.rot + 90) % 360; rotAskAt = millis() | 1; Serial.printf("Screen turned to %d (keep?)\n", cfg.rot); render(); return; }
  if (smallBtn(D_START, 150).hit(x, y)) {   // next screen this display shows
    int k = cfg.startPage < NSCREENS ? pagePos(cfg.startPage) : -1;
    for (int i = 1; i <= NPAGES; i++) { int p = PAGE_ORDER[(k + i + NPAGES) % NPAGES]; if (p < NSCREENS && pageAllowed(p)) { cfg.startPage = p; break; } }
    Serial.printf("Start screen: %s\n", startName().c_str()); saveConfig(); render(); return;
  }
}

// ---- tab 1: Screens (each screen on / off; the roles follow: a role is on while any of its screens is)
int roleOf(int p) { return isInstrumentPage(p) ? R_NAV : isWeatherPage(p) ? R_WX : R_MON; }
const int SG_ROLE[3] = {R_NAV, R_MON, R_WX}; const char *const SG_NAME[3] = {"Navigate", "Monitor", "Weather"};
const char *const ALLNONE[3] = {"All", "Some", "None"};
bool shownHere(int p) { return (cfg.roles & roleOf(p)) && ((cfg.pageMask >> p) & 1); }
void miniHeaderIcon(int p, int cx, int cy, bool on, uint32_t bg) {   // small copies of the screens' own header icons
  uint32_t g = on ? SET_GREEN : SET_DIM, m = on ? MUT : SET_DIM;
  switch (p) {
    case P_AUTO: ringW(cx, cy, 7, 2, C(g)); cv->fillCircle(cx, cy, 2, C(g));
      for (int a = 0; a < 360; a += 120) { float x, y; polarPt(cx, cy, a, 7, x, y); tline(cx, cy, x, y, 2, g); }
      for (int a = 0; a < 360; a += 45) { float x0, y0, x1, y1; polarPt(cx, cy, a, 7, x0, y0); polarPt(cx, cy, a, 10, x1, y1); tline(x0, y0, x1, y1, 2.5f, g); } break;
    case P_COMBINED: case P_WIND: sailIcon(cx, cy, 24, 0, !on, 0); break;
    case P_COMPASS: { const float k = 0.75f, h[][2] = {{0, -14}, {5, -7}, {6.5f, 2}, {5.5f, 13}, {-5.5f, 13}, {-6.5f, 2}, {-5, -7}};
      for (int i = 0; i < 7; i++) { int j = (i + 1) % 7; tline(cx + h[i][0] * k, cy + h[i][1] * k, cx + h[j][0] * k, cy + h[j][1] * k, 2, g); }
      tri(cx, cy - 14 * k, cx + 5 * k, cy - 7 * k, cx - 5 * k, cy - 7 * k, g); break; }
    case P_SPEED: case P_POS: { const float k = 0.62f;
      rotRect(cx, cy, -7.5f * k, -7.5f * k, 7.5f * k, 7.5f * k, -45, g);
      rotRect(cx, cy, -18 * k, -4 * k, -10.5f * k, 4 * k, -45, g); rotRect(cx, cy, 10.5f * k, -4 * k, 18 * k, 4 * k, -45, g);
      rotRect(cx, cy, -10.5f * k, -1 * k, 10.5f * k, 1 * k, -45, g); break; }
    case P_DEPTH: bellIconK(cx, cy, on ? (cfg.alarmOn ? 0xe24b4a : MUT) : SET_DIM, 0.7f); break;
    case P_ANCHOR: anchorIcon(cx, cy, g, 0.62f); break;
    case P_ENGINES: case P_ENGROOM: engineIconK(cx, cy, g, 0.72f, bg); break;
    case P_WEATHER: disc(cx - 3, cy - 3, 4, on ? 0xffc93c : SET_DIM);
      for (int a = 0; a < 360; a += 45) { float x0, y0, x1, y1; polarPt(cx - 3, cy - 3, a, 6, x0, y0); polarPt(cx - 3, cy - 3, a, 8, x1, y1); tline(x0, y0, x1, y1, 1.5f, on ? 0xffc93c : SET_DIM); }
      disc(cx + 1, cy + 4, 4, m); disc(cx + 6, cy + 2, 5, m); cv->fillRoundRect(cx - 5, cy + 3, 18, 6, 3, C(m)); break;
    case P_FORECAST: for (int i = 0; i < 2; i++) cv->drawRoundRect(cx - 9 + i, cy - 7 + i, 18 - 2 * i, 17 - 2 * i, 3, C(m));
      cv->fillRect(cx - 9, cy - 3, 18, 2, C(m)); cv->fillRect(cx - 5, cy - 10, 2, 5, C(m)); cv->fillRect(cx + 3, cy - 10, 2, 5, C(m));
      disc(cx - 1, cy + 4, 2, m); disc(cx + 2, cy + 3, 3, m); break;
    case P_SEA: for (int r = -1; r <= 1; r += 2) { float px = cx - 10, py = cy + r * 4;
      for (int i = 1; i <= 10; i++) { float x = cx - 10 + 2 * i, y = cy + r * 4 - sinf(i * PI / 5) * 2.5f; tline(px, py, x, y, 2, m); px = x; py = y; } } break;
  }
}
const int SC_W = 177, SC_H = 29, SC_P = 32;
int scrTop(int g) { int y = 84; for (int i = 0; i < g; i++) { int n = 0; for (int j = 0; j < NSCREENS; j++) if (roleOf(PAGE_ORDER[j]) == SG_ROLE[i]) n++; y += 32 + ((n + 1) / 2) * SC_P + 4; } return y; }
Btn scrChip(int g, int i) { return Btn{SET_L + (i % 2) * (SC_W + 6), scrTop(g) + 32 + (i / 2) * SC_P, SC_W, SC_H}; }
void drawTabScreens() {
  int n = 0; for (int p = 0; p < NSCREENS; p++) if (shownHere(p)) n++;
  txt(F_TICK, SUBT, SET_L, 76, String(n) + " of " + NSCREENS + " screens on this display \xC2\xB7 tap to switch");
  for (int g = 0; g < 3; g++) {
    int top = scrTop(g), on = 0, all = 0, k = 0;
    for (int j = 0; j < NSCREENS; j++) { int p = PAGE_ORDER[j]; if (roleOf(p) != SG_ROLE[g]) continue; all++; if (shownHere(p)) on++; }
    txt(F_LAB, TXT, SET_L, top + 21, SG_NAME[g]);
    seg(top + 15, ALLNONE, 3, on == all ? 0 : on ? 1 : 2, true, BLU, true);
    for (int j = 0; j < NSCREENS; j++) {
      int p = PAGE_ORDER[j]; if (roleOf(p) != SG_ROLE[g]) continue;
      Btn b = scrChip(g, k++); bool s = shownHere(p); uint32_t bg = s ? 0x1d3a5c : BTN_BG;
      cv->fillRoundRect(b.x, b.y, b.w, b.h, 8, C(bg)); cv->drawRoundRect(b.x, b.y, b.w, b.h, 8, C(s ? BLU : BTN_LINE));
      miniHeaderIcon(p, b.x + 18, b.y + b.h / 2, s, bg);
      txt(F_TICK, s ? TXT : MUT, b.x + 36, b.y + 20, PAGE_NAME[p]);
      if (s) { int cx = b.x + b.w - 16, cy = b.y + b.h / 2; tline(cx - 5, cy, cx - 1, cy + 4, 2.5f, BLU); tline(cx - 1, cy + 4, cx + 6, cy - 5, 2.5f, BLU); }
    }
  }
}
void screensSet(int mask, int roles, const char *what) {
  bool any = false; for (int p = 0; p < NSCREENS; p++) if ((roles & roleOf(p)) && ((mask >> p) & 1)) any = true;
  if (!any) { toast("Keep at least one screen"); return; }
  cfg.pageMask = mask; cfg.roles = roles;
  Serial.printf("Screens: %s; roles %s\n", what, rolesText().c_str());
  if (cfg.startPage < NSCREENS && !pageAllowed(cfg.startPage)) cfg.startPage = firstPage();
  if (wantsWeather() && !W.ok) refresh();
  saveConfig(); render();
}
void tabScreensTap(int x, int y) {
  for (int g = 0; g < 3; g++) {
    int r = SG_ROLE[g], c = segHit(scrTop(g) + 15, ALLNONE, 3, x, y, true);
    int gm = 0; for (int p = 0; p < NSCREENS; p++) if (roleOf(p) == r) gm |= 1 << p;
    if (c == 0) { screensSet(cfg.pageMask | gm, cfg.roles | r, SG_NAME[g]); return; }
    if (c == 2) { screensSet(cfg.pageMask & ~gm, cfg.roles & ~r, SG_NAME[g]); return; }
    int k = 0;
    for (int j = 0; j < NSCREENS; j++) {
      int p = PAGE_ORDER[j]; if (roleOf(p) != r) continue;
      if (!scrChip(g, k++).hit(x, y)) continue;
      int m = shownHere(p) ? cfg.pageMask & ~(1 << p) : cfg.pageMask | (1 << p);
      int roles = (m & gm) ? (cfg.roles | r) : (cfg.roles & ~r);
      if (!shownHere(p) && !(cfg.roles & r)) m = (m & ~gm) | (1 << p);   // a role that was off: start it with just this screen
      screensSet(m, roles, PAGE_NAME[p]); return;
    }
  }
}

// ---- tab 2: Units (shared by all displays, sync.ino)
const char *const U_SPEED[4] = {"kts", "km/h", "mph", "m/s"}; const int U_SU[4] = {0, 2, 1, 3};   // wind unit -> boat speed unit
const char *const U_DEPTH[2] = {"ft", "m"}; const int U_HU[2] = {1, 0}; const char *const U_TEMP[2] = {"\xC2\xB0" "F", "\xC2\xB0" "C"}; const int U_TU[2] = {1, 0};
const char *const U_RAIN[2] = {"in", "mm"}; const int U_RU[2] = {1, 0};
const char *const U_VIS[3] = {"nm", "mi", "km"}; const int U_VU[3] = {1, 2, 0};   // shown order -> saved value
int idxOf(const int *v, int n, int x) { for (int i = 0; i < n; i++) if (v[i] == x) return i; return -1; }
const char *const U_POS[3] = {"mm.mmm'", "m's\"", "d.ddd\xC2\xB0"}; const char *const ONOFF[2] = {"On", "Off"};
int uTop(int i) { return 80 + i * 52; }
void drawTabUnits() {
  txt(F_TICK, SUBT, SET_L, 74, "Shared by all displays");
  int sp = U_SU[cfg.wu] == cfg.su ? cfg.wu : -1;   // wind and boat speed set apart on the screens: nothing marked until one is picked
  rowLabel(uTop(0), I_GAUGE, "Speed", ""); seg(uTop(0) + 25, U_SPEED, 4, sp, true, BLU); rowSep(uTop(1));
  rowLabel(uTop(1), I_DEPTH, "Depth", ""); seg(uTop(1) + 25, U_DEPTH, 2, idxOf(U_HU, 2, cfg.hu), true, BLU); rowSep(uTop(2));
  rowLabel(uTop(2), I_THERMO, "Temperature", ""); seg(uTop(2) + 25, U_TEMP, 2, idxOf(U_TU, 2, cfg.tu), true, BLU); rowSep(uTop(3));
  rowLabel(uTop(3), I_DROP, "Rain", ""); seg(uTop(3) + 25, U_RAIN, 2, idxOf(U_RU, 2, cfg.ru), true, BLU); rowSep(uTop(4));
  rowLabel(uTop(4), I_EYE, "Visibility", ""); seg(uTop(4) + 25, U_VIS, 3, idxOf(U_VU, 3, cfg.vu), true, BLU); rowSep(uTop(5));
  rowLabel(uTop(5), I_PIN, "Pos.", ""); seg(uTop(5) + 25, U_POS, 3, cfg.posFmt, true, BLU); rowSep(uTop(6));
  { int cy = uTop(6) + 25; rIcon(I_HAND, SET_L + 10, cy, MUT, 1); txt(F_PRES, TXT, SET_L + 30, cy - 3, "Tap to switch units"); txt(F_PRES, TXT, SET_L + 30, cy + 16, "on screens"); }
  seg(uTop(6) + 25, ONOFF, 2, cfg.uLock ? 1 : 0, true, BLU);
}
void tabUnitsTap(int x, int y) {
  int c;
  if ((c = segHit(uTop(0) + 25, U_SPEED, 4, x, y)) >= 0) { cfg.wu = c; cfg.su = U_SU[c]; }
  else if ((c = segHit(uTop(1) + 25, U_DEPTH, 2, x, y)) >= 0) { c = U_HU[c]; if (c != cfg.hu) anchorPopClose(); cfg.hu = c; }
  else if ((c = segHit(uTop(2) + 25, U_TEMP, 2, x, y)) >= 0) cfg.tu = U_TU[c];
  else if ((c = segHit(uTop(3) + 25, U_RAIN, 2, x, y)) >= 0) cfg.ru = U_RU[c];
  else if ((c = segHit(uTop(4) + 25, U_VIS, 3, x, y)) >= 0) cfg.vu = U_VU[c];
  else if ((c = segHit(uTop(5) + 25, U_POS, 3, x, y)) >= 0) cfg.posFmt = c;
  else if ((c = segHit(uTop(6) + 25, ONOFF, 2, x, y)) >= 0) cfg.uLock = c;
  else return;
  Serial.printf("Units: %s %s %s, %s, vis %d, pos %d, taps %s\n", wuName(), suName(), huName(), tuLabel().c_str(), cfg.vu, cfg.posFmt, cfg.uLock ? "off" : "on");
  saveConfig(); render();
}

// ---- tab 3: Alarms
const char *const OFFON[2] = {"Off", "On"};
int aTop(int i) { return 56 + i * 52; }
void drawTabAlarms() {   // Depth and Anchor are set on their own screens; here they are shown, the reef alarm switched
  rowLabel(aTop(0), I_BELL, "Depth alarm", "set on the DEPTH screen");
  txt(F_PRES, cfg.alarmOn ? TXT : MUT, SET_R, aTop(0) + 31, cfg.alarmOn ? "On \xC2\xB7 " + depthTxt(cfg.shallow) + " " + huName() : String("Off"), 2); rowSep(aTop(1));
  rowLabel(aTop(1), I_SAIL, "Reef alarm", ""); seg(aTop(1) + 25, OFFON, 2, cfg.reefOn, true, BLU); rowSep(aTop(2));
  txt(F_TICK, SUBT, SET_L + 30, aTop(2) + 59, "set on the ANCHOR screen");
  rowLabel(aTop(2), I_ANCHOR, "Anchor alarm", "bow " + radTxt(cfg.aBow) + " \xC2\xB7 GPS " + radTxt(cfg.aGps) + " \xC2\xB7 margin " + radTxt(cfg.aMarg) + " " + huName());
  txt(F_PRES, cfg.anchorOn ? SET_AMBER : SET_GREEN, SET_R, aTop(2) + 31, cfg.anchorOn ? "On" : "Off", 2);
}
void tabAlarmsTap(int x, int y) {
  int c = segHit(aTop(1) + 25, OFFON, 2, x, y);
  if (c < 0) return;
  cfg.reefOn = c; if (!c) reefMuted = false;
  Serial.printf("Reef alarm %s\n", c ? "on" : "off");
  saveConfig(); render();
}

// ---- tab 4: Connect
int cTop(int i) { return i == 0 ? 56 : 138 + (i - 1) * 52; }
void drawTabConnect() {
  bool on = WiFi.status() == WL_CONNECTED, saved = cfg.ssid.length() > 0;
  rowLabel(cTop(0), I_WIFI, fitText(F_PRES, saved ? docSsid() : String("No network saved"), 200), on ? String(" ") : saved ? String("Not connected") : String(""));
  if (on) { txt(F_TICK, SET_GREEN, SET_L + 30, cTop(0) + 40, docIp()); signalBars(SET_R - 140, cTop(0) + 34, WiFi.RSSI()); }   // connected: the address in green
  smallButton(cTop(0), "Change"); rowSep(cTop(0) + 50);
  txt(F_TICK, SUBT, SET_L, 128, "DATA SOURCES \xC2\xB7 the first one live is used");
  int sk = skStatusCode();
  const char *const SKS[4] = {"off", "connecting", "no data", "live"};
  rowLabel(cTop(1), I_SERVER, "1  Signal K", (cfg.skHost.length() ? cfg.skHost : String("not set")) + " \xC2\xB7 " + SKS[sk]);
  if (sk == 3) disc(SET_R - 124, cTop(1) + 25, 5, SET_GREEN);
  smallButton(cTop(1), "Change"); rowSep(cTop(2));
  String u = !wantsNmea() ? String("off (no Navigate or Monitor screens)") : skLive() ? String("backup") : String("in use");
  rowLabel(cTop(2), I_BROADCAST, "2  NMEA 0183 over UDP", String("port ") + NMEA_PORT + " \xC2\xB7 " + u); rowSep(cTop(3));
  rowLabel(cTop(3), I_ENGINE, "Sensor boxes", String("port ") + SENS_PORT + " \xC2\xB7 " + (wantsMonitor() ? "listening" : "off (no Monitor screens)")); rowSep(cTop(4));
  rowLabel(cTop(4), I_LOCK, "Password", "");
  txt(F_TICK, SUBT, SET_R, cTop(4) + 31, otaPwOwn ? "On" : "Off \xC2\xB7 set from a laptop", 2);
}
void tabConnectTap(int x, int y) {
  if (smallBtn(cTop(0)).hit(x, y)) { wifiScan(); return; }
  if (smallBtn(cTop(1)).hit(x, y)) { openKeyboard(3, cfg.skHost); return; }
}

// ---- the page
void settingsDrawPage() {
  txt(F_TITLE, MUT, 16, 34, "SETTINGS");   // same title style and place as the other screens
  gearIcon(450, 28, MUT);                  // where the other screens have their own icon
  bool emuOk = emuReachable();
  for (int i = 0; i < 6; i++) {
    Btn b = tabBtn(i); bool sel = i == setTab, grey = i == 5 && !emuOk;
    uint32_t acc = i == 5 ? (grey ? MUT : SET_AMBER) : BLU;
    if (sel) { cv->fillRoundRect(b.x, b.y, b.w, b.h, 10, C(PANEL)); cv->fillRoundRect(b.x, b.y + 8, 4, b.h - 16, 2, C(acc)); }
    uint32_t col = grey ? 0x3a4558 : sel ? TXT : MUT;
    rIcon(TAB_ICON[i], b.x + b.w / 2 + 2, b.y + 23, i == 5 && !grey ? SET_AMBER : col, 1.2f);
    txt(F_LAB, col, b.x + b.w / 2 + 2, b.y + b.h - 8, TAB_NAME[i], 1);   // bold: the regular 12 px font spaces "Em" wide
  }
  card(SP_X, SP_Y, SP_W, SP_H, 14);
  switch (setTab) {
    case 0: drawTabDisplay(); break;
    case 1: drawTabScreens(); break;
    case 2: drawTabUnits(); break;
    case 3: drawTabAlarms(); break;
    case 4: drawTabConnect(); break;
    default: emuDrawTab(); break;
  }
  if (rotAskAt) {   // Rotation: Keep / Turn back box over the page
    cv->fillRoundRect(40, 160, 400, 180, 16, C(0xd9a752)); cv->fillRoundRect(42, 162, 396, 176, 15, C(0x0f1a24));
    txt(F_ROW, TXT, 240, 205, "Screen turned to " + String(cfg.rot) + "\xC2\xB0", 1);
    int left = 10 - (int)((millis() - rotAskAt) / 1000); if (left < 1) left = 1;
    txt(F_SUB, SUBT, 240, 240, "Turning back in " + String(left) + " s", 1);
    button(B_ROT_KEEP, "Keep", true); button(B_ROT_BACK, "Turn back", false);
  }
}
void settingsPageTap(int x, int y) {
  if (rotAskAt) {   // only the box's two buttons while it is up
    if (B_ROT_KEEP.hit(x, y)) { rotAskAt = 0; Serial.printf("Screen turn kept: %d\n", cfg.rot); saveConfig(); render(); }
    else if (B_ROT_BACK.hit(x, y)) { rotAskAt = 0; cfg.rot = rotPrev; Serial.printf("Screen turned back: %d\n", cfg.rot); render(); }
    return;
  }
  for (int i = 0; i < 6; i++) if (tabBtn(i).hit(x, y)) { if (i != setTab) { setTab = i; if (i == 5) emuAsk(""); render(); } return; }
  switch (setTab) {
    case 0: tabDisplayTap(x, y); break;
    case 1: tabScreensTap(x, y); break;
    case 2: tabUnitsTap(x, y); break;
    case 3: tabAlarmsTap(x, y); break;
    case 4: tabConnectTap(x, y); break;
    default: emuTabTap(x, y); break;
  }
}
void settingsSetTab(int t) { setTab = constrain(t, 0, 5); modal = M_NONE; }   // /screen?tab=0..5

// ---------------------------------------------------------------- brightness bar over any screen (hold a screen, item 271)
// Holding a screen brings up a brightness bar (quicker than Settings at night) with "Start screen: <this screen>"
// below it (holding a screen used to set the start screen straight away). Closes 4 s after the last touch or on a
// tap outside the box.
bool brPop = false, brPopWait = false, brPopDirty = false; uint32_t brPopAt = 0; int brPopPage = 0;
const int BP_X = 30, BP_Y = 140, BP_W = 420, BP_H = 210, BP_X0 = 90, BP_X1 = 380, BP_BY = 226;
const Btn B_BP_START{60, 272, 360, 50};
bool brPopShown() { return brPop; }
void brPopOpen() { brPop = true; brPopWait = true; brPopAt = millis(); brPopPage = page; Serial.println("Brightness bar"); render(); }
void brPopClose() { if (!brPop) return; brPop = false; if (brPopDirty) { brPopDirty = false; saveConfig(); } render(); }
void brPopPoll() { if (brPop && !brPopWait && millis() - brPopAt > 4000) brPopClose(); }
void brPopDraw() {
  const Theme &t = th(); bool day = cfg.theme == 1, night = cfg.theme == 2;
  uint32_t bg = t.bg, ink = night ? t.title : day ? 0x111821 : TXT, edge = night ? t.ringMinor : day ? 0x9cc0e6 : BTN_LINE;
  cv->fillRoundRect(BP_X - 2, BP_Y - 2, BP_W + 4, BP_H + 4, 20, C(edge)); cv->fillRoundRect(BP_X, BP_Y, BP_W, BP_H, 18, C(bg));
  txt(F_PRES, ink, BP_X + 24, BP_Y + 34, "Brightness"); txt(F_PRES, ink, BP_X + BP_W - 24, BP_Y + 34, String(cfg.bright) + "%", 2);
  brightBar(BP_X0, BP_X1, BP_BY, 16, night ? 0x2a0606 : day ? 0xd6dde4 : 0x2a3448, night ? t.title : BLU, night ? t.title : day ? 0x1565c0 : 0xffffff, night ? t.title : 0xffc93c);
  if (brPopPage < NSCREENS) {
    bool is = cfg.startPage == brPopPage; const Btn &b = B_BP_START;
    cv->fillRoundRect(b.x, b.y, b.w, b.h, 12, C(edge)); cv->fillRoundRect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, 11, C(bg));
    txt(F_PRES, ink, 240, b.y + 32, is ? String(PAGE_NAME[brPopPage]) + " is the start screen" : "Make " + String(PAGE_NAME[brPopPage]) + " the start screen", 1);
  }
}
void brPopTouch(bool down, int sx, int sy, int lx, int g) {   // from loop() while the box is up
  if (brPopWait) { if (!down) brPopWait = false; return; }   // the hold that opened it: wait for the finger to lift
  if (down) brPopAt = millis();
  bool onBar = sx >= BP_X && sx < BP_X + BP_W && abs(sy - BP_BY) < 36;
  if (down && onBar) {
    int pct = constrain(5 + (lx - BP_X0) * 95 / (BP_X1 - BP_X0), 5, 100);
    if (pct != cfg.bright) { cfg.bright = pct; setBacklight(pct); brPopDirty = true; if (millis() - brLastDraw > 50) { render(); brLastDraw = millis(); } }
    return;
  }
  if (g != 3) return;
  if (brPopPage < NSCREENS && B_BP_START.hit(sx, sy)) { cfg.startPage = brPopPage; saveConfig(); Serial.printf("Start screen: %s\n", PAGE_NAME[brPopPage]); render(); return; }
  if (sx < BP_X || sx >= BP_X + BP_W || sy < BP_Y || sy >= BP_Y + BP_H) brPopClose();
}

// ---------------------------------------------------------------- busy overlay (blocking work)
void busy(const String &msg) { modal = M_BUSY; busyMsg = msg; render(); }

// ---------------------------------------------------------------- Wi-Fi scan + list
bool scanFailed = false;   // the last scan returned an error (not the same as finding nothing)
void wifiScan() {
  busy("Scanning for Wi-Fi networks\xE2\x80\xA6");
  // The radio cannot scan while it is trying to connect (the scan returns an error, not 0 networks): stop connecting
  // first, and restart the radio once if the scan still fails (item 273)
  bool wasOn = WiFi.status() == WL_CONNECTED;
  if (!wasOn) { WiFi.disconnect(); delay(200); }
  int n = WiFi.scanNetworks();
  if (n < 0 && !wasOn) {
    Serial.printf("Scan failed (%d): restarting the radio\n", n);
    WiFi.scanDelete(); WiFi.mode(WIFI_OFF); delay(300); WiFi.mode(WIFI_STA); delay(300);
    n = WiFi.scanNetworks();
  }
  scanFailed = n < 0;
  if (scanFailed) Serial.printf("Scan failed (%d)\n", n);
  nNets = 0; netOff = 0; listMsg = "";
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i); if (!s.length()) continue;   // hidden networks
    int k = 0; while (k < nNets && nets[k].ssid != s) k++;
    if (k < nNets) { if (WiFi.RSSI(i) > nets[k].rssi) nets[k].rssi = WiFi.RSSI(i); continue; }   // same network, other access point
    if (nNets >= 30) continue;
    nets[nNets++] = {s, WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN};
  }
  WiFi.scanDelete();
  for (int i = 1; i < nNets; i++) for (int j = i; j > 0 && nets[j].rssi > nets[j - 1].rssi; j--) { Net t = nets[j]; nets[j] = nets[j - 1]; nets[j - 1] = t; }
  Serial.printf("Scan: %d networks\n", nNets);
  if (WiFi.status() != WL_CONNECTED && cfg.ssid.length()) WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
  modal = M_WIFI_LIST; render();
}
const Btn B_PREV{8, 424, 150, 48}, B_NEXT{322, 424, 150, 48};
void drawWifiList() {
  modalHeader("Choose Wi-Fi", true, "Rescan");
  if (!nNets) { txt(F_COND, MUT, 240, 240, scanFailed ? "Wi-Fi scan failed" : "No networks found", 1); txt(F_SUB, SUBT, 240, 272, scanFailed ? "Tap Rescan, or switch the display off and on" : "Only 2.4 GHz networks can be used", 1); return; }
  for (int r = 0; r < NET_ROWS && netOff + r < nNets; r++) {
    Net &n = nets[netOff + r]; int y = 72 + r * 50;
    card(8, y, 464, 44, 12);
    bool cur = n.ssid == cfg.ssid;
    txt(F_ROW, cur ? BLU : TXT, 22, y + 30, fitText(F_ROW, n.ssid, 340));
    if (!n.open) lockIcon(402, y + 12);
    signalBars(428, y + 34, n.rssi);
  }
  if (listMsg.length()) txt(F_SUB, 0xff8a5c, 240, 418, listMsg, 1);
  if (nNets > NET_ROWS) {
    if (netOff > 0) button(B_PREV, "Previous", false);
    if (netOff + NET_ROWS < nNets) button(B_NEXT, "More", false);
    char pg[16]; snprintf(pg, sizeof pg, "%d / %d", netOff / NET_ROWS + 1, (nNets + NET_ROWS - 1) / NET_ROWS);
    txt(F_SUB, SUBT, 240, 455, pg, 1);
  }
}
void wifiListTap(int x, int y) {
  if (B_BACK.hit(x, y)) { modal = M_NONE; render(); return; }
  if (B_HDR2.hit(x, y)) { wifiScan(); return; }
  if (nNets > NET_ROWS && B_PREV.hit(x, y) && netOff > 0) { netOff -= NET_ROWS; render(); return; }
  if (nNets > NET_ROWS && B_NEXT.hit(x, y) && netOff + NET_ROWS < nNets) { netOff += NET_ROWS; render(); return; }
  if (y < 72 || y >= 72 + NET_ROWS * 50) return;
  int i = netOff + (y - 72) / 50; if (i >= nNets) return;
  if (nets[i].open) wifiTry(nets[i].ssid, "");
  else { kbSsid = nets[i].ssid; openKeyboard(0, ""); }
}
// connect; save only if it works, otherwise go back to the old network
void wifiTry(const String &ssid, const String &pass) {
  busy("Connecting to " + fitText(F_COND, ssid, 300) + "\xE2\x80\xA6");
  WiFi.disconnect(); delay(200);
  WiFi.begin(ssid.c_str(), pass.c_str());
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000) delay(100);
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("Connected to \"%s\", IP %s\n", ssid.c_str(), WiFi.localIP().toString().c_str());
    cfg.ssid = ssid; cfg.pass = pass; saveConfig();
    modal = M_NONE; page = P_SETTINGS; refresh();
    return;
  }
  Serial.printf("Could not connect to \"%s\" (status %d)\n", ssid.c_str(), WiFi.status());
  WiFi.disconnect(); delay(100);
  if (cfg.ssid.length()) WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());   // back to the saved network
  if (pass.length()) { modal = M_KEYBOARD; kbMsg = "Couldn't connect. Check the password."; kbMsgErr = true; }
  else { modal = M_WIFI_LIST; listMsg = "Couldn't connect to " + ssid; }
  render();
}

// ---------------------------------------------------------------- on-screen keyboard
enum { KC_INS = 0, KC_SHIFT = 1, KC_BKSP, KC_LAYER, KC_LAYER2, KC_SPACE, KC_OK };
Key keys[48]; int nKeys = 0;
const int KB_Y = 236, KB_P = 60, KB_H = 52;

void openKeyboard(int purpose, const String &text) {
  kbPurpose = purpose; kbText = text; kbLayer = 0; kbShift = (purpose == 1 || purpose == 2) && !text.length(); kbShow = false; kbMsgErr = false;
  kbMsg = purpose == 0 ? "Network: " + kbSsid : purpose == 1 ? String("Type a town or city, then Search, or:")
        : purpose == 2 ? String("A name for this display, e.g. Helm, Nav or Saloon") : String("Signal K server: host name or IP, or off");
  modal = M_KEYBOARD; render();
}
void addKey(int x, int y, int w, const char *lab, int code) {
  if (nKeys >= 48) return; Key &k = keys[nKeys++];
  k.x = x; k.y = y; k.w = w; k.h = KB_H; strncpy(k.lab, lab, 7); k.lab[7] = 0; k.code = code;
}
void addRow(int y, const char *const *items, int n, int x0, int x1) {   // spread n keys over x0..x1
  int pitch = min(46, (x1 - x0 + 4) / n), w = pitch - 4, total = n * pitch - 4, s = x0 + ((x1 - x0) - total) / 2;
  for (int i = 0; i < n; i++) addKey(s + i * pitch, y, w, items[i], KC_INS);
}
void buildKeys() {
  static const char *L1[] = {"q","w","e","r","t","y","u","i","o","p"}, *L2[] = {"a","s","d","f","g","h","j","k","l"}, *L3[] = {"z","x","c","v","b","n","m"};
  static const char *A1[] = {"1","2","3","4","5","6","7","8","9","0"}, *A2[] = {"-","/",":",";","(",")","$","&","@","\""}, *A3[] = {".",",","?","!","'"};
  static const char *B1[] = {"[","]","{","}","#","%","^","*","+","="}, *B2[] = {"_","\\","|","~","<",">","`","\xC3\xA6","\xC3\xB8","\xC3\xA5"}, *B3[] = {".",",","?","!","'"};
  nKeys = 0; int y0 = KB_Y, y1 = KB_Y + KB_P, y2 = KB_Y + 2 * KB_P, y3 = KB_Y + 3 * KB_P;
  if (kbLayer == 0) { addRow(y0, L1, 10, 12, 468); addRow(y1, L2, 9, 12, 468); addKey(12, y2, 65, "", KC_SHIFT); addRow(y2, L3, 7, 81, 399); }
  else if (kbLayer == 1) { addRow(y0, A1, 10, 12, 468); addRow(y1, A2, 10, 12, 468); addKey(12, y2, 65, "#+=", KC_LAYER2); addRow(y2, A3, 5, 81, 399); }
  else { addRow(y0, B1, 10, 12, 468); addRow(y1, B2, 10, 12, 468); addKey(12, y2, 65, "123", KC_LAYER2); addRow(y2, B3, 5, 81, 399); }
  addKey(403, y2, 65, "", KC_BKSP);
  addKey(12, y3, 90, kbLayer == 0 ? "123" : "ABC", KC_LAYER);
  addKey(106, y3, 228, "space", KC_SPACE);
  addKey(338, y3, 130, kbPurpose == 0 ? "Connect" : kbPurpose == 1 ? "Search" : "Save", KC_OK);
}
const Btn B_SHOW{384, 72, 80, 40}, B_RECENT{22, 172, 250, 44};
void drawKeyboard() {
  modalHeader(kbPurpose == 0 ? "Wi-Fi password" : kbPurpose == 1 ? "Search location" : kbPurpose == 2 ? "Display name" : "Signal K server", true);
  // text field
  card(8, 72, 464, 56, 14);
  String shown = kbText;
  if (kbPurpose == 0 && !kbShow) { shown = ""; for (int i = 0; i < utf8Len(kbText); i++) shown += "*"; }
  int maxw = kbPurpose == 0 ? 340 : 430;
  while (shown.length() && textW(F_ROW, shown) > maxw) shown.remove(0, ((uint8_t)shown[0] >= 0xC0) ? 2 : 1);   // show the end
  int e = 22;
  if (shown.length()) e = txt(F_ROW, TXT, 22, 72 + 37, shown);
  else txt(F_ROW, 0x56637a, 22, 72 + 37, kbPurpose == 0 ? "Password" : kbPurpose == 1 ? "Town or city" : kbPurpose == 2 ? "Helm" : "boatpi.local");
  cv->fillRect(shown.length() ? e + 2 : 20, 72 + 16, 2, 26, C(BLU));   // cursor
  if (kbPurpose == 0) button(B_SHOW, kbShow ? "Hide" : "Show", false);
  // message line
  txt(F_SUB, kbMsgErr ? 0xff8a5c : SUBT, 22, 162, fitText(F_SUB, kbMsg, 440));
  if (kbPurpose == 0) txt(F_SUB, MUT, 22, 192, String(utf8Len(kbText)) + " characters");
  else if (kbPurpose == 1) button(B_RECENT, "Previous locations", false);
  // keys
  buildKeys();
  for (int i = 0; i < nKeys; i++) {
    Key &k = keys[i];
    bool special = k.code != KC_INS && k.code != KC_SPACE;
    uint32_t bg = k.code == KC_OK ? BLU : (k.code == KC_SHIFT && kbShift) ? 0x4a5a78 : special ? KEY_SPECIAL : KEY_BG;
    cv->fillRoundRect(k.x, k.y, k.w, k.h, 8, C(bg));
    int cx = k.x + k.w / 2, cy = k.y + k.h / 2;
    if (k.code == KC_SHIFT) { upTri(cx, cy + 4, TXT, 8); cv->fillRect(cx - 4, cy + 3, 9, 7, C(TXT)); }
    else if (k.code == KC_BKSP) {   // ⌫
      tri(cx - 16, cy, cx - 7, cy - 10, cx - 7, cy + 10, TXT); cv->fillRect(cx - 7, cy - 10, 22, 21, C(TXT));
      tline(cx - 3, cy - 5, cx + 7, cy + 5, 2.5, KEY_SPECIAL); tline(cx - 3, cy + 5, cx + 7, cy - 5, 2.5, KEY_SPECIAL);
    } else {
      String lab = k.lab;
      if (k.code == KC_INS && kbLayer == 0 && kbShift) lab.toUpperCase();
      const uint8_t *f = (k.code == KC_INS) ? F_ROW : F_PRES;
      txt(f, k.code == KC_OK ? 0x06121f : TXT, cx, cy + (k.code == KC_INS ? 8 : 7), lab, 1);
    }
  }
}
void keyboardTap(int x, int y) {
  if (B_BACK.hit(x, y)) { modal = kbPurpose == 0 ? M_WIFI_LIST : M_NONE; listMsg = ""; render(); return; }
  if (kbPurpose == 0 && B_SHOW.hit(x, y)) { kbShow = !kbShow; render(); return; }
  if (kbPurpose == 1 && B_RECENT.hit(x, y)) { listRecent = true; modal = M_LOC_LIST; render(); return; }
  for (int i = 0; i < nKeys; i++) {
    Key &k = keys[i];
    if (x < k.x - 2 || x > k.x + k.w + 2 || y < k.y - 4 || y > k.y + k.h + 4) continue;
    int maxLen = kbPurpose == 0 || kbPurpose == 3 ? 63 : kbPurpose == 1 ? 40 : 20;
    switch (k.code) {
      case KC_INS: if ((int)kbText.length() < maxLen) { String s = k.lab; if (kbLayer == 0 && kbShift) { s.toUpperCase(); kbShift = false; } kbText += s; } break;
      case KC_SPACE: if ((int)kbText.length() < maxLen) kbText += ' '; break;
      case KC_BKSP: if (kbText.length()) popUtf8(kbText); break;
      case KC_SHIFT: kbShift = !kbShift; break;
      case KC_LAYER: kbLayer = kbLayer == 0 ? 1 : 0; break;
      case KC_LAYER2: kbLayer = kbLayer == 1 ? 2 : 1; break;
      case KC_OK:
        if (kbPurpose == 0) wifiTry(kbSsid, kbText);
        else if (kbPurpose == 1) placeSearch(kbText);
        else if (kbPurpose == 2) { kbText.trim(); cfg.dname = kbText; Serial.printf("Display name: \"%s\"\n", cfg.dname.c_str()); saveConfig(); modal = M_NONE; render(); }
        else {   // Signal K server (Connect tab): "off" or empty = off, NMEA 0183 over UDP only
          String h = kbText; h.trim(); if (h.equalsIgnoreCase("off")) h = "";
          if (h.indexOf('"') >= 0 || h.indexOf(' ') >= 0) { kbMsg = "No spaces or quotes in a host name"; kbMsgErr = true; render(); return; }
          cfg.skHost = h; skSetHost(h); Serial.printf("Signal K server: \"%s\"\n", h.c_str()); saveConfig(); modal = M_NONE; render();
        }
        return;
    }
    kbMsgErr = false;
    render(); return;
  }
}

// ---------------------------------------------------------------- place search (Open-Meteo geocoding)
String urlEncode(const String &s) {
  String o; const char *hex = "0123456789ABCDEF";
  for (unsigned i = 0; i < s.length(); i++) { uint8_t c = s[i];
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c;
    else { o += '%'; o += hex[c >> 4]; o += hex[c & 15]; } }
  return o;
}
void placeSearch(String q) {
  q.trim();
  if (!q.length()) { kbMsg = "Type a place name first."; kbMsgErr = true; render(); return; }
  if (WiFi.status() != WL_CONNECTED) { kbMsg = "No Wi-Fi connection. Set up Wi-Fi first."; kbMsgErr = true; render(); return; }
  lastQuery = q;
  busy("Searching for " + fitText(F_COND, q, 280) + "\xE2\x80\xA6");
  JsonDocument d(&psAlloc);   // in external memory (getJSON)
  bool ok = getJSON("https://geocoding-api.open-meteo.com/v1/search?count=6&language=en&format=json&name=" + urlEncode(q), d);
  nPlaces = 0;
  if (ok) for (JsonObject r : d["results"].as<JsonArray>()) {
    if (nPlaces >= 6) break; Place &p = places[nPlaces++];
    p.name = r["name"] | ""; p.lat = r["latitude"] | 0.0f; p.lon = r["longitude"] | 0.0f;
    String a1 = r["admin1"] | "", co = r["country"] | "";
    p.region = a1.length() && co.length() ? a1 + ", " + co : a1 + co;
  }
  if (!ok) { modal = M_KEYBOARD; kbMsg = "Search failed. Check the connection and try again."; kbMsgErr = true; render(); return; }
  listRecent = false; modal = M_LOC_LIST; render();
}
void drawPlaceList() {
  Place *src = listRecent ? recents : places; int n = listRecent ? nRecent : nPlaces;
  modalHeader(listRecent ? "Previous locations" : "Choose location", true);
  if (!n) {
    if (listRecent) txt(F_COND, MUT, 240, 240, "No previous locations yet", 1);
    else { txt(F_COND, MUT, 240, 230, "No places found", 1); txt(F_SUB, SUBT, 240, 262, "for \"" + fitText(F_SUB, lastQuery, 300) + "\". Tap Back to edit.", 1); }
    return;
  }
  for (int i = 0; i < n; i++) {
    Place &p = src[i]; int y = 72 + i * 66;
    card(8, y, 464, 60, 12);
    bool cur = listRecent && p.name == cfg.place;   // the place in use now is shown in blue
    char ll[40]; snprintf(ll, sizeof ll, "%.2f\xC2\xB0%c, %.2f\xC2\xB0%c", fabsf(p.lat), p.lat >= 0 ? 'N' : 'S', fabsf(p.lon), p.lon >= 0 ? 'E' : 'W');
    if (listRecent) {   // stored as the full display name; coordinates underneath
      txt(F_ROW, cur ? BLU : TXT, 22, y + 27, fitText(F_ROW, p.name, 430));
      txt(F_SUB, SUBT, 22, y + 51, String(ll) + (cur ? "  \xC2\xB7  in use" : ""));
    } else {
      txt(F_ROW, TXT, 22, y + 27, fitText(F_ROW, p.name, 290));
      txt(F_SUB, SUBT, 22, y + 51, fitText(F_SUB, p.region, 290));
      txt(F_SUB, MUT, 458, y + 27, ll, 2);
    }
  }
}
void placeListTap(int x, int y) {
  if (B_BACK.hit(x, y)) { modal = M_KEYBOARD; render(); return; }
  if (y < 72) return;
  int n = listRecent ? nRecent : nPlaces;
  int i = (y - 72) / 66; if (i >= n || (y - 72) % 66 > 60) return;
  Place p = listRecent ? recents[i] : places[i];   // copy: addRecent() reorders the list
  if (listRecent) cfg.place = p.name;
  else { String region = p.region; int comma = region.indexOf(',');
    cfg.place = p.name + (region.length() ? ", " + (comma > 0 ? region.substring(0, comma) : region) : ""); }
  cfg.lat = p.lat; cfg.lon = p.lon;
  addRecent(cfg.place, cfg.lat, cfg.lon); saveConfig();
  W.ok = false;   // don't show the old place's weather under the new name
  busy("Loading weather for " + fitText(F_COND, p.name, 240) + "\xE2\x80\xA6");
  modal = M_NONE; if (pageAllowed(P_WEATHER)) page = P_WEATHER; refresh();
}

// ---------------------------------------------------------------- Rotation countdown (Display tab)
void dispRotTick() {   // main loop: countdown redraw and the automatic turn back
  if (!rotAskAt) return;
  static uint32_t lastS = 0;
  uint32_t el = millis() - rotAskAt;
  if (el >= 10000) { rotAskAt = 0; cfg.rot = rotPrev; Serial.printf("Screen turn not kept: back to %d\n", cfg.rot); render(); return; }
  if (el / 1000 != lastS) { lastS = el / 1000; render(); }
}
void previewPlaceList() { listRecent = true; modal = M_LOC_LIST; }   // /screen?loclist=1
void previewDisplaySetup(bool on) { if (on) settingsSetTab(1); else modal = M_NONE; }   // /screen?dispsetup=1: the Screens tab

// ---------------------------------------------------------------- dispatch
void settingsDrawModal() {
  switch (modal) {
    case M_WIFI_LIST: drawWifiList(); break;
    case M_KEYBOARD: drawKeyboard(); break;
    case M_LOC_LIST: drawPlaceList(); break;
    case M_BUSY:
      modalHeader("Settings", false);
      txt(F_COND, TXT, 240, 250, busyMsg, 1);
      txt(F_SUB, SUBT, 240, 282, "This takes a few seconds", 1);
      break;
  }
}
void settingsTap(int x, int y) {
  if (!privateInput()) Serial.printf("Settings tap %d,%d\n", x, y);
  switch (modal) {
    case M_WIFI_LIST: wifiListTap(x, y); break;
    case M_KEYBOARD: keyboardTap(x, y); break;
    case M_LOC_LIST: placeListTap(x, y); break;
  }
}
