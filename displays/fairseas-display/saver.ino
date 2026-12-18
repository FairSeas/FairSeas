// ---------------------------------------------------------------- Splash (start-up) and screen saver
// The FairSeas logo (logo_img.h: the mark and the name, made by logo\make-logo.html, item 212) is shown in the
// display's colours (Normal, Day, Night) while the display starts up, and dim on black as a screen saver on the
// instrument screens after 5 minutes without NMEA data (2 minutes if no NMEA data has arrived since start-up; and no
// touch). The saver drifts a few pixels each minute (no burn-in), backlight at a third of the set brightness. Any touch
// wakes it for 5 minutes; returning data ends it.
// Since 8 Dec 2026 (item 38) each instrument screen also sleeps 5 min after its own value went missing (saverOwnAt).
#include "logo_img.h"
const uint32_t SAVER_AFTER = 5UL * 60000;
uint32_t saverTouchAt = 0;
bool saverOn = false;
const int LOGO_DOWN = 45;   // start-up and saver: logo and name a tad below the middle, centred at y 254 of 480 (items 216, 217)

// the logo at its place + (dx, dy): each pixel blends the background towards the ink or the sun colour by its coverage
void drawLogo(int dx, int dy, uint32_t bg, uint32_t ink, uint32_t sun) {
  uint16_t *fb = cv->getFramebuffer();
  uint16_t li[16], ls[16];
  for (int i = 0; i < 16; i++) { li[i] = C(mix(bg, ink, i / 15.0f)); ls[i] = C(mix(bg, sun, i / 15.0f)); }
  uint32_t k = 0;
  for (uint32_t j = 0; j + 1 < LOGO_RLE_LEN; j += 2) {
    uint8_t n = LOGO_RLE[j], v = LOGO_RLE[j + 1];
    if (!v) { k += n; continue; }
    uint16_t c = (v >> 4) ? li[v >> 4] : ls[v & 15];
    for (int r = 0; r < n; r++, k++) {
      int x = LOGO_X + dx + (int)(k % LOGO_W), y = LOGO_Y + dy + (int)(k / LOGO_W);
      if (x >= 0 && x < 480 && y >= 0 && y < 480) fb[y * 480 + x] = c;
    }
  }
}
// start-up: the logo in this display's colours (cfg.theme 0 Normal, 1 Day, 2 Night), its name below
void drawSplash() { partsStale = true;
  uint32_t bg = 0x0b1620, ink = 0xf2f4f7, sun = 0xe8473b, nm = 0x8391a0;            // Normal: white on the screens' navy
  if (cfg.theme == 1) { bg = 0xffffff; ink = 0x0b1620; sun = 0xd8321e; nm = 0x6b7888; }   // Day: navy on white
  if (cfg.theme == 2) { bg = 0x000000; ink = sun = 0xb3170f; nm = 0x7a0e0b; }            // Night: red only
  cv->fillScreen(C(bg)); drawLogo(0, LOGO_DOWN, bg, ink, sun);
  if (cfg.dname.length()) txt(F_ILAB, nm, 240, 464, cfg.dname, 1);   // this display's name under the logo
}
const uint32_t SAVER_AFTER_BOOT = 2UL * 60000;   // no NMEA at all since start-up (e.g. at home): sooner
extern EngData eng[2];   // signalk.ino
// Screens the saver may cover (2 Dec 2026): the instrument screens, Anchor while no anchor is down, and Engines /
// Engine room while both engines are off.
bool saverEngPage(int p) { return p == P_ENGINES || p == P_ENGROOM; }
bool saverPage(int p) { return isInstrumentPage(p) || (p == P_ANCHOR && !cfg.anchorOn) || saverEngPage(p); }
// last time an engine ran or an engine-room box saw motion (0 = not since start-up); kept up to date on every page
uint32_t saverEngAt = 0;
void saverEngTrack() {
  bool busy = engRunning(eng[0]) || engRunning(eng[1]);
  for (int i = 0; i < sboxCount; i++) if (sensMotionActive(i)) busy = true;
  if (busy) { saverEngAt = millis(); if (!saverEngAt) saverEngAt = 1; }
}
// COMBINED (7 Dec 2026): the GPS keeps sending at the dock, so also "quiet" while there is no wind data, no depth
// data, and no speed data or the boat stands still (standstill filter, sogShown() = 0). Last time it was not quiet:
// Per screen (8 Dec 2026, item 38): each instrument screen also sleeps while ITS OWN value is missing, so the GPS or
// the WS85 at the dock no longer keep DEPTH, SPEED, WIND ... awake. Last time each was not quiet (0 = not since start):
//   DEPTH  depth data              SPEED  speed data and moving       WIND  any wind (WS85 too, item 44)
//   COMBINED, POSITION, ANCHOR (no anchor down): any of those three;  AUTO: the same, or autopilot data
uint32_t saverCbAt = 0, saverDepthAt = 0, saverSpeedAt = 0, saverWindAt = 0, saverApAt = 0;
extern volatile uint32_t skWindOtherAt;   // signalk.ino
void saverStamp(uint32_t &at) { at = millis(); if (!at) at = 1; }
void saverCbTrack() {
  // wind from the WS85 backup doesn't count (8 Dec 2026): only Raymarine / emulator wind keeps a screen awake
  // (COMBINED / POSITION / ANCHOR / AUTO); the WIND screen counts any wind, WS85 included (8 Dec 2026, item 44)
  bool windAny = inst.aws.ok() || inst.awa.ok() || inst.tws.ok() || inst.twa.ok();
  bool wind = windAny && skWindOtherAt && millis() - skWindOtherAt < 5000;
  bool noSpeed = !inst.stw.ok() && !inst.sog.ok();
  bool still = inst.sog.ok() && sogShown() == 0.0f && !(inst.stw.ok() && inst.stw.v >= 0.1f);
  bool moving = !(noSpeed || still), depth = inst.depth.ok();
  if (windAny) saverStamp(saverWindAt);
  if (depth) saverStamp(saverDepthAt);
  if (moving) saverStamp(saverSpeedAt);
  if (wind || depth || moving) saverStamp(saverCbAt);
  if (pilotPresent()) saverStamp(saverApAt);
}
// the "last busy" time for the screen p's own rule (instrument screens and Anchor)
uint32_t saverOwnAt(int p) {
  switch (p) {
    case P_DEPTH: return saverDepthAt;
    case P_SPEED: return saverSpeedAt;
    case P_WIND:  return saverWindAt;
    case P_AUTO:  return max(saverCbAt, saverApAt);
    default:      return saverCbAt;   // COMBINED, POSITION, ANCHOR
  }
}
bool saverWanted() {
  saverEngTrack(); saverCbTrack();
  if (!saverPage(page) || settingsModal()) return false;
  if (alertsLaneActive() || alertsBlocking()) return false;   // an alert always shows (and wakes the saver)
  if (saverEngPage(page))   // Engines / Engine room: 5 min after an engine last ran (or motion) and the last touch
    return millis() - max(saverEngAt, saverTouchAt) >= SAVER_AFTER;
  if (millis() - max(saverOwnAt(page), saverTouchAt) >= SAVER_AFTER) return true;   // this screen's own value missing
  uint32_t last = max(inst.lastAny, saverTouchAt);   // last instrument value or touch (0 = since start-up)
  return millis() - last >= (inst.lastAny ? SAVER_AFTER : SAVER_AFTER_BOOT);
}
bool saverActive() { return saverOn; }
void saverTouch() { saverTouchAt = millis(); if (!saverTouchAt) saverTouchAt = 1; }
// from loop(): switch the saver on / off when its condition changes
void saverPoll() {
  bool w = saverWanted();
  if (w == saverOn) return;
  saverOn = w;
  Serial.printf("Screen saver %s\n", w ? "on" : "off");
  setBacklight(w ? max(5, cfg.bright / 3) : cfg.bright);   // a third of the set brightness
  render();
}
void drawSaver() { partsStale = true;
  cv->fillScreen(0);
  uint32_t m = millis() / 60000;   // drift a little every minute, so nothing stays on the same pixels
  int dx = lroundf(10 * sinf(m * 0.7f)), dy = lroundf(8 * cosf(m * 0.9f));
  bool night = cfg.theme == 2;   // always on black (item 212); dim grey, or dark red at night
  uint32_t mk = night ? 0x6a0c09 : 0x808a95, lab = night ? 0x7a0e0b : 0x9aa3b4, tap = night ? 0x5a0a08 : 0x6b7385;
  drawLogo(dx, dy + LOGO_DOWN, 0x000000, mk, mk);
  // top left: the screen it covers, in capitals (8 Dec 2026, item 41: replaces the clock), e.g. ENGINES, ENGINE ROOM
  if (page >= 0 && page < (int)(sizeof PAGE_NAME / sizeof PAGE_NAME[0])) {
    String n = PAGE_NAME[page]; n.toUpperCase(); txt(F_ITXT, lab, 16 + dx, 36 + dy, n);
  }
  if (cfg.dname.length()) txt(F_ITXT, lab, 454 + dx, 36 + dy, cfg.dname, 2);   // display name top right, drifts with the logo
  txt(F_ILAB, tap, 240, 470, "tap to wake", 1);   // only this (8 Dec 2026, item 38)
}
