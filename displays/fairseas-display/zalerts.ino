// ===================================================================================
//  Unified alerts (1 Dec 2026, pending-changes.md #8): one system for every alert on every screen.
//   - Alert lane: the bottom row (12..468 x 414..468) that otherwise holds the page dots. A watch (solid amber), a
//     forecast (dashed amber) or a silenced alarm (red outline + countdown) shows there; it never covers an instrument.
//     Tap the lane -> the screen that owns the alert (engine alerts: that engine's page); "+n" or hold the lane ->
//     ALERTS list, where a watch or forecast can be hidden for 10 min ("Hide", or swipe the lane / the row sideways);
//     reef: Done in the lane.
//   - Lost link to the Pi: the last Signal K alerts stay, plus a watch "No data from the Pi" (2 Dec 2026 test findings).
//   - Order within a level: engine / bilge / anchor / depth before the Pi link, reef and port-vs-starboard comparisons.
//   - Alarm: split screen. The red half explains (who, cause, the number, what to do, Silence); the other half keeps
//     the instrument that matters (the other engine, the wind, the anchor circle, the depth). Port alarms take the
//     left half, everything else the right.
//   - Emergency (Signal K state "emergency"): full screen, hold to silence.
//   - Cleared: green lane for 10 s; then in the list under "Earlier today".
//  Sources: Signal K notifications (fairseas-engine-alerts plugin on the Pi: engine temperatures, bilge water,
//  vibration), the reef advice (reef.ino), the anchor watch (watch.ino) and the shallow alarm (instruments.ino).
//  (Named zalerts.ino so it comes after the files whose helpers and fonts it uses.)
// ===================================================================================
extern int engDetail;   // zengines.ino: lane tap on an engine alert opens that engine's page
const int LN_X = 12, LN_Y = 414, LN_W = 456, LN_H = 54;
const uint32_t A_AMB = 0xf0a020, A_AMB_T = 0xf6c46a, A_AMB_D = 0xd9a752, A_AMB_BG = 0x2a1f0a,
               A_RED = 0xe24b4a, A_RED_T = 0xff9b9b, A_RED_BG = 0x5a1414, A_RED_BG2 = 0x6c1a1a, A_RED_L = 0xffb4b4, A_RED_P = 0xffd2d2,
               A_GRN = 0x3fbf7f, A_GRN_T = 0x9fe0bd, A_GRN_BG = 0x0f2a1c;
const int NAL = 48;   // item 191: was 22 (external memory)
Alert *AL = nullptr; int nAL = 0;                   // current alerts, sorted: most important first (NAL, external memory: allocLists)
const int NALM = 64; AlMem *ALM = nullptr; int nALM = 0;   // per key: first seen, silenced until, last level / title
char alGreen[64] = ""; uint32_t alGreenUntil = 0;    // "back to normal" confirmation in the lane
struct AlHist { char title[56]; time_t t; }; const int NHIST = 4; AlHist alHist[NHIST]; int nHist = 0;
bool shOn = false; uint32_t shOkSince = 0; float shLast = NAN;   // shallow alarm: on, deep enough since, the last depth that came in
bool shLost() { return shOn && !inst.depth.ok(); }   // on, and no depth any more (item 389)
bool alListOpen = false; uint32_t alSig = 0, alPollAt = 0;
// NOTIFICATIONS log (item 191, draft; renamed from MESSAGES, item 195): the newest NMSG notifications, in external memory (allocLists). Written from the main loop
// only. NOTIFICATIONS view: tab 0 Now (the active alerts, as the ALERTS list was), tab 1 Today (this log).
const int NMSG = 120; Msg *MSG = nullptr; int msgHead = 0, nMsg = 0; uint32_t msgGen = 0;
int alListTab = 0, msgFirst = 0; bool msgAlertsOnly = false;
const int MSG_ROWS = 10;   // Today rows over a screen; the NOTIFICATIONS screen keeps its page dots and shows 9
int msgRows() { return page == P_NOTIF && !alListOpen ? 9 : MSG_ROWS; }
void msgLog(uint8_t lvl, const String &s) {
  if (!MSG || !s.length()) return;
  if (nMsg) {   // the same confirmation again within a minute (a repeated tap): once is enough
    const Msg &p = MSG[(msgHead - 1 + NMSG) % NMSG];
    if (!lvl && !p.lvl && !strcmp(p.text, s.c_str()) && time(nullptr) - p.t < 60) return;
  }
  msgLogAt(time(nullptr), lvl, s);
}
// at time t, in its place in time order (a "back to normal" is written once the flap window is over, item 198)
void msgLogAt(time_t t, uint8_t lvl, const String &s) {
  if (!MSG || !s.length()) return;
  int k = 0;   // how many newer entries it goes behind
  while (k < nMsg && k < NMSG - 1 && t > 1700000000 && msgAt(k).t > t) k++;
  for (int j = 0; j < k; j++) MSG[(msgHead - j + NMSG) % NMSG] = MSG[(msgHead - j - 1 + NMSG) % NMSG];   // move them up one
  Msg &m = MSG[(msgHead - k + NMSG) % NMSG]; m.t = t; m.lvl = lvl; strlcpy(m.text, s.c_str(), sizeof m.text);
  msgHead = (msgHead + 1) % NMSG; if (nMsg < NMSG) nMsg++; msgGen++;
  Serial.printf("Notification (%s): %s\n", msgLvlWord(lvl), m.text);
}
const Msg &msgAt(int i) { return MSG[(msgHead - 1 - i + NMSG) % NMSG]; }   // 0 = the newest
const char *msgLvlWord(uint8_t l) { return l == AL_EMERG ? "emergency" : l == AL_ALARM ? "alarm" : l == AL_WATCH ? "warning" : l == AL_FORECAST ? "advice" : "info"; }
uint32_t msgCol(uint8_t l) { return l >= AL_ALARM ? A_RED : l >= AL_FORECAST ? A_AMB : BLU; }

// an alert that clears and comes back within this time is one episode in the log (item 198: a simulated engine
// forecast flapped on / off 67 times in 90 min, about every 8 s)
const uint32_t AL_FLAP_MS = 120000UL;
// the words for "it's over"
String alEndWords(const AlMem &m) {
  if (m.src == AS_LINK) return !strcmp(m.key, "local.anchorpi") ? "Anchor watch: Pi back" : "Data from the Pi again";
  if (!strcmp(m.key, "local.ancspot")) return spAns == 3 ? "Anchor mark moved" : spAns == 2 ? "Anchor mark kept" : "Anchor suggestion taken back";
  if (!strcmp(m.key, "local.ancunsure")) return "Anchor mark check over";
  if (m.src == AS_ANCHOR) return !strcmp(m.key, "local.anchorgps") ? "Anchor watch: GPS back" : "Anchor: back inside the circle";
  if (m.src == AS_BOAT) return !strcmp(m.key, "local.boat") ? "No boat coming closer any more" : !strcmp(m.key, "local.boatais") ? "Boats close by: followed again" : "Boat note over";
  if (m.src == AS_SHALLOW) return cfg.alarmOn ? "Depth back to normal" : "Depth alarm switched off";
  if (m.src == AS_REEF) return "Reef advice over";
  String t = m.title; int s1 = t.indexOf(' '), s2 = s1 > 0 ? t.indexOf(' ', s1 + 1) : -1;
  return (s2 > 0 ? t.substring(0, s2) : t) + " back to normal";
}

