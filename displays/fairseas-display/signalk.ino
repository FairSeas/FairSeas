// ===================================================================================
//  Signal K: live instrument data from the Signal K server on the boat Pi (read-only).
//  A background task keeps a WebSocket open to ws://<cfg.skHost>:3000/signalk/v1/stream, subscribes to the values
//  the screens use and fills in `inst`, exactly as the NMEA 0183 decoder does. Signal K sends SI units
//  (radians, m/s, kelvin); they are converted here to degrees, knots and Celsius.
//  While Signal K delivers data, NMEA 0183 from UDP 1456 is ignored (except the simulated pilot's $PFSAP);
//  if Signal K goes quiet for 5 s, or the Pi is off, the display falls back to UDP by itself.
//  Signal K must allow read-only access (Security > Settings > "Allow Readonly Access").
//  cfg.skHost: host name or IP of the server, "" = Signal K off. Set from the PC: /setup?signalk=boatpi.local
// ===================================================================================
#include <ESPmDNS.h>

const uint16_t SK_PORT = 3000;
const uint32_t SK_FRESH_MS = 5000;        // Signal K counts as "live" this long after its last value
volatile uint32_t skLastData = 0;         // millis() of the last value from Signal K (0 = none yet)
volatile uint32_t skValues = 0;           // values received since start-up
volatile int skState = 0;                 // 0 off, 1 connecting, 2 connected
char skPeer[16] = "";                     // resolved address, for /info
// the server name as the background task sees it: a plain copy (no String shared between tasks); skGen changes
// whenever it is set, so a running session notices and reconnects to the new server
char skHostC[64] = ""; volatile uint32_t skGen = 0;
void skSetHost(const String &h) { strlcpy(skHostC, h.c_str(), sizeof skHostC); skGen = skGen + 1; }
String skPeerText() { return String(skPeer); }
unsigned long skValueCount() { return skValues; }
TaskHandle_t skTask = nullptr;

bool skLive() { return skLastData && millis() - skLastData < SK_FRESH_MS; }
const char *skStateText() { return skState == 2 ? (skLive() ? "live" : "connected, no data") : skState == 1 ? "connecting" : "off"; }
int skStatusCode() { return !skHostC[0] ? 0 : skLive() ? 3 : skState == 2 ? 2 : 1; }   // off / connecting / no data / live
long skAgeS() { return skLastData ? (long)((millis() - skLastData) / 1000) : -1; }

// ---------------------------------------------------------------- values
static float skDeg(float rad) { return rad * RAD_TO_DEG; }
static float skKn(float ms) { return ms * 1.943844f; }
static float skSigned(float deg) { deg = fmodf(deg, 360); if (deg > 180) deg -= 360; if (deg < -180) deg += 360; return deg; }
static float skHdgMag = NAN, skVar = NAN; static uint32_t skHdgMagT = 0;

// ---- autopilot (read only): the paths the signalk-autopilot plugin publishes for a Raymarine pilot
//  steering.autopilot.state                     "standby" | "auto" | "wind" | "route"
//  steering.autopilot.target.headingMagnetic    locked heading (rad, magnetic) in auto / route
//  steering.autopilot.target.headingTrue        locked heading (rad, true), if a source sends it
//  steering.autopilot.target.windAngleApparent  locked apparent wind angle (rad, + = starboard) in wind
// They fill inst.apAuto (0 standby, 1 heading, 2 wind) and inst.apLock (true heading, or wind angle), the same values the
// simulated pilot's $PFSAP gives. Commands still go to the simulated pilot over UDP (phase 2: through Signal K).
volatile uint32_t skPilotT = 0;   // last pilot value from Signal K
static int skApMode = -1; static float skTgtMag = NAN, skTgtTrue = NAN, skTgtWind = NAN; static uint32_t skTgtMagT = 0, skTgtTrueT = 0, skTgtWindT = 0;
bool skPilotLive() { return skPilotT && millis() - skPilotT < SK_FRESH_MS; }
static void skPilotApply() {
  if (skApMode < 0) return;
  inst.apAuto.set(skApMode);
  float lock = NAN; uint32_t now = millis();
  if (skApMode == 1) {
    if (!isnan(skTgtTrue) && now - skTgtTrueT < SK_FRESH_MS) lock = skTgtTrue;
    else if (!isnan(skTgtMag) && now - skTgtMagT < SK_FRESH_MS) lock = fmodf(skTgtMag + (isnan(skVar) ? 0 : skVar) + 720, 360);
  } else if (skApMode == 2 && !isnan(skTgtWind) && now - skTgtWindT < SK_FRESH_MS) lock = skTgtWind;
  if (!isnan(lock)) inst.apLock.set(lock); else inst.apLock.t = 0;
  skPilotT = now; if (!skPilotT) skPilotT = 1;
}

