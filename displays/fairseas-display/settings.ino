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
  cfg.ru = prefs.getInt("ru", 0) & 1; cfg.vu = prefs.getInt("vu", 0) & 1; cfg.hu = prefs.getInt("hu", 0) & 1;
  cfg.su = constrain(prefs.getInt("su", 0), 0, 2);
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
  cfg.aHdg = prefs.getFloat("aHdg", NAN);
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
enum { M_NONE, M_WIFI_LIST, M_KEYBOARD, M_LOC_LIST, M_BUSY, M_DISPLAY, M_EMU };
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

// ---------------------------------------------------------------- Settings page (screen 3)
const int WIFI_Y = 72, LOC_Y = 230, SET_H = 150;          // the two cards
const Btn B_WIFI{22, WIFI_Y + 88, 240, 46}, B_LOC{22, LOC_Y + 88, 240, 46}, B_ULOCK{8, 388, 380, 56}, B_DISPSET{288, 15, 176, 42}, B_EMUSET{164, 15, 116, 42};
const int CARD_W = 380;   // Wi-Fi / Location card width (the brightness slider takes the rest)
void settingsDrawPage() {
  txt(F_TITLE, MUT, 16, 34, "SETTINGS");   // same title style as the other screens (no clock: the button sits there)
  button(B_DISPSET, "Display setup", false);   // name, role, screens on this display
  button(B_EMUSET, "Emulator", false);         // the boat emulator on the Pi (simulator.ino)

  // Wi-Fi and Location: two equal cards (narrowed to leave room for the brightness slider), each a name and a button
  card(8, WIFI_Y, CARD_W, SET_H, 16); label(8, WIFI_Y, "WI-FI");
  bool on = WiFi.status() == WL_CONNECTED, saved = cfg.ssid.length() > 0;
  String st = on ? WiFi.localIP().toString() : saved ? String("Not connected") : String();   // after the name: address in green, or amber (item 226)
  int stW = st.length() ? textW(F_SUB, st) + 14 : 0;
  int e = txt(F_ROW, TXT, 22, WIFI_Y + 64, fitText(F_ROW, saved ? cfg.ssid : String("No network saved"), CARD_W - 28 - stW));
  if (stW) txt(F_SUB, on ? 0x7bd56f : 0xffb347, e + 14, WIFI_Y + 64, st);
  if (on) signalBars(8 + CARD_W - 40, WIFI_Y + 38, WiFi.RSSI());   // level with the sun on the slider
  button(B_WIFI, "Change Wi-Fi", true);

  card(8, LOC_Y, CARD_W, SET_H, 16); label(8, LOC_Y, "LOCATION");
  txt(F_ROW, TXT, 22, LOC_Y + 64, fitText(F_ROW, cfg.place, CARD_W - 28));
  button(B_LOC, "Change location", true);
  checkTile(B_ULOCK, "Units locked", cfg.uLock, true);   // taps on the screens then leave the units alone (item 224)

  drawBrightness();
}

