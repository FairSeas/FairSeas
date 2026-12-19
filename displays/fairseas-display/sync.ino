// ---------------------------------------------------------------- Sync between displays on the boat
// Settings that must match on every display travel as a UDP broadcast on port 1458:
//   $PFSSY,<from>,<seq>,<sail 0-5>,<reef alarm 0/1>,<reef mute seconds left>,<shallow alarm 0/1>,<shallow cm>,
//          <anchor 0/1>,<anchor lat x1e7>,<anchor lon x1e7>,<radius m>,<ahead m>,<drop heading x10 | -1>*cs
//   (the anchor fields came later; displays with older firmware ignore them)
// <from> = this display's id (end of its MAC), so a display ignores its own messages. A display sends when one of
// these changes on it (tap), and at start-up asks the others with $PFSRQ,<from>*cs; any display answers with its
// state. The newest message wins. Screens, role, colors and brightness stay per display.
//   $PFSUN,<from>,<seq>,<locked 0/1>,<temp>,<wind>,<rain>,<visibility>,<depth>,<speed>,<position format>*cs
//   Units and the units lock (items 224, 225), sent the same way. Displays with older firmware ignore it.
const int SYNC_PORT = 1458;
WiFiUDP syncUdp; bool syncUp = false;
char syncId[8] = "";
uint32_t syncSeq = 0, syncSig = 0, syncAskAt = 0;
bool syncAsked = false;
uint32_t syncResendAt = 0; char syncResend[160] = "";
uint32_t unitSig = 0, unitResendAt = 0; char unitResend[64] = "";