// ---- engines (ENGINES screen) and notifications (alert lane / alarms, zalerts.ino)
EngData eng[2];   // 0 port, 1 starboard
static int skEngIdx(const char *&q) {   // "port.xxx" / "starboard.xxx" -> 0 / 1, q moved past the dot
  if (!strncmp(q, "port.", 5)) { q += 5; return 0; }
  if (!strncmp(q, "starboard.", 10)) { q += 10; return 1; }
  return -1;
}
static void skEngine(const char *q, JsonVariant v) {   // q = path after "propulsion."
  int i = skEngIdx(q); if (i < 0) return;
  EngData &e = eng[i];
  if (!strcmp(q, "state")) {
    const char *s = v.as<const char *>(); if (!s) return;
    bool st = !strcmp(s, "started") || !strcmp(s, "running");
    if (st && !e.started) e.startedAt = millis() | 1;
    if (!st && e.started) e.stoppedAt = millis() | 1;
    e.started = st; return;
  }
  if (!strcmp(q, "transmission.gear")) { const char *s = v.as<const char *>(); if (s) e.inGear = !strcasecmp(s, "forward") || !strcasecmp(s, "reverse"); return; }
  if (!v.is<float>()) return;
  float x = v.as<float>();
  if (!strcmp(q, "revolutions")) e.rpm.set(x * 60);
  else if (!strcmp(q, "coolantTemperature")) e.coolant.set(x - 273.15f);
  else if (!strcmp(q, "exhaustTemperature")) e.exhaust.set(x - 273.15f);
  else if (!strcmp(q, "transmission.oilTemperature")) e.drive.set(x - 273.15f);
  else if (!strcmp(q, "vibration.rms")) e.rms.set(x);
  else if (!strcmp(q, "vibration.learned")) e.learned.set(x);
  else if (!strcmp(q, "vibration.learnedHours")) e.learnedH.set(x);
  else if (!strncmp(q, "vibration.score.", 16)) {
    static const char *const K[NVIB] = {"shaft", "half", "order1", "firing", "high"};
    for (int k = 0; k < NVIB; k++) if (!strcmp(q + 16, K[k])) e.score[k].set(x);
  }
}
// notifications: kept in a small table the main loop copies (the Signal K task writes it)
const int SK_NOTES = 40;   // item 191: was 16 (external memory now, allocLists)
volatile uint32_t skNoteDropped = 0;   // notifications that didn't fit (item 191, /info)
Alert *skNotes = nullptr; int skNoteN = 0;   /* SK_NOTES of them, external memory (allocLists) */ portMUX_TYPE skNoteMux = portMUX_INITIALIZER_UNLOCKED; volatile uint32_t skNoteGen = 0;
static void skNote(const char *key, JsonVariant v) {
  if (!strncmp(key, "navigation.anchor", 17)) return;   // the Pi's anchor alarm (item 74) comes by its own heartbeat (sync.ino)
  const char *st = v["state"] | "normal";
  JsonVariant fs = v["fairseas"];
  uint8_t lvl = AL_NONE;
  if (!fs.isNull()) { const char *l = fs["level"] | ""; lvl = !strcmp(l, "alarm") ? AL_ALARM : !strcmp(l, "watch") ? AL_WATCH : (!strcmp(l, "forecast") || !strcmp(l, "advice")) ? AL_FORECAST : AL_NONE; }
  if (!strcmp(st, "emergency")) lvl = AL_EMERG;
  else if (fs.isNull()) lvl = !strcmp(st, "alarm") ? AL_ALARM : !strcmp(st, "warn") ? AL_WATCH : !strcmp(st, "alert") ? AL_FORECAST : AL_NONE;   // Signal K "alert" = the mildest (item 190)
  if (!strcmp(st, "normal") || !strcmp(st, "nominal")) lvl = AL_NONE;
  Alert a; memset(&a, 0, sizeof a);
  strlcpy(a.key, key, sizeof a.key); a.lvl = lvl; a.src = AS_SK;
  if (lvl) {
    const char *side = fs["side"] | "";
    a.side = !strcmp(side, "port") ? -1 : !strcmp(side, "starboard") ? 1 : 0;
    const char *k = fs["kind"] | ""; a.kind = !strcmp(k, "temp") ? 1 : !strcmp(k, "vib") ? 2 : !strcmp(k, "bilge") ? 3 : 0;
    a.emu = fs["emu"] | false;
    strlcpy(a.title, fs["title"] | (v["message"] | key), sizeof a.title);
    strlcpy(a.cause, fs["cause"] | (v["message"] | ""), sizeof a.cause); strlcpy(a.big, fs["big"] | "", sizeof a.big);
    strlcpy(a.detail, fs["detail"] | "", sizeof a.detail);
    if (fs.isNull()) {   // only a message: its first sentence is the title, the rest the detail (30 Dec 2026)
      const char *m = v["message"] | "", *dot = strstr(m, ". ");
      if (dot) {
        size_t n = dot - m; strlcpy(a.title, m, min(n + 1, sizeof a.title)); strlcpy(a.cause, m, min(n + 1, sizeof a.cause));
        strlcpy(a.detail, dot + 2, sizeof a.detail);
      }
    }
    strlcpy(a.act1, fs["act1"] | "", sizeof a.act1); strlcpy(a.act2, fs["act2"] | "", sizeof a.act2);
  }
  portENTER_CRITICAL(&skNoteMux);
  int i = 0; while (i < skNoteN && strcmp(skNotes[i].key, key)) i++;
  if (!lvl) { if (i < skNoteN) { skNotes[i] = skNotes[--skNoteN]; skNoteGen = skNoteGen + 1; } }
  else {
    if (i >= skNoteN && skNoteN >= SK_NOTES) {   // table full (item 191): the mildest makes room for a more severe one
      int j = 0; for (int k = 1; k < skNoteN; k++) if (skNotes[k].lvl < skNotes[j].lvl) j = k;
      skNoteDropped = skNoteDropped + 1;   // shown in /info: one was lost either way
      if (skNotes[j].lvl < lvl) { skNotes[j] = skNotes[--skNoteN]; i = skNoteN; } else i = -1;
    }
    if (i >= 0) {
      a.since = i < skNoteN ? skNotes[i].since : (millis() | 1); a.seen = millis() | 1;
      bool chg = i >= skNoteN || skNotes[i].lvl != a.lvl || strcmp(skNotes[i].title, a.title) || strcmp(skNotes[i].big, a.big);
      if (i >= skNoteN) skNoteN++;
      skNotes[i] = a; if (chg) skNoteGen = skNoteGen + 1;
    }
  }
  portEXIT_CRITICAL(&skNoteMux);
}
// The table is kept while the link is down (alerts must not vanish with the Wi-Fi). After a (re)connect Signal K
// sends every current notification again; 15 s later, entries it didn't send are gone on the Pi and are dropped.
volatile uint32_t skConnAt = 0;
int skNotesCopy(Alert *out, int max) {
  portENTER_CRITICAL(&skNoteMux);
  if (skState == 2 && skConnAt && millis() - skConnAt > 15000)
    for (int i = skNoteN - 1; i >= 0; i--) if ((int32_t)(skNotes[i].seen - skConnAt) < 0) { skNotes[i] = skNotes[--skNoteN]; skNoteGen = skNoteGen + 1; }
  int n = min(skNoteN, max); for (int i = 0; i < n; i++) out[i] = skNotes[i];
  portEXIT_CRITICAL(&skNoteMux);
  return n;
}

