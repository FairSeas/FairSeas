// ---------------------------------------------------------------- Reefing alarm
// Sail plan advice from the Lucia 40 reef table (apparent wind, knots), upwind (close-hauled to beam reach) and
// downwind (broad reach to running). The display can't see the sails, so the crew sets the current sail plan
// (tap the sail icon on the WIND / Combined screen); the alarm only goes off when the advised plan is more reefed.
//   raise: AWS at or above a limit for 30 s;  clear: AWS 2 kts below it for 2 min (gusts and lulls don't flap it)
//   upwind table while |AWA| < 100 (switches at 105 going down, 95 coming back up)
// Pop-up: six sail plans + "Reef alarm On / Off" (cfg.reefOn) + OK. Banner: "Mute 10m" = mute 10 min, "Done" = reefed.
const float REEF_UP[5] = {18, 25, 30, 35, 40}, REEF_DN[5] = {15, 20, 25, 30, 35};   // upper limit of plans 0..4
const char *const SAIL_NAME[6] = {"Full", "Reef 1", "Reef 2", "Reef 3", "Reef 3", "No main"};
const char *const GENOA_TXT[6] = {"full", "2/3", "1/2", "1/3", "1/5", "1/10"};
const char *const SAIL_TILE[6] = {"Full", "R1 \xC2\xB7 2/3", "R2 \xC2\xB7 1/2", "R3 \xC2\xB7 1/3", "R3 \xC2\xB7 1/5", "No main"};
const uint32_t SAIL_COL[6] = {0xFFF3B0, 0xFCE58A, 0xFAC775, 0xEF9F27, 0xD85A30, 0xE24B4A};   // as in the manual: pale -> red
const uint32_t REEF_DELAY = 30000, REEF_CLEAR = 120000, REEF_MUTE = 10UL * 60000;
const float REEF_HYST = 2;

int reefAdv = 0;                       // advised sail plan 0..5
bool reefUpwind = true;
uint32_t reefUpSince[6], reefDnSince[6];
uint32_t reefMuteUntil = 0; bool reefMuted = false;
bool reefPop = false; int reefPopSail = 0, reefPopOn = 1; uint32_t reefPopAt = 0;

void reefUpdate() {
  if (!inst.aws.ok() || !inst.awa.ok()) return;
  float aws = inst.aws.v, a = fabsf(inst.awa.v);
  bool up = reefUpwind ? a < 105 : a < 95;
  if (up != reefUpwind) { reefUpwind = up; memset(reefUpSince, 0, sizeof reefUpSince); memset(reefDnSince, 0, sizeof reefDnSince); }
  const float *L = up ? REEF_UP : REEF_DN;
  uint32_t now = millis(); if (!now) now = 1;
  for (int k = 1; k <= 5; k++) {
    float lim = L[k - 1];
    if (aws >= lim) { if (!reefUpSince[k]) reefUpSince[k] = now; } else reefUpSince[k] = 0;
    if (aws < lim - REEF_HYST) { if (!reefDnSince[k]) reefDnSince[k] = now; } else reefDnSince[k] = 0;
  }
  while (reefAdv < 5 && reefUpSince[reefAdv + 1] && now - reefUpSince[reefAdv + 1] >= REEF_DELAY) reefAdv++;
  while (reefAdv > 0 && reefDnSince[reefAdv] && now - reefDnSince[reefAdv] >= REEF_CLEAR) reefAdv--;
  if (reefMuted && (int32_t)(millis() - reefMuteUntil) >= 0) reefMuted = false;
}
// 0 = quiet, 1 = reef advised (amber), 2 = two or more steps behind, or the top of the table (red)
// reefLevel() ignores the mute (the alert lane shows a silenced reef alarm as an outline); reefAlarm() is quiet while muted
int reefLevel() {
  if (!cfg.reefOn || !inst.aws.ok() || reefAdv <= cfg.sail) return 0;
  return (reefAdv - cfg.sail >= 2 || reefAdv == 5) ? 2 : 1;
}
int reefAlarm() { return reefMuted ? 0 : reefLevel(); }
// from the alert lane / alarm (zalerts.ino)
void reefMute() { reefMuted = true; reefMuteUntil = millis() + REEF_MUTE; }   // shared with the other displays (sync.ino)
void reefDone() { cfg.sail = reefAdv; reefMuted = false; saveConfig(); }        // "Done": the advised plan is up
void reefOpenPopup() { reefPopSail = reefAdv; reefPopOn = cfg.reefOn; reefPop = true; reefPopAt = millis(); }
uint32_t reefMuteLeftMs() { return reefMuted ? (uint32_t)max((int32_t)0, (int32_t)(reefMuteUntil - millis())) : 0; }

