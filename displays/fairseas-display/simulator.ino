// ===================================================================================
//  EMULATOR (Settings > Emulator): controls the boat emulator on the Pi (service fairseas-emulator, HTTP port 3010
//  on the Signal K host), so a display, the Pi and the sensor box can be tested together without the laptop.
//  The emulator feeds Signal K like real instruments would and runs the simulated autopilot (AUTO screen).
//  While it runs, every screen shows an amber SIM badge (from the Signal K path fairseas.emulator.mode), so
//  simulated data is never taken for the real thing.
// ===================================================================================
const uint16_t EMU_PORT = 3010;
const uint32_t EMU_AMBER = 0xffb347;

// last answer from the emulator (written by the background task, read by the screen)
struct EmuStatus {
  bool ok = false; char mode[8] = ""; long runS = 0; float windBoost = 0; float drag = 0; bool veering = false;
  char pilot[6] = ""; float tws = NAN, depth = NAN, anchorDist = NAN, dragged = NAN; int twd = 0;
  float current = 0; int currentDir = 0;   // knots at its peak, the way it flows then (deg true)
  float curNow = NAN; int curNowDir = 0, windNow = 0;   // the tide right now (NAN: not running); average wind direction
  char engines[6] = "", fault[12] = "", faultEngine[6] = "";   // which engines run (off/port/stbd/both), test fault and its engine
};
EmuStatus emuSt; portMUX_TYPE emuMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool emuFresh = false, emuBusy = false, emuLost = false;   // emuLost: a command got no answer (logged from emuPoll)
char emuReq[96] = "";                 // pending command ("/set?..."), "" = just read the status
TaskHandle_t emuTask = nullptr;
uint32_t emuAskedAt = 0;

// SIM badge: set from Signal K (signalk.ino passes fairseas.emulator.mode here)
volatile uint32_t emuSimT = 0; volatile bool emuSimOn = false;
void emuSimMode(const char *m) { emuSimOn = m && strcmp(m, "off"); emuSimT = millis(); if (!emuSimT) emuSimT = 1; }
bool emuSimActive() { return emuSimOn && emuSimT && millis() - emuSimT < 10000; }
// SIM badge: in the page-dot row just left of the dots (clear of the trend's "Log" switch and the numbers); while the
// alert lane is up, a small tab on the lane's top edge. Dim in the Night colours. (2 Dec 2026 test findings)
void drawSimBadge() {
  if (!emuSimActive()) return;
  bool night = (themedPage() || engThemedPage()) && cfg.theme == 2;
  uint32_t bg = night ? 0x5a3a08 : EMU_AMBER, ink = night ? 0x1a0c02 : 0x1a1204;
  if (alertsLaneActive() || (millis() < toastUntil && alLaneAllowed())) {   // lane busy (alert or confirmation): sit on its top edge
    cv->fillRoundRect(26, 405, 42, 18, 9, C(bg));   // on the lane's top edge (lane: 12..468 x 414..468, zalerts.ino)
    txt(F_TICK, ink, 47, 419, "SIM", 1);
    return;
  }
  int n = 0; for (int i = 0; i < NPAGES; i++) if (pageAllowed(i)) n++;
  int x1 = 240 - (n - 1) * 9 - 14;   // right edge, 14 px left of the first dot
  cv->fillRoundRect(x1 - 46, 459, 46, 20, 10, C(bg));
  txt(F_TICK, ink, x1 - 23, 474, "SIM", 1);
}