// wind from a source other than the WS85 backup (fairseas-ecowitt.ws85): Raymarine or emulator. The COMBINED
// standstill saver ignores the WS85 (8 Dec 2026), saver.ino
const char *skUpdSrc = nullptr;
volatile uint32_t skWindOtherAt = 0;
// After connecting, Signal K first sends the last value it has of everything, however old: an engine "started" left by the
// emulator hours ago, then the real "stopped", which looked like an engine just switched off (items 228, 232). So for the
// first 15 s the engine readings older than 30 s are left out. "Now" is the server's own clock, from its hello message.
static int64_t skSrvS = 0; static uint32_t skSrvAt = 0; static int32_t skUpdAge = 0;
float skS2T = NAN, skT2K = NAN, skDraft = NAN;   // surface to sounder, sounder to keel, draft (m), where Signal K knows them (item 389)
static int64_t skTime(const char *s) {   // "2026-12-18T17:15:24.451Z" -> seconds, 0 = not a time
  int y, mo, d, h, mi, se; if (!s || sscanf(s, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &se) != 6) return 0;
  y -= mo <= 2; int era = y / 400, yoe = y - era * 400, doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return ((int64_t)era * 146097 + doe - 719468) * 86400 + h * 3600 + mi * 60 + se;
}
static int32_t skAgeAtStart(const char *ts) {   // seconds, 0 = not known, or connected longer than 15 s
  int64_t t = skTime(ts); if (!t || !skSrvS || millis() - skSrvAt > 15000) return 0;
  return (int32_t)constrain(skSrvS + (int64_t)((millis() - skSrvAt) / 1000) - t, (int64_t)0, (int64_t)1000000000);
}
static bool skEnginePath(const char *p) {   // not the learned vibration and the gear: those may only be sent when they change
  if (!strncmp(p, "propulsion.", 11)) return !strstr(p, ".vibration.") && !strstr(p, ".gear");
  return !strncmp(p, "electrical.alternators.", 23) || !strncmp(p, "environment.bilge.", 18);
}
// Values that come all the time while they are live (item 389): right after connecting an old position, depth, heading or
// autopilot state showed as the current one for 5 s, and an old deep reading would end a shallow alarm.
static bool skLivePath(const char *p) {
  static const char *const L[] = {"navigation.position", "navigation.speed", "navigation.courseOverGround", "navigation.heading", "navigation.attitude", "navigation.rateOfTurn", "navigation.compass.",
                                  "navigation.gnss.satellites", "environment.wind.", "environment.depth.below", "steering.autopilot."};
  for (const char *l : L) if (!strncmp(p, l, strlen(l))) return true;
  return false;
}
void skValue(const char *p, JsonVariant v) {
  if (!p) return;
  if (skUpdAge > 10 && skLivePath(p)) return;
  if (skUpdAge > 30 && (skEnginePath(p) || !strcmp(p, "environment.water.temperature"))) return;
  if (!strncmp(p, "environment.wind.", 17) && !(skUpdSrc && !strcmp(skUpdSrc, "fairseas-ecowitt.ws85"))) { skWindOtherAt = millis(); if (!skWindOtherAt) skWindOtherAt = 1; }
  if (!strncmp(p, "notifications.", 14)) { if (v.is<JsonObject>()) skNote(p + 14, v); return; }
  if (!strncmp(p, "propulsion.", 11)) { skEngine(p + 11, v); return; }
  if (!strncmp(p, "electrical.alternators.", 23)) { const char *q = p + 23; int i = skEngIdx(q); if (i >= 0 && !strcmp(q, "temperature") && v.is<float>()) eng[i].alt.set(v.as<float>() - 273.15f); return; }
  if (!strncmp(p, "environment.bilge.", 18)) { const char *q = p + 18; int i = skEngIdx(q); if (i >= 0 && !strcmp(q, "level") && v.is<float>()) eng[i].bilge.set(v.as<float>() * 100); return; }
  if (!strcmp(p, "fairseas.emulator.mode")) { emuSimMode(v.as<const char *>()); return; }   // SIM badge (simulator.ino)
  if (!strncmp(p, "steering.autopilot.", 19)) {
    const char *q = p + 19;
    if (!strcmp(q, "state")) {
      const char *s = v.as<const char *>(); if (!s) return;
      if (!strcmp(s, "standby")) skApMode = 0;
      else if (!strcmp(s, "auto") || !strcmp(s, "route") || !strcmp(s, "track")) skApMode = 1;   // route: steering a heading too
      else if (!strcmp(s, "wind")) skApMode = 2;
      else return;   // off-line / unknown: let the state go stale
    } else {
      if (!v.is<float>()) return;
      float d = skDeg(v.as<float>());
      if (!strcmp(q, "target.headingMagnetic")) { skTgtMag = fmodf(d + 360, 360); skTgtMagT = millis(); }
      else if (!strcmp(q, "target.headingTrue")) { skTgtTrue = fmodf(d + 360, 360); skTgtTrueT = millis(); }
      else if (!strcmp(q, "target.windAngleApparent")) { skTgtWind = skSigned(d); skTgtWindT = millis(); }
      else return;
    }
    skPilotApply();
    skValues = skValues + 1; skLastData = millis(); if (!skLastData) skLastData = 1;
    return;
  }
  if (!strcmp(p, "design.draft")) { float d = v["maximum"] | (v["current"] | NAN); if (d > 0 && d < 20) skDraft = d; return; }
  if (!strcmp(p, "navigation.attitude")) {   // heel / pitch from the GPS box (fairseas-gnss plugin), COMPASS screen
    if (v["roll"].is<float>()) inst.roll.set(skDeg(v["roll"].as<float>()));
    if (v["pitch"].is<float>()) inst.pitch.set(skDeg(v["pitch"].as<float>()));
  } else if (!strcmp(p, "navigation.position")) {
    if (!v["latitude"].is<double>() || !v["longitude"].is<double>()) return;
    gpsLa = v["latitude"].as<double>(); gpsLo = v["longitude"].as<double>();
    inst.lat.set(gpsLa); inst.lon.set(gpsLo); posTrack();
  } else {
    if (!v.is<float>()) return;   // null = value no longer available
    float x = v.as<float>();
    if (!strcmp(p, "environment.wind.angleApparent")) inst.awa.set(skSigned(skDeg(x)));
    else if (!strcmp(p, "environment.wind.speedApparent")) inst.aws.set(skKn(x));
    else if (!strcmp(p, "environment.wind.angleTrueWater")) inst.twa.set(skSigned(skDeg(x)));
    else if (!strcmp(p, "environment.wind.speedTrue")) inst.tws.set(skKn(x));
    else if (!strcmp(p, "environment.wind.directionTrue")) inst.twd.set(fmodf(skDeg(x) + 360, 360));
    else if (!strcmp(p, "navigation.speedThroughWater")) inst.stw.set(skKn(x));
    else if (!strcmp(p, "navigation.speedOverGround")) inst.sog.set(skKn(x));
    else if (!strcmp(p, "navigation.courseOverGroundTrue")) inst.cog.set(fmodf(skDeg(x) + 360, 360));
    else if (!strcmp(p, "navigation.headingTrue")) inst.hdg.set(fmodf(skDeg(x) + 360, 360));
    else if (!strcmp(p, "navigation.headingMagnetic") || !strcmp(p, "navigation.magneticVariation")) {
      if (p[11] == 'h') { skHdgMag = skDeg(x); skHdgMagT = millis(); inst.hdgM.set(fmodf(skHdgMag + 720, 360)); } else skVar = skDeg(x);
      // magnetic heading + variation, only while no true heading arrives (as with NMEA HDG)
      if (!isnan(skHdgMag) && millis() - skHdgMagT < 2500 && !inst.hdg.ok(2500))
        inst.hdg.set(fmodf(skHdgMag + (isnan(skVar) ? 0 : skVar) + 720, 360));
    }
    else if (!strcmp(p, "environment.depth.belowKeel")) inst.depth.set(x);
    else if (!strcmp(p, "environment.depth.belowTransducer")) { inst.depTrans.set(x); if (!inst.depth.ok(3000)) inst.depth.set(x); }
    else if (!strcmp(p, "environment.depth.belowSurface")) inst.depSurf.set(x);
    else if (!strcmp(p, "environment.depth.surfaceToTransducer")) skS2T = x;
    else if (!strcmp(p, "environment.depth.transducerToKeel")) skT2K = x;
    else if (!strcmp(p, "environment.water.temperature")) inst.wtemp.set(x - 273.15f);
    else if (!strcmp(p, "navigation.gnss.satellites")) inst.sats.set(x);
    else if (!strcmp(p, "navigation.rateOfTurn")) inst.rot.set(skDeg(x));   // rad/s -> deg/s (COMPASS)
    else if (!strcmp(p, "navigation.compass.disturbed")) inst.magBad.set(x);   // magnet or metal near the compass (BOAT icon)
    else return;
  }
  skValues = skValues + 1; skLastData = millis(); if (!skLastData) skLastData = 1;
  inst.lastAny = skLastData;
}