// ---------------------------------------------------------------- bookkeeping
AlMem *alMem(const char *key, bool create) {
  for (int i = 0; i < nALM; i++) if (!strcmp(ALM[i].key, key)) return &ALM[i];
  if (!create) return nullptr;
  int i = nALM < NALM ? nALM++ : -1;
  if (i < 0) { for (int j = 0; j < NALM; j++) if (!ALM[j].lvl && !ALM[j].clearAt && (int32_t)(millis() - ALM[j].silUntil) >= 0) { i = j; break; } }
  if (i < 0) i = 0;
  memset(&ALM[i], 0, sizeof ALM[i]); strlcpy(ALM[i].key, key, sizeof ALM[i].key); return &ALM[i];
}
// silenced (alarm) or hidden (watch / forecast), only at the level it had then: a hidden forecast that turns into an
// alarm sounds at once, a silenced alarm that drops to a watch shows in the lane again.
bool alSilenced(const Alert &a) {
  if (a.src == AS_REEF && a.lvl >= AL_ALARM) return reefMuteLeftMs() > 0;   // reef alarm mute is shared (sync.ino)
  if ((a.src == AS_ANCHOR || a.src == AS_BOAT) && a.lvl >= AL_ALARM) return anMuteUntil && (int32_t)(millis() - anMuteUntil) < 0;   // one Silence for both, shared (sync.ino)
  AlMem *m = alMem(a.key, false); return m && m->silUntil && (int32_t)(millis() - m->silUntil) < 0 && a.lvl == m->silLvl;
}
uint32_t alSilenceLeft(const Alert &a) {
  if (a.src == AS_REEF && a.lvl >= AL_ALARM) return reefMuteLeftMs();
  if ((a.src == AS_ANCHOR || a.src == AS_BOAT) && a.lvl >= AL_ALARM) return anMuteUntil ? (uint32_t)max((int32_t)0, (int32_t)(anMuteUntil - millis())) : 0;
  AlMem *m = alMem(a.key, false); return m && m->silUntil ? (uint32_t)max((int32_t)0, (int32_t)(m->silUntil - millis())) : 0;
}
void alSilence(const Alert &a) {
  if (a.src == AS_REEF) reefMute();                                  // 10 min, shared with the other displays
  else if (a.src == AS_ANCHOR || a.src == AS_BOAT) { anMuteUntil = (millis() + AN_MUTE) | 1; syncSendSilence(); }   // 2 min, on the Pi and the other displays too
  else { AlMem *m = alMem(a.key, true); m->silUntil = (millis() + (a.src == AS_SHALLOW ? 120000UL : 300000UL)) | 1; m->silLvl = a.lvl; }
  Serial.printf("Alert silenced: %s\n", a.title); msgLog(0, String("Silenced: ") + a.title);
}
void alGreenSet(const String &s) { strlcpy(alGreen, s.c_str(), sizeof alGreen); alGreenUntil = (millis() + 10000) | 1; }
bool alGreenOn() { return alGreenUntil && (int32_t)(millis() - alGreenUntil) < 0; }
int alRank(const Alert &a) {   // a silenced watch / forecast is hidden (ALERTS list "Hide"): last
  bool s = alSilenced(a);
  return a.lvl == AL_EMERG ? (s ? 3 : 6) : a.lvl == AL_ALARM ? (s ? 3 : 5) : s ? 0 : a.lvl == AL_WATCH ? 2 : 1;
}
int alCls(const Alert &a) {   // importance of the kind of alert within one level
  if (a.src == AS_REEF) return 1;
  if (a.src == AS_ANCHOR && a.lvl < AL_ALARM) return 1;   // a suggestion, no hurry
  if (a.src == AS_LINK || a.src == AS_BOAT) return 2;   // the own anchor alarm goes before another boat
  if (a.src == AS_SK && strstr(a.key, "twin")) return 0;   // port vs starboard comparisons: context, not the cause
  return 3;
}
void alHide(const Alert &a) {   // watch / forecast: out of the lane for 10 min (still in the ALERTS list), this display only
  AlMem *m = alMem(a.key, true); m->silUntil = (millis() + 600000UL) | 1; m->silLvl = a.lvl;
  Serial.printf("Alert hidden: %s\n", a.title); msgLog(0, String("Hidden 10 min: ") + a.title);
}
static Alert &alNew(const char *key, uint8_t src, uint8_t lvl) {
  Alert &a = AL[nAL++]; memset(&a, 0, sizeof a); strlcpy(a.key, key, sizeof a.key); a.src = src; a.lvl = lvl; return a;
}
String mmss(uint32_t ms) { char b[12]; uint32_t s = (ms + 999) / 1000; snprintf(b, sizeof b, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60)); return b; }