void emuTaskFn(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    emuBusy = true;
    char req[96]; strlcpy(req, emuReq, sizeof req); emuReq[0] = 0;
    // the Pi's address is remembered: a .local lookup now and then gets no answer, and that lost the command (item 275).
    // Two tries, the second with a fresh lookup; every command sets a value, so sending it twice does no harm.
    EmuStatus st; static IPAddress ip; static char ipHost[64] = ""; static int misses = 0;
    if (strcmp(ipHost, skHostC)) { strlcpy(ipHost, skHostC, sizeof ipHost); ip = IPAddress((uint32_t)0); }
    for (int att = 0; att < 2 && !st.ok && skHostC[0] && WiFi.status() == WL_CONNECTED; att++) {
      if (att || ip == IPAddress((uint32_t)0)) { IPAddress fresh; if (skResolve(String(skHostC), fresh)) ip = fresh; }
      if (ip == IPAddress((uint32_t)0)) continue;
      WiFiClient c; HTTPClient h; h.setTimeout(2500); h.setConnectTimeout(2000);
      if (h.begin(c, ip.toString(), EMU_PORT, req[0] ? req : "/status")) {
        if (h.GET() == 200) {
          JsonDocument d;
          if (!deserializeJson(d, h.getString())) {
            st.ok = true;
            strlcpy(st.mode, d["mode"] | "", sizeof st.mode); st.runS = d["run_s"] | 0L;
            st.windBoost = d["windBoost"] | 0.0f; st.drag = d["drag"] | 0.0f; st.veering = d["veering"] | false;
            strlcpy(st.pilot, d["pilot"] | "", sizeof st.pilot);
            st.tws = d["tws"].is<float>() ? d["tws"].as<float>() : NAN; st.twd = d["twd"] | 0;
            st.depth = d["depth"].is<float>() ? d["depth"].as<float>() : NAN;
            st.anchorDist = d["anchorDist"].is<float>() ? d["anchorDist"].as<float>() : NAN;
            st.dragged = d["dragged"].is<float>() ? d["dragged"].as<float>() : NAN;
            st.current = d["current"] | 0.0f; st.currentDir = d["currentDir"] | 0;
            st.curNow = d["currentNow"].is<float>() ? d["currentNow"].as<float>() : NAN;
            st.curNowDir = d["currentNowDir"] | st.currentDir; st.windNow = d["windNow"] | st.twd;
            strlcpy(st.engines, d["engines"] | "", sizeof st.engines); strlcpy(st.fault, d["fault"] | "", sizeof st.fault);
            strlcpy(st.faultEngine, d["faultEngine"] | "", sizeof st.faultEngine);
          }
        }
        h.end();
      }
    }
    misses = st.ok ? 0 : misses + 1;
    if (!st.ok && req[0]) emuLost = true;
    if (st.ok || misses >= 3) { portENTER_CRITICAL(&emuMux); emuSt = st; portEXIT_CRITICAL(&emuMux); }   // one missed answer does not grey the tab
    emuBusy = false; emuFresh = true;
  }
}
void emuAsk(const char *req) {   // req "" = status only
  if (!emuTask) xTaskCreatePinnedToCore(emuTaskFn, "emu", 8192, nullptr, 1, &emuTask, 0);
  if (req && req[0]) strlcpy(emuReq, req, sizeof emuReq);
  emuAskedAt = millis();
  xTaskNotifyGive(emuTask);
}
// from loop(): on the Settings screen, ask the emulator for its status (every 2 s on the Emulate tab, else every 10 s,
// so the tab greys out when there is none) and redraw on an answer
void emuPoll() {
  if (emuLost) { emuLost = false; Serial.println("Emulator: no answer, command not sent"); }
  if (page != P_SETTINGS || settingsModal()) return;
  static bool lastOk = false;
  if (emuFresh) { emuFresh = false; bool ok = emuReachable(); if (setTab == 5 || ok != lastOk) render(); lastOk = ok; }
  if (!emuBusy && millis() - emuAskedAt > (setTab == 5 ? 2000u : 10000u)) emuAsk("");
}
void previewEmulator() {   // /screen?emu=1: wait (up to 3 s) for a status answer, then show the Emulate tab for the capture
  emuFresh = false; emuAsk("");
  for (uint32_t t0 = millis(); !emuFresh && millis() - t0 < 3000; ) delay(20);
  emuFresh = false; settingsSetTab(5);
}
// ---------------------------------------------------------------- Settings > Emulate tab (item 271; was the EMULATOR page)
// Greyed (rail icon and rows) while no emulator answers on the Signal K host; the weather place at the bottom always
// works: it is where the weather comes from, and where a new emulator run starts.
const char *const EMU_MODE[] = {"off", "sail", "anchor"};
const char *const EMU_MODE_NAME[] = {"Off", "Sailing", "At anchor"};
const char *const EMU_ENG[] = {"off", "port", "stbd", "both"};
const char *const EMU_ENG_NAME[] = {"Off", "Port", "Stbd"};   // "both" can still be set from a laptop: Port and Stbd are then both lit
const int EMU_NFAULT = 9;   // as FAULTS in emulator.js
const char *const EMU_FAULT[] = {"none", "impeller", "overheat", "alternator", "bilge", "rope", "misfire", "bearing", "knock"};
const char *const EMU_FAULT_NAME[] = {"No fault", "Impeller", "Overheat", "Alternator", "Bilge leak", "Rope", "Misfire", "Bearing", "Knock"};
int emuFaultIdx(const char *f) { for (int i = 0; i < EMU_NFAULT; i++) if (!strcmp(f, EMU_FAULT[i])) return i; return 0; }
bool emuReachable() { portENTER_CRITICAL(&emuMux); bool ok = emuSt.ok; portEXIT_CRITICAL(&emuMux); return ok; }