void skDelta(const char *json, size_t len) {
  JsonDocument doc;
  if (deserializeJson(doc, json, len)) return;
  JsonArray ups = doc["updates"].as<JsonArray>();
  if (ups.isNull()) { int64_t t = skTime(doc["timestamp"].as<const char *>()); if (t) { skSrvS = t; skSrvAt = millis(); } return; }   // the server's hello message (with its time), or something else
  for (JsonObject u : ups) {
    skUpdSrc = u["$source"].as<const char *>(); skUpdAge = skAgeAtStart(u["timestamp"].as<const char *>());
    for (JsonObject val : u["values"].as<JsonArray>()) skValue(val["path"].as<const char *>(), val["value"]);
  }
  skUpdSrc = nullptr; skUpdAge = 0;
}

// ---------------------------------------------------------------- minimal WebSocket client (RFC 6455)
static bool skReadN(WiFiClient &c, uint8_t *b, size_t n, uint32_t toMs) {
  uint32_t t0 = millis();
  while (n) {
    int a = c.available();
    if (a > 0) { int r = c.read(b, min((size_t)a, n)); if (r > 0) { b += r; n -= r; t0 = millis(); continue; } }
    if (!c.connected() || millis() - t0 > toMs) return false;
    vTaskDelay(pdMS_TO_TICKS(5));
  }
  return true;
}
static bool skSendFrame(WiFiClient &c, uint8_t op, const uint8_t *d, size_t n) {   // client frames must be masked
  uint8_t h[8]; size_t hl = 0; uint32_t mk = esp_random(); uint8_t *m = (uint8_t *)&mk;
  h[hl++] = 0x80 | op;
  if (n < 126) h[hl++] = 0x80 | n; else { h[hl++] = 0x80 | 126; h[hl++] = n >> 8; h[hl++] = n & 0xFF; }
  memcpy(h + hl, m, 4); hl += 4;
  uint8_t *buf = (uint8_t *)malloc(hl + n); if (!buf) return false;
  memcpy(buf, h, hl); for (size_t i = 0; i < n; i++) buf[hl + i] = d[i] ^ m[i & 3];
  size_t w = c.write(buf, hl + n); free(buf);
  return w == hl + n;
}
static bool skResolve(const String &host, IPAddress &ip) {
  if (ip.fromString(host)) return true;
  if (host.endsWith(".local")) {   // mDNS (the Pi announces itself as boatpi.local)
    ip = MDNS.queryHost(host.substring(0, host.length() - 6), 1500);
    return ip != IPAddress((uint32_t)0);
  }
  return WiFi.hostByName(host.c_str(), ip) == 1;
}