// ---------------------------------------------------------------- display brightness (vertical slider, top = bright)
const int SL_X = 8 + CARD_W + 8, SL_W = 472 - SL_X;       // slider card: x 396..472
const int SL_CX = SL_X + SL_W / 2, SL_TOP = 158, SL_BOT = 384;
int pctToDuty(int p) { return max(3, (int)lroundf(255 * powf(p / 100.0f, 1.8f))); }   // roughly even steps to the eye
void setBacklight(int pct) { ledcWrite(PIN_BL, pctToDuty(constrain(pct, 5, 100))); }
int sliderY(int pct) { return SL_BOT - (pct - 5) * (SL_BOT - SL_TOP) / 95; }
bool brightnessZone(int x, int y) { return x >= SL_X && y >= 72 && y < 444; }
void drawBrightness() {
  card(SL_X, 72, SL_W, 372, 16);
  // bright sun on top, dim sun at the bottom
  cv->fillCircle(SL_CX, 100, 7, C(0xffc93c));
  for (int i = 0; i < 8; i++) { float a = i * PI / 4; tline(SL_CX + cosf(a) * 11, 100 + sinf(a) * 11, SL_CX + cosf(a) * 15, 100 + sinf(a) * 15, 2.5, 0xffc93c); }
  txt(F_SUB, TXT, SL_CX, 140, String(cfg.bright) + "%", 1);
  cv->fillCircle(SL_CX, 414, 5, C(0x8a7a40));
  for (int i = 0; i < 8; i++) { float a = i * PI / 4; tline(SL_CX + cosf(a) * 8, 414 + sinf(a) * 8, SL_CX + cosf(a) * 10, 414 + sinf(a) * 10, 2, 0x8a7a40); }
  // track, filled part, knob
  int ky = sliderY(cfg.bright);
  cv->fillRoundRect(SL_CX - 5, SL_TOP, 10, SL_BOT - SL_TOP, 5, C(0x2a3448));
  cv->fillRoundRect(SL_CX - 5, ky, 10, SL_BOT - ky, 5, C(BLU));
  cv->fillCircle(SL_CX, ky, 15, C(0x0b111c)); cv->fillCircle(SL_CX, ky, 13, C(0xffffff));
}
bool brDirty = false; uint32_t brLastDraw = 0;
void brightnessTouch(bool down, int y) {   // called from loop() while a touch that started on the slider is active
  if (down) {
    int pct = constrain(5 + (SL_BOT - y) * 95 / (SL_BOT - SL_TOP), 5, 100);
    if (pct != cfg.bright) { cfg.bright = pct; setBacklight(pct); brDirty = true; }
    if (brDirty && millis() - brLastDraw > 40) { drawBrightness(); panelFlush(); brLastDraw = millis(); }
  } else if (brDirty) {   // finger lifted: show final value and save once
    brDirty = false; drawBrightness(); panelFlush(); saveConfig();
  }
}
void settingsPageTap(int x, int y) {
  if (B_DISPSET.hit(x, y)) { modal = M_DISPLAY; render(); return; }
  if (B_EMUSET.hit(x, y)) { emuOpen(); return; }
  if (B_WIFI.hit(x, y)) wifiScan();
  else if (B_LOC.hit(x, y)) openKeyboard(1, "");
  else if (B_ULOCK.hit(x, y)) { cfg.uLock ^= 1; Serial.printf("Units %s\n", cfg.uLock ? "locked" : "unlocked"); saveConfig(); render(); }
}

// ---------------------------------------------------------------- busy overlay (blocking work)
void busy(const String &msg) { modal = M_BUSY; busyMsg = msg; render(); }