// ---------------------------------------------------------------- collect all sources
void alertsCollect() {
  nAL = 0;
  // Signal K notifications (engine alerts). While the link is down the last known ones stay (signalk.ino keeps the
  // table), and after 20 s a watch says so: an alarm must never just disappear with the Wi-Fi.
  bool skWanted = skHostC[0] && wantsNmea();
  if (skWanted) nAL = skNotesCopy(AL, NAL - 4);
  static uint32_t skDownSince = 0;
  if (skWanted && skState != 2) { if (!skDownSince) skDownSince = millis() | 1; } else skDownSince = 0;
  int32_t downMs = skDownSince ? (int32_t)(millis() - skDownSince) : 0;   // signed: "| 1" can put the start 1 ms after now (71582 min, 20 Dec 2026)
  if (downMs > 20000) {
    Alert &a = alNew("local.link", AS_LINK, AL_WATCH);
    uint32_t m = downMs / 60000;
    strlcpy(a.cause, "No data from the Pi", sizeof a.cause);
    if (m) snprintf(a.title, sizeof a.title, "No data from the Pi \xC2\xB7 %lu min", (unsigned long)m); else strlcpy(a.title, "No data from the Pi", sizeof a.title);
    strlcpy(a.detail, "Engine alerts may be out of date", sizeof a.detail);
  }
  // reef advice (reef.ino): one step behind = watch, two or more / no main = alarm
  int rl = reefLevel();
  if (rl) {
    Alert &a = alNew("local.reef", AS_REEF, rl == 2 ? AL_ALARM : AL_WATCH);
    snprintf(a.title, sizeof a.title, "%s \xC2\xB7 genoa %s", SAIL_NAME[reefAdv], GENOA_TXT[reefAdv]);
    snprintf(a.cause, sizeof a.cause, "%s now", SAIL_NAME[reefAdv]);
    snprintf(a.detail, sizeof a.detail, "AWS %d kts %s", (int)lroundf(inst.aws.v), reefUpwind ? "upwind" : "downwind");
  }
  // anchor watch (watch.ino), on displays with the Monitor role
  // (item 74: the Pi's verdict while its heartbeat comes, else this display's own; anDragOn() / anNoGpsOn())
  if (anDragOn() && wantsMonitor()) {
    Alert &a = alNew("local.anchor", AS_ANCHOR, AL_ALARM);
    float dm = !isnan(anDist) ? anDist : (anPiUsed() && piAwDistDm >= 0 ? piAwDistDm / 10.0f : NAN);
    String d = isnan(dm) ? String("--") : radTxt(dm) + " " + huName();
    snprintf(a.title, sizeof a.title, "Anchor %s from anchor", d.c_str());
    strlcpy(a.cause, "Dragging?", sizeof a.cause); strlcpy(a.big, d.c_str(), sizeof a.big);
    snprintf(a.detail, sizeof a.detail, gpsOk() ? "outside %s %s circle" : "no GPS: last distance, %s %s", radTxt(cfg.aRad).c_str(), huName());
    strlcpy(a.act1, "Check position", sizeof a.act1); strlcpy(a.act2, "Start engine if needed", sizeof a.act2);
  }
  if (spOn && cfg.anchorOn && !anDragOn() && wantsMonitor()) {   // a better spot for the mark, from the swing (item 303)
    Alert &a = alNew("local.ancspot", AS_ANCHOR, AL_WATCH);
    float x, y; anchorXY(spLa, spLo, x, y); String d = radTxt(hypotf(x, y)) + " " + huName() + " " + dir8(fmodf(atan2f(x, y) * RAD_TO_DEG + 360, 360));
    snprintf(a.title, sizeof a.title, "Adjust anchor location: %s", d.c_str()); strlcpy(a.cause, "Adjust anchor location", sizeof a.cause); strlcpy(a.detail, d.c_str(), sizeof a.detail);
  }
  if (spotUnsure() && wantsMonitor()) {
    Alert &a = alNew("local.ancunsure", AS_ANCHOR, AL_FORECAST);
    snprintf(a.title, sizeof a.title, "Anchor mark not checked: %s", spWhy == SW_SWING ? "too little swing" : "no clear circle"); strlcpy(a.cause, "Anchor mark not checked", sizeof a.cause); strlcpy(a.detail, "The drag alarm works as usual", sizeof a.detail);
  }
  // GPS lost while the anchor is down (item 63): the drag alarm can't see the boat any more
  if (anNoGpsOn() && cfg.anchorOn && wantsMonitor()) {
    Alert &a = alNew("local.anchorgps", AS_ANCHOR, AL_ALARM);
    uint32_t s = anPiUsed() && piAwGpsAge >= 0 ? (uint32_t)piAwGpsAge : anNoGpsSince ? (millis() - anNoGpsSince) / 1000 + AN_GPS_MAX / 1000 : AN_GPS_MAX / 1000;
    strlcpy(a.title, "Anchor watch: no GPS", sizeof a.title);
    strlcpy(a.cause, "GPS lost", sizeof a.cause); strlcpy(a.big, "No GPS", sizeof a.big);
    snprintf(a.detail, sizeof a.detail, "no position for %u s, drag alarm blind", (unsigned)s);
    strlcpy(a.act1, "Check GPS / power", sizeof a.act1); strlcpy(a.act2, "Watch the anchor by eye", sizeof a.act2);
  }
  // the Pi's anchor watch silent for 20 s with the anchor down (item 74): this display watches on its own meanwhile
  if (anPiLost && cfg.anchorOn && wantsMonitor()) {
    Alert &a = alNew("local.anchorpi", AS_LINK, AL_WATCH);
    strlcpy(a.title, "Anchor watch: Pi not responding", sizeof a.title);
    strlcpy(a.cause, "Pi not responding", sizeof a.cause);
    strlcpy(a.detail, "This display watches the anchor; no phone alerts", sizeof a.detail);
  }
  // another boat comes closer, or something about the boats close by is worth knowing (the Pi follows them, sync.ino)
  if (boatAlarmOn() && wantsMonitor()) {
    Alert &a = alNew("local.boat", AS_BOAT, AL_ALARM); String d = radTxt(ax.alGap) + " " + huName();
    bool in = ax.alMin <= 0;   // minutes 0: inside its limit (stays on while it is there, 20 Dec 2026)
    snprintf(a.title, sizeof a.title, in ? "Boat inside the limit, %s %s" : "Boat closing from %s, %s", in ? d.c_str() : dir8(ax.alBrg).c_str(), in ? dir8(ax.alBrg).c_str() : d.c_str());
    strlcpy(a.cause, in ? "Boat inside limit" : "Boat closing", sizeof a.cause); strlcpy(a.big, d.c_str(), sizeof a.big);
    if (in) snprintf(a.detail, sizeof a.detail, "to the %s, inside the limit", dir8(ax.alBrg).c_str());
    else snprintf(a.detail, sizeof a.detail, "from %s, here in about %d min", dir8(ax.alBrg).c_str(), ax.alMin);
  }
  if (cfg.anchorOn && ax.note > 0 && ax.note < 6 && axOk(20000) && wantsMonitor()) {
    char key[20]; if (ax.note >= 3 && ax.note < 5) strlcpy(key, "local.boatais", sizeof key); else snprintf(key, sizeof key, "local.boatn%d", ax.noteNo);   // a new one isn't hidden by the last one's Hide
    Alert &a = alNew(key, AS_BOAT, AL_WATCH); String d = radTxt(ax.noteGap) + " " + huName() + " " + dir8(ax.noteBrg);
    snprintf(a.title, sizeof a.title, "%s", ax.note == 1 ? ("Boat close: " + d).c_str() : ax.note == 2 ? ("Neighbor moving: " + d).c_str() : ax.note == 3 ? "No boats on AIS any more" : ax.note == 4 ? "Not following other boats" : ("Boat off AIS, last " + d).c_str());
    strlcpy(a.cause, a.title, sizeof a.cause); strlcpy(a.detail, "AIS", sizeof a.detail);
  }
  // shallow alarm (instruments.ino), with hysteresis: clears 0.3 m deeper than the limit for 10 s.
  // No depth any more (item 389, 26 Dec 2026; it used to end as "Depth back to normal"): the last one counts, so it stays on
  if (inst.depth.ok()) shLast = inst.depth.v;
  if (shallowAlarm()) { shOn = true; shOkSince = 0; }
  else if (shOn) {
    if (!cfg.alarmOn) shOn = false;
    else if (shLast > cfg.shallow + 0.3f) { if (!shOkSince) shOkSince = millis() | 1; if ((int32_t)(millis() - shOkSince) > 10000) shOn = false; }   // signed: "| 1" can start 1 ms after now, which ended the alarm at once
    else shOkSince = 0;
  }
  if (shOn) {
    Alert &a = alNew("local.shallow", AS_SHALLOW, AL_ALARM);
    bool lost = shLost(); String d = depthTxt(shLast) + " " + huName();
    snprintf(a.title, sizeof a.title, lost ? "Depth lost, last %s" : "Shallow %s", d.c_str());
    strlcpy(a.cause, lost ? "Depth lost" : "Shallow water", sizeof a.cause); snprintf(a.big, sizeof a.big, lost ? "Last %s" : "%s", d.c_str());
    snprintf(a.detail, sizeof a.detail, "below keel, alarm at %s %s", depthTxt(cfg.shallow).c_str(), huName());
    strlcpy(a.act1, "Check depth and course", sizeof a.act1);
  }
  // first seen / cleared
  for (int i = 0; i < nAL; i++) {
    AlMem *m = alMem(AL[i].key, true);
    // NOTIFICATIONS log (item 191): a new alert, or one that gets worse or eases off. Back within the flap window
    // (item 198): the same episode, so no new entry (and no "back to normal" for the short gap), unless its level changed
    if (!m->lvl && m->clearAt && millis() - m->clearAt < AL_FLAP_MS) {
      m->clearAt = 0;
      if (AL[i].lvl != m->endLvl) msgLog(AL[i].lvl, String(AL[i].lvl > m->endLvl ? "Worse: " : "Easing: ") + AL[i].title);
    }
    else if (!m->lvl) { m->first = millis() | 1; m->clearAt = 0; msgLog(AL[i].lvl, String(AL[i].title) + (AL[i].emu ? " (SIM)" : "")); }
    else if (m->lvl != AL[i].lvl) msgLog(AL[i].lvl, String(AL[i].lvl > m->lvl ? "Worse: " : "Easing: ") + AL[i].title);
    m->lvl = AL[i].lvl; m->src = AL[i].src; strlcpy(m->title, AL[i].title, sizeof m->title);
    if (AL[i].src != AS_SK || !AL[i].since) AL[i].since = m->first;
  }
  for (int j = 0; j < nALM; j++) {
    AlMem &m = ALM[j];
    if (!m.lvl) {   // over: its "back to normal" goes in the log once it has stayed away for the flap window (item 198)
      if (m.clearAt && millis() - m.clearAt >= AL_FLAP_MS) { msgLogAt(m.endT, 0, alEndWords(m) + " (was: " + m.title + ")"); m.clearAt = 0; }
      continue;
    }
    bool still = false; for (int i = 0; i < nAL; i++) if (!strcmp(AL[i].key, m.key)) { still = true; break; }
    if (still) continue;
    String g = alEndWords(m);
    if (m.lvl >= AL_WATCH && m.src != AS_REEF && !(m.src == AS_BOAT && m.lvl < AL_ALARM)) alGreenSet(g);   // reef: "Done" gives its own confirmation; a note about a boat just ends
    m.clearAt = millis() | 1; m.endLvl = m.lvl; m.endT = time(nullptr);   // logged later, with this time (item 198)
    if (m.lvl >= AL_WATCH && m.src != AS_LINK) {   // history for the list
      memmove(&alHist[1], &alHist[0], sizeof(AlHist) * (NHIST - 1));
      strlcpy(alHist[0].title, m.title, sizeof alHist[0].title); alHist[0].t = time(nullptr); if (nHist < NHIST) nHist++;
    }
    m.lvl = 0;
  }
  // most important first: unsilenced emergency, unsilenced alarm, silenced alarm, watch, forecast, hidden; within a
  // level the more important kind (engine, bilge, anchor, depth > Pi link > reef > port-vs-starboard), then newest
  for (int i = 1; i < nAL; i++) for (int k = i; k > 0; k--) {
    int ra = alRank(AL[k - 1]), rb = alRank(AL[k]), ca = alCls(AL[k - 1]), cb = alCls(AL[k]);
    if (rb > ra || (rb == ra && (cb > ca || (cb == ca && (int32_t)(AL[k].since - AL[k - 1].since) > 0)))) { Alert t = AL[k]; AL[k] = AL[k - 1]; AL[k - 1] = t; } else break;
  }
}
int alSplitIdx() { for (int i = 0; i < nAL; i++) if (AL[i].lvl == AL_ALARM && !alSilenced(AL[i])) return i; return -1; }
// Full-screen alarm (items 78 / 79, 11 Dec 2026): an anchor or shallow alarm no longer splits the screen. It opens its
// own screen (ANCHOR / DEPTH) at full size and the alarm goes round it: a blinking red frame, a red label top left
// ("DRAGGING 130 ft" / "NO GPS" / "SHALLOW 6.2 ft") and a red strip in the alert row at the bottom (what and how
// long, the trend, Silence). Silenced: a steady thin frame, and the strip shows the countdown as before. Other alarms
// (engines, reef) keep the split screen.
int alFullIdx() {
  int s = alSplitIdx(); if (s < 0) return -1;
  const Alert &a = AL[s];
  if ((a.src == AS_ANCHOR || a.src == AS_BOAT) && pageAllowed(P_ANCHOR)) return s;
  if (a.src == AS_SHALLOW && pageAllowed(P_DEPTH)) return s;
  return -1;
}
int alFullPage(const Alert &a) { return a.src == AS_ANCHOR || a.src == AS_BOAT ? P_ANCHOR : P_DEPTH; }
bool alFullHere() { int f = alFullIdx(); return f >= 0 && page == alFullPage(AL[f]); }
const Btn B_FULL_SIL{348, 418, 116, 46};   // the same gap on the right as above and below (item 296)
const Btn B_FULL_DIS{226, 418, 116, 46};   // boat alarm only
int alEmergIdx() { for (int i = 0; i < nAL; i++) if (AL[i].lvl == AL_EMERG && !alSilenced(AL[i])) return i; return -1; }
// the lane: the first alert that isn't taking the whole screen; -3 = the anchor being adjusted; -2 = green confirmation; -1 = nothing (page dots)
const Btn B_SP_MOVE{288, 420, 84, 42}, B_SP_KEEP{378, 420, 84, 42};
bool alSpotStrip(const Alert &a) { return page == P_ANCHOR && !strcmp(a.key, "local.ancspot"); }
bool alAnyAlarm() { for (int i = 0; i < nAL; i++) if (AL[i].lvl >= AL_ALARM) return true; return false; }
int alLaneIdx() {
  if ((adjOn || adjWait) && page == P_ANCHOR) return -3;   // the spot being adjusted (item 374); any alarm ends that first
  if (page == P_ANCHOR && spOn) {   // Move / Keep go before other advice here, never before an alarm
    int s = -1; for (int i = 0; i < nAL; i++) { if (AL[i].lvl >= AL_ALARM) { s = -1; break; } if (alSpotStrip(AL[i]) && !alSilenced(AL[i])) s = i; }
    if (s >= 0) return s;
  }
  for (int i = 0; i < nAL; i++) if (AL[i].lvl <= AL_WATCH ? !alSilenced(AL[i]) : alSilenced(AL[i])) return i;   // hidden watches: list only
  return alGreenOn() ? -2 : -1;
}
bool alLaneAllowed() { return !settingsModal() && page != P_SETTINGS && page != P_NOTIF && !bootHold; }   // NOTIFICATIONS lists them itself
bool alertsLaneActive() { return (!benchOn || shotAlerts) && alLaneAllowed() && (alLaneIdx() != -1 || alFullHere()); }   // full-screen alarm: its strip is in the lane
// an alarm owns the lane (or the whole screen): a confirmation must not take its place (item 189)
bool alertsLaneLoud() {
  if (alFullHere() || alertsBlocking()) return true;
  int li = alLaneIdx(); return li >= 0 && AL[li].lvl >= AL_ALARM;   // a silenced alarm's countdown
}
// a confirmation (toast) in the lane, same size and place as an alert, so nothing on the screen is covered
void toastDrawLane(const String &m) {
  cv->fillRect(0, LN_Y - 4, 480, 480 - (LN_Y - 4), C(themedPage() ? th().bg : BG));   // clear under the lane
  cv->fillRoundRect(LN_X, LN_Y, LN_W, LN_H, 12, C(BLU));
  txt(F_PRES, 0x06121f, 240, LN_Y + 34, fitText(F_PRES, m, LN_W - 24), 1);
}
bool alertsBlocking() { return !settingsModal() && !bootHold && (alListOpen || alSplitIdx() >= 0 || alEmergIdx() >= 0); }
// highest level of the alerts on one engine (side -1 port / +1 starboard), kind 0 = any (ENGINES screen)
int alertsFor(int side, int kind) {
  int l = 0; for (int i = 0; i < nAL; i++) if (AL[i].src == AS_SK && AL[i].side == side && (!kind || AL[i].kind == kind)) l = max(l, (int)AL[i].lvl);
  return l;
}
void alertsPoll() {
  if (millis() - alPollAt < 300) return;
  alPollAt = millis();
  alertsCollect();
  uint32_t h = 2166136261u;
  auto mixIn = [&](const char *s) { while (*s) { h ^= (uint8_t)*s++; h *= 16777619u; } };
  for (int i = 0; i < nAL; i++) { mixIn(AL[i].key); mixIn(AL[i].title); mixIn(AL[i].big); h ^= AL[i].lvl * 31 + (alSilenced(AL[i]) ? 7 : 0); h *= 16777619u; }
  bool listShown = alListOpen || (page == P_NOTIF && !settingsModal());   // over a screen, or the NOTIFICATIONS screen (item 208)
  h ^= alGreenOn() ? 0x55 : 0; h ^= alListOpen ? 0xAA00 : 0;
  if (listShown && alListTab == 1) { h ^= msgGen * 2654435761u; h *= 16777619u; }   // Today: new messages show at once
  // an alarm or emergency is never held back by a Settings dialog (item 189): the dialog steps aside, keeping what was
  // typed, and comes back on the same screen once the alarm is silenced or over (if that is within 5 minutes and no
  // other dialog was opened meanwhile). The busy dialog is left alone: it only shows while its own work runs.
  static int keptModal = M_NONE, keptPage = 0; static uint32_t keptAt = 0;
  bool loud = alSplitIdx() >= 0 || alEmergIdx() >= 0;
  if (loud && settingsModal() && modal != M_BUSY && !bootHold) {
    keptModal = modal; keptPage = page; keptAt = millis() | 1; modal = M_NONE;
    Serial.println("Alarm: Settings dialog put aside"); h ^= 0x4321;
  } else if (!loud && keptAt) {
    if (millis() - keptAt < 300000UL && !settingsModal()) { modal = keptModal; page = keptPage; Serial.println("Settings dialog back after the alarm"); h ^= 0x8765; }
    keptAt = 0;
  }
  // full-screen alarm: its own screen comes up (pop-ups and the ALERTS list close), whatever screen was showing
  int f = alFullIdx();
  if (f >= 0 && alFullPage(AL[f]) == P_ANCHOR) anchorPopClose();   // a question or pop-up never covers the alarm
  if (f >= 0 && !settingsModal() && !bootHold && page != alFullPage(AL[f])) {
    speedCancelConfirm(); alListOpen = false; page = alFullPage(AL[f]);
    Serial.printf("Alarm: %s screen\n", page == P_ANCHOR ? "ANCHOR" : "DEPTH"); h ^= 0x1234;
  }
  if (h != alSig) { alSig = h; render(); }
}