void toggleBtn(const Btn &b, const String &label, bool on, bool enabled) {
  cv->fillRoundRect(b.x, b.y, b.w, b.h, 10, C(on ? EMU_AMBER : BTN_BG));
  if (!on) cv->drawRoundRect(b.x, b.y, b.w, b.h, 10, C(BTN_LINE));
  txt(F_PRES, on ? 0x1a1204 : enabled ? TXT : SET_DIM, b.x + b.w / 2, b.y + b.h / 2 + 7, label, 1);
}
int eTop(int i) { return i == 0 ? 56 : 98 + (i - 1) * 50; }   // 0 status, 1 mode, 2 wind, 3 current, 4 engines, 5 fault, 6 anchor tests
const int E_PLACE = 402;
const Btn B_EMU_WMINUS{SET_R - 252, eTop(2) + 8, 40, 34}, B_EMU_WPLUS{SET_R - 118, eTop(2) + 8, 40, 34}, B_EMU_WDIR{SET_R - 70, eTop(2) + 8, 70, 34};
const Btn B_EMU_CMINUS{SET_R - 252, eTop(3) + 8, 40, 34}, B_EMU_CPLUS{SET_R - 118, eTop(3) + 8, 40, 34}, B_EMU_CDIR{SET_R - 70, eTop(3) + 8, 70, 34};
const Btn B_EMU_FMINUS{SET_R - 262, eTop(5) + 8, 40, 34}, B_EMU_FPLUS{SET_R - 118, eTop(5) + 8, 40, 34}, B_EMU_FSIDE{SET_R - 70, eTop(5) + 8, 70, 34};
const Btn B_EMU_DRAG{SET_R - 226, eTop(6) + 8, 110, 34}, B_EMU_VEER{SET_R - 110, eTop(6) + 8, 110, 34};
// "+8 kts", "+0.9 km/h"; the emulator itself works in knots (steps: wind 4 kn, current 0.5 kn), only the text is converted
String emuPlus(float v, int dec, const char *unit) { char b[20]; snprintf(b, sizeof b, "+%.*f %s", v < 0.05f ? 0 : dec, v < 0.05f ? 0.0f : v, unit); return b; }
// direction button: an arrow the way it moves on a north-up map, and the direction in degrees; each tap turns it 30 deg
void emuDirBtn(const Btn &b, int deg, float moves, bool en) {
  toggleBtn(b, "", false, en);
  uint32_t c = en ? TXT : SET_DIM; float a = moves * DEG_TO_RAD, sx = sinf(a), cy = -cosf(a), ox = b.x + 17, oy = b.y + b.h / 2;
  tline(ox - sx * 9, oy - cy * 9, ox + sx * 4, oy + cy * 4, 2.2f, c);
  tri(ox + sx * 10, oy + cy * 10, ox + sx * 2 - cy * 5, oy + cy * 2 + sx * 5, ox + sx * 2 + cy * 5, oy + cy * 2 - sx * 5, c);
  txt(F_TICK, c, b.x + 47, b.y + b.h / 2 + 5, String(deg) + "\xC2\xB0", 1);
}
int emuTurn(int deg) { return (deg / 30 + 1) * 30 % 360; }   // next 30 deg step
void emuDrawTab() {
  EmuStatus st; portENTER_CRITICAL(&emuMux); st = emuSt; portEXIT_CRITICAL(&emuMux);
  int mi = -1; for (int i = 0; i < 3; i++) if (!strcmp(st.mode, EMU_MODE[i])) mi = i;
  bool en = st.ok, run = st.ok && mi > 0, anc = st.ok && mi == 2;
  // status line (Restart on the right while it runs)
  disc(SET_L + 10, eTop(0) + 20, 6, !st.ok ? MUT : run ? EMU_AMBER : SET_GREEN);
  String s;
  if (!st.ok) s = emuBusy || !emuAskedAt ? String("Asking the Pi\xE2\x80\xA6") : String("No emulator found on ") + (skHostC[0] ? skHostC : "the Pi");
  else if (mi <= 0) s = "Emulator off \xC2\xB7 real data only";
  else { char b[16]; snprintf(b, sizeof b, "%ld:%02ld", st.runS / 60, st.runS % 60); s = String(EMU_MODE_NAME[mi]) + " \xC2\xB7 " + b; }
  txt(F_PRES, st.ok ? (run ? EMU_AMBER : TXT) : MUT, SET_L + 26, eTop(0) + 26, fitText(F_PRES, s, run ? 230 : 340));
  if (run) { Btn b{SET_R - 96, eTop(0) + 4, 96, 32}; toggleBtn(b, "Restart", false, true); }
  rowSep(eTop(1));
  rowLabel(eTop(1), I_FLASK, "Emulator", "", en); seg(eTop(1) + 25, EMU_MODE_NAME, 3, mi, en, EMU_AMBER, true); rowSep(eTop(2));
  rowLabel(eTop(2), I_WIND, "Wind", "", en); button(B_EMU_WMINUS, "-", false); button(B_EMU_WPLUS, "+", false);
  txt(F_PRES, en ? TXT : SET_DIM, SET_R - 165, eTop(2) + 31, emuPlus(st.windBoost * WU_F[cfg.wu], cfg.wu == 3 ? 1 : 0, wuName()), 1);
  emuDirBtn(B_EMU_WDIR, st.windNow, st.windNow + 180, en); rowSep(eTop(3));   // named by where it comes from
  // Current: the value set is the peak of the tide, "now" is this moment
  rowLabel(eTop(3), I_CURRENT, "Current", !isnan(st.curNow) && st.current > 0.05f ? "now " + String(spdV(st.curNow), 1) : String(""), en); button(B_EMU_CMINUS, "-", false); button(B_EMU_CPLUS, "+", false);
  txt(F_PRES, en ? TXT : SET_DIM, SET_R - 165, eTop(3) + 31, st.current > 0.05f ? emuPlus(spdV(st.current), 1, suName()).substring(1) : String("None"), 1);
  emuDirBtn(B_EMU_CDIR, st.currentDir, isnan(st.curNow) ? st.currentDir : st.curNowDir, en); rowSep(eTop(4));   // named by where it goes; the arrow turns with the tide
  int ei = 0; for (int i = 0; i < 4; i++) if (!strcmp(st.engines, EMU_ENG[i])) ei = i;
  rowLabel(eTop(4), I_ENGINE, "Engines", "", run); seg(eTop(4) + 25, EMU_ENG_NAME, 3, !run ? -1 : ei == 3 ? SEG_REST : ei, run, EMU_AMBER, true); rowSep(eTop(5));
  int fi = emuFaultIdx(st.fault);
  rowLabel(eTop(5), I_ALERT, "Fault", "", en); button(B_EMU_FMINUS, "-", false); button(B_EMU_FPLUS, "+", false);
  txt(F_TICK, !en ? SET_DIM : fi ? EMU_AMBER : TXT, (B_EMU_FMINUS.x + 40 + B_EMU_FPLUS.x) / 2, eTop(5) + 30, EMU_FAULT_NAME[fi], 1);
  toggleBtn(B_EMU_FSIDE, !strcmp(st.faultEngine, "port") ? "PORT" : "STBD", false, en); rowSep(eTop(6));
  rowLabel(eTop(6), I_ANCHOR, "Anchor", "", anc);
  toggleBtn(B_EMU_DRAG, st.drag > 0 ? "Dragging" : "Drag", st.drag > 0, anc);
  toggleBtn(B_EMU_VEER, st.veering ? "Veering\xE2\x80\xA6" : "Veer 90\xC2\xB0", st.veering, anc);
  // the weather place: always available
  cv->fillRect(SET_L - 4, E_PLACE - 1, SET_R - SET_L + 8, 2, C(SET_LINE));
  rowLabel(E_PLACE, I_PIN, "Weather place", fitText(F_TICK, docPlace(), 210));
  smallButton(E_PLACE, "Change");
}
void emuTabTap(int x, int y) {
  if (smallBtn(E_PLACE).hit(x, y)) { openKeyboard(1, ""); return; }
  EmuStatus st; portENTER_CRITICAL(&emuMux); st = emuSt; portEXIT_CRITICAL(&emuMux);
  if (!st.ok) { emuAsk(""); return; }
  int mi = -1; for (int i = 0; i < 3; i++) if (!strcmp(st.mode, EMU_MODE[i])) mi = i;
  char q[96] = "";
  // a new run (Sail / Anchor / Restart) starts at the weather place of this display (7 Dec 2026)
  char at[40]; snprintf(at, sizeof at, "&lat=%.4f&lon=%.4f", cfg.lat, cfg.lon);
  int c = segHit(eTop(1) + 25, EMU_MODE_NAME, 3, x, y, true);
  if (c >= 0 && c != mi) snprintf(q, sizeof q, "/set?mode=%s%s", EMU_MODE[c], c > 0 ? at : "");
  if (B_EMU_WMINUS.hit(x, y)) snprintf(q, sizeof q, "/set?windBoost=%d", max(0, (int)lroundf(st.windBoost) - 4));
  if (B_EMU_WPLUS.hit(x, y)) snprintf(q, sizeof q, "/set?windBoost=%d", min(20, (int)lroundf(st.windBoost) + 4));
  if (B_EMU_CMINUS.hit(x, y)) snprintf(q, sizeof q, "/set?current=%.1f", max(0.0f, st.current > 3.01f ? ceilf(st.current - 1.01f) : ceilf(st.current * 2 - 1.01f) / 2));   // 0.5 kn steps to 3, then 1 kn, to 9
  if (B_EMU_CPLUS.hit(x, y)) snprintf(q, sizeof q, "/set?current=%.1f", min(9.0f, st.current > 2.99f ? floorf(st.current + 1.01f) : floorf(st.current * 2 + 1.01f) / 2));
  if (B_EMU_WDIR.hit(x, y)) snprintf(q, sizeof q, "/set?windDir=%d", emuTurn(st.windNow));
  if (B_EMU_CDIR.hit(x, y)) snprintf(q, sizeof q, "/set?currentDir=%d", emuTurn(st.currentDir));
  c = segHit(eTop(4) + 25, EMU_ENG_NAME, 3, x, y, true);
  if (mi > 0 && c >= 0) snprintf(q, sizeof q, "/set?engines=%s", EMU_ENG[c]);
  int fi = emuFaultIdx(st.fault);
  if (B_EMU_FMINUS.hit(x, y)) snprintf(q, sizeof q, "/set?fault=%s", EMU_FAULT[(fi + EMU_NFAULT - 1) % EMU_NFAULT]);
  if (B_EMU_FPLUS.hit(x, y)) snprintf(q, sizeof q, "/set?fault=%s", EMU_FAULT[(fi + 1) % EMU_NFAULT]);
  if (B_EMU_FSIDE.hit(x, y))   // other engine; a running fault starts again there
    snprintf(q, sizeof q, "/set?faultEngine=%s&fault=%s", !strcmp(st.faultEngine, "port") ? "stbd" : "port", EMU_FAULT[fi]);
  if (mi == 2 && B_EMU_DRAG.hit(x, y)) snprintf(q, sizeof q, "/set?drag=%d", st.drag > 0 ? 0 : 20);
  if (mi == 2 && B_EMU_VEER.hit(x, y)) strlcpy(q, "/set?veer=90", sizeof q);
  if (mi > 0 && Btn{SET_R - 96, eTop(0) + 4, 96, 32}.hit(x, y)) snprintf(q, sizeof q, "/restart?%s", at + 1);
  if (!q[0]) return;
  Serial.printf("Emulator: %s\n", q);
  emuAsk(q);
}