// sail plan icon after the manual: mast, main (gone at step 5) and genoa shrinking, pale yellow -> red.
// (cx, cy) = centre, h = height. grey = alarm off.
void sailIcon(int cx, int cy, int h, int step, bool grey, uint32_t tint = 0) {   // tint: one colour (Night header icon)
  static const float MT[6] = {0.04f, 0.20f, 0.34f, 0.48f, 0.48f, 2};    // head of the main, from the masthead (2 = no main)
  static const float MW[6] = {0.46f, 0.42f, 0.38f, 0.32f, 0.32f, 0};    // foot of the main
  static const float GT[6] = {0.10f, 0.28f, 0.44f, 0.58f, 0.72f, 0.86f};// head of the genoa
  static const float GW[6] = {0.40f, 0.32f, 0.26f, 0.20f, 0.13f, 0.07f};// foot of the genoa
  step = constrain(step, 0, 5);
  float top = cy - h * 0.5f, boom = cy + h * 0.34f, m = boom - top, lw = max(1.2f, h / 50.0f);
  uint32_t col = grey ? th().off : tint ? tint : SAIL_COL[step], line = grey ? th().off : tint ? th().tick : 0x5F5E5A;
  if (MT[step] < 1) {
    float yt = top + m * MT[step], w = h * MW[step], ym = yt + (boom - yt) * 0.3f;
    tri(cx, yt, cx - w * 0.82f, ym, cx, boom, col); tri(cx - w * 0.82f, ym, cx - w, boom, cx, boom, col);
    tline(cx, yt, cx - w * 0.82f, ym, lw, line); tline(cx - w * 0.82f, ym, cx - w, boom, lw, line); tline(cx - w, boom, cx, boom, lw, line);
  }
  { float yt = top + m * GT[step], gx = cx + 2 + h * GW[step];
    tri(cx + 2, yt, cx + 2, boom, gx, boom, col);
    tline(cx + 2, yt, gx, boom, lw, line); tline(gx, boom, cx + 2, boom, lw, line); }
  tline(cx, top, cx, boom + h * 0.06f, max(1.5f, h / 36.0f), line);                                   // mast
  cv->fillRoundRect(lroundf(cx - h * 0.36f), lroundf(boom + h * 0.06f), lroundf(h * 0.72f), max(3, h / 12), 2, C(line));   // hulls
}

// ---- header icon on the WIND and Combined screens (between the heading badge and "AWS")
const int SAIL_X = 446, SAIL_Y = 36, SAIL_H = 54;   // top right, where the boat icon was (SAIL_H sets the size)
bool sailHit(int x, int y) { return (page == P_WIND || page == P_COMBINED) && x >= 392 && y < 76; }
void sailHeaderIcon() { sailIcon(SAIL_X, SAIL_Y, SAIL_H, cfg.sail, !cfg.reefOn, cfg.theme == 2 || instDimmed() ? th().title : 0); }   // Night: dim red, not bright yellow; no data: grey

// ---- pop-up: what is up now + alarm on/off
const int RP_X = 20, RP_Y = 56, RP_W = 440, RP_H = 350;
Btn reefTile(int i) { return Btn{34 + (i % 3) * 140, RP_Y + 62 + (i / 3) * 112, 132, 104}; }
const Btn B_RON{176, RP_Y + 292, 70, 44}, B_ROFF{250, RP_Y + 292, 70, 44}, B_ROK{340, RP_Y + 290, 106, 48};
void reefPopClose() { reefPop = false; }
void reefPreviewPop() { reefPopSail = cfg.sail; reefPopOn = cfg.reefOn; reefPop = true; reefPopAt = millis(); }   // /screen?reefpop=1
bool reefPopOpen() { return reefPop; }
void drawReefPopup() {
  cv->fillRoundRect(RP_X, RP_Y, RP_W, RP_H, 22, C(0x3a4558));
  cv->fillRoundRect(RP_X + 2, RP_Y + 2, RP_W - 4, RP_H - 4, 20, C(0x16202f));
  txt(F_ITXT, TXT, 240, RP_Y + 40, "Sail plan now", 1);
  for (int i = 0; i < 6; i++) {
    Btn b = reefTile(i); bool sel = i == reefPopSail;
    cv->fillRoundRect(b.x, b.y, b.w, b.h, 12, C(sel ? BLU : 0x34405a));
    cv->fillRoundRect(b.x + (sel ? 3 : 1), b.y + (sel ? 3 : 1), b.w - (sel ? 6 : 2), b.h - (sel ? 6 : 2), sel ? 9 : 11, C(0x1d2738));
    sailIcon(b.x + b.w / 2, b.y + 40, 60, i, false);
    txt(F_ILAB, sel ? TXT : 0xb6c2d3, b.x + b.w / 2, b.y + b.h - 10, SAIL_TILE[i], 1);
  }
  txt(F_ILAB, TXT, 36, B_RON.y + 28, "Reef alarm");
  auto seg = [&](const Btn &b, const char *l, bool on) {
    cv->fillRoundRect(b.x, b.y, b.w, b.h, 10, C(on ? BLU : 0x1d2738));
    if (!on) cv->drawRoundRect(b.x, b.y, b.w, b.h, 10, C(0x34405a));
    txt(F_ILAB, on ? 0x06121f : TXT, b.x + b.w / 2, b.y + b.h / 2 + 6, l, 1);
  };
  seg(B_RON, "On", reefPopOn); seg(B_ROFF, "Off", !reefPopOn);
  button(B_ROK, "OK", true);
}