// ---------------------------------------------------------------- where an alert belongs
void alGoOwner(const Alert &a) {
  speedCancelConfirm(); alListOpen = false;
  int p = -1;
  if (a.src == AS_SK) {   // engine alerts: straight to that engine's detail page
    p = pageAllowed(P_ENGINES) ? P_ENGINES : pageAllowed(P_ENGROOM) ? P_ENGROOM : -1;
    if (p == P_ENGINES && a.side) engDetail = a.side < 0 ? 0 : 1;
  }
  else if (a.src == AS_ANCHOR || a.src == AS_BOAT) p = pageAllowed(P_ANCHOR) ? P_ANCHOR : -1;
  else if (a.src == AS_SHALLOW) p = pageAllowed(P_DEPTH) ? P_DEPTH : pageAllowed(P_COMBINED) ? P_COMBINED : -1;
  else if (a.src == AS_REEF) {
    if (!isInstrumentPage(page)) p = pageAllowed(P_WIND) ? P_WIND : pageAllowed(P_COMBINED) ? P_COMBINED : -1;
    reefOpenPopup();
  }
  if (p >= 0) page = p;
  render();
}

// ---------------------------------------------------------------- drawing helpers
void alRRect(int x, int y, int w, int h, int r, uint32_t col, int th) {   // outline, th px thick
  if (aaOn()) { aaRRect(x, y, w, h, r, C(col), th); return; }
  for (int i = 0; i < th; i++) cv->drawRoundRect(x + i, y + i, w - 2 * i, h - 2 * i, r - i, C(col));
}
void alDashedRR(int x, int y, int w, int h, int r, uint32_t col) {   // dashed outline, 2 px (forecast)
  if (aaOn()) aaCorners(x, y, w, h, r, C(col), 2);   // smooth solid corners; the dashes below are straight anyway
  for (int i = 0; i < 2; i++) {
    int X0 = x + i, Y0 = y + i, W = w - 2 * i, H = h - 2 * i, R = r - i;
    for (int s = X0 + R; s < X0 + W - R; s += 16) { int e = min(s + 9, X0 + W - R); cv->drawFastHLine(s, Y0, e - s, C(col)); cv->drawFastHLine(s, Y0 + H - 1, e - s, C(col)); }
    for (int s = Y0 + R; s < Y0 + H - R; s += 16) { int e = min(s + 9, Y0 + H - R); cv->drawFastVLine(X0, s, e - s, C(col)); cv->drawFastVLine(X0 + W - 1, s, e - s, C(col)); }
    for (int a = 0; a <= 90 && !aaOn(); a += 3) {   // solid corners
      float c = cosf(a * DEG_TO_RAD) * R, sn = sinf(a * DEG_TO_RAD) * R;
      cv->drawPixel(lroundf(X0 + R - c), lroundf(Y0 + R - sn), C(col)); cv->drawPixel(lroundf(X0 + W - 1 - R + c), lroundf(Y0 + R - sn), C(col));
      cv->drawPixel(lroundf(X0 + R - c), lroundf(Y0 + H - 1 - R + sn), C(col)); cv->drawPixel(lroundf(X0 + W - 1 - R + c), lroundf(Y0 + H - 1 - R + sn), C(col));
    }
  }
}
void alChevron(int x, int y, uint32_t col) { tline(x - 5, y - 8, x + 2, y, 3, col); tline(x + 2, y, x - 5, y + 8, 3, col); }
void alWarnIcon(int cx, int cy, uint32_t col, uint32_t ink) {
  tri(cx, cy - 13, cx - 13, cy + 11, cx + 13, cy + 11, col);
  cv->fillRect(cx - 1, cy - 4, 3, 9, C(ink)); cv->fillRect(cx - 1, cy + 7, 3, 3, C(ink));
}
// split a line into two at a space so each fits maxw (second line cut with ... if needed)
void alWrap2(const uint8_t *f, const String &s, int maxw, String &l1, String &l2) {
  l1 = s; l2 = "";
  if (textW(f, s) <= maxw) return;
  int best = -1; for (int i = 0; i < (int)s.length(); i++) if (s[i] == ' ' && textW(f, s.substring(0, i)) <= maxw) best = i;
  if (best < 0) { l1 = fitText(f, s, maxw); return; }
  l1 = s.substring(0, best); l2 = fitText(f, s.substring(best + 1), maxw);
}
// one line in maxw px: the normal font, else the smaller one, and only then cut (2 Dec 2026: no more "4...." titles)
void alLine(const uint8_t *big, const uint8_t *small, uint32_t col, int x, int y, const String &s, int maxw) {
  if (textW(big, s) <= maxw) txt(big, col, x, y, s);
  else txt(small, col, x, y, textW(small, s) <= maxw ? s : fitText(small, s, maxw));
}
const Btn B_LN_BADGE{388, 425, 66, 32};
Btn alLaneDoneBtn(bool badge) { return Btn{badge ? 300 : 378, 422, 82, 38}; }

