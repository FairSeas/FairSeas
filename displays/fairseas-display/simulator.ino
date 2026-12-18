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
  float current = 0; int currentDir = 0;   // knots, the way it flows (deg true)
  char engines[6] = "", fault[12] = "", faultEngine[6] = "";   // which engines run (off/port/stbd/both), test fault and its engine
};
EmuStatus emuSt; portMUX_TYPE emuMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool emuFresh = false, emuBusy = false;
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
    EmuStatus st; IPAddress ip;
    if (skHostC[0] && WiFi.status() == WL_CONNECTED && skResolve(String(skHostC), ip)) {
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
            strlcpy(st.engines, d["engines"] | "", sizeof st.engines); strlcpy(st.fault, d["fault"] | "", sizeof st.fault);
            strlcpy(st.faultEngine, d["faultEngine"] | "", sizeof st.faultEngine);
          }
        }
        h.end();
      }
    }
    portENTER_CRITICAL(&emuMux); emuSt = st; portEXIT_CRITICAL(&emuMux);
    emuBusy = false; emuFresh = true;
  }
}
void emuAsk(const char *req) {   // req "" = status only
  if (!emuTask) xTaskCreatePinnedToCore(emuTaskFn, "emu", 8192, nullptr, 1, &emuTask, 0);
  if (req && req[0]) strlcpy(emuReq, req, sizeof emuReq);
  emuAskedAt = millis();
  xTaskNotifyGive(emuTask);
}
// from loop(): while the EMULATOR page is open, ask for the status every 2 s and redraw on an answer
void emuPoll() {
  if (modal != M_EMU) return;
  if (emuFresh) { emuFresh = false; render(); }
  if (!emuBusy && millis() - emuAskedAt > 2000) emuAsk("");
}
void emuOpen() { modal = M_EMU; emuAsk(""); render(); }
void previewEmulator() {   // /screen?emu=1: wait (up to 3 s) for a status answer, then show the page for the capture
  emuFresh = false; emuAsk("");
  for (uint32_t t0 = millis(); !emuFresh && millis() - t0 < 3000; ) delay(20);
  emuFresh = false; modal = M_EMU;
}

// ---------------------------------------------------------------- page
const Btn &B_EMU_BACK = B_RIGHT;
const Btn &B_EMU_RESTART = B_HDR2;   // header, left of Back (as Rescan on Choose Wi-Fi)
// rows of 50 px (card) with 42 px buttons: Mode 122, Wind 178, Current 234, Engines 290, Fault 346, anchor tests 404
Btn emuModeBtn(int i) { return Btn{96 + i * 125, 126, 119, 42}; }   // Off / Sailing / At anchor (as the role buttons)
const Btn B_EMU_WMINUS{96, 182, 60, 42}, B_EMU_WPLUS{404, 182, 60, 42};
const Btn B_EMU_CMINUS{96, 238, 60, 42}, B_EMU_CPLUS{404, 238, 60, 42};
Btn emuEngBtn(int i) { return Btn{96 + i * 93, 294, 88, 42}; }      // Off / Port / Stbd / Both
const Btn B_EMU_FMINUS{96, 350, 52, 42}, B_EMU_FPLUS{318, 350, 52, 42}, B_EMU_FSIDE{376, 350, 88, 42};
const Btn B_EMU_DRAG{8, 404, 228, 42}, B_EMU_VEER{244, 404, 228, 42};
const char *const EMU_MODE[] = {"off", "sail", "anchor"};
const char *const EMU_MODE_NAME[] = {"Off", "Sailing", "At anchor"};
const char *const EMU_ENG[] = {"off", "port", "stbd", "both"};
const char *const EMU_ENG_NAME[] = {"Off", "Port", "Stbd", "Both"};
const int EMU_NFAULT = 9;   // as FAULTS in emulator.js
const char *const EMU_FAULT[] = {"none", "impeller", "overheat", "alternator", "bilge", "rope", "misfire", "bearing", "knock"};
const char *const EMU_FAULT_NAME[] = {"No fault", "Impeller", "Overheat", "Alternator", "Bilge leak", "Rope", "Misfire", "Bearing", "Knock"};
int emuFaultIdx(const char *f) { for (int i = 0; i < EMU_NFAULT; i++) if (!strcmp(f, EMU_FAULT[i])) return i; return 0; }