uint32_t syncSignature() {   // changes whenever any synced value changes
  uint32_t mute = reefMuted ? (reefMuteUntil | 1) : 0;   // the mute's end time: fixed while it runs, so the countdown isn't a change
  uint32_t anc = cfg.anchorOn ? ((uint32_t)llround(cfg.aLat * 1e6) * 31u + (uint32_t)llround(cfg.aLon * 1e6)) * 31u + (uint32_t)lroundf(cfg.aRad) * 131u + cfg.aAhead * 7u + 1 : 0;
  return ((cfg.sail | cfg.reefOn << 3 | cfg.alarmOn << 4 | (uint32_t)lroundf(cfg.shallow * 10) << 5) ^ (mute * 2654435761u)) ^ (anc * 40503u);
}
void syncSendLine(const String &body) {
  uint8_t cs = 0; for (unsigned i = 0; i < body.length(); i++) cs ^= (uint8_t)body[i];
  char tail[8]; snprintf(tail, sizeof tail, "*%02X\r\n", cs);
  String line = "$" + body + tail;
  IPAddress bc = WiFi.localIP(); IPAddress mask = WiFi.subnetMask();
  for (int i = 0; i < 4; i++) bc[i] = bc[i] | ~mask[i];   // subnet broadcast, e.g. 192.168.1.255
  syncUdp.beginPacket(bc, SYNC_PORT); syncUdp.write((const uint8_t *)line.c_str(), line.length()); syncUdp.endPacket();
}
void syncSendState(const char *why) {
  int32_t left = reefMuted ? max((int32_t)0, (int32_t)(reefMuteUntil - millis()) / 1000) : 0;
  char b[160];
  long aLa = cfg.anchorOn ? (long)llround(cfg.aLat * 1e7) : 0, aLo = cfg.anchorOn ? (long)llround(cfg.aLon * 1e7) : 0;
  snprintf(b, sizeof b, "PFSSY,%s,%lu,%d,%d,%ld,%d,%d,%d,%ld,%ld,%d,%d,%d", syncId, (unsigned long)++syncSeq, cfg.sail, cfg.reefOn, (long)left, cfg.alarmOn,
           (int)lroundf(cfg.shallow * 100), cfg.anchorOn, aLa, aLo, (int)lroundf(cfg.aRad), cfg.aAhead, isnan(cfg.aHdg) ? -1 : (int)lroundf(cfg.aHdg * 10));
  syncSendLine(b); syncResendAt = (millis() + 200) | 1; strncpy(syncResend, b, sizeof syncResend - 1);   // UDP can drop: send twice
  Serial.printf("Sync sent (%s): %s\n", why, b);
}
// ---- the Pi's anchor watch (item 74). The Pi (fairseas-gnss) runs the main anchor watch and every 2 s broadcasts
//   $PFSAW,SKPI00,<seq>,<anchor 0/1>,<lat x1e7>,<lon x1e7>,<radius m>,<flags: 1 drag, 2 no GPS>,<dist dm | -1>,<gps age s | -1>
// While it comes and matches this display's anchor, the display shows and sounds the Pi's verdict (watch.ino
// anDragOn() / anNoGpsOn()); otherwise its own check. If the Pi holds another anchor state for a few seconds, this
// display tells it: $PFSAN,<from>,<anchor 0/1>,<lat x1e7>,<lon x1e7>,<radius m>,<rode m> (other displays ignore it).
uint32_t piAwAt = 0; bool piAwMatch = false, piAwDrag = false, piAwNoGps = false; int piAwDistDm = -1, piAwGpsAge = -1;
uint32_t piAwMisSince = 0, piAwFixAt = 0;
void syncSendPiFix() {
  long aLa = cfg.anchorOn ? (long)llround(cfg.aLat * 1e7) : 0, aLo = cfg.anchorOn ? (long)llround(cfg.aLon * 1e7) : 0;
  char b[96]; snprintf(b, sizeof b, "PFSAN,%s,%d,%ld,%ld,%d,%d", syncId, cfg.anchorOn, aLa, aLo, (int)lroundf(cfg.aRad), cfg.aAhead);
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
uint32_t unitSignature() { return cfg.uLock | cfg.tu << 1 | cfg.wu << 2 | cfg.ru << 4 | cfg.vu << 5 | cfg.hu << 6 | cfg.su << 7 | cfg.posFmt << 9; }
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
  int v[8]; const int top[8] = {1, 1, 3, 1, 1, 1, 2, 2};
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
  int sail = atoi(f[3]), reef = atoi(f[4]); long left = atol(f[5]); int alarm = atoi(f[6]); float shallow = atoi(f[7]) / 100.0f;
  if (sail < 0 || sail > 5 || shallow < 0.1f || shallow > 30) return;
  cfg.sail = sail; cfg.reefOn = reef ? 1 : 0; cfg.alarmOn = alarm ? 1 : 0; cfg.shallow = shallow;
  reefMuted = left > 0; if (reefMuted) reefMuteUntil = millis() + (uint32_t)left * 1000;
  reefPopClose();
  if (n >= 14) {   // anchor watch
    int on = atoi(f[8]) ? 1 : 0; double la = atol(f[9]) / 1e7, lo = atol(f[10]) / 1e7; int h10 = atoi(f[13]);
    bool moved = on && (!cfg.anchorOn || fabs(la - cfg.aLat) > 1e-6 || fabs(lo - cfg.aLon) > 1e-6);
    cfg.anchorOn = on;
    if (on) { cfg.aLat = la; cfg.aLon = lo; cfg.aHdg = h10 < 0 ? NAN : h10 / 10.0f; }
    { int r = constrain(atoi(f[11]), 10, 150); if (lroundf(cfg.aRad) != r) cfg.aRad = r; }   // sent in whole metres
    cfg.aAhead = constrain(atoi(f[12]), 0, 100);   // the rode (item 70: this line had slipped into the comment above)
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
    syncUdp.begin(SYNC_PORT); syncUp = true; syncSig = syncSignature(); unitSig = unitSignature(); syncAskAt = millis() + 3000;
    Serial.printf("Display sync on UDP %d, id %s\n", SYNC_PORT, syncId);
  }
  if (!syncAsked && (int32_t)(millis() - syncAskAt) >= 0) { syncAsked = true; syncSendLine(String("PFSRQ,") + syncId); }
  if (syncResendAt && (int32_t)(millis() - syncResendAt) >= 0) { syncResendAt = 0; syncSendLine(syncResend); }
  if (unitResendAt && (int32_t)(millis() - unitResendAt) >= 0) { unitResendAt = 0; syncSendLine(unitResend); }
  for (int k = 0; k < 4; k++) {   // a few packets per loop
    int len = syncUdp.parsePacket(); if (len <= 0) break;
    char buf[192]; len = syncUdp.read(buf, sizeof buf - 1); if (len <= 0) continue; buf[len] = 0;
    char *star = strchr(buf, '*'); if (buf[0] != '$' || !star) continue;
    uint8_t cs = 0; for (char *p = buf + 1; p < star; p++) cs ^= (uint8_t)*p;
    if ((uint8_t)strtol(star + 1, nullptr, 16) != cs) continue;
    *star = 0;
    char *f[16]; int n = 0; char *p = buf;
    while (n < 16) { f[n++] = p; char *c = strchr(p, ','); if (!c) break; *c = 0; p = c + 1; }
    if (n < 2 || !strcmp(f[1], syncId)) continue;   // our own broadcast
    if (!strcmp(f[0], "$PFSSY")) syncApply(f, n);
    else if (!strcmp(f[0], "$PFSRQ")) { syncSendState("asked"); unitSend("asked"); }
    else if (!strcmp(f[0], "$PFSUN")) unitApply(f, n);
    else if (!strcmp(f[0], "$PFSAW")) syncPiWatch(f, n);
  }
  uint32_t s = syncSignature();
  if (s != syncSig) { syncSig = s; syncSendState("changed here"); }
  s = unitSignature();
  if (s != unitSig) { unitSig = s; unitSend("changed here"); }
}