const char *SK_SUB =
  "{\"context\":\"vessels.self\",\"subscribe\":["
  "{\"path\":\"navigation.position\",\"policy\":\"instant\",\"minPeriod\":500},"
  "{\"path\":\"navigation.speedThroughWater\",\"policy\":\"instant\",\"minPeriod\":250},"
  "{\"path\":\"navigation.speedOverGround\",\"policy\":\"instant\",\"minPeriod\":250},"
  "{\"path\":\"navigation.courseOverGroundTrue\",\"policy\":\"instant\",\"minPeriod\":250},"
  "{\"path\":\"navigation.headingTrue\",\"policy\":\"instant\",\"minPeriod\":200},"
  "{\"path\":\"navigation.headingMagnetic\",\"policy\":\"instant\",\"minPeriod\":200},"
  "{\"path\":\"navigation.magneticVariation\",\"policy\":\"instant\",\"minPeriod\":5000},"
  "{\"path\":\"navigation.gnss.satellites\",\"policy\":\"instant\",\"minPeriod\":1000},"
  "{\"path\":\"navigation.attitude\",\"policy\":\"instant\",\"minPeriod\":500},"   // COMPASS: heel / pitch (13 Dec 2026)
  "{\"path\":\"navigation.rateOfTurn\",\"policy\":\"instant\",\"minPeriod\":500},"
  "{\"path\":\"navigation.compass.disturbed\",\"policy\":\"instant\",\"minPeriod\":1000},"
  "{\"path\":\"environment.wind.*\",\"policy\":\"instant\",\"minPeriod\":200},"
  "{\"path\":\"environment.depth.*\",\"policy\":\"instant\",\"minPeriod\":250},"
  "{\"path\":\"design.draft\",\"policy\":\"instant\",\"minPeriod\":5000},"   // for the scope (item 389)
  "{\"path\":\"environment.water.temperature\",\"policy\":\"instant\",\"minPeriod\":5000},"
  "{\"path\":\"steering.autopilot.*\",\"policy\":\"instant\",\"minPeriod\":100},"
  "{\"path\":\"fairseas.emulator.mode\",\"policy\":\"instant\",\"minPeriod\":1000},"
  "{\"path\":\"propulsion.*\",\"policy\":\"instant\",\"minPeriod\":1000},"
  "{\"path\":\"electrical.alternators.*\",\"policy\":\"instant\",\"minPeriod\":2000},"
  "{\"path\":\"environment.bilge.*\",\"policy\":\"instant\",\"minPeriod\":2000},"
  "{\"path\":\"notifications.*\",\"policy\":\"instant\"}"
  "]}";

