// ---------------------------------------------------------------- engine temperature probes (DS18B20, 1-Wire)
//  Up to 8 waterproof DS18B20 probes on one bus (3 Dec 2026), all wires joined:
//    red -> 3V3    black -> GND    yellow (data) -> D32 (GPIO 32)    one 4.7 k resistor between yellow and red (3V3)
//  (2.2-3.3 k if readings drop out on long cables). Read directly, no library, like the DHT22.
//  Every 10 s all probes convert at once (skip ROM + 0x44); 800 ms later each is read by its own 64-bit ID.
//  The bus is searched at start-up and every 60 s, so probes can be added or swapped while running.
//  Network, every 10 s, just after the readings:
//    $PFSTP,<name>,<id>:<temp C>,<id>:<temp C>,...*CS      id = 16 hex digits (the probe's ROM), temp empty = no reading
//  The Pi plugin (fairseas-sensors) maps each id to an engine and a place (coolant, exhaust, drive, alternator).
#include "driver/gpio.h"

// Corrections (C added to the reading), from an ice-water test on 3 Dec 2026 (0 C bath, checked with an IR
// thermometer on the water: 0.4 C): the probes read 3.1-3.4 C low (likely copied DS18B20 chips). One point only:
// check at boiling (~100 C) before relying on it near coolant temperatures. Probes not listed: no correction.
struct ProbeCal { const char *id; float add; };
const ProbeCal PROBE_CAL[] = {
  {"28CCA2D3000000C5", 3.2f},   // tag 1  (-3.21 in ice)
  {"286537D6000000EB", 3.4f},   // tag 2  (-3.36)
  {"28A118DA0000002D", 3.3f},   // tag 3  (-3.31)
  {"28DDB0D300000056", 3.1f}};  // tag 4  (-3.10)
const gpio_num_t OW_PIN = GPIO_NUM_32;
const int PR_MAX = 8;
uint8_t prRom[PR_MAX][8]; float prT[PR_MAX]; uint8_t prFail[PR_MAX]; int prN = 0;
portMUX_TYPE owMux = portMUX_INITIALIZER_UNLOCKED;

// open drain: level 0 pulls the line low, level 1 lets the resistor pull it up; the input stays on
static inline void owLevel(int v) { gpio_set_level(OW_PIN, v); }
static inline int owIn() { return gpio_get_level(OW_PIN); }
bool owReset() {   // true when at least one probe answers
  owLevel(0); delayMicroseconds(480);
  portENTER_CRITICAL(&owMux); owLevel(1); delayMicroseconds(70); bool p = owIn() == 0; portEXIT_CRITICAL(&owMux);
  delayMicroseconds(410);
  return p;
}
void owBit(int b) {
  portENTER_CRITICAL(&owMux);
  owLevel(0);
  if (b) { delayMicroseconds(6); owLevel(1); delayMicroseconds(64); }
  else { delayMicroseconds(60); owLevel(1); delayMicroseconds(10); }
  portEXIT_CRITICAL(&owMux);
}
int owReadBit() {
  portENTER_CRITICAL(&owMux);
  owLevel(0); delayMicroseconds(3); owLevel(1); delayMicroseconds(10); int b = owIn();
  portEXIT_CRITICAL(&owMux);
  delayMicroseconds(53);
  return b;
}
void owWrite(uint8_t v) { for (int i = 0; i < 8; i++) owBit((v >> i) & 1); }
uint8_t owRead() { uint8_t v = 0; for (int i = 0; i < 8; i++) if (owReadBit()) v |= 1 << i; return v; }
uint8_t owCrc(const uint8_t *d, int n) {   // Dallas/Maxim CRC-8
  uint8_t c = 0;
  for (int i = 0; i < n; i++) { uint8_t b = d[i]; for (int k = 0; k < 8; k++) { uint8_t mix = (c ^ b) & 1; c >>= 1; if (mix) c ^= 0x8C; b >>= 1; } }
  return c;
}
String romHex(const uint8_t *r) { char s[17]; for (int i = 0; i < 8; i++) sprintf(s + 2 * i, "%02X", r[i]); return String(s); }

float probeCal(const uint8_t *rom) {
  String id = romHex(rom);
  for (const ProbeCal &c : PROBE_CAL) if (id == c.id) return c.add;
  return 0;
}

