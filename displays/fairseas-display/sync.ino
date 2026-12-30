// ---------------------------------------------------------------- Sync between displays on the boat
// Settings that must match on every display travel as a UDP broadcast on port 1458:
//   $PFSSY,<from>,<seq>,<sail 0-5>,<reef alarm 0/1>,<reef mute seconds left>,<shallow alarm 0/1>,<shallow cm>,
//          <anchor 0/1>,<anchor lat x1e7>,<anchor lon x1e7>,<radius m>,<rode m>,<drop heading x10 | -1>,<rode cm>,<1 answer | 0 changed>,<ms since the change>*cs
//   (the anchor fields came later, the rode in cm on 20 Dec 2026; displays with older firmware ignore them)
// <from> = this display's id (end of its MAC), so a display ignores its own messages. A display sends when one of
// these changes on it (tap), and at start-up asks the others with $PFSRQ,<from>*cs; any display answers with its
// state. The newest message wins. Screens, role, colors and brightness stay per display.
//   $PFSUN,<from>,<seq>,<locked 0/1>,<temp>,<wind>,<rain>,<visibility>,<depth>,<speed>,<position format>*cs
//   Units and the units lock (items 224, 225), sent the same way. Displays with older firmware ignore it.
//   $PFSSP,<from>,<seq>,<1 suggested | 2 kept | 3 moved>,<lat x1e7>,<lon x1e7>,<swing radius dm>,<mark lat x1e7>,<mark lon x1e7>*cs
//   "Adjust anchor location" (item 303): the same suggestion on every display, answered once. Older firmware ignores it.
// Straight to the Pi (27 Dec 2026, item 407): a router may hold broadcasts back, so every message also goes to the Pi alone, and the
// anchor service there passes it on straight to the other displays. The broadcast stays, for a boat without the Pi and for older
// firmware. So a message comes more than once, and a held-up copy can come late: syncOld() knows both by the number.
//   $PFSHI,<from>,<n>   every 10 s straight to the Pi: "I am here"; it answers $PFSHA,SKPI00,<n>
//   $PFSRQ,<from>,<seq> at start-up, and again when the Pi is first found or was away for a while: something may have been missed
const int SYNC_PORT = 1458;
// >>> syncold
const uint32_t SYNC_LATE_MS = 90000;
struct SyncSeen { char from[8]; char type; uint32_t seq, at; } syncSeen[32];
bool syncOld(const char *from, char type, uint32_t seq, uint32_t now) {   // true: a repeat, or older than one already used
  int k = -1, spare = 0;
  for (int i = 0; i < 32; i++) {
    if (syncSeen[i].type == type && !strncmp(syncSeen[i].from, from, 7)) { k = i; break; }
    if (syncSeen[spare].type && (!syncSeen[i].type || now - syncSeen[i].at > now - syncSeen[spare].at)) spare = i;
  }
  if (k >= 0 && now - syncSeen[k].at < SYNC_LATE_MS && seq <= syncSeen[k].seq && syncSeen[k].seq - seq <= 50) return true;
  if (k < 0) { k = spare; strncpy(syncSeen[k].from, from, 7); syncSeen[k].from[7] = 0; syncSeen[k].type = type; }
  syncSeen[k].seq = seq; syncSeen[k].at = now; return false;
}
void syncForget(const char *from) {   // older firmware has started again: its numbers begin at 0
  for (SyncSeen &e : syncSeen) if (e.type && e.type != 'R' && !strncmp(e.from, from, 7)) e.type = 0;
}
// <<< syncold
WiFiUDP syncUdp; bool syncUp = false;
char syncId[8] = "";
uint32_t syncSeq = 0, syncSig = 0,   // syncSeq goes on counting up after a restart (syncPoll)
         syncAskAt = 0;
bool syncAsked = false;
uint32_t syncResendAt = 0; char syncResend[176] = "";
uint32_t spotResendAt = 0; char spotResend[112] = "";
uint32_t unitSig = 0, unitResendAt = 0; char unitResend[64] = "";