static void skSession(const String &host, uint32_t gen) {
  IPAddress ip;
  if (!skResolve(host, ip)) { Serial.printf("Signal K: can't find %s\n", host.c_str()); return; }
  strlcpy(skPeer, ip.toString().c_str(), sizeof skPeer);
  WiFiClient c;
  if (!c.connect(ip, SK_PORT, 2000)) { Serial.printf("Signal K: no answer from %s:%u\n", skPeer, SK_PORT); return; }
  c.setNoDelay(true);
  c.printf("GET /signalk/v1/stream?subscribe=none HTTP/1.1\r\nHost: %s:%u\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
           "Sec-WebSocket-Key: RmFpclNlYXNEaXNwbGF5IQ==\r\nSec-WebSocket-Version: 13\r\nUser-Agent: FairSeas\r\n\r\n", host.c_str(), SK_PORT);
  // status line + headers
  String line; bool upgraded = false; uint32_t t0 = millis();
  while (millis() - t0 < 4000) {
    if (!c.available()) { if (!c.connected()) break; vTaskDelay(pdMS_TO_TICKS(5)); continue; }
    char ch = c.read();
    if (ch == '\n') {
      line.trim();
      if (line.startsWith("HTTP/")) { upgraded = line.indexOf(" 101") > 0; if (!upgraded) Serial.printf("Signal K: refused (%s)\n", line.c_str()); }
      else if (!line.length()) break;   // end of headers
      line = "";
    } else if (line.length() < 200) line += ch;
  }
  if (!upgraded) { c.stop(); return; }
  if (!skSendFrame(c, 0x1, (const uint8_t *)SK_SUB, strlen(SK_SUB))) { c.stop(); return; }
  skConnAt = millis() | 1; skState = 2;
  Serial.printf("Signal K: connected to %s (%s)\n", host.c_str(), skPeer);

  const size_t CAP = 16384;
  uint8_t *msg = (uint8_t *)heap_caps_malloc(CAP + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!msg) msg = (uint8_t *)malloc(CAP + 1);
  size_t mlen = 0; bool skipping = false;
  uint32_t lastRx = millis(), lastPing = millis();
  while (c.connected() && skGen == gen) {
    if (!c.available()) {
      if (millis() - lastPing > 10000) { lastPing = millis(); skSendFrame(c, 0x9, (const uint8_t *)"fs", 2); }   // ping: keeps a quiet link checked
      if (millis() - lastRx > 25000) { Serial.println("Signal K: link silent, reconnecting"); break; }
      vTaskDelay(pdMS_TO_TICKS(10)); continue;
    }
    uint8_t h[2]; if (!skReadN(c, h, 2, 3000)) break;
    bool fin = h[0] & 0x80; uint8_t op = h[0] & 0x0F; bool masked = h[1] & 0x80; uint64_t n = h[1] & 0x7F;
    if (n == 126) { uint8_t e[2]; if (!skReadN(c, e, 2, 3000)) break; n = (e[0] << 8) | e[1]; }
    else if (n == 127) { uint8_t e[8]; if (!skReadN(c, e, 8, 3000)) break; n = 0; for (int i = 0; i < 8; i++) n = (n << 8) | e[i]; }
    uint8_t mk[4] = {0}; if (masked && !skReadN(c, mk, 4, 3000)) break;
    lastRx = millis();
    if (op >= 0x8) {   // control frame (max 125 bytes)
      uint8_t cb[126]; if (n > 125 || !skReadN(c, cb, n, 3000)) break;
      if (op == 0x8) { Serial.println("Signal K: server closed the link"); break; }
      if (op == 0x9) skSendFrame(c, 0xA, cb, n);   // ping -> pong
      continue;
    }
    if (op == 0x1) { mlen = 0; skipping = false; }   // start of a text message (0x0 = continuation)
    else if (op != 0x0) skipping = true;              // binary: not used by Signal K
    if (!msg || skipping || mlen + n > CAP) {         // too big: read past it
      skipping = true; uint8_t junk[256];
      while (n) { size_t k = min((uint64_t)sizeof junk, n); if (!skReadN(c, junk, k, 3000)) { n = UINT64_MAX; break; } n -= k; }
      if (n == UINT64_MAX) break;
    } else {
      if (!skReadN(c, msg + mlen, n, 3000)) break;
      if (masked) for (size_t i = 0; i < n; i++) msg[mlen + i] ^= mk[i & 3];
      mlen += n;
    }
    if (fin) { if (!skipping && mlen) { msg[mlen] = 0; skDelta((const char *)msg, mlen); } mlen = 0; skipping = false; }
  }
  if (msg) free(msg);
  c.stop();
  Serial.println("Signal K: disconnected");
}

void skTaskFn(void *) {
  uint32_t wait = 2000;
  for (;;) {
    uint32_t gen = skGen; String host = skHostC;
    if (!host.length() || WiFi.status() != WL_CONNECTED) { skState = 0; vTaskDelay(pdMS_TO_TICKS(2000)); continue; }
    skState = 1;
    uint32_t t0 = millis();
    skSession(host, gen);
    skState = skHostC[0] ? 1 : 0;
    if (skGen != gen) { wait = 2000; continue; }   // new server name: connect at once
    wait = millis() - t0 > 60000 ? 2000 : min(wait * 2, (uint32_t)30000);   // back off while the Pi is away
    for (uint32_t w = 0; w < wait && skGen == gen; w += 250) vTaskDelay(pdMS_TO_TICKS(250));
  }
}
// from startNet(): once the network is up, on displays that show instrument data
void skStart() {
  skSetHost(cfg.skHost);
  if (skTask || !wantsNmea()) return;
  xTaskCreatePinnedToCore(skTaskFn, "signalk", 12288, nullptr, 1, &skTask, 0);
}