// ---------------------------------------------------------------- the lane
// the full-screen alarm's strip, in the lane: what + how long (line 1), the trend (line 2), Silence on the right
void alDrawFullStrip(const Alert &a) {
  cv->fillRoundRect(LN_X, LN_Y, LN_W, LN_H, 12, C(blinkOn() ? A_RED_BG : A_RED_BG2)); alRRect(LN_X, LN_Y, LN_W, LN_H, 12, A_RED, 2);
  String l1, l2; uint32_t since = millis() - a.since;
  if (!strcmp(a.key, "local.anchorgps")) {
    l1 = a.detail[0] ? String(a.detail) : String("No position"); l2 = "Watch the anchor by eye";
    int c = l1.indexOf(','); if (c > 0) { l2 = l1.substring(c + 2); l1 = l1.substring(0, c); }   // "no position for 26 s" / "drag alarm blind"
    l1.setCharAt(0, toupper(l1[0]));
  } else if (a.src == AS_ANCHOR) {
    l1 = "Outside " + radTxt(cfg.aRad) + " " + huName() + " circle \xC2\xB7 " + mmss(since);
    l2 = ax.note == 6 && axOk(20000) ? "Toward a boat, " + radTxt(ax.noteGap) + " " + huName() + " " + dir8(ax.noteBrg) : anchorDriftTxt();
  } else if (a.src == AS_BOAT) {
    l1 = (ax.alMin <= 0 ? "Boat inside limit, " : "Boat closing from ") + dir8(ax.alBrg) + " \xC2\xB7 " + mmss(since);
    l2 = ax.alMin <= 0 ? String("Dismiss: until 10 m closer") : "Here in about " + String(ax.alMin) + " min";
  } else {   // shallow
    l1 = "Below " + depthTxt(cfg.shallow) + " " + huName() + " limit \xC2\xB7 " + mmss(since);
    l2 = depthRateTxt();
    if (shLost()) { l1 = a.title; l2 = "Alarm at " + depthTxt(cfg.shallow) + " " + huName() + " \xC2\xB7 " + mmss(since); }
  }
  int tw = a.src == AS_BOAT ? 186 : 310;   // the boat alarm has Dismiss too
  txt(F_SUB, 0xffffff, 26, 437, fitText(F_SUB, l1, tw));
  txt(F_SUB, A_RED_P, 26, 460, fitText(F_SUB, l2, tw));
  if (a.src == AS_BOAT) { alRRect(B_FULL_DIS.x, B_FULL_DIS.y, B_FULL_DIS.w, B_FULL_DIS.h, 8, A_RED_L, 2); txt(F_PRES, 0xffffff, B_FULL_DIS.x + B_FULL_DIS.w / 2, B_FULL_DIS.y + 31, "Dismiss", 1); }
  alRRect(B_FULL_SIL.x, B_FULL_SIL.y, B_FULL_SIL.w, B_FULL_SIL.h, 8, 0xffffff, 2);
  txt(F_PRES, 0xffffff, B_FULL_SIL.x + B_FULL_SIL.w / 2, B_FULL_SIL.y + 31, "Silence", 1);
}
// frame round the whole screen: blinking while it sounds, steady and thin once silenced
void alDrawFrame(bool loud) {
  int th_ = loud ? 8 : 4; uint32_t c = loud ? (blinkOn() ? A_RED : 0x7a1a1a) : A_RED;
  for (int i = 0; i < th_; i++) cv->drawRect(i, i, 480 - 2 * i, 480 - 2 * i, C(c));
}
// the red label top left, over the screen's title
void alDrawFullLabel(const Alert &a, int others) {
  String s = !strcmp(a.key, "local.anchorgps") ? String("NO GPS") : a.src == AS_ANCHOR ? "DRAGGING " + String(a.big) : a.src == AS_BOAT ? "BOAT " + String(a.big) : shLost() ? String("DEPTH LOST") : "SHALLOW " + String(a.big);
  int w = max(textW(F_PRES, s) + 36, textW(F_ITXT, page == P_ANCHOR ? "ANCHOR" : "DEPTH (ft)") + 8);   // covers the title
  cv->fillRoundRect(12, 8, w + 4, 46, 23, C(A_RED));   // covers the title; no clearing round it: a wind label next to it stays whole
  txt(F_PRES, 0xffffff, 14 + w / 2, 40, s, 1);
  if (others > 0) txt(F_ILAB, A_RED_T, 14 + w + 12, 40, "+" + String(others) + (others > 1 ? " alarms" : " alarm"));
}
void drawSpotBtns() {   // Move / Keep
  cv->fillRoundRect(B_SP_MOVE.x, B_SP_MOVE.y, B_SP_MOVE.w, B_SP_MOVE.h, 9, C(SPOT_C)); txt(F_PRES, 0x160d2b, B_SP_MOVE.x + B_SP_MOVE.w / 2, B_SP_MOVE.y + 29, "Move", 1);
  alRRect(B_SP_KEEP.x, B_SP_KEEP.y, B_SP_KEEP.w, B_SP_KEEP.h, 9, SPOT_C, 2); txt(F_PRES, 0xffffff, B_SP_KEEP.x + B_SP_KEEP.w / 2, B_SP_KEEP.y + 29, "Keep", 1);
}
void drawAdjStrip() {
  if (adjWait) {
    cv->fillRoundRect(LN_X, LN_Y, LN_W, LN_H, 12, C(0x241a3d)); alRRect(LN_X, LN_Y, LN_W, LN_H, 12, SPOT_C, 2);
    txt(F_PRES, 0xffffff, 240, 448, "Finding the anchor...", 1); return;
  }
  int o = adjOut(); const uint32_t amb = 0xffb020; String d = radTxt(adjDist()) + " " + huName() + " from the mark";
  String t = d; if (o == 2) t = "Boat is outside"; else if (o) t = "Track goes outside"; else if (!adjHand) t = adjKind ? String("Drag it: ") + d : String("Drag the anchor");
  cv->fillRoundRect(LN_X, LN_Y, LN_W, LN_H, 12, C(0x241a3d)); alRRect(LN_X, LN_Y, LN_W, LN_H, 12, SPOT_C, 2);
  txt(F_PRES, 0xffffff, 28, 438, adjHand ? "Moved by hand" : adjKind == 3 ? "Good fit" : adjKind == 2 ? "Best guess" : adjKind == 1 ? "Rough guess" : "Place it yourself");
  txt(F_SUB, o ? amb : 0xd9c8ff, 28, 460, fitText(F_SUB, t, 256));
  drawSpotBtns();
}
bool alertsDrawLane() {
  if (benchOn && !shotAlerts) return false;
  if (!alLaneAllowed()) return false;
  if (alFullHere()) { cv->fillRect(0, LN_Y - 4, 480, 480 - (LN_Y - 4), C(themedPage() ? th().bg : BG)); alDrawFullStrip(AL[alFullIdx()]); return true; }
  int li = alLaneIdx(); if (li == -1) return false;
  cv->fillRect(0, LN_Y - 4, 480, 480 - (LN_Y - 4), C(themedPage() ? th().bg : BG));   // clear under the lane
  if (li == -3) { drawAdjStrip(); return true; }
  if (li == -2) {   // cleared: green confirmation
    cv->fillRoundRect(LN_X, LN_Y, LN_W, LN_H, 12, C(A_GRN_BG)); alRRect(LN_X, LN_Y, LN_W, LN_H, 12, A_GRN, 2);
    tline(36, 441, 46, 451, 4, A_GRN); tline(46, 451, 64, 431, 4, A_GRN);
    alLine(F_ROW, F_SUB, A_GRN_T, 80, 448, alGreen, 376);
    return true;
  }
  const Alert &a = AL[li];
  int others = nAL - 1; bool badge = others > 0;
  if (alSpotStrip(a)) {   // answered here, where the suggested circle shows
    cv->fillRoundRect(LN_X, LN_Y, LN_W, LN_H, 12, C(0x241a3d)); alRRect(LN_X, LN_Y, LN_W, LN_H, 12, SPOT_C, 2);
    txt(F_PRES, 0xffffff, 28, 438, "Adjust anchor location"); txt(F_SUB, 0xd9c8ff, 28, 460, String(a.detail) + (badge ? " \xC2\xB7 +" + String(others) + " more" : String("")));
    drawSpotBtns();
    return true;
  }
  bool anyAlarm = false; for (int i = 0; i < nAL; i++) if (i != li && AL[i].lvl >= AL_ALARM) anyAlarm = true;
  bool sil = a.lvl >= AL_ALARM;   // only a silenced alarm reaches the lane
  int maxw = badge ? 290 : 360;
  if (sil) {
    alRRect(LN_X, LN_Y, LN_W, LN_H, 12, A_RED, 2);
    String who = a.src == AS_REEF ? (String(SAIL_NAME[reefAdv]) + " advised") : String(a.title), left = mmss(alSilenceLeft(a));
    int w = badge ? 350 : 420;
    String t = who + " \xC2\xB7 silenced \xC2\xB7 back in " + left;
    if (textW(F_PRES, t) > w) t = who + " \xC2\xB7 silenced " + left;
    if (textW(F_PRES, t) <= w) txt(F_PRES, A_RED_T, 30, 448, t);
    else if (textW(F_SUB, t) <= w) txt(F_SUB, A_RED_T, 30, 448, t);   // smaller before cutting
    else txt(F_SUB, A_RED_T, 30, 448, fitText(F_SUB, who, w - textW(F_SUB, " \xC2\xB7 silenced " + left)) + " \xC2\xB7 silenced " + left);   // keep the countdown
  } else if (a.lvl == AL_FORECAST) {
    alDashedRR(LN_X, LN_Y, LN_W, LN_H, 12, A_AMB);
    alLine(F_ROW, F_SUB, A_AMB_T, 32, 448, a.title, maxw + 40);
    if (!badge) alChevron(446, 441, A_AMB_T);
  } else {   // watch
    cv->fillRoundRect(LN_X, LN_Y, LN_W, LN_H, 12, C(A_AMB_BG)); alRRect(LN_X, LN_Y, LN_W, LN_H, 12, A_AMB, 2);
    if (a.src == AS_REEF) {
      cv->fillRoundRect(20, 418, 46, 46, 8, C(0xf7f3e8)); sailIcon(43, 441, 40, reefAdv, false);
      alLine(F_ROW, F_SUB, A_AMB_T, 78, 439, a.title, badge ? 210 : 290);
      txt(F_ILAB, A_AMB_D, 78, 460, fitText(F_ILAB, a.detail, badge ? 210 : 290));
      Btn d = alLaneDoneBtn(badge);
      cv->fillRoundRect(d.x, d.y, d.w, d.h, 8, C(0x5a3d08)); txt(F_PRES, 0xfff6e0, d.x + d.w / 2, d.y + 26, "Done", 1);
    } else {
      alWarnIcon(48, 442, A_AMB, A_AMB_BG);
      alLine(F_ROW, F_SUB, A_AMB_T, 74, 448, a.title, maxw);
      if (!badge) alChevron(446, 441, A_AMB_T);
    }
  }
  if (badge) {
    cv->fillRoundRect(B_LN_BADGE.x, B_LN_BADGE.y, B_LN_BADGE.w, B_LN_BADGE.h, 16, C(anyAlarm ? A_RED : A_AMB));
    txt(F_ROW, anyAlarm ? 0xffffff : A_AMB_BG, B_LN_BADGE.x + B_LN_BADGE.w / 2, B_LN_BADGE.y + 23, "+" + String(others), 1);
  }
  return true;
}
bool alertsLaneTap(int x, int y) {
  if (!alLaneAllowed() || y < LN_Y - 4) return false;
  int li = alLaneIdx(); if (li == -1) return false;
  if (li == -3) { if (B_SP_MOVE.hit(x, y)) adjAnswer(true); else if (B_SP_KEEP.hit(x, y)) adjAnswer(false); return true; }
  if (li == -2) return true;   // green: nothing to open
  const Alert &a = AL[li]; bool badge = nAL > 1;
  if (alSpotStrip(a)) { if (B_SP_MOVE.hit(x, y)) spotAnswer(true); else if (B_SP_KEEP.hit(x, y)) spotAnswer(false); return true; }
  if (badge && B_LN_BADGE.hit(x, y + 0)) { alListOpen = true; render(); return true; }
  if (a.src == AS_REEF && a.lvl == AL_WATCH && alLaneDoneBtn(badge).hit(x, y)) {
    reefDone(); alGreenSet(String("Sail plan saved: ") + SAIL_NAME[cfg.sail] + " \xC2\xB7 genoa " + GENOA_TXT[cfg.sail]); render(); return true;
  }
  alGoOwner(a); return true;
}
// swipe sideways over the lane or an ALERTS row: hide a watch / forecast (as "Hide"), clear the green confirmation.
// A silenced alarm stays (it comes back while the cause is there); the swipe then only says so. sx, sy = start point.
bool alertsSwipe(int sx, int sy) {
  if (settingsModal() || bootHold) return false;
  if (alSplitIdx() >= 0 || alEmergIdx() >= 0) return true;   // a sounding alarm on screen: only its buttons
  if (alListOpen) {
    for (int i = 0; i < min(nAL, 4); i++) if (alRow(i).hit(sx, sy)) {
      Alert a = AL[i];
      if (a.lvl <= AL_WATCH && a.src != AS_LINK && !alSilenced(a)) { alHide(a); alertsCollect(); render(); }
      else if (a.lvl >= AL_ALARM) toast("Alarm stays: use Silence");
    }
    return true;   // no page change under the list
  }
  if (page == P_NOTIF && alListTab == 0) {   // the NOTIFICATIONS screen: swipe a Now row to hide it, elsewhere change screen
    for (int i = 0; i < min(nAL, 4); i++) if (alRow(i).hit(sx, sy)) {
      Alert a = AL[i];
      if (a.lvl <= AL_WATCH && a.src != AS_LINK && !alSilenced(a)) { alHide(a); alertsCollect(); render(); }
      else if (a.lvl >= AL_ALARM) toast("Alarm stays: use Silence");
      return true;
    }
    return false;
  }
  if (!alertsLaneActive() || sy < LN_Y - 4) return false;
  int li = alLaneIdx();
  if (li == -3) return true;
  if (li == -2) { alGreenUntil = 0; render(); return true; }
  const Alert &a = AL[li];
  if (a.src == AS_LINK) toast("Goes when the Pi is back");
  else if (a.lvl <= AL_WATCH) { Alert c = a; alHide(c); alertsCollect(); render(); }
  else toast("Alarm stays: use Silence");
  return true;
}
// hold the lane: the ALERTS list, also with a single alert
bool alertsLaneHold(int x, int y) {
  if (!alertsLaneActive() || y < LN_Y - 4) return false;
  alListOpen = true; render(); return true;
}