void toggleBtn(const Btn &b, const String &label, bool on, bool enabled) {
  cv->fillRoundRect(b.x, b.y, b.w, b.h, 10, C(on ? BLU : BTN_BG));
  if (!on) cv->drawRoundRect(b.x, b.y, b.w, b.h, 10, C(BTN_LINE));
  txt(F_PRES, on ? 0x06121f : enabled ? TXT : MUT, b.x + b.w / 2, b.y + b.h / 2 + 7, label, 1);
}
void drawEmulator() {
  EmuStatus st; portENTER_CRITICAL(&emuMux); st = emuSt; portEXIT_CRITICAL(&emuMux);
  txt(F_TITLE, MUT, 16, 34, "EMULATOR");
  button(B_EMU_BACK, "Back", false);
  int mi0 = -1; for (int i = 0; i < 3; i++) if (!strcmp(st.mode, EMU_MODE[i])) mi0 = i;
  toggleBtn(B_EMU_RESTART, "Restart", false, st.ok && mi0 > 0);   // start the sail or anchorage again
  // status
  card(8, 72, 464, 44, 12);
  int mi = -1; for (int i = 0; i < 3; i++) if (!strcmp(st.mode, EMU_MODE[i])) mi = i;
  uint32_t dot = !st.ok ? 0xff8a80 : mi > 0 ? EMU_AMBER : MUT;
  cv->fillCircle(30, 94, 7, C(dot));
  String s;
  if (!st.ok) s = emuBusy || !emuAskedAt ? String("Asking the Pi\xE2\x80\xA6") : String("Emulator not reachable on ") + skHostC;
  else if (mi <= 0) s = "Off \xC2\xB7 real instrument data only";
  else { char b[16]; snprintf(b, sizeof b, "%ld:%02ld", st.runS / 60, st.runS % 60); s = String(EMU_MODE_NAME[mi]) + " \xC2\xB7 running " + b + " \xC2\xB7 pilot " + st.pilot; }
  txt(F_ROW, st.ok ? TXT : 0xff8a80, 46, 102, fitText(F_ROW, s, 410));
  // mode
  card(8, 122, 464, 50, 12);
  txt(F_SUB, SUBT, 22, 153, "Mode");
  for (int i = 0; i < 3; i++) toggleBtn(emuModeBtn(i), EMU_MODE_NAME[i], i == mi, st.ok);
  // wind
  card(8, 178, 464, 50, 12);
  txt(F_SUB, SUBT, 22, 209, "Wind");
  button(B_EMU_WMINUS, "-", false); button(B_EMU_WPLUS, "+", false);
  String w = String("+") + String((int)lroundf(st.windBoost)) + " kn";
  if (st.ok && mi > 0 && !isnan(st.tws)) w += String(" \xC2\xB7 TWS ") + windS(st.tws) + " " + wuName();   // the emulator reports knots
  txt(F_ROW, TXT, 280, 210, w, 1);
  // current (knots, the way it flows)
  card(8, 234, 464, 50, 12);
  txt(F_SUB, SUBT, 22, 265, "Current");
  button(B_EMU_CMINUS, "-", false); button(B_EMU_CPLUS, "+", false);
  String c = st.current > 0.05f ? String(st.current, 1) + " kn \xC2\xB7 flows " + String(st.currentDir) + "\xC2\xB0" : String("None");
  txt(F_ROW, TXT, 280, 266, c, 1);
  // engines (twin D1-30; run only while the emulator runs)
  bool run = st.ok && mi > 0;
  card(8, 290, 464, 50, 12);
  txt(F_SUB, SUBT, 22, 321, "Engines");
  int ei = 0; for (int i = 0; i < 4; i++) if (!strcmp(st.engines, EMU_ENG[i])) ei = i;
  for (int i = 0; i < 4; i++) toggleBtn(emuEngBtn(i), EMU_ENG_NAME[i], run && i == ei, run);
  // test fault: - / + steps through the faults, the right button picks the engine
  card(8, 346, 464, 50, 12);
  txt(F_SUB, SUBT, 22, 377, "Fault");
  int fi = emuFaultIdx(st.fault);
  button(B_EMU_FMINUS, "-", false); button(B_EMU_FPLUS, "+", false);
  txt(F_ROW, fi ? EMU_AMBER : TXT, 233, 378, EMU_FAULT_NAME[fi], 1);
  toggleBtn(B_EMU_FSIDE, !strcmp(st.faultEngine, "port") ? "PORT" : "STBD", false, st.ok);
  // anchor tests (at anchor only)
  bool anc = st.ok && mi == 2;
  toggleBtn(B_EMU_DRAG, st.drag > 0 ? "Dragging 20 m/min" : "Drag anchor", st.drag > 0, anc);
  toggleBtn(B_EMU_VEER, st.veering ? "Wind veering\xE2\x80\xA6" : "Wind veers 90\xC2\xB0", st.veering, anc);
  String foot = anc && !isnan(st.anchorDist) ? "Boat " + radTxt(st.anchorDist) + " " + huName() + " from the emulator's anchor" +
                (st.dragged > 0.5f ? ", dragged " + radTxt(st.dragged) + " " + huName() : String(""))
              : mi == 2 ? String("") : String("Anchor tests work at anchor only");
  if (foot.length()) txt(F_SUB, SUBT, 22, 470, fitText(F_SUB, foot, 440));
}
void emulatorTap(int x, int y) {
  if (B_EMU_BACK.hit(x, y)) { modal = M_NONE; render(); return; }
  EmuStatus st; portENTER_CRITICAL(&emuMux); st = emuSt; portEXIT_CRITICAL(&emuMux);
  if (!st.ok) { emuAsk(""); return; }
  int mi = -1; for (int i = 0; i < 3; i++) if (!strcmp(st.mode, EMU_MODE[i])) mi = i;
  char q[96] = "";
  // a new run (Sail / Anchor / Restart) starts at the place picked on this display (Settings > Location), 7 Dec 2026
  char at[40]; snprintf(at, sizeof at, "&lat=%.4f&lon=%.4f", cfg.lat, cfg.lon);
  for (int i = 0; i < 3; i++) if (emuModeBtn(i).hit(x, y) && i != mi) snprintf(q, sizeof q, "/set?mode=%s%s", EMU_MODE[i], i > 0 ? at : "");
  if (B_EMU_WMINUS.hit(x, y)) snprintf(q, sizeof q, "/set?windBoost=%d", max(0, (int)lroundf(st.windBoost) - 4));
  if (B_EMU_WPLUS.hit(x, y)) snprintf(q, sizeof q, "/set?windBoost=%d", min(20, (int)lroundf(st.windBoost) + 4));
  if (B_EMU_CMINUS.hit(x, y)) snprintf(q, sizeof q, "/set?current=%.1f", max(0.0f, st.current - 0.5f));   // 0.5 kn steps, 0..3
  if (B_EMU_CPLUS.hit(x, y)) snprintf(q, sizeof q, "/set?current=%.1f", min(3.0f, st.current + 0.5f));
  for (int i = 0; i < 4; i++) if (mi > 0 && emuEngBtn(i).hit(x, y)) snprintf(q, sizeof q, "/set?engines=%s", EMU_ENG[i]);
  int fi = emuFaultIdx(st.fault);
  if (B_EMU_FMINUS.hit(x, y)) snprintf(q, sizeof q, "/set?fault=%s", EMU_FAULT[(fi + EMU_NFAULT - 1) % EMU_NFAULT]);
  if (B_EMU_FPLUS.hit(x, y)) snprintf(q, sizeof q, "/set?fault=%s", EMU_FAULT[(fi + 1) % EMU_NFAULT]);
  if (B_EMU_FSIDE.hit(x, y))   // other engine; a running fault starts again there
    snprintf(q, sizeof q, "/set?faultEngine=%s&fault=%s", !strcmp(st.faultEngine, "port") ? "stbd" : "port", EMU_FAULT[fi]);
  if (mi == 2 && B_EMU_DRAG.hit(x, y)) snprintf(q, sizeof q, "/set?drag=%d", st.drag > 0 ? 0 : 20);
  if (mi == 2 && B_EMU_VEER.hit(x, y)) strlcpy(q, "/set?veer=90", sizeof q);
  if (mi > 0 && B_EMU_RESTART.hit(x, y)) snprintf(q, sizeof q, "/restart?%s", at + 1);
  if (!q[0]) return;
  Serial.printf("Emulator: %s\n", q);
  emuAsk(q);
}