// ---- alert banner along the bottom of the instrument screens
const Btn B_RBANNER{12, 342, 456, 106}, B_RNOW{352, 350, 108, 42}, B_RDONE{352, 398, 108, 42};   // buttons stacked on the right
bool reefBannerShowing() { return reefAlarm() && page != P_AUTO && !depthPopupOpen() && !reefPop; }
void drawReefBanner() {
  int lvl = reefAlarm();
  uint32_t base = lvl == 2 ? 0xE24B4A : 0xEF9F27, fill = blinkOn() ? base : mix(base, 0x000000, 0.18f);
  uint32_t ink = lvl == 2 ? 0xffffff : 0x2a1a04, btn = mix(base, 0x000000, 0.30f);
  const Btn &B = B_RBANNER;
  cv->fillRoundRect(B.x, B.y, B.w, B.h, 16, C(fill));
  cv->fillRoundRect(B.x + 14, B.y + 10, 72, 86, 12, C(0xf7f3e8));   // light tile so the pale sails show
  sailIcon(B.x + 50, B.y + 54, 74, reefAdv, false);
  { String t = String(SAIL_NAME[reefAdv]) + " \xC2\xB7 genoa " + GENOA_TXT[reefAdv];   // smaller font if it would reach the buttons
    txt(textW(F_ITXT, t) <= 236 ? F_ITXT : F_ILAB, ink, B.x + 98, B.y + 44, t); }
  txt(F_ILAB, ink, B.x + 98, B.y + 78, String("AWS ") + (int)lroundf(inst.aws.v) + " kts " + (reefUpwind ? "upwind" : "downwind"));
  auto bb = [&](const Btn &b, const char *l) {
    cv->fillRoundRect(b.x, b.y, b.w, b.h, 10, C(btn));
    txt(F_ILAB, lvl == 2 ? 0xffffff : 0xfff6e0, b.x + b.w / 2, b.y + b.h / 2 + 6, l, 1);
  };
  bb(B_RNOW, "Mute 10m"); bb(B_RDONE, "Done");
}

// drawn last on every instrument screen (from render()): the sail-plan pop-up. The reef alert itself is drawn by the
// unified alert lane / split-screen alarm (zalerts.ino) since 2026-12-01; the old banner and AUTO pill are unused.
void reefOverlay() {
  if (reefPop) {
    if (millis() - reefPopAt > 30000) reefPop = false;   // left open: close without saving
    else drawReefPopup();
  }
}

// taps on instrument screens; true = handled here
bool reefTap(int x, int y) {
  if (reefPop) {
    reefPopAt = millis();
    for (int i = 0; i < 6; i++) if (reefTile(i).hit(x, y)) { reefPopSail = i; render(); return true; }
    if (B_RON.hit(x, y)) { reefPopOn = 1; render(); return true; }
    if (B_ROFF.hit(x, y)) { reefPopOn = 0; render(); return true; }
    if (B_ROK.hit(x, y)) {
      cfg.sail = reefPopSail; cfg.reefOn = reefPopOn; reefPop = false; reefMuted = false;
      Serial.printf("Sail plan %s, reef alarm %s\n", SAIL_TILE[cfg.sail], cfg.reefOn ? "on" : "off");
      toast(cfg.reefOn ? String("Sail plan: ") + SAIL_NAME[cfg.sail] : String("Reef alarm off")); saveConfig(); return true;
    }
    if (!(x >= RP_X && x < RP_X + RP_W && y >= RP_Y && y < RP_Y + RP_H)) { reefPop = false; render(); }   // tap outside: cancel
    return true;
  }
  if (sailHit(x, y)) { reefPopSail = cfg.sail; reefPopOn = cfg.reefOn; reefPop = true; reefPopAt = millis(); render(); return true; }
  return false;
}