// ---------------------------------------------------------------- split-screen alarm: the other half
void alCtxWind(int cx) {
  txt(F_PRES, MUT, cx, 56, "WIND", 1);
  ringW(cx, 225, 88, 2, C(0x2a343b));
  if (inst.awa.ok()) { ringArrow(cx, 225, 88, inst.awa.v, BLU, true, nullptr, BG); arrowLetter(cx, 225, 88, inst.awa.v, "A", BG); }
  txt(F_BIG, TXT, cx, 240, inst.aws.ok() ? String((int)lroundf(inst.aws.v)) : String("--"), 1);
  txt(F_SUB, MUT, cx, 268, "kts apparent", 1);
  txt(F_SUB, SUBT, cx, 360, String("Sail plan set: ") + SAIL_NAME[cfg.sail], 1);
}
void alCtxAnchor(int cx) {
  txt(F_PRES, MUT, cx, 56, "ANCHOR", 1);
  for (int a = 0; a < 360; a += 12) { float x0, y0, x1, y1; polarPt(cx, 230, a, 80, x0, y0); polarPt(cx, 230, a + 6, 80, x1, y1); tline(x0, y0, x1, y1, 3, 0x35c6c0); }
  cv->fillCircle(cx, 230, 6, C(0x35c6c0));
  if (!isnan(anDist) && !isnan(anBrg)) {   // the boat: from the anchor, opposite the bearing boat -> anchor
    float r = min(105.0f, anDist / max(cfg.aRad, 1.0f) * 80), bx, by; polarPt(cx, 230, anBrg + 180, r, bx, by);
    tline(cx, 230, bx, by, 2, 0x3a454d); cv->fillCircle(lroundf(bx), lroundf(by), 10, C(0xff6b6b));
  }
  txt(F_SUB, SUBT, cx, 370, isnan(anDist) ? String("No GPS") : radTxt(anDist) + " " + huName() + " from anchor", 1);
}
void alCtxDepth(int cx) {   // red while the shallow alarm is on; no depth any more: the last one, and that it is old
  bool lost = shLost();
  txt(F_PRES, shOn ? A_RED_T : MUT, cx, 56, lost ? "DEPTH LOST" : shOn ? "SHALLOW" : "DEPTH", 1);
  if (shOn) alRRect(cx - 104, 150, 208, 180, 14, A_RED, 3);
  txt(F_BIG, shOn ? A_RED_T : TXT, cx, 240, lost ? depthTxt(shLast) : inst.depth.ok() ? depthTxt(inst.depth.v) : String("--"), 1);
  txt(F_SUB, shOn ? A_RED_T : MUT, cx, 272, lost ? String(huName()) + ", last reading" : String(huName()) + " below keel", 1);
  if (shOn) txt(F_SUB, MUT, cx, 306, "Alarm at " + depthTxt(cfg.shallow) + " " + huName(), 1);
}
void alDrawSplit(const Alert &a, int others) {
  bool left = a.side < 0; int px = left ? 0 : 240, cx = left ? 360 : 120;
  cv->fillRect(left ? 240 : 0, 0, 240, 480, C(BG));
  if (shOn) alCtxDepth(cx);   // another alarm on top of a shallow alarm: the depth stays in sight (item 389)
  else if (a.src == AS_SK && a.side) engMini(a.side < 0 ? 1 : 0, cx, 230);   // the other engine
  else if (a.src == AS_REEF) alCtxWind(cx);
  else if (a.src == AS_ANCHOR) alCtxAnchor(cx);
  else if (a.src == AS_SHALLOW) alCtxDepth(cx);
  else if (cfg.anchorOn) alCtxAnchor(cx);   // e.g. the Pi's anchor alarm stopped: how the boat lies (30 Dec 2026)
  else txt(F_PRES, MUT, cx, 56, "ALARM", 1);
  cv->fillRect(px, 0, 240, 480, C(blinkOn() ? A_RED_BG : A_RED_BG2));
  int x = px + 22;
  String hdr = a.src == AS_REEF ? "REEF" : a.src == AS_BOAT ? "OTHER BOAT" : a.src == AS_ANCHOR ? "ANCHOR" : a.src == AS_SHALLOW ? "DEPTH" :
               a.side ? String(a.side < 0 ? "PORT" : "STBD") + " ENGINE" : String("ALARM");
  if (a.emu) hdr += " \xC2\xB7 SIM";
  txt(F_PRES, A_RED_L, x, 50, hdr);
  if (others > 0) txt(F_ILAB, A_RED_L, px + 228, 50, "+" + String(others) + (others > 1 ? " alarms" : " alarm"), 2);
  // the cause: two lines above a big number; without one there is room for four (30 Dec 2026: "The anchor alarm serv...")
  String rest = a.cause[0] ? a.cause : a.title; int cy = 98, most = a.big[0] || a.src == AS_REEF ? 2 : 4;
  for (int i = 0; i < most && rest.length(); i++, cy += 30) {
    int b = -1;   // last space that still fits; the last line takes all that is left, cut if it must
    if (i < most - 1 && textW(F_TITLE, rest) > 200) for (int k = 0; k < (int)rest.length(); k++) if (rest[k] == ' ' && textW(F_TITLE, rest.substring(0, k)) <= 200) b = k;
    txt(F_TITLE, 0xffffff, x, cy, fitText(F_TITLE, b > 0 ? rest.substring(0, b) : rest, 200)); rest = b > 0 ? rest.substring(b + 1) : String("");
  }
  if (a.src == AS_REEF) {
    cv->fillRoundRect(x, 148, 96, 104, 12, C(0xf7f3e8)); sailIcon(x + 48, 200, 84, reefAdv, false);
    txt(F_SUB, A_RED_P, x + 110, 182, String("genoa ") + GENOA_TXT[reefAdv]);
    int st = reefAdv - cfg.sail; txt(F_SUB, A_RED_P, x + 110, 206, String(st) + (st == 1 ? " step" : " steps"));
    txt(F_SUB, A_RED_P, x + 110, 230, "behind");
    txt(F_SUB, A_RED_L, x, 280, fitText(F_SUB, a.detail, 200));
    cv->fillRoundRect(x, 318, 196, 50, 8, C(0x8a2a2a)); txt(F_PRES, 0xffffff, x + 98, 350, "Done, reefed", 1);
  } else {
    if (a.big[0]) { const uint8_t *bf = textW(F_BIG, a.big) <= 200 ? F_BIG : textW(F_VAL, a.big) <= 200 ? F_VAL : F_TITLE; txt(bf, A_RED_P, x, 206, a.big); }
    String d1, d2; alWrap2(F_SUB, a.detail, 200, d1, d2);   // two lines rather than "in ..."
    int dy = !a.big[0] ? cy + 10 : d2.length() ? 234 : 238;
    txt(F_SUB, A_RED_L, x, dy, d1); if (d2.length()) txt(F_SUB, A_RED_L, x, dy + 22, d2);
    // advice lines (act1 / act2, e.g. "Check position / Start engine if needed") no longer drawn: too much text
    // (item 68, 9 Dec 2026); the alerts still carry them
  }
  if (a.src == AS_BOAT) {   // Silence and Dismiss side by side
    alRRect(x, 400, 96, 50, 8, A_RED_L, 2); txt(F_PRES, 0xffffff, x + 48, 432, "Silence", 1);
    alRRect(x + 102, 400, 96, 50, 8, A_RED_L, 2); txt(F_PRES, 0xffffff, x + 150, 432, "Dismiss", 1);
  } else { alRRect(x, 400, 130, 50, 8, A_RED_L, 2); txt(F_PRES, 0xffffff, x + 65, 432, "Silence", 1); }
}
// Dismiss a boat alarm: the Pi ends it, and it comes back only if that boat gets 10 m closer. Quiet here until the Pi answers;
// no shared Silence, so a drag alarm in the next minutes still sounds
void alDismissBoat() { anMuteUntil = (millis() + 10000) | 1; syncSendDismiss(); }
void alDrawEmergency(const Alert &a) {
  cv->fillScreen(C(blinkOn() ? 0x7a1010 : 0x8a1414));
  alRRect(6, 6, 468, 468, 12, 0xffffff, 3);
  txt(F_PRES, A_RED_P, 240, 64, a.emu ? "EMERGENCY \xC2\xB7 SIM" : "EMERGENCY", 1);
  String c1, c2; alWrap2(F_TITLE, a.cause[0] ? a.cause : a.title, 420, c1, c2);
  txt(F_TITLE, 0xffffff, 240, 126, c1, 1); if (c2.length()) txt(F_TITLE, 0xffffff, 240, 156, c2, 1);
  if (a.big[0]) txt(F_BIG, 0xffffff, 240, 290, a.big, 1);
  txt(F_SUB, A_RED_P, 240, 326, fitText(F_SUB, a.detail, 420), 1);
  if (shOn) txt(F_TITLE, 0xffffff, 240, 368, (shLost() ? "Depth lost, last " : "Shallow ") + depthTxt(shLast) + " " + huName(), 1);   // item 389
  alRRect(120, 390, 240, 56, 10, 0xffffff, 2); txt(F_PRES, 0xffffff, 240, 425, "Hold to silence", 1);
}
// ---------------------------------------------------------------- ALERTS list
Btn alRow(int i) { return Btn{16, 112 + i * 70, 448, 62}; }   // below the NOTIFICATIONS tabs (item 191)
// NOTIFICATIONS view tabs and Today buttons (item 191, draft)
const Btn B_TAB_NOW{16, 62, 88, 38}, B_TAB_DAY{110, 62, 100, 38}, B_MSG_FLT{216, 62, 90, 38}, B_MSG_NEW{312, 62, 74, 38}, B_MSG_OLD{392, 62, 72, 38};
int msgCount() { if (!msgAlertsOnly) return nMsg; int n = 0; for (int i = 0; i < nMsg; i++) if (msgAt(i).lvl) n++; return n; }
const Msg *msgNth(int k) {   // k-th newest, after the All / Alerts filter
  for (int i = 0; i < nMsg; i++) { if (msgAlertsOnly && !msgAt(i).lvl) continue; if (!k--) return &msgAt(i); }
  return nullptr;
}
void alDrawToday() {
  int n = msgCount(), rows = msgRows(); msgFirst = constrain(msgFirst, 0, max(0, ((n - 1) / rows) * rows));
  button(B_MSG_FLT, msgAlertsOnly ? "Alerts" : "All", false);
  button(B_MSG_NEW, "Newer", false); button(B_MSG_OLD, "Older", false);
  if (!n) { txt(F_ROW, MUT, 240, 180, msgAlertsOnly ? "No alerts yet" : "No notifications yet", 1); return; }
  for (int r = 0; r < rows; r++) {
    const Msg *m = msgNth(msgFirst + r); if (!m) break;
    int y = 112 + r * 34;
    char hb[6] = "--:--"; if (m->t > 1700000000) { struct tm lt; localtime_r(&m->t, &lt); strftime(hb, 6, "%H:%M", &lt); }
    cv->fillRect(16, y + 5, 5, 24, C(msgCol(m->lvl)));
    txt(F_SUB, MUT, 30, y + 24, hb);
    txt(F_SUB, m->lvl ? TXT : SUBT, 96, y + 24, fitText(F_SUB, m->text, 368));
  }
  txt(F_SUB, MUT, 240, rows < MSG_ROWS ? 440 : 472, String(msgFirst + 1) + "-" + String(min(n, msgFirst + rows)) + " of " + String(n), 1);   // above the page dots on the screen
}
Btn alRowBtn(int i) { Btn r = alRow(i); return Btn{r.x + r.w - 108, r.y + 11, 98, 40}; }
// the row's button: Silence for a sounding alarm, Hide (10 min) for a watch or forecast; none once done or for the Pi link
const char *alRowAct(const Alert &a) {
  if (alSilenced(a) || a.src == AS_LINK) return nullptr;
  return a.lvl >= AL_ALARM ? "Silence" : "Hide";
}
void alDrawList(bool asPage) {   // asPage: the NOTIFICATIONS screen (item 208): no Back, swipe sideways as on any screen
  cv->fillScreen(C(BG));
  txt(F_TITLE, MUT, 16, 34, "NOTIFICATIONS"); if (!asPage) button(B_RIGHT, "Back", false);
  button(B_TAB_NOW, "Now " + String(nAL), alListTab == 0); button(B_TAB_DAY, "Today", alListTab == 1);
  if (alListTab == 1) { alDrawToday(); return; }
  int n = min(nAL, 4);
  if (!n) txt(F_ROW, MUT, 240, 180, "No active alerts", 1);
  for (int i = 0; i < n; i++) {
    const Alert &a = AL[i]; Btn r = alRow(i); bool sil = alSilenced(a);
    uint32_t col = a.lvl >= AL_ALARM ? A_RED : A_AMB;
    cv->fillRoundRect(r.x, r.y, r.w, r.h, 10, C(a.lvl >= AL_ALARM ? 0x1a1416 : 0x1d1a12));
    if (a.lvl == AL_FORECAST) alDashedRR(r.x, r.y, r.w, r.h, 10, col); else alRRect(r.x, r.y, r.w, r.h, 10, col, 1);
    cv->fillRect(r.x, r.y + 4, 6, r.h - 8, C(col));
    const char *act = alRowAct(a); int tw = act ? 300 : 410;
    alLine(F_ROW, F_SUB, TXT, r.x + 22, r.y + 27, a.title, tw);
    String s = msgLvlWord(a.lvl);   // emergency / alarm / warning / advice (item 190)
    if (sil) s += String(a.lvl >= AL_ALARM ? " \xC2\xB7 silenced" : " \xC2\xB7 hidden") + " \xC2\xB7 back in " + mmss(alSilenceLeft(a));
    s += " \xC2\xB7 " + String((millis() - a.since) / 60000) + " min";
    if (a.emu) s += " \xC2\xB7 SIM";
    txt(F_SUB, SUBT, r.x + 22, r.y + 51, fitText(F_SUB, s, tw));
    if (act) { Btn b = alRowBtn(i); alRRect(b.x, b.y, b.w, b.h, 8, col, 1); txt(F_PRES, TXT, b.x + b.w / 2, b.y + 27, act, 1); }
  }
  if (nAL > 4) txt(F_SUB, MUT, 240, 112 + 4 * 70 + 10, "+" + String(nAL - 4) + " more \xC2\xB7 all of them under Today", 1);
  else txt(F_SUB, MUT, 240, 112 + max(n, 1) * 70 + 30, "Earlier notifications: Today", 1);   // was "EARLIER TODAY" (4 lines)
}