// ROM search (Maxim app note 187): finds every probe's 64-bit ID
int owSearch(uint8_t out[][8], int max) {
  uint8_t rom[8] = {0}; int lastDisc = -1, n = 0; bool done = false;
  while (!done && n < max) {
    if (!owReset()) return n;
    owWrite(0xF0);
    int disc = -1;
    for (int bit = 0; bit < 64; bit++) {
      int a = owReadBit(), b = owReadBit(), dir;
      if (a && b) return n;   // nobody answered (line noise)
      if (a != b) dir = a;
      else { dir = bit < lastDisc ? (rom[bit / 8] >> (bit % 8)) & 1 : bit == lastDisc; if (!dir) disc = bit; }
      if (dir) rom[bit / 8] |= 1 << (bit % 8); else rom[bit / 8] &= ~(1 << (bit % 8));
      owBit(dir);
    }
    lastDisc = disc; if (disc < 0) done = true;
    if (owCrc(rom, 7) == rom[7] && rom[0] == 0x28) memcpy(out[n++], rom, 8);   // 0x28 = DS18B20
  }
  return n;
}

void probesFind() {
  uint8_t found[PR_MAX][8]; int n = owSearch(found, PR_MAX);
  bool same = n == prN; for (int i = 0; same && i < n; i++) same = !memcmp(found[i], prRom[i], 8);
  if (same) return;
  // keep the last reading of probes that are still there
  float t[PR_MAX]; uint8_t f[PR_MAX];
  for (int i = 0; i < n; i++) { t[i] = NAN; f[i] = 0; for (int j = 0; j < prN; j++) if (!memcmp(found[i], prRom[j], 8)) { t[i] = prT[j]; f[i] = prFail[j]; } }
  memcpy(prRom, found, sizeof found); memcpy(prT, t, sizeof t); memcpy(prFail, f, sizeof f); prN = n;
  Serial.printf("Temperature probes on GPIO %d: %d found\n", (int)OW_PIN, n);
  for (int i = 0; i < n; i++) Serial.printf("  probe %d  id %s\n", i + 1, romHex(prRom[i]).c_str());
}
void probesStart() {
  gpio_reset_pin(OW_PIN); gpio_set_direction(OW_PIN, GPIO_MODE_INPUT_OUTPUT_OD); gpio_set_pull_mode(OW_PIN, GPIO_PULLUP_ONLY);
  owLevel(1); delay(5);
  probesFind();
}
void probesConvert() { if (prN && owReset()) { owWrite(0xCC); owWrite(0x44); } }   // all probes at once, 750 ms at 12 bits
void probesRead() {
  for (int i = 0; i < prN; i++) {
    uint8_t d[9]; bool ok = false;
    if (owReset()) {
      owWrite(0x55); for (int k = 0; k < 8; k++) owWrite(prRom[i][k]); owWrite(0xBE);
      for (int k = 0; k < 9; k++) d[k] = owRead();
      int16_t raw = (int16_t)((d[1] << 8) | d[0]);
      // CRC, the config byte's fixed bits (an all-zero answer passes the CRC) and 85.0 C = "never converted"
      ok = owCrc(d, 8) == d[8] && (d[4] & 0x1F) == 0x1F && !(raw == 0x0550 && isnan(prT[i]));
      if (ok) { prT[i] = raw / 16.0f + probeCal(prRom[i]); prFail[i] = 0; }
    }
    if (!ok && prFail[i] < 255 && ++prFail[i] >= 3) prT[i] = NAN;   // 3 misses (30 s) in a row: no reading
  }
}
void probesSend() {
  if (!prN) return;
  String s = "PFSTP," + cleanName();
  for (int i = 0; i < prN; i++) s += "," + romHex(prRom[i]) + ":" + num1(prT[i]);
  sendLine(s);
}
// called from loop(): convert with the 10 s sample, read 800 ms later, search again every 60 s
void probesLoop(bool sampleNow) {
  static uint32_t convAt = 0, lastFind = 0; uint32_t now = millis();
  if (sampleNow) {
    if (now - lastFind > 60000) { lastFind = now; probesFind(); }
    probesConvert(); convAt = now | 1;
  }
  if (convAt && now - convAt >= 800) {
    convAt = 0; probesRead(); probesSend();
    if (prN) { Serial.print("Probes"); for (int i = 0; i < prN; i++) Serial.printf("  %s %s C", romHex(prRom[i]).substring(10).c_str(), num1(prT[i]).c_str()); Serial.println(); }
  }
}