uint32_t syncSignature() {   // changes whenever any synced value changes
  uint32_t mute = reefMuted ? (reefMuteUntil | 1) : 0;   // the mute's end time: fixed while it runs, so the countdown isn't a change
  uint32_t anc = cfg.anchorOn ? ((uint32_t)llround(cfg.aLat * 1e6) * 31u + (uint32_t)llround(cfg.aLon * 1e6)) * 31u + (uint32_t)lroundf(cfg.aRad) * 131u + (uint32_t)lroundf(cfg.aRode * 100) * 7u + 1 : 0;
  return ((cfg.sail | cfg.reefOn << 3 | cfg.alarmOn << 4 | (uint32_t)lroundf(cfg.shallow * 10) << 5) ^ (mute * 2654435761u)) ^ (anc * 40503u);
}
IPAddress piAddr; bool piKnown = false; uint32_t piLinkAt = 0, piHiAt = 0, piSent = 0, piHiN = 0;   // piLinkAt: the Pi last answered our "I am here"
void syncToPi(const String &line) { syncUdp.beginPacket(piAddr, SYNC_PORT); syncUdp.write((const uint8_t *)line.c_str(), line.length()); syncUdp.endPacket(); piSent++; }
void syncSendLine(const String &body, bool all = true) {   // all = false: only to the Pi
  uint8_t cs = 0; for (unsigned i = 0; i < body.length(); i++) cs ^= (uint8_t)body[i];
  char tail[8]; snprintf(tail, sizeof tail, "*%02X\r\n", cs);
  String line = "$" + body + tail;
  if (piKnown) syncToPi(line);
  if (!all) return;
  IPAddress bc = WiFi.localIP(); IPAddress mask = WiFi.subnetMask();
  for (int i = 0; i < 4; i++) bc[i] = bc[i] | ~mask[i];   // subnet broadcast, e.g. 192.168.1.255
  syncUdp.beginPacket(bc, SYNC_PORT); syncUdp.write((const uint8_t *)line.c_str(), line.length()); syncUdp.endPacket();
}
bool syncUnheard = false;     // changed here, and the Pi may not have it yet (syncPiAnswer)
// When the shared settings last changed, here or on another display: messages carry how long ago, and the newest change wins.
const uint32_t SYNC_LONG = 2000000000UL;   // 23 days, or not known (nothing changed since the start)
uint32_t syncChangedAt = 0;
uint32_t syncStamp(uint32_t t) { return t ? t : 1; }   // 0 = not known; never a later moment than now
uint32_t syncAge() { return syncChangedAt ? min(millis() - syncChangedAt, SYNC_LONG) : SYNC_LONG; }
void syncSendState(const char *why) {   // the last field says: 1 = only an answer to a question, 0 = changed here
  int32_t left = reefMuted ? max((int32_t)0, (int32_t)(reefMuteUntil - millis()) / 1000) : 0;
  char b[176];
  long aLa = cfg.anchorOn ? (long)llround(cfg.aLat * 1e7) : 0, aLo = cfg.anchorOn ? (long)llround(cfg.aLon * 1e7) : 0;
  snprintf(b, sizeof b, "PFSSY,%s,%lu,%d,%d,%ld,%d,%d,%d,%ld,%ld,%d,%d,%d,%d,%d,%lu", syncId, (unsigned long)++syncSeq, cfg.sail, cfg.reefOn, (long)left, cfg.alarmOn,
           (int)lroundf(cfg.shallow * 100), cfg.anchorOn, aLa, aLo, (int)lroundf(cfg.aRad), cfg.aAhead, isnan(cfg.aHdg) ? -1 : (int)lroundf(cfg.aHdg * 10), (int)lroundf(cfg.aRode * 100), strcmp(why, "asked") ? 0 : 1, (unsigned long)syncAge());
  syncSendLine(b); syncResendAt = (millis() + 200) | 1; strncpy(syncResend, b, sizeof syncResend - 1);   // UDP can drop: send twice
  Serial.printf("Sync sent (%s): %s\n", why, b);
}
int syncPiLinkMs() { return piLinkAt ? (int)(millis() - piLinkAt) : -1; }   // for /info
uint32_t syncPiSent() { return piSent; }
void syncAsk(const char *why) {
  char b[32]; snprintf(b, sizeof b, "PFSRQ,%s,%lu", syncId, (unsigned long)++syncSeq); syncSendLine(b); syncAsked = true;
  extern uint32_t piAwMisSince; piAwMisSince = 0;   // first hear the others, then tell the Pi what we have
  Serial.printf("Asked for the shared settings (%s)\n", why);
}
void unitSend(const char *why);
void syncPiAnswer() {   // $PFSHA. An "I am here" went unanswered before this one: something may have been lost
  bool gap = !piLinkAt || millis() - piLinkAt > 15000, away = !piLinkAt || millis() - piLinkAt > 25000;
  piLinkAt = millis() | 1;
  if (gap && syncUnheard) { syncSendState("changed while the Pi was away"); unitSend("changed while the Pi was away"); }   // ours is the newest: never ask, that could undo an anchor set here
  else if (away) syncAsk("the Pi is there");
  syncUnheard = false;
}
void syncPiHello() {   // from syncPoll: where the Pi is, and "I am here" every 10 s
  static uint32_t lookAt = 0;
  if (millis() - lookAt > 1000) {   // the Signal K host, unless the Pi's own messages have told (syncPoll)
    lookAt = millis(); IPAddress a;
    if (skState == 2 && (!piKnown || !piLinkAt || millis() - piLinkAt > 25000) && a.fromString(skPeer) && (!piKnown || a != piAddr)) { piAddr = a; piKnown = true; piHiAt = 0; }
  }
  if (!piKnown || (piHiAt && millis() - piHiAt < 10000)) return;
  piHiAt = millis() | 1; char b[32]; snprintf(b, sizeof b, "PFSHI,%s,%lu", syncId, (unsigned long)++piHiN); syncSendLine(b, false);
}
// ---- the Pi's anchor watch (item 74). The Pi (fairseas-gnss) runs the main anchor watch and every 2 s broadcasts
//   $PFSAW,SKPI00,<seq>,<anchor 0/1>,<lat x1e7>,<lon x1e7>,<radius m>,<flags: 1 drag, 2 no GPS>,<dist dm | -1>,<gps age s | -1>
// While it comes and matches this display's anchor, the display shows and sounds the Pi's verdict (watch.ino
// anDragOn() / anNoGpsOn()); otherwise its own check. If the Pi holds another anchor state for a few seconds, this
// display tells it: $PFSAN,<from>,<anchor 0/1>,<lat x1e7>,<lon x1e7>,<radius m>,<rode m>,<ms since the change> (other displays ignore it).
uint32_t piAwAt = 0; bool piAwMatch = false, piAwDrag = false, piAwNoGps = false; int piAwDistDm = -1, piAwGpsAge = -1;
uint32_t piAwMisSince = 0, piAwFixAt = 0;
void syncSendPiFix() {
  long aLa = cfg.anchorOn ? (long)llround(cfg.aLat * 1e7) : 0, aLo = cfg.anchorOn ? (long)llround(cfg.aLon * 1e7) : 0;
  char b[112]; snprintf(b, sizeof b, "PFSAN,%s,%d,%ld,%ld,%d,%d,%lu", syncId, cfg.anchorOn, aLa, aLo, (int)lroundf(cfg.aRad), cfg.aAhead, (unsigned long)syncAge());
  syncSendLine(b); Serial.printf("Anchor state sent to the Pi: %s\n", b);
}
void syncPiWatch(char **f, int n) {
  if (n < 10) return;   // $PFSAW + 9 fields
  int on = atoi(f[3]) ? 1 : 0; long la = atol(f[4]), lo = atol(f[5]); int rad = atoi(f[6]), flags = atoi(f[7]);
  long myLa = (long)llround(cfg.aLat * 1e7), myLo = (long)llround(cfg.aLon * 1e7);
  bool match = on == (cfg.anchorOn ? 1 : 0) && (!on || (labs(la - myLa) <= 1 && labs(lo - myLo) <= 1 && rad == (int)lroundf(cfg.aRad)));
  bool drag = match && on && (flags & 1), noGps = match && on && (flags & 2);
  bool rose = (drag && !(piAwMatch && piAwDrag)) || (noGps && !(piAwMatch && piAwNoGps));
  piAwAt = millis() | 1; piAwMatch = match; piAwDrag = drag; piAwNoGps = noGps;
  piAwDistDm = atoi(f[8]); piAwGpsAge = atoi(f[9]);
  if (rose) anchorPiAlarmRose(drag, noGps);
  if (match) piAwMisSince = 0;
  else {
    if (!piAwMisSince) piAwMisSince = millis() | 1;
    if (millis() - piAwMisSince > 4000 && (!piAwFixAt || millis() - piAwFixAt > 5000)) { piAwFixAt = millis() | 1; syncSendPiFix(); }
  }
}
// ---- from the Pi's anchor service (20 Dec 2026), both ignored by older firmware:
//   $PFSAX,SKPI00,<seq>,<version>,<silence s left>,<bow cm>,<GPS to bow cm>,<margin cm>,<distance from rode 0/1>,<depth cm | -1>,<rode cm>,
//          <boat alarm no | 0>,<gap dm>,<bearing>,<minutes>,<note 0..6>,<gap dm>,<bearing>,<AIS 0 none 1 receives 2 sends too>,<note no>   every 2 s
//   $PFSAB,SKPI00,<seq>,<count>,<index>,<lat x1e7>,<lon x1e7>,<heading | -1>,<length dm>,<state>,<gap dm>,<name>   one per boat, every 6 s
// Silence is shared: $PFSAS,<from>,<seq>,<seconds>, sent twice by the display it is pressed on. The Pi and the other
// displays follow it; the Pi also repeats what is left of it in $PFSAX (pressed on the page or in Signal K).
extern uint32_t anMuteUntil;   // watch.ino: Silence for the anchor alarm and for a boat coming closer
struct { uint32_t at = 0; float depth = NAN; int alNo = 0; float alGap = 0; int alBrg = 0, alMin = 0, note = 0; float noteGap = 0; int noteBrg = 0, mode = 0, noteNo = 0; } ax;
NearBoat nearB[8], nearNew[8]; int nearN = 0, nearGot = 0; uint32_t nearAt = 0, nearSeq = 0;
uint32_t silResendAt = 0; char silResend[40] = "";
uint32_t disResendAt = 0; char disResend[40] = "";   // Dismiss of a boat alarm: $PFSAD,<from>,<seq>,<alarm no>, twice. The Pi decides
bool axOk(uint32_t maxAge) { return ax.at && millis() - ax.at < maxAge; }
void syncExtra(char **f, int n) {
  if (n < 20 || atoi(f[3]) < 1) return;
  float bow = constrain(atoi(f[5]) / 100.0f, 0.0f, 10.0f), gps = constrain(atoi(f[6]) / 100.0f, 0.0f, 40.0f), mar = constrain(atoi(f[7]) / 100.0f, 0.0f, 50.0f); int from = atoi(f[8]) ? 1 : 0;
  if (fabsf(bow - cfg.aBow) > 0.006f || fabsf(gps - cfg.aGps) > 0.006f || fabsf(mar - cfg.aMarg) > 0.006f || from != cfg.aFrom) {
    cfg.aBow = bow; cfg.aGps = gps; cfg.aMarg = mar; cfg.aFrom = from; saveConfig();
    Serial.printf("Anchor setup from the Pi: bow %.2f m, GPS %.2f m behind it, margin %.2f m%s\n", bow, gps, mar, from ? "" : ", fixed distance");
  }
  int no = atoi(f[11]), left = constrain(atoi(f[4]), 0, 120); bool rose = no && no != ax.alNo;
  ax.at = millis() | 1; ax.depth = atoi(f[9]) >= 0 ? atoi(f[9]) / 100.0f : NAN;
  ax.alNo = no; ax.alGap = atoi(f[12]) / 10.0f; ax.alBrg = atoi(f[13]); ax.alMin = atoi(f[14]);
  ax.note = atoi(f[15]); ax.noteGap = atoi(f[16]) / 10.0f; ax.noteBrg = atoi(f[17]); ax.mode = atoi(f[18]); ax.noteNo = atoi(f[19]);
  if (rose && !left) { anMuteUntil = 0; Serial.printf("BOAT ALARM from the Pi: %.0f m, bearing %d, %d min\n", ax.alGap, ax.alBrg, ax.alMin); render(); }
  else if (left > 2 && (!anMuteUntil || (int32_t)(anMuteUntil - millis()) < (left - 3) * 1000)) { anMuteUntil = (millis() + left * 1000UL) | 1; render(); }   // silenced elsewhere
}
void syncBoat(char **f, int n) {
  if (n < 5) return;
  uint32_t seq = strtoul(f[2], nullptr, 10); int cnt = atoi(f[3]), i = atoi(f[4]);
  if (cnt <= 0) { nearN = 0; nearAt = millis() | 1; return; }
  if (n < 11 || cnt > 8 || i < 0 || i >= cnt) return;
  if (seq != nearSeq) { nearSeq = seq; nearGot = 0; }
  NearBoat &b = nearNew[i]; b.la = atol(f[5]) / 1e7; b.lo = atol(f[6]) / 1e7; b.hdg = atoi(f[7]) < 0 ? NAN : atoi(f[7]); b.len = constrain(atoi(f[8]) / 10.0f, 3.0f, 400.0f);
  b.st = constrain(atoi(f[9]), 0, 4); b.gap = atoi(f[10]) / 10.0f; strlcpy(b.name, n > 11 ? f[11] : "", sizeof b.name);
  nearGot |= 1 << i;
  if (nearGot == (1 << cnt) - 1) { memcpy(nearB, nearNew, sizeof nearB); nearN = cnt; nearAt = millis() | 1; }   // all there: show them
}
int nearCount() { return nearAt && millis() - nearAt < 20000 ? nearN : 0; }
void syncSendSpot(int st, double la, double lo, float r, double mLa, double mLo) {
  snprintf(spotResend, sizeof spotResend, "PFSSP,%s,%lu,%d,%ld,%ld,%d,%ld,%ld", syncId, (unsigned long)++syncSeq, st, (long)llround(la * 1e7), (long)llround(lo * 1e7),
           (int)lroundf(r * 10), (long)llround(mLa * 1e7), (long)llround(mLo * 1e7));
  syncSendLine(spotResend); spotResendAt = (millis() + 200) | 1;   // UDP can drop: send twice
}
void syncSendSilence() {
  snprintf(silResend, sizeof silResend, "PFSAS,%s,%lu,120", syncId, (unsigned long)++syncSeq);
  syncSendLine(silResend); silResendAt = (millis() + 200) | 1; Serial.println("Silence sent to the Pi and the other displays");
}
void syncSendDismiss() {
  snprintf(disResend, sizeof disResend, "PFSAD,%s,%lu,%d", syncId, (unsigned long)++syncSeq, ax.alNo);
  syncSendLine(disResend); disResendAt = (millis() + 200) | 1; Serial.println("Boat alarm dismiss sent to the Pi");
}
void syncSilence(char **f, int n) {   // pressed on another display: only for an alarm that is on here too
  static char last[24] = ""; char id[24]; if (n < 4) return;
  snprintf(id, sizeof id, "%s %s", f[1], f[2]); if (!strcmp(id, last)) return;
  strlcpy(last, id, sizeof last);
  if (!cfg.anchorOn || !(anDragOn() || anNoGpsOn() || boatAlarmOn())) return;
  anMuteUntil = (millis() + constrain(atoi(f[3]), 10, 120) * 1000UL) | 1; Serial.printf("Silenced on display %s\n", f[1]); render();
}
uint32_t unitSignature() { return cfg.uLock | cfg.tu << 1 | cfg.wu << 2 | cfg.ru << 4 | cfg.vu << 5 | cfg.hu << 7 | cfg.su << 8 | cfg.posFmt << 10; }   // vu 0-2, su 0-3 (item 271)
void unitSend(const char *why) {
  snprintf(unitResend, sizeof unitResend, "PFSUN,%s,%lu,%d,%d,%d,%d,%d,%d,%d,%d", syncId, (unsigned long)++syncSeq, cfg.uLock, cfg.tu, cfg.wu, cfg.ru, cfg.vu, cfg.hu, cfg.su, cfg.posFmt);
  syncSendLine(unitResend); unitResendAt = (millis() + 200) | 1;   // UDP can drop: send twice
  Serial.printf("Units sent (%s): %s\n", why, unitResend);
}
void unitApply(char **f, int n) {
  static uint32_t lastSeq = 0; static char lastFrom[8] = "";
  if (n < 11) return;
  uint32_t seq = strtoul(f[2], nullptr, 10);
  if (!strcmp(f[1], lastFrom) && seq == lastSeq) return;   // the repeat of a message already applied
  int v[8]; const int top[8] = {1, 1, 3, 1, 2, 1, 3, 2};   // visibility mi and speed m/s since 2026.12.20d (older displays ignore those)
  for (int i = 0; i < 8; i++) { v[i] = atoi(f[3 + i]); if (!isdigit((unsigned char)f[3 + i][0]) || v[i] > top[i]) return; }   // not valid: ignore all of it
  strncpy(lastFrom, f[1], sizeof lastFrom - 1); lastSeq = seq;
  if (v[5] != cfg.hu) anchorPopClose();   // the rode being set there is in the old unit
  cfg.uLock = v[0]; cfg.tu = v[1]; cfg.wu = v[2]; cfg.ru = v[3]; cfg.vu = v[4]; cfg.hu = v[5]; cfg.su = v[6]; cfg.posFmt = v[7];
  unitResendAt = 0;                       // an older message of ours must not undo this
  uint32_t s = unitSignature(); if (s == unitSig) return;
  unitSig = s;                            // came from another display: don't send it back
  Serial.printf("Units from %s: %s, %s, %s, %s%s\n", f[1], wuName(), suName(), huName(), tuLabel().c_str(), cfg.uLock ? ", locked" : "");
  saveConfig(); render();
}
uint32_t syncLastSeqFrom = 0; char syncLastFrom[8] = "";
void syncApply(char **f, int n) {   // $PFSSY, from, seq, sail, reef, mute s, shallow alarm, shallow cm
  if (n < 8) return;
  uint32_t seq = strtoul(f[2], nullptr, 10);
  if (!strcmp(f[1], syncLastFrom) && seq == syncLastSeqFrom) return;   // the repeat of a message already applied
  strncpy(syncLastFrom, f[1], sizeof syncLastFrom - 1); syncLastSeqFrom = seq;
  if (n >= 17) {   // newer firmware: an answer never undoes a change made here that isn't known yet, nor an older change a newer one
    uint32_t age = min((uint32_t)strtoul(f[16], nullptr, 10), SYNC_LONG);
    if ((atoi(f[15]) && syncUnheard) || (syncChangedAt && age > syncAge() + 300)) { Serial.printf("Older settings from %s ignored\n", f[1]); return; }
    syncChangedAt = syncStamp(millis() - age);
  } else syncChangedAt = syncStamp(millis());
  syncUnheard = false;
  int sail = atoi(f[3]), reef = atoi(f[4]); long left = atol(f[5]); int alarm = atoi(f[6]); float shallow = atoi(f[7]) / 100.0f;
  if (sail < 0 || sail > 5 || shallow < 0.1f || shallow > 30) return;
  cfg.sail = sail; cfg.reefOn = reef ? 1 : 0; cfg.alarmOn = alarm ? 1 : 0; cfg.shallow = shallow;
  reefMuted = left > 0; if (reefMuted) reefMuteUntil = millis() + (uint32_t)left * 1000;
  reefPopClose();
  if (n >= 14) {   // anchor watch
    int on = atoi(f[8]) ? 1 : 0; double la = atol(f[9]) / 1e7, lo = atol(f[10]) / 1e7; int h10 = atoi(f[13]);
    bool moved = on && (!cfg.anchorOn || fabs(la - cfg.aLat) > 1e-6 || fabs(lo - cfg.aLon) > 1e-6);
    if (moved || !on) adjOff();   // the spot being adjusted here belonged to the old mark
    if (on && !cfg.anchorOn) spotReset();   // dropped on another display: a new anchoring
    else if (moved || !on) spOff();
    cfg.anchorOn = on;
    if (on) { cfg.aLat = la; cfg.aLon = lo; cfg.aHdg = h10 < 0 ? NAN : h10 / 10.0f; }
    { int r = constrain(atoi(f[11]), 10, 150); if (lroundf(cfg.aRad) != r) cfg.aRad = r; }   // sent in whole metres
    float was = cfg.aRode;
    cfg.aAhead = constrain(atoi(f[12]), 0, 100);   // the rode (item 70: this line had slipped into the comment above)
    cfg.aRode = n >= 15 && f[14][0] ? constrain(atoi(f[14]) / 100.0f, 0.0f, 101.0f) : fabsf(cfg.aRode - cfg.aAhead) <= 0.51f ? cfg.aRode : (float)cfg.aAhead;   // exact, or as it was when it still fits the whole metres
    if (!on || moved || fabsf(cfg.aRode - was) > 0.01f) anchorPopClose();   // answered on another display or the page
    if (moved) anchorTrackReset();
    if (!on) anchorAlarmClear();
  }
  syncSig = syncSignature();   // came from another display: don't send it back
  Serial.printf("Sync from %s: sail %d, reef alarm %d, mute %lds, shallow alarm %d at %.1f m\n", f[1], sail, reef, left, alarm, shallow);
  saveConfig(); render();
}
// from loop()
void syncPoll() {
  if (!syncUp) {
    if (WiFi.status() != WL_CONNECTED) return;
    uint8_t mac[6]; WiFi.macAddress(mac); snprintf(syncId, sizeof syncId, "%02X%02X%02X", mac[3], mac[4], mac[5]);
    prefs.begin("fssync", false); uint32_t boots = prefs.getUInt("boots", 0) + 1; prefs.putUInt("boots", boots); prefs.end();
    syncSeq = (boots % 100000) * 10000;   // higher than before the restart, so the others don't take us for a late copy
    syncUdp.begin(SYNC_PORT); syncUp = true; syncSig = syncSignature(); unitSig = unitSignature(); syncAskAt = millis() + 3000;
    Serial.printf("Display sync on UDP %d, id %s\n", SYNC_PORT, syncId);
  }
  if (!syncAsked && (int32_t)(millis() - syncAskAt) >= 0) syncAsk("start");
  syncPiHello();
  if (syncResendAt && (int32_t)(millis() - syncResendAt) >= 0) { syncResendAt = 0; syncSendLine(syncResend); }
  if (unitResendAt && (int32_t)(millis() - unitResendAt) >= 0) { unitResendAt = 0; syncSendLine(unitResend); }
  if (silResendAt && (int32_t)(millis() - silResendAt) >= 0) { silResendAt = 0; syncSendLine(silResend); }
  if (spotResendAt && (int32_t)(millis() - spotResendAt) >= 0) { spotResendAt = 0; syncSendLine(spotResend); }
  if (disResendAt && (int32_t)(millis() - disResendAt) >= 0) { disResendAt = 0; syncSendLine(disResend); }
  for (int k = 0; k < 8; k++) {   // a few packets per loop
    int len = syncUdp.parsePacket(); if (len <= 0) break;
    char buf[192]; len = syncUdp.read(buf, sizeof buf - 1); if (len <= 0) continue; buf[len] = 0;
    char *star = strchr(buf, '*'); if (buf[0] != '$' || !star) continue;
    uint8_t cs = 0; for (char *p = buf + 1; p < star; p++) cs ^= (uint8_t)*p;
    if ((uint8_t)strtol(star + 1, nullptr, 16) != cs) continue;
    *star = 0;
    char *f[24]; int n = 0; char *p = buf;
    while (n < 24) { f[n++] = p; char *c = strchr(p, ','); if (!c) break; *c = 0; p = c + 1; }
    if (n < 2 || !strcmp(f[1], syncId)) continue;   // our own broadcast
    if (strlen(f[0]) != 6 || strncmp(f[0], "$PFS", 4)) continue;
    if (!strcmp(f[1], "SKPI00") && (!piKnown || syncUdp.remoteIP() != piAddr)) { piAddr = syncUdp.remoteIP(); piKnown = true; piHiAt = 0; }
    const char *kinds[] = {"SY", "UN", "AS", "SP", "AW", "AX", "RQ"}; char type = 0;   // these carry a number
    for (int i = 0; i < 7; i++) if (!strcmp(f[0] + 4, kinds[i])) type = "SUAPWXR"[i];
    if (type == 'R' && n < 3) { if (syncOld(f[1], 'R', millis() / 1500, millis())) continue; syncForget(f[1]); }
    else if (type && (n < 3 || syncOld(f[1], type, strtoul(f[2], nullptr, 10), millis()))) continue;
    if (!strcmp(f[0], "$PFSAB") && n > 4 && syncOld(f[1], 'B', strtoul(f[2], nullptr, 10) * 8 + (atoi(f[4]) & 7), millis())) continue;
    if (!strcmp(f[0], "$PFSHA")) syncPiAnswer();
    else if (!strcmp(f[0], "$PFSSY")) syncApply(f, n);
    else if (!strcmp(f[0], "$PFSRQ")) { syncSendState("asked"); unitSend("asked"); }
    else if (!strcmp(f[0], "$PFSUN")) unitApply(f, n);
    else if (!strcmp(f[0], "$PFSAW")) syncPiWatch(f, n);
    else if (!strcmp(f[0], "$PFSAX")) syncExtra(f, n);
    else if (!strcmp(f[0], "$PFSAB")) syncBoat(f, n);
    else if (!strcmp(f[0], "$PFSAS")) syncSilence(f, n);
    else if (!strcmp(f[0], "$PFSSP") && n >= 9) spotFromSync(atoi(f[3]), atol(f[4]) / 1e7, atol(f[5]) / 1e7, atoi(f[6]) / 10.0f, atol(f[7]) / 1e7, atol(f[8]) / 1e7);
  }
  if (syncChangedAt && millis() - syncChangedAt > SYNC_LONG) syncChangedAt = syncStamp(millis() - SYNC_LONG);   // long ago stays long ago when millis() wraps
  uint32_t s = syncSignature();
  if (s != syncSig) { syncSig = s; syncUnheard = true; syncChangedAt = syncStamp(millis()); syncSendState("changed here"); }
  s = unitSignature();
  if (s != unitSig) { unitSig = s; syncUnheard = true; unitSend("changed here"); }
}