// ---------------------------------------------------------------- overlay + its taps
void alertsDrawOverlay() {
  if (settingsModal() || bootHold) return;
  int e = alEmergIdx(); if (e >= 0) { alDrawEmergency(AL[e]); return; }
  int s = alSplitIdx();
  if (s >= 0) {
    int others = 0; for (int i = 0; i < nAL; i++) if (i != s && AL[i].lvl >= AL_ALARM && !alSilenced(AL[i])) others++;
    if (alFullHere()) { alDrawFrame(true); alDrawFullLabel(AL[s], others); return; }   // items 78 / 79
    alDrawSplit(AL[s], others); return;
  }
  if (alListOpen) { alDrawList(false); return; }
  // a silenced anchor / shallow alarm on its own screen: steady thin frame (the lane shows the countdown)
  for (int i = 0; i < nAL; i++) {
    const Alert &a = AL[i];
    if (a.lvl < AL_ALARM || !alSilenced(a)) continue;
    if (((a.src == AS_ANCHOR || a.src == AS_BOAT) && page == P_ANCHOR) || (a.src == AS_SHALLOW && page == P_DEPTH)) { alDrawFrame(false); break; }
  }
}
void alertsOverlayTap(int x, int y) {
  if (alEmergIdx() >= 0) return;   // hold to silence
  int s = alSplitIdx();
  if (s >= 0 && alFullHere()) {   // full-screen alarm: only Silence (the screen underneath stays as it is)
    if (B_FULL_SIL.hit(x, y)) { Alert a = AL[s]; alSilence(a); alertsCollect(); render(); }
    else if (AL[s].src == AS_BOAT && B_FULL_DIS.hit(x, y)) { alDismissBoat(); alertsCollect(); render(); }
    return;
  }
  if (s >= 0) {
    Alert a = AL[s]; int px = a.side < 0 ? 0 : 240, bx = px + 22;
    if (x < px || x >= px + 240) return;   // the other half: nothing
    if (a.src == AS_BOAT && Btn{bx + 102, 400, 96, 50}.hit(x, y)) { alDismissBoat(); alertsCollect(); render(); return; }
    if (Btn{bx, 400, a.src == AS_BOAT ? 96 : 130, 50}.hit(x, y)) { alSilence(a); alertsCollect(); render(); return; }
    if (a.src == AS_REEF && Btn{bx, 318, 196, 50}.hit(x, y)) {
      reefDone(); alGreenSet(String("Sail plan saved: ") + SAIL_NAME[cfg.sail] + " \xC2\xB7 genoa " + GENOA_TXT[cfg.sail]);
      alertsCollect(); render(); return;
    }
    alSilence(a); alertsCollect(); alGoOwner(a); return;   // the rest of the red half: go and look
  }
  if (alListOpen) alListTap(x, y, false);
}
// NOTIFICATIONS taps, over a screen (Back) or as its own screen (item 208)
void alListTap(int x, int y, bool asPage) {
  if (!asPage && B_RIGHT.hit(x, y)) { alListOpen = false; render(); return; }
  if (B_TAB_NOW.hit(x, y)) { alListTab = 0; render(); return; }
  if (B_TAB_DAY.hit(x, y)) { alListTab = 1; msgFirst = 0; render(); return; }
  if (alListTab == 1) {   // Today: filter and paging
    int rows = msgRows();
    if (B_MSG_FLT.hit(x, y)) { msgAlertsOnly = !msgAlertsOnly; msgFirst = 0; }
    else if (B_MSG_NEW.hit(x, y)) msgFirst = max(0, msgFirst - rows);
    else if (B_MSG_OLD.hit(x, y)) { if (msgFirst + rows < msgCount()) msgFirst += rows; }
    else return;
    render(); return;
  }
  for (int i = 0; i < min(nAL, 4); i++) {
    Alert a = AL[i];
    if (alRowAct(a) && alRowBtn(i).hit(x, y)) { if (a.lvl >= AL_ALARM) alSilence(a); else alHide(a); alertsCollect(); render(); return; }
    if (alRow(i).hit(x, y)) { alListOpen = false; alGoOwner(a); return; }
  }
}
void alDrawPage() { alDrawList(true); }
// swipe up on any screen (item 208): NOTIFICATIONS over it, Now when something is active, else Today; Back returns
void alListOpenFromSwipe() { alListOpen = true; alListTab = nAL ? 0 : 1; msgFirst = 0; render(); }
// the NOTIFICATIONS screen redraws each second while Now shows (minutes, countdowns); Today redraws when a line comes
bool alPageLive() { return page == P_NOTIF && !alListOpen && alListTab == 0 && nAL > 0; }
void alertsOverlayHold(int x, int y) {
  int e = alEmergIdx(); if (e >= 0) { alSilence(AL[e]); alertsCollect(); render(); }
}