// ---------------------------------------------------------------- Wi-Fi scan + list
void wifiScan() {
  busy("Scanning for Wi-Fi networks\xE2\x80\xA6");
  int n = WiFi.scanNetworks();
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
  if (!nNets) { txt(F_COND, MUT, 240, 240, "No networks found", 1); txt(F_SUB, SUBT, 240, 272, "Tap Rescan to try again", 1); return; }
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
  kbPurpose = purpose; kbText = text; kbLayer = 0; kbShift = purpose >= 1 && !text.length(); kbShow = false; kbMsgErr = false;
  kbMsg = purpose == 0 ? "Network: " + kbSsid : purpose == 1 ? String("Type a town or city, then Search, or:")
                                              : String("A name for this display, e.g. Helm, Nav or Saloon");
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
  modalHeader(kbPurpose == 0 ? "Wi-Fi password" : kbPurpose == 1 ? "Search location" : "Display name", true);
  // text field
  card(8, 72, 464, 56, 14);
  String shown = kbText;
  if (kbPurpose == 0 && !kbShow) { shown = ""; for (int i = 0; i < utf8Len(kbText); i++) shown += "*"; }
  int maxw = kbPurpose == 0 ? 340 : 430;
  while (shown.length() && textW(F_ROW, shown) > maxw) shown.remove(0, ((uint8_t)shown[0] >= 0xC0) ? 2 : 1);   // show the end
  int e = 22;
  if (shown.length()) e = txt(F_ROW, TXT, 22, 72 + 37, shown);
  else txt(F_ROW, 0x56637a, 22, 72 + 37, kbPurpose == 0 ? "Password" : kbPurpose == 1 ? "Town or city" : "Helm");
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
  if (B_BACK.hit(x, y)) { modal = kbPurpose == 0 ? M_WIFI_LIST : kbPurpose == 2 ? M_DISPLAY : M_NONE; listMsg = ""; render(); return; }
  if (kbPurpose == 0 && B_SHOW.hit(x, y)) { kbShow = !kbShow; render(); return; }
  if (kbPurpose == 1 && B_RECENT.hit(x, y)) { listRecent = true; modal = M_LOC_LIST; render(); return; }
  for (int i = 0; i < nKeys; i++) {
    Key &k = keys[i];
    if (x < k.x - 2 || x > k.x + k.w + 2 || y < k.y - 4 || y > k.y + k.h + 4) continue;
    int maxLen = kbPurpose == 0 ? 63 : kbPurpose == 1 ? 40 : 20;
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
        else { kbText.trim(); cfg.dname = kbText; Serial.printf("Display name: \"%s\"\n", cfg.dname.c_str()); saveConfig(); modal = M_DISPLAY; render(); }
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
  modal = M_NONE; page = P_WEATHER; refresh();
}

// ---------------------------------------------------------------- Display setup: name, role, screens on this display
// Each display on the boat can show its own set: e.g. the helm only AUTO / WIND / Combined, the saloon only weather.
// Roles are switched on and off one by one (at least one stays on): Navigate = instrument screens + NMEA,
// Weather = forecast screens + weather download, Monitor = engine room / sensor-box screens.
const Btn B_DNAME{240, 79, 92, 42};
// Turn screen (13 Dec 2026, item 135): button beside the Name card; each tap turns 90° clockwise, then a Keep / Turn back
// box turns it back by itself after 10 s unless Keep is tapped (a wrong turn can't lock anyone out)
const Btn B_DROT{350, 72, 122, 56}, B_ROT_KEEP{64, 270, 160, 50}, B_ROT_BACK{256, 270, 160, 50};
uint32_t rotAskAt = 0; int rotPrev = 0;
void dispRotTick() {   // main loop: countdown redraw and the automatic turn back
  if (!rotAskAt) return;
  static uint32_t lastS = 0;
  uint32_t el = millis() - rotAskAt;
  if (el >= 10000) { rotAskAt = 0; cfg.rot = rotPrev; Serial.printf("Screen turn not kept: back to %d\n", cfg.rot); render(); return; }
  if (el / 1000 != lastS) { lastS = el / 1000; render(); }
}
// Roles and screens are both check-box tiles (Signal K state is in /info; the SIM badge shows emulator data).
Btn roleBtn(int i) { return Btn{8 + i * 157, 170, 150, 31}; }
Btn pageTile(int i) { return Btn{8 + (i % 2) * 236, 244 + (i / 2) * 31, 228, 28}; }   // 7 rows (13 screens, COMPASS 13 Dec 2026), clear of the page dots
void checkTile(const Btn &b, const char *name, bool on, bool enabled) {
  bool shown = enabled && on;
  cv->fillRoundRect(b.x, b.y, b.w, b.h, 10, C(shown ? 0x1d3a5c : BTN_BG));
  cv->drawRoundRect(b.x, b.y, b.w, b.h, 10, C(shown ? BLU : BTN_LINE));
  int cx = b.x + 24, cy = b.y + b.h / 2;   // check box
  cv->drawRoundRect(cx - 9, cy - 9, 18, 18, 4, C(enabled ? TXT : MUT));
  if (on) { tline(cx - 5, cy, cx - 1, cy + 4, 2.5, enabled ? BLU : MUT); tline(cx - 1, cy + 4, cx + 6, cy - 5, 2.5, enabled ? BLU : MUT); }
  txt(F_PRES, enabled ? TXT : MUT, b.x + 44, b.y + b.h / 2 + 8, name);
}
const Btn &B_DS_BACK = B_RIGHT;   // Back top right; the title sits top left like on the other screens
void drawDisplaySetup() {
  txt(F_TITLE, MUT, 16, 34, "DISPLAY SETUP");   // same title style as SETTINGS / SPEED / ...
  button(B_DS_BACK, "Back", false);
  card(8, 72, 334, 56, 12);
  txt(F_SUB, SUBT, 22, 106, "Name");
  txt(F_ROW, cfg.dname.length() ? TXT : MUT, 84, 108, fitText(F_ROW, cfg.dname.length() ? cfg.dname : String("Not set"), 150));
  button(B_DNAME, "Change", false);
  {   // Turn screen button (amber, so it doesn't read as a check-box tile)
    const Btn &b = B_DROT;
    cv->fillRoundRect(b.x, b.y, b.w, b.h, 12, C(0xd9a752)); cv->fillRoundRect(b.x + 1, b.y + 1, b.w - 2, b.h - 2, 11, C(0x2a1f0a));
    txt(F_SUB, 0xf6c46a, b.x + b.w / 2, b.y + 22, "Turn", 1);
    String v = String(cfg.rot) + "\xC2\xB0"; int vw = textW(F_PRES, v), gap = 8, aw = 16;   // value plus a small clockwise arrow, centred as a pair
    int vx = b.x + (b.w - vw - gap - aw) / 2;
    int ax = vx + vw + gap + aw / 2, ay = b.y + 38;
    txt(F_PRES, 0xf6c46a, vx, b.y + 46, v);
    for (int a = -60; a <= 200; a += 10) { float r1 = a * DEG_TO_RAD, r2 = (a + 10) * DEG_TO_RAD; tline(ax + 7 * cosf(r1), ay + 7 * sinf(r1), ax + 7 * cosf(r2), ay + 7 * sinf(r2), 2, 0xf6c46a); }
    float e = 210 * DEG_TO_RAD; int ex = ax + 7 * cosf(e), ey = ay + 7 * sinf(e);
    tri(ex - 4, ey + 1, ex + 4, ey + 1, ex, ey - 5, 0xf6c46a);
  }
  txt(F_SUB, SUBT, 22, 160, "Roles (tap to switch on / off)");
  for (int i = 0; i < NROLES; i++) { int r = ROLE_ORDER[i]; checkTile(roleBtn(i), ROLE_NAME[r], (cfg.roles >> r) & 1, true); }
  txt(F_SUB, SUBT, 22, 234, "Screens (tap to show / hide)");
  for (int i = 0; i < NSCREENS; i++) {   // the choosable screens (not NOTIFICATIONS / Settings), in display order; greyed when no role of this display uses it
    int p = PAGE_ORDER[i];
    checkTile(pageTile(i), PAGE_NAME[p], (cfg.pageMask >> p) & 1, roleAllows(p));
  }
  txt(F_SUB, MUT, pageTile(13).x + 14, pageTile(13).y + 20, String("Version ") + FW_VERSION);   // the free place after the last screen (item 230)
  if (rotAskAt) {   // Keep / Turn back box over the list
    cv->fillRoundRect(40, 160, 400, 180, 16, C(0xd9a752)); cv->fillRoundRect(42, 162, 396, 176, 15, C(0x0f1a24));
    txt(F_ROW, TXT, 240, 205, "Screen turned to " + String(cfg.rot) + "\xC2\xB0", 1);
    int left = 10 - (int)((millis() - rotAskAt) / 1000); if (left < 1) left = 1;
    txt(F_SUB, SUBT, 240, 240, "Turning back in " + String(left) + " s", 1);
    button(B_ROT_KEEP, "Keep", true); button(B_ROT_BACK, "Turn back", false);
  }
}
void previewPlaceList() { listRecent = true; modal = M_LOC_LIST; }   // /screen?loclist=1
void previewDisplaySetup(bool on) { modal = on ? M_DISPLAY : M_NONE; }   // /screen?dispsetup=1
void displaySetupTap(int x, int y) {
  if (rotAskAt) {   // only the box's two buttons while it is up
    if (B_ROT_KEEP.hit(x, y)) { rotAskAt = 0; Serial.printf("Screen turn kept: %d\n", cfg.rot); saveConfig(); render(); }
    else if (B_ROT_BACK.hit(x, y)) { rotAskAt = 0; cfg.rot = rotPrev; Serial.printf("Screen turned back: %d\n", cfg.rot); render(); }
    return;
  }
  if (B_DROT.hit(x, y)) { rotPrev = cfg.rot; cfg.rot = (cfg.rot + 90) % 360; rotAskAt = millis() | 1; Serial.printf("Screen turned to %d (keep?)\n", cfg.rot); render(); return; }
  if (B_DS_BACK.hit(x, y)) { modal = M_NONE; if (!pageAllowed(page)) page = P_SETTINGS; render(); return; }
  if (B_DNAME.hit(x, y)) { openKeyboard(2, cfg.dname); return; }
  for (int i = 0; i < NROLES; i++) if (roleBtn(i).hit(x, y)) {
    int r = cfg.roles ^ (1 << ROLE_ORDER[i]);
    if (!r) { toast("Keep at least one role"); return; }
    cfg.roles = r; Serial.printf("Display roles: %s\n", rolesText().c_str());   // the saved start screen stays; start-up skips hidden ones
    if (wantsWeather() && !W.ok) refresh();
    saveConfig(); render(); return;
  }
  for (int i = 0; i < NSCREENS; i++) if (pageTile(i).hit(x, y)) {
    int p = PAGE_ORDER[i];
    int m = cfg.pageMask ^ (1 << p);
    bool any = false; for (int q = 0; q < NSCREENS; q++) if (roleAllows(q) && ((m >> q) & 1)) any = true;
    if (!any) { toast("Keep at least one screen"); return; }   // the role would show nothing but Settings
    cfg.pageMask = m; Serial.printf("Screen %s %s\n", PAGE_NAME[p], (m >> p) & 1 ? "shown" : "hidden");
    saveConfig(); render(); return;
  }
}

// ---------------------------------------------------------------- dispatch
void settingsDrawModal() {
  switch (modal) {
    case M_WIFI_LIST: drawWifiList(); break;
    case M_KEYBOARD: drawKeyboard(); break;
    case M_LOC_LIST: drawPlaceList(); break;
    case M_DISPLAY: drawDisplaySetup(); break;
    case M_EMU: drawEmulator(); break;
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
    case M_DISPLAY: displaySetupTap(x, y); break;
    case M_EMU: emulatorTap(x, y); break;
  }
}
