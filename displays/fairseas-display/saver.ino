// ---------------------------------------------------------------- Splash (start-up) and screen saver
// The FairSeas drawing (splash_img.h, made by displays\tools\make-splash.ps1) is shown full white while the
// display starts up, and dim as a screen saver on the instrument screens after 5 minutes without NMEA data
// (2 minutes if no NMEA data has arrived since start-up; and no touch). The saver: black, drawing at ~55% grey
// drifting a few pixels each minute (no burn-in), the time, backlight at a third of the set brightness. Any touch wakes it for 5 minutes; returning data ends it.
// Since 8 Dec 2026 (item 38) each instrument screen also sleeps 5 min after its own value went missing (saverOwnAt).
#include "splash_img.h"

const uint32_t SAVER_AFTER = 5UL * 60000;
uint32_t saverTouchAt = 0;
bool saverOn = false;

// draw the drawing at its place + (dx, dy); level 0..255 = brightness of the white
void drawSplashImg(int dx, int dy, int level) {
  uint16_t *fb = cv->getFramebuffer();
  uint16_t lut[16];
  for (int i = 0; i < 16; i++) { uint32_t v = (uint32_t)i * 17 * level / 255; lut[i] = C((v << 16) | (v << 8) | v); }
  const uint8_t *p = SPLASH_IMG;
  for (int y = 0; y < SPLASH_H; y++) {
    int ty = SPLASH_Y + dy + y;
    if (ty < 0 || ty >= 480) { p += SPLASH_W / 2; continue; }
    uint16_t *row = fb + ty * 480;
    for (int x = 0; x < SPLASH_W; x += 2) {
      uint8_t b = *p++; int tx = SPLASH_X + dx + x;
      if ((b >> 4) && tx >= 0 && tx < 480) row[tx] = lut[b >> 4];
      if ((b & 15) && tx + 1 >= 0 && tx + 1 < 480) row[tx + 1] = lut[b & 15];
    }
  }
}
void drawSplash() { partsStale = true;
  cv->fillScreen(0); drawSplashImg(0, 0, 255);
  if (cfg.dname.length()) txt(F_ILAB, 0x9aa3b4, 240, 464, cfg.dname, 1);   // this display's name under "FairSeas"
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
  drawSplashImg(dx, dy, 140);   // ~55% grey
  // top left: the screen it covers, in capitals (8 Dec 2026, item 41: replaces the clock), e.g. ENGINES, ENGINE ROOM
  if (page >= 0 && page < (int)(sizeof PAGE_NAME / sizeof PAGE_NAME[0])) {
    String n = PAGE_NAME[page]; n.toUpperCase(); txt(F_ITXT, 0x9aa3b4, 16 + dx, 36 + dy, n);
  }
  if (cfg.dname.length()) txt(F_ITXT, 0x9aa3b4, 454 + dx, 36 + dy, cfg.dname, 2);   // display name top right, drifts with the drawing
  txt(F_ILAB, 0x6b7385, 240, 470, "tap to wake", 1);   // only this (8 Dec 2026, item 38)
}