// /notifications (items 191, 195): the NOTIFICATIONS log as JSON for the laptop, newest first; login as for the screen mirror
void handleNotifications() {
  if (!web.authenticate("fairseas", otaPw.c_str())) { web.requestAuthentication(); return; }
  JsonDocument d(&psAlloc);
  JsonArray now = d["now"].to<JsonArray>();
  for (int i = 0; i < nAL; i++) {
    JsonObject o = now.add<JsonObject>(); o["level"] = msgLvlWord(AL[i].lvl); o["title"] = AL[i].title;
    o["silenced"] = alSilenced(AL[i]); o["minutes"] = (millis() - AL[i].since) / 60000; if (AL[i].emu) o["sim"] = true;
  }
  JsonArray all = d["today"].to<JsonArray>();
  for (int i = 0; i < nMsg; i++) {
    const Msg &m = msgAt(i); JsonObject o = all.add<JsonObject>();
    char tb[20] = ""; if (m.t > 1700000000) { struct tm lt; localtime_r(&m.t, &lt); strftime(tb, sizeof tb, "%Y-%m-%dT%H:%M:%S", &lt); }
    o["time"] = tb; o["level"] = msgLvlWord(m.lvl); o["text"] = m.text;
  }
  d["sk_notes_dropped"] = skNoteDropped;
  String s; serializeJson(d, s);
  web.sendHeader("Cache-Control", "no-store"); web.send(200, "application/json", s);
}
