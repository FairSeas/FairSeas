// Types used in function signatures must be declared before the Arduino
// preprocessor's auto-generated prototypes, so they live in this header.
#pragma once
#include <Arduino.h>
#include <math.h>

// colour scheme for the Speed / Wind / Depth screens (Normal, Day, Night)
struct Theme {
  uint32_t bg, num, title, tick, minmax, trend, trendWind;   // background, big number, title, "10 min/now", min/max, trend lines
  uint32_t ring, ringMid, ringMinor, cardinal, cardinalN;    // compass ring, ticks, E/S/W and N labels
  uint32_t ok, off, alarm, alarmDim, nodata, dotOn, dotOff;  // icon on/off, alarm (bright/dim), no data, page dots
  uint32_t port, stbd;                                       // close-hauled sectors on the apparent-wind ring
};

// one instrument value with the time it last arrived; "fresh" = arrived within maxAge ms
struct NV {
  float v = NAN; uint32_t t = 0; bool demo = false;   // demo: live values wait while made-up ones are shown
  void force(float x) { v = x; t = millis(); if (!t) t = 1; }
  void set(float x) { extern volatile bool benchHold; if (!benchHold && !demo) force(x); }   // benchHold: live data waits during a timing run
  bool ok(uint32_t maxAge = 5000) const { return t && millis() - t < maxAge && !isnan(v); }
};
struct Inst {
  NV awa, aws, twa, tws, twd, stw, sog, cog, depth, wtemp, hdg;   // angles: awa/twa -180..180 (+ = starboard)
  NV depSurf, depTrans;                                             // depth from the surface / from the sounder (depth itself: below the keel), for the scope (item 389)
  NV lat, lon;                                                      // GPS position, decimal degrees (+ = N / E)
  NV sats;                                                          // satellites used in the GPS fix (GGA / navigation.gnss.satellites)
  NV apLock, apAuto;                                               // autopilot: locked heading (while engaged), mode 1 auto / 0 standby
  NV hdgM, roll, pitch, rot;                                       // COMPASS (13 Dec 2026): magnetic heading, heel (+ stbd), pitch (+ bow up), rate of turn deg/s (+ stbd)
  NV magBad;                                                       // 1 = something magnetic near the compass, 0 = fine (navigation.compass.disturbed, fairseas-gnss plugin)
  uint32_t lastAny = 0, count = 0, bad = 0;                        // last sentence time, sentences, bad checksums
};

enum Kind { K_CLEAR, K_PCLOUD, K_CLOUD, K_FOG, K_RAIN, K_SNOW, K_STORM };

// one engine from Signal K (propulsion.<port|starboard>, electrical.alternators.<id>, environment.bilge.<id>);
// temperatures in C, bilge in cm, vibration scores in dB against the learned normal (fairseas-engine-alerts plugin)
const int NVIB = 5;   // shaft (propeller), half order, 1x rpm, firing, high band
struct EngData {
  NV rpm, coolant, exhaust, drive, alt, bilge, rms, learned, learnedH; NV score[NVIB];
  bool started = false, inGear = false; uint32_t startedAt = 0, stoppedAt = 0;
};

// unified alerts (zalerts.ino): one entry per active alert, from Signal K notifications or from the display itself
enum { AL_NONE = 0, AL_FORECAST = 1, AL_WATCH = 2, AL_ALARM = 3, AL_EMERG = 4 };
enum { AS_SK = 0, AS_REEF = 1, AS_ANCHOR = 2, AS_SHALLOW = 3, AS_LINK = 4, AS_BOAT = 5 };   // AS_LINK: no data from the Pi; AS_BOAT: another boat close by
// boats close by, from the Pi ($PFSAB, sync.ino). st 0 at its place, 1 moving, 2 closing in, 3 no AIS report any more, 4 ignored
struct NearBoat { double la, lo; float hdg, len, gap; uint8_t st; char name[16]; };
struct Alert {
  char key[40]; uint8_t lvl = 0, src = 0, kind = 0; int8_t side = 0;   // side -1 port, +1 starboard, 0 none; kind 1 temp 2 vib 3 bilge
  bool emu = false; uint32_t since = 0, seen = 0;                       // seen: last time Signal K sent it (signalk.ino)
  char title[56], cause[64], big[16], detail[40], act1[28], act2[32];
};
// NOTIFICATIONS log (zalerts.ino, items 191, 195): every alert as it starts, changes level and ends, silences and confirmations.
// lvl: 0 info, else the alert level (AL_FORECAST advice, AL_WATCH warning, AL_ALARM, AL_EMERG)
struct Msg { time_t t; uint8_t lvl; char text[71]; };
struct AlMem { char key[40]; uint8_t lvl, src, silLvl; uint32_t first, silUntil; char title[56];
               uint32_t clearAt; uint8_t endLvl; time_t endT; };   // cleared, waiting out the flap window (item 198)   // per alert key: first seen, silenced / hidden until, at which level

// touch button / keyboard key rectangles (settings screens)
struct Btn {
  int x, y, w, h;
  bool hit(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};
struct Key { int x, y, w, h; char lab[8]; int code; };   // code 0 = insert lab

// weather icon drawing box: 64x64 design units at (ox,oy), scaled by s
struct Ico {
  int ox, oy; float s;
  int X(float x) { return (int)lroundf(ox + x * s); }
  int Y(float y) { return (int)lroundf(oy + y * s); }
  int R(float r) { int v = (int)lroundf(r * s); return v < 1 ? 1 : v; }
};
// the sideways slider (item 378): colours, and where it is
struct TapeLook { uint32_t bg, edge, ink, num, major, minor; };
struct TapeBox { int x, y, w, h; bool hit(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; } };
// finger travel per step of the sideways sliders, in pixels (29 Dec 2026, was 8 and 4): more = slower and easier to hit a number
const int TAPE_PX = 12, BRIGHT_PX = 10;
