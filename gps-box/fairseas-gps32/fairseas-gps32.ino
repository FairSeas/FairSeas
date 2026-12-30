/*
  FairSeas GPS box, ESP32 version (28 Dec 2026, item 417). ESP32 DevKit (classic ESP32, e.g. ESP-WROOM-32) + REYAX RYS352A
  (Airoha AG3352: GPS / GLONASS / Galileo / BeiDou / QZSS) + BMI160 gyro / accelerometer + QMC5883P compass.
  Reads everything the three give, works out one steady heading, and sends a few combined messages to the Pi over Wi-Fi.
  The ESP8266 version (fairseas-gps) stays as the spare.

  Wiring (all 3.3 V; never 5 V on the GPS or the sensors):
    GPS, 6-pin connector, pin 1 = PPS end:
      red    pin 5 VCC   -> 3V3   (2.5-3.63 V, about 33 mA)
      black  pin 2 GND   -> GND
      green  pin 3 TXD   -> D25 (GPIO 25)   GPS out -> ESP32 in
      white  pin 4 RXD   -> D26 (GPIO 26)   ESP32 out -> GPS in (only for settings)
      blue   pin 1 PPS and yellow pin 6 RESET: not connected
    BMI160 and QMC5883P: SCL -> D22 (GPIO 22), SDA -> D21 (GPIO 21), 3V3, GND; BMI160 CS -> 3V3, SAO -> GND (address 0x68)
  The GPS has its own serial port, so the USB port stays free: messages at 115200 baud, and the update password.

  Network: UDP port 10112, straight to the Pi, or as a broadcast to every device ("Send GPS data to" on the status page, see
  sendto below). The GPS's lines go out unchanged, several in one message (see pack below); positions are never averaged.
  Status page: http://<ip>/ . GST (position error in metres) is switched on in the GPS by this sketch (PAIR062) and passed on too.

  Wi-Fi setup: no network is stored in this file. With nothing saved (or after holding the BOOT button for 3 s) the box opens
  its own Wi-Fi "FairSeas-GPS-setup"; join it with a phone, a setup page opens (or browse to 192.168.4.1), pick the boat
  network and type its password. It is kept on the box only.
*/
#if !defined(CONFIG_IDF_TARGET_ESP32)
#error "This version is for the classic ESP32. An ESP32-S3 or -C3 has other pins."
#endif
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <HTTPUpdateServer.h>
#include <Preferences.h>
#include <EEPROM.h>
#include <Wire.h>

const int GPS_RX = 25, GPS_TX = 26, SDA_PIN = 21, SCL_PIN = 22;
#define GpsSerial Serial2
struct Pack;   // several GPS lines in one message, see pack below

// Sensor check (12 Dec 2026, item 91): the gyro / accelerometer and compass on the I2C bus, read only (nothing is
// written to them). Wiring (item 90): BMI160 and QMC5883P both SCL -> GPIO 22, SDA -> GPIO 21, 3V3, GND;
// BMI160 CS -> 3V3 (I2C mode), SAO -> GND (address 0x68). The QMC5883P is fixed at 0x2C.
// Checked at start-up and every 10 s for the status page.
const uint8_t BMI_ADDR = 0x68, BMI_ADDR2 = 0x69, QMC_ADDR = 0x2C;
struct { uint32_t at = 0, checks = 0; String found; int bmiAddr = -1, bmiId = -1, qmcId = -1; } sens;
int i2cRead(uint8_t addr, uint8_t reg) {   // one register, -1 = no answer
  Wire.beginTransmission(addr); Wire.write(reg); if (Wire.endTransmission(false) != 0) return -1;
  if (Wire.requestFrom((int)addr, 1) != 1) return -1; return Wire.read();
}
void sensorCheck() {
  sens.found = "";
  for (uint8_t a = 0x08; a < 0x78; a++) {   // which addresses answer at all
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { char b[6]; snprintf(b, sizeof b, "0x%02X", a); if (sens.found.length()) sens.found += " "; sens.found += b; }
  }
  sens.bmiAddr = -1; sens.bmiId = -1;
  for (uint8_t a : {BMI_ADDR, BMI_ADDR2}) { int id = i2cRead(a, 0x00); if (id >= 0) { sens.bmiAddr = a; sens.bmiId = id; break; } }   // CHIP_ID, 0xD1
  sens.qmcId = i2cRead(QMC_ADDR, 0x00);                                                                                                 // chip id, 0x80
  sens.at = millis(); sens.checks++;
}
String bmiText() {
  if (sens.bmiAddr < 0) return "not found (check SCL D22, SDA D21, 3V3, CS to 3V3)";
  char b[64]; snprintf(b, sizeof b, "0x%02X, chip id 0x%02X %s", sens.bmiAddr, sens.bmiId, sens.bmiId == 0xD1 ? "= BMI160, OK" : "(BMI160 should be 0xD1)");
  return String(b) + (sens.bmiAddr == BMI_ADDR2 ? " (SAO is high: expected 0x68 with SAO to GND)" : "");
}
String qmcText() {
  if (sens.qmcId < 0) return "not found at 0x2C (check SCL D22, SDA D21, 3V3)";
  char b[48]; snprintf(b, sizeof b, "0x2C, chip id 0x%02X %s", sens.qmcId, sens.qmcId == 0x80 ? "= QMC5883P, OK" : "(QMC5883P should be 0x80)");
  return b;
}

// ---------------------------------------------------------------- heading (12 Dec 2026, item 92)
// Mounting assumed: both sensor boards flat, component side up; the box's "forward" is the compass board's X arrow.
// The BMI160 board is turned 90 deg against it (item 97, remapped in imuStep). Any turn of the box against the bow is taken out with the mounting offset (status page).
// Sums in the sensor frame X forward, Y left, Z up (BMI160 axes face up), moved to X fwd / Y right / Z down for the
// tilt compensation (Freescale AN4248). 50 Hz: accel -> roll / pitch, compass -> tilt-compensated magnetic heading,
// gyro -> heading between compass readings (complementary filter, 3 s), so the heading is steady in a seaway.
// Calibration (status page): turn the box (the boat) slowly through a full circle or more; the compass's min / max
// give its hard-iron offsets and axis scales; the turn direction from the gyro shows if the compass axes are mirrored.
// Kept in flash (EEPROM 64..). The heading goes to Signal K (NMEA HDM, ROT) only once a calibration is stored.
// item 98: two calibrations. "3D" (in hand, at the mounting spot, turned in every direction) gives offsets + scales
// for X, Y and Z, so the heading holds when the boat heels. "Circle" (the boat turning a full circle) gives X/Y offsets
// and the X:Y scale ratio; after a 3D one it keeps Z and the overall scale (a flat circle sees only the horizontal field).
struct Cal { float off[3] = {0, 0, 0}, sc[3] = {1, 1, 1}, mount = 0; uint8_t flip = 0, valid = 0, has3d = 0, hasCircle = 0; } cal;
struct {
  bool bmiOk = false, qmcOk = false; uint32_t at = 0, n = 0, bad = 0;
  float a[3] = {0, 0, 1}, g[3] = {0, 0, 0}, m[3] = {0, 0, 0}, bias[3] = {0, 0, 0};   // g (accel, filtered), deg/s, raw counts
  float roll = 0, pitch = 0, magHdg = NAN, hdg = NAN, rot = 0, field = 0;            // deg, deg, deg (mag), deg (fused), deg/min
  uint32_t biasN = 0, stillSince = 0; bool biasOk = false;
} imu;
struct { bool on = false, is3d = false; uint32_t start = 0; float mn[3], mx[3], turn = 0, agree = 0, lastMag = NAN; } calRun;
int cal3dPct(int i) {   // 3D coverage of one axis: its range against the largest axis range, %
  float r = calRun.mx[i] - calRun.mn[i], rm = 0; for (int k = 0; k < 3; k++) rm = max(rm, calRun.mx[k] - calRun.mn[k]);
  return rm > 0 && r > 0 ? (int)(100 * r / rm) : 0;
}
const int EE_CAL = 64;
void saveCal() {
  EEPROM.write(EE_CAL, 'C'); EEPROM.write(EE_CAL + 1, '2'); EEPROM.put(EE_CAL + 2, cal); EEPROM.commit();   // '2': item 98 layout
}
void loadCal() { if (EEPROM.read(EE_CAL) == 'C' && EEPROM.read(EE_CAL + 1) == '2') EEPROM.get(EE_CAL + 2, cal); if (!cal.valid) cal = Cal(); }
void i2cWrite(uint8_t addr, uint8_t reg, uint8_t v) { Wire.beginTransmission(addr); Wire.write(reg); Wire.write(v); Wire.endTransmission(); }
bool i2cReadN(uint8_t addr, uint8_t reg, uint8_t *b, int n) {
  Wire.beginTransmission(addr); Wire.write(reg); if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)addr, n) != n) return false; for (int i = 0; i < n; i++) b[i] = Wire.read(); return true;
}
void imuInit() {   // the only writes to the sensors: power modes, ranges, rates
  imu.bmiOk = sens.bmiId == 0xD1; imu.qmcOk = sens.qmcId == 0x80;
  if (imu.bmiOk) {
    uint8_t a = sens.bmiAddr;
    i2cWrite(a, 0x7E, 0x11); delay(5);    // accelerometer normal mode
    i2cWrite(a, 0x7E, 0x15); delay(85);   // gyro normal mode
    i2cWrite(a, 0x40, 0x28);              // accel 100 Hz, normal filter
    i2cWrite(a, 0x41, 0x03);              // accel +-2 g (16384 / g)
    i2cWrite(a, 0x42, 0x28);              // gyro 100 Hz, normal filter
    i2cWrite(a, 0x43, 0x03);              // gyro +-250 deg/s (131.2 / deg/s)
  }
  if (imu.qmcOk) {
    i2cWrite(QMC_ADDR, 0x29, 0x06);       // axis signs (datasheet start-up sequence)
    i2cWrite(QMC_ADDR, 0x0B, 0x08);       // +-8 gauss (3750 / G), set / reset on
    i2cWrite(QMC_ADDR, 0x0A, 0xCD);       // continuous, 200 Hz, oversampling
  }
}
float wrap360(float d) { d = fmodf(d, 360); return d < 0 ? d + 360 : d; }
float wrap180(float d) { d = fmodf(d + 180, 360); if (d < 0) d += 360; return d - 180; }
void imuStep() {
  uint32_t now = millis(); if (now - imu.at < 20) return;
  float dt = imu.at ? (now - imu.at) / 1000.0f : 0.02f; imu.at = now; if (dt > 0.2f) dt = 0.2f;
  uint8_t b[12];
  if (imu.bmiOk) {
    if (i2cReadN(sens.bmiAddr, 0x0C, b, 12)) {   // gyro x y z, accel x y z, little endian
      // item 97: the BMI160 board sits turned 90 deg against the compass board (BMI X = compass Y, BMI Y = compass -X,
      // both Z up; found with a tilt test), so its readings are moved into the compass board's axes:
      // x = -BMI y, y = BMI x, z = BMI z
      float gr[3], ac[3];
      for (int i = 0; i < 3; i++) { gr[i] = (int16_t)(b[2 * i] | b[2 * i + 1] << 8) / 131.2f; ac[i] = (int16_t)(b[6 + 2 * i] | b[7 + 2 * i] << 8) / 16384.0f; }
      const float gm3[3] = {-gr[1], gr[0], gr[2]}, am3[3] = {-ac[1], ac[0], ac[2]};
      for (int i = 0; i < 3; i++) {
        imu.g[i] = gm3[i] - imu.bias[i]; imu.a[i] += 0.1f * (am3[i] - imu.a[i]);   // accel low-passed (~0.4 s)
      }
      // gyro bias: learned while the box is still (2 s at start, then slowly)
      float gm = fabsf(imu.g[0]) + fabsf(imu.g[1]) + fabsf(imu.g[2]);
      if (gm < 3.0f) { if (!imu.stillSince) imu.stillSince = now; } else imu.stillSince = 0;
      if (imu.stillSince && now - imu.stillSince > 1000) {
        float k = imu.biasN < 100 ? 1.0f / (imu.biasN + 1) : 0.002f;
        for (int i = 0; i < 3; i++) imu.bias[i] += k * imu.g[i];
        imu.biasN++; if (imu.biasN >= 100) imu.biasOk = true;
      }
    } else imu.bad++;
  }
  if (imu.qmcOk) {
    if (i2cReadN(QMC_ADDR, 0x01, b, 6)) for (int i = 0; i < 3; i++) imu.m[i] = (int16_t)(b[2 * i] | b[2 * i + 1] << 8);
    else imu.bad++;
  }
  imu.n++;
  // roll / pitch from gravity (X fwd / Y right / Z down: gravity = (-ax, ay, az) in the board's Z-up readings)
  float gx = -imu.a[0], gy = imu.a[1], gz = imu.a[2];
  float ph = atan2f(gy, gz), th = atanf(-gx / (gy * sinf(ph) + gz * cosf(ph)));
  imu.roll = ph * RAD_TO_DEG; imu.pitch = th * RAD_TO_DEG;
  // compass: calibrated, then into X fwd / Y right / Z down
  float m[3]; for (int i = 0; i < 3; i++) m[i] = (imu.m[i] - cal.off[i]) * cal.sc[i];
  if (cal.flip) m[1] = -m[1];
  // item 110: the QMC5883P chip's own axes sit 90 deg against the board's printed arrows (found with a heel test:
  // heeling changed raw X, not raw Y). Its raw Y points along the printed X arrow (forward), raw X to the right.
  // Turned here, after the calibration (which stays in raw axes): forward = raw Y, left = -raw X.
  { float fx = m[1], fy = -m[0]; m[0] = fx; m[1] = fy; }
  float bx = m[0], by = -m[1], bz = -m[2];
  imu.field = sqrtf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]) / 3750.0f;   // gauss
  if (imu.qmcOk && (m[0] != 0 || m[1] != 0)) {
    float yh = bz * sinf(ph) - by * cosf(ph), xh = bx * cosf(th) + by * sinf(th) * sinf(ph) + bz * sinf(th) * cosf(ph);
    imu.magHdg = wrap360(atan2f(yh, xh) * RAD_TO_DEG + cal.mount);
  }
  // gyro: heading rate (deg/s, clockwise +) from the Z-up gyro: turning to starboard = negative Z rate
  // Euler: psi' = (q sin(roll) + r cos(roll)) / cos(pitch), q / r = rates about Y right / Z down = -gy / -gz of the board
  float rate = -(imu.g[1] * sinf(ph) + imu.g[2] * cosf(ph)) / cosf(th);
  imu.rot += 0.05f * (rate * 60 - imu.rot);                                      // deg/min, smoothed ~1 s
  if (!isnan(imu.magHdg)) {
    if (isnan(imu.hdg)) imu.hdg = imu.magHdg;
    else { float h = imu.hdg + (imu.bmiOk ? rate * dt : 0); h += (imu.bmiOk ? dt / 3.0f : 0.2f) * wrap180(imu.magHdg - h); imu.hdg = wrap360(h); }
  }
  if (calRun.on) {
    for (int i = 0; i < 3; i++) { calRun.mn[i] = min(calRun.mn[i], imu.m[i]); calRun.mx[i] = max(calRun.mx[i], imu.m[i]); }
    calRun.turn += rate * dt;
    float raw = atan2f(imu.m[1] - (calRun.mx[1] + calRun.mn[1]) / 2, imu.m[0] - (calRun.mx[0] + calRun.mn[0]) / 2) * RAD_TO_DEG;   // rough, flat
    if (!isnan(calRun.lastMag)) { float dm = wrap180(raw - calRun.lastMag); calRun.agree += dm * rate * dt; }
    calRun.lastMag = raw;
  }
}
void calStart(bool is3d) { calRun = {}; calRun.on = true; calRun.is3d = is3d; calRun.start = millis(); for (int i = 0; i < 3; i++) { calRun.mn[i] = 1e9; calRun.mx[i] = -1e9; } calRun.lastMag = NAN; }
String calFinish() {   // returns a message for the page
  calRun.on = false;
  float r[3]; for (int i = 0; i < 3; i++) r[i] = (calRun.mx[i] - calRun.mn[i]) / 2;
  if (calRun.is3d) {   // item 98: every axis must have seen the field both ways, about equally
    float rm = max(r[0], max(r[1], r[2])), rn = min(r[0], min(r[1], r[2]));
    if (rn < 200) return "Not saved: the compass hardly changed on one axis (check the compass wiring, or turn the box more).";
    if (rn < 0.75f * rm) return "Not saved: not turned in every direction yet (coverage X " + String(cal3dPct(0)) + "%, Y " + String(cal3dPct(1)) + "%, Z " + String(cal3dPct(2)) + "%; all need 75%+).";
    Cal c = cal; float avg = (r[0] + r[1] + r[2]) / 3;
    for (int i = 0; i < 3; i++) { c.off[i] = (calRun.mx[i] + calRun.mn[i]) / 2; c.sc[i] = avg / r[i]; }
    c.has3d = 1; c.hasCircle = 0; c.valid = 1; cal = c; saveCal(); imu.hdg = NAN;
    return "Saved 3D calibration (X, Y and Z). Next, once the box is fixed in place: the circle calibration under way.";
  }
  if (fabsf(calRun.turn) < 300) return "Not saved: turn at least one full circle (turned " + String((int)fabsf(calRun.turn)) + " degrees).";
  if (r[0] < 200 || r[1] < 200) return "Not saved: the compass hardly changed (check the compass wiring).";
  Cal c = cal; float avg = (r[0] + r[1]) / 2;
  c.off[0] = (calRun.mx[0] + calRun.mn[0]) / 2; c.off[1] = (calRun.mx[1] + calRun.mn[1]) / 2;
  if (cal.has3d) {   // keep Z and the overall scale from the 3D one; only the X:Y ratio from the circle
    float m = (cal.sc[0] + cal.sc[1]) / 2;
    c.sc[0] = 2 * m * r[1] / (r[0] + r[1]); c.sc[1] = 2 * m * r[0] / (r[0] + r[1]);
  } else {
    c.sc[0] = avg / r[0]; c.sc[1] = avg / r[1];
    if (r[2] > 0.6f * avg) { c.off[2] = (calRun.mx[2] + calRun.mn[2]) / 2; c.sc[2] = avg / r[2]; }   // Z only if the box was tilted enough
  }
  c.hasCircle = 1;
  // compass and gyro must turn the same way: the board-frame compass angle atan2(y, x) (Y left) is the heading itself,
  // so it grows when turning to starboard, like the gyro rate. If they turned opposite ways the compass is mirrored.
  c.flip = calRun.agree < 0 ? 1 : 0;
  c.valid = 1; cal = c; saveCal(); imu.hdg = NAN;
  return String("Saved. Circle ") + (calRun.turn > 0 ? "clockwise" : "anticlockwise") + " " + String((int)fabsf(calRun.turn)) + " degrees; compass " + (c.flip ? "mirrored (fixed)" : "normal") + ".";
}
String calMsg;
uint32_t hdmAt = 0, rotAt = 0;

// ---------------------------------------------------------------- deviation card (12 Dec 2026, item 109)
// Like a ship's compass card: 8 slots (N, NE ... NW, by the box's own heading). On a known magnetic heading the user
// records the real heading; the slot nearest the box's heading keeps the box's heading and the difference. Between
// recorded slots the correction is interpolated (circularly); one slot = a constant correction; none = no correction.
// heading out = box heading (calibrated + mounting offset) + deviation(box heading). EEPROM 100.. ('D','1' + 8 x 2 int16).
const int EE_DEV = 100;
struct { int16_t h[8], d[8]; } dev;   // deci-degrees; h = -1: slot empty
const char *DEV_NAMES[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
void devClear() { for (int i = 0; i < 8; i++) { dev.h[i] = -1; dev.d[i] = 0; } }
void devSave() { EEPROM.write(EE_DEV, 'D'); EEPROM.write(EE_DEV + 1, '1'); EEPROM.put(EE_DEV + 2, dev); EEPROM.commit(); }
void devLoad() { devClear(); if (EEPROM.read(EE_DEV) == 'D' && EEPROM.read(EE_DEV + 1) == '1') EEPROM.get(EE_DEV + 2, dev); for (int i = 0; i < 8; i++) if (dev.h[i] < -1 || dev.h[i] >= 3600) { devClear(); break; } }
int devCount() { int n = 0; for (int i = 0; i < 8; i++) if (dev.h[i] >= 0) n++; return n; }
float devAt(float hdg) {   // correction in degrees at the box's heading hdg
  int n = 0; float hs[8], ds[8];
  for (int i = 0; i < 8; i++) if (dev.h[i] >= 0) { hs[n] = dev.h[i] / 10.0f; ds[n] = dev.d[i] / 10.0f; n++; }
  if (n == 0) return 0; if (n == 1) return ds[0];
  for (int i = 1; i < n; i++) for (int k = i; k > 0 && hs[k] < hs[k - 1]; k--) { float t = hs[k]; hs[k] = hs[k - 1]; hs[k - 1] = t; t = ds[k]; ds[k] = ds[k - 1]; ds[k - 1] = t; }
  for (int i = 0; i < n; i++) {   // the pair (i, i+1) around the circle that holds hdg
    float a = hs[i], b = hs[(i + 1) % n], span = wrap360(b - a), off = wrap360(hdg - a);
    if (span == 0) span = 360;
    if (off <= span) return ds[i] + (ds[(i + 1) % n] - ds[i]) * off / span;
  }
  return ds[0];
}
float hdgOut() {   // the heading everyone gets: calibrated + offset + deviation; NAN if none
  if (isnan(imu.hdg)) return NAN;
  float h = wrap360(imu.hdg + devAt(imu.hdg)); return h >= 359.95f ? 0 : h;   // never "360.0"
}
String devRecord(float real) {
  if (isnan(imu.hdg)) return "Not recorded: no heading yet.";
  int slot = ((int)lroundf(imu.hdg / 45.0f)) % 8;
  float d = wrap180(real - imu.hdg);
  dev.h[slot] = (int16_t)lroundf(imu.hdg * 10) % 3600; dev.d[slot] = (int16_t)lroundf(d * 10);
  if (cal.valid) devSave();
  return String("Recorded in slot ") + DEV_NAMES[slot] + ": box " + String(imu.hdg, 1) + ", real " + String(real, 1) + ", deviation " + (d >= 0 ? "+" : "") + String(d, 1) + " degrees" + (cal.valid ? "." : " (not stored: calibrate first).");
}
void udpSend(const char *b, int n);   // below, next to the GPS's own UDP sending
extern bool packOn;
String nmeaText(const String &body) {   // our own sentence, with checksum
  uint8_t cs = 0; for (unsigned i = 0; i < body.length(); i++) cs ^= (uint8_t)body[i];
  char tail[6]; snprintf(tail, sizeof tail, "*%02X\r\n", cs); return "$" + body + tail;
}
void headingOut() {
  uint32_t now = millis();
  if (!cal.valid || isnan(imu.hdg) || !imu.qmcOk || calRun.on) return;
  String o;
  if (now - hdmAt >= 200) { hdmAt = now; o = nmeaText("HCHDM," + String(hdgOut(), 1) + ",M"); }   // 5 Hz, with the deviation card (item 109)
  if (imu.bmiOk && imu.biasOk && now - rotAt >= 1000 && (o.length() || !packOn)) {   // 1 Hz, in the same message as a heading
    rotAt = now; String r = nmeaText("HCROT," + String(imu.rot, 1) + ",A");
    if (packOn) o += r; else udpSend(r.c_str(), r.length());
  }
  if (o.length()) udpSend(o.c_str(), o.length());
}

// Updates over Wi-Fi, same as the displays: update-all.ps1 -Displays <ip>. The password is not in this file: it is sent over USB
// as "otapw:<password>" (set-ota-password.ps1) and kept on the box. It is never printed or shown. None stored = no updates over Wi-Fi.
HTTPUpdateServer httpUpdater;
String otaPw;
const char *BUILD = __DATE__ " " __TIME__;
// EEPROM area: 0..63 update password, 64.. compass calibration (item 92), 100.. deviation card (item 109), 140.. where to send (item 403), 150.. combine (417)
void loadOtaPw() {
  EEPROM.begin(256); otaPw = "";
  if (EEPROM.read(0) == 'O' && EEPROM.read(1) == 'P') { int n = EEPROM.read(2); if (n >= 8 && n <= 40) for (int i = 0; i < n; i++) otaPw += (char)EEPROM.read(3 + i); }
}
bool saveOtaPw(const String &p) {
  EEPROM.write(0, 'O'); EEPROM.write(1, 'P'); EEPROM.write(2, p.length());
  for (unsigned i = 0; i < p.length(); i++) EEPROM.write(3 + i, p[i]);
  return EEPROM.commit();
}
void otaPwPoll() {   // from loop()
  static String in;
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') { if (in.length() < 80) in += c; continue; }
    if (in.startsWith("otapw:")) {
      String p = in.substring(6); p.trim(); bool ok = p.length() >= 8 && p.length() <= 40;
      for (unsigned i = 0; ok && i < p.length(); i++) if (p[i] <= ' ' || p[i] > '~') ok = false;
      if (ok && saveOtaPw(p)) { Serial.println("OTA password set, restarting"); Serial.flush(); delay(200); ESP.restart(); }
      Serial.println("OTA password not set: needs 8-40 characters, no spaces");
    }
    in = "";
  }
}

// Why the box last restarted (item 417). The run time before a restart is kept in memory that survives everything but a power cut.
Preferences prefs; String ssid, pass;
RTC_NOINIT_ATTR uint32_t rtcMagic, rtcUp; uint32_t boots = 0, lastUp = 0; bool lastUpOk = false; const char *resetWhy = "unknown";
void bootNote() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: resetWhy = "power on"; break;
    case ESP_RST_EXT: resetWhy = "reset button"; break;
    case ESP_RST_SW: resetWhy = "restarted by the software"; break;
    case ESP_RST_PANIC: resetWhy = "software crash"; break;
    case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: resetWhy = "software hung (watchdog)"; break;
    case ESP_RST_BROWNOUT: resetWhy = "low voltage"; break;
    default: break;
  }
  lastUpOk = esp_reset_reason() != ESP_RST_POWERON && rtcMagic == 0x46534750; lastUp = lastUpOk ? rtcUp : 0;
  rtcMagic = 0x46534750; rtcUp = 0;
  prefs.begin("fsgps", false); boots = prefs.getUInt("boots", 0) + 1; prefs.putUInt("boots", boots);
  ssid = prefs.getString("ssid", ""); pass = prefs.getString("pass", ""); prefs.end();
}

const int GPS_PORT = 10112, LED_PIN = 2, BTN_PIN = 0;   // LED_PIN: the blue LED on the DevKit (on = high)
const char *AP_NAME = "FairSeas-GPS-setup";

WiFiUDP udp;
WebServer web(80);
DNSServer dns;
bool portal = false;

// ---------------------------------------------------------------- GPS state (for the status page)
// >>> sendto (27 Dec 2026, item 403): where the data goes. Wi-Fi repeats a packet to one device until it arrives, but never a
// broadcast, and a router may hold broadcasts back. So:
//   auto (normal)  straight to the Pi; to every device while the Pi does not answer (or no address is set)
//   pi             always straight to the Pi
//   all            always to every device (broadcast)
// Once a second the box asks "$PFSGP,<n>" straight at the Pi; the anchor alarm service there answers "$PFSGA,<n>".
// In auto the Pi counts as there for SENDTO_OK_MS after an answer: well inside the 10 s after which the watch has "no GPS".
// EEPROM 140..: 'T','1', mode, the Pi's address (4 bytes).
enum { SEND_AUTO = 0, SEND_PI = 1, SEND_ALL = 2 };
const uint32_t SENDTO_OK_MS = 4000, SENDTO_ASK_MS = 1000; const int EE_SENDTO = 140, SENDTO_PORT = 10113;
struct { uint8_t mode = SEND_AUTO, ip[4] = {0, 0, 0, 0}; uint32_t seq = 0, askAt = 0, ackAt = 0, direct = 0, all = 0, switches = 0; bool acked = false, wasDirect = false; } sendto_;
bool sendtoHasIp() { return sendto_.ip[0] != 0; }
bool sendtoPiOk(uint32_t now) { return sendto_.acked && now - sendto_.ackAt < SENDTO_OK_MS; }
bool sendtoDirect(uint32_t now) {   // true: this packet goes straight to the Pi
  if (sendto_.mode == SEND_ALL || !sendtoHasIp()) return false;
  return sendto_.mode == SEND_PI || sendtoPiOk(now);
}
bool sendtoIpOk(const uint8_t *a) { return a[0] >= 1 && a[0] <= 223 && a[0] != 127 && a[3] != 0 && a[3] != 255; }   // a single device's address
bool sendtoParse(const char *t, uint8_t *a) {   // "192.168.1.50" -> 4 numbers; anything else = false
  int n = 0, v = -1, digits = 0;
  for (;; t++) {
    if (*t >= '0' && *t <= '9') { v = (v < 0 ? 0 : v) * 10 + (*t - '0'); if (++digits > 3 || v > 255) return false; }
    else if (*t == '.' || *t == 0) { if (v < 0 || n > 3) return false; a[n++] = v; v = -1; digits = 0; if (*t == 0) break; }
    else return false;
  }
  return n == 4 && sendtoIpOk(a);
}
bool sendtoAnswer(const char *t, uint32_t now) {   // "$PFSGA,<n>*cs": the answer to one of the last questions
  if (strncmp(t, "$PFSGA,", 7) != 0) return false;
  uint8_t cs = 0; const char *p = t + 1; while (*p && *p != '*') cs ^= (uint8_t)*p++;
  if (*p != '*' || strtol(p + 1, nullptr, 16) != cs) return false;
  uint32_t n = strtoul(t + 7, nullptr, 10); if (n == 0 || n > sendto_.seq || sendto_.seq - n > 5) return false;
  sendto_.acked = true; sendto_.ackAt = now; return true;
}
// <<< sendto

// >>> pack (28 Dec 2026, item 417): several of the GPS's lines in one message, whole and unchanged. The ESP8266 box sent every line
// alone: 27 messages a second, over half of them satellite details. Now:
//   position, speed, time, accuracy (every line that is not GSV / GSA): together, once the GPS is quiet for PACK_QUIET_MS
//   satellites (GSV, GSA): one full round every 2 s (the Pi's satellite page drops them after 10 s)
// A message never splits a line (Signal K does not join pieces) and holds at most PACK_MAX characters: one Wi-Fi packet, and less
// than the displays' 1500. "$PFSGP" stays alone: the anchor service on the Pi only knows it that way.
const int PACK_MAX = 1400;
const uint32_t PACK_QUIET_MS = 20, PACK_HOLD_MS = 300, SAT_EVERY_MS = 1900, SAT_LEN_MS = 700;
struct Pack { char b[PACK_MAX + 1]; int n = 0; uint32_t first = 0; };
Pack packPos, packSat; uint32_t satStart = 0; bool satAny = false;
void udpSend(const char *b, int n);
void packFlush(Pack &p) { if (p.n) { p.b[p.n] = 0; udpSend(p.b, p.n); } p.n = 0; }
void packAdd(Pack &p, const char *s, uint32_t now) {
  int l = strlen(s); if (l + 2 > PACK_MAX) return;
  if (p.n + l + 2 > PACK_MAX) packFlush(p);
  if (!p.n) p.first = now;
  memcpy(p.b + p.n, s, l); p.n += l; p.b[p.n++] = '\r'; p.b[p.n++] = '\n';
}
bool packIsSat(const char *s) { return strlen(s) > 6 && s[1] != 'P' && (!strncmp(s + 3, "GSV", 3) || !strncmp(s + 3, "GSA", 3)); }
bool packLine(const char *s, uint32_t now) {   // one checked line, without its line end; false: left out on purpose
  if (!packIsSat(s)) { packAdd(packPos, s, now); return true; }
  if (!satAny || now - satStart >= SAT_EVERY_MS) { satAny = true; satStart = now; }
  if (now - satStart >= SAT_LEN_MS) return false;   // a round starts with the GPS's own round and lasts well under a second
  packAdd(packSat, s, now); return true;
}
void packStep(uint32_t now, uint32_t lastByte) {
  bool quiet = now - lastByte >= PACK_QUIET_MS;
  if (packPos.n && (quiet || now - packPos.first >= PACK_HOLD_MS)) packFlush(packPos);
  if (packSat.n && (quiet || now - packSat.first >= PACK_HOLD_MS)) packFlush(packSat);
}
// <<< pack
bool packOn = true; const int EE_PACK = 150;   // off: every line in a message of its own, as the ESP8266 box did (for other equipment)

struct { uint32_t lines = 0, bad = 0, sent = 0, lastLine = 0, gst = 0, lastGst = 0, gstTries = 0; int fixQ = -1, sats = -1; float hdop = NAN;
         String lastRmc, lastGga, lastGstLine, lastAck; } gps;
// GST (8 Dec 2026, item 47): the position error estimate in metres. The AG3352 sends it only when switched on with
// PAIR062,<type>,<rate> (type 8 = GST, 1 = every fix); the setting may not survive a power cut, so it is sent again
// whenever no GST has arrived for 10 s (every 15 s, after 10 tries only every 5 min).
const char *GST_ON = "PAIR062,8,1";
// SBAS (8 Dec 2026, item 49): corrections from WAAS / EGNOS / MSAS ... whichever is in view (PAIR410,1 = on;
// PAIR411 asks, the GPS answers $PAIR411,<0|1>). Sent together with the GST switch-on (a GPS that lost GST after a
// power cut lost this too), and asked every 5 min; switched on again if it reads off.
const char *SBAS_ON = "PAIR410,1", *SBAS_ASK = "PAIR411";
struct { int state = -1; uint32_t at = 0, tries = 0, askAt = 0, asks = 0; String ack; } sbas;   // state: -1 unknown, 0 off, 1 on
// DGPS source (9 Dec 2026, item 54): PAIR410 only makes the GPS search SBAS satellites; to USE their corrections the
// DGPS source must be SBAS: PAIR400,2 (0 none, 1 RTCM, 2 SBAS); PAIR401 asks, answer $PAIR401,<mode>.
const char *DGPS_SBAS = "PAIR400,2", *DGPS_ASK = "PAIR401";
struct { int mode = -1; uint32_t tries = 0; String ack; } dgps;
void sendGps(const String &body);
String pairLog[4], sbasSats; uint32_t sbasSeen = 0;   // last GPS replies; last SBAS satellite in view (status page)
String field(const String &s, int n) {   // n-th comma field (0 = the sentence id)
  int st = 0; for (int i = 0; i < n; i++) { st = s.indexOf(',', st); if (st < 0) return ""; st++; }
  int e = s.indexOf(',', st); int star = s.indexOf('*', st);
  if (e < 0 || (star >= 0 && star < e)) e = star; return e < 0 ? s.substring(st) : s.substring(st, e);
}
bool checksumOk(const String &s) {   // $....*HH
  int star = s.lastIndexOf('*'); if (s[0] != '$' || star < 0 || star + 3 > (int)s.length()) return false;
  uint8_t cs = 0; for (int i = 1; i < star; i++) cs ^= (uint8_t)s[i];
  return strtol(s.substring(star + 1, star + 3).c_str(), nullptr, 16) == cs;
}
void handleLine(const String &s) {
  gps.lines++; gps.lastLine = millis();
  if (!checksumOk(s)) { gps.bad++; return; }
  String id = s.substring(3, 6);
  if (id == "GGA") { gps.lastGga = s; String q = field(s, 6), n = field(s, 7), h = field(s, 8);
                     gps.fixQ = q.length() ? q.toInt() : -1; gps.sats = n.length() ? n.toInt() : -1; gps.hdop = h.length() ? h.toFloat() : NAN; }
  if (id == "RMC") gps.lastRmc = s;
  if (id == "GST") { gps.gst++; gps.lastGst = millis(); gps.lastGstLine = s; }
  if (s.startsWith("$PAIR001,062")) gps.lastAck = s;   // the GPS's answer to PAIR062 (last field 0 = done)
  if (s.startsWith("$PAIR001,410")) sbas.ack = s;
  if (s.startsWith("$PAIR")) { for (int i = 3; i > 0; i--) pairLog[i] = pairLog[i - 1]; pairLog[0] = String(millis() / 1000) + " s: " + s; }
  if (id == "GSV") {   // SBAS satellites: NMEA ids 33-64 (PRN 120-151), with their signal strength
    for (int k = 4; k <= 16; k += 4) { String sv = field(s, k); int n = sv.toInt();
      if (n >= 33 && n <= 64) { String snr = field(s, k + 3); sbasSeen = millis(); sbasSats = "PRN " + String(n + 87) + " snr " + (snr.length() ? snr : String("-")); } }
  }
  if (s.startsWith("$PAIR411,")) {
    String v = field(s, 1); sbas.state = v.length() ? v.toInt() : -1; sbas.at = millis();
    if (sbas.state == 0 && sbas.tries < 10) { sendGps(SBAS_ON); sbas.tries++; sbas.askAt = millis() - 295000UL; }   // on, ask again in 5 s
  }
  if (s.startsWith("$PAIR001,400")) dgps.ack = s;
  if (s.startsWith("$PAIR401,")) {
    String v = field(s, 1); dgps.mode = v.length() ? v.toInt() : -1;
    if (dgps.mode != 2 && dgps.mode >= 0 && dgps.tries < 10) { sendGps(DGPS_SBAS); dgps.tries++; sbas.askAt = millis() - 295000UL; }
  }
  if (WiFi.status() == WL_CONNECTED) {
    if (packOn) { if (packLine(s.c_str(), millis())) gps.sent++; }
    else { String o = s + "\r\n"; udpSend(o.c_str(), o.length()); gps.sent++; }
  }
}
IPAddress piIp() { return IPAddress(sendto_.ip[0], sendto_.ip[1], sendto_.ip[2], sendto_.ip[3]); }
void udpSend(const char *b, int n) {   // one message, straight to the Pi or to every device
  if (WiFi.status() != WL_CONNECTED) return;
  bool d = sendtoDirect(millis());
  if (d != sendto_.wasDirect) { sendto_.wasDirect = d; sendto_.switches++; }
  udp.beginPacket(d ? piIp() : IPAddress(255, 255, 255, 255), GPS_PORT); udp.write((const uint8_t *)b, n); udp.endPacket();
  if (d) sendto_.direct++; else sendto_.all++;
}
void sendtoStep() {   // ask the Pi once a second, take its answers
  static bool up = false;
  if (WiFi.status() != WL_CONNECTED) { up = false; return; }
  if (!up) { udp.stop(); up = udp.begin(SENDTO_PORT); if (!up) return; }
  for (int k = 0; k < 8 && udp.parsePacket() > 0; k++) {
    char b[40]; int n = udp.read(b, sizeof b - 1); b[n > 0 ? n : 0] = 0;
    if (sendtoHasIp() && udp.remoteIP() == piIp()) sendtoAnswer(b, millis());
  }
  uint32_t now = millis();
  if (sendto_.mode == SEND_ALL || !sendtoHasIp() || now - sendto_.askAt < SENDTO_ASK_MS) return;
  sendto_.askAt = now;
  char q[24], tail[6]; int n = snprintf(q, sizeof q, "PFSGP,%u", (unsigned)++sendto_.seq);
  uint8_t cs = 0; for (int i = 0; i < n; i++) cs ^= (uint8_t)q[i];
  snprintf(tail, sizeof tail, "*%02X\r\n", cs);
  udp.beginPacket(piIp(), GPS_PORT); udp.write((const uint8_t *)"$", 1); udp.write((const uint8_t *)q, n); udp.write((const uint8_t *)tail, 5); udp.endPacket();
}
void sendtoSave() {
  EEPROM.write(EE_SENDTO, 'T'); EEPROM.write(EE_SENDTO + 1, '1'); EEPROM.write(EE_SENDTO + 2, sendto_.mode);
  for (int i = 0; i < 4; i++) EEPROM.write(EE_SENDTO + 3 + i, sendto_.ip[i]);
  EEPROM.write(EE_PACK, packOn ? 'C' : 'S'); EEPROM.commit();
}
void sendtoLoad() {   // nothing (valid) stored: auto without an address = to every device, combined
  packOn = EEPROM.read(EE_PACK) != 'S';
  if (EEPROM.read(EE_SENDTO) != 'T' || EEPROM.read(EE_SENDTO + 1) != '1' || EEPROM.read(EE_SENDTO + 2) > SEND_ALL) return;
  uint8_t a[4]; for (int i = 0; i < 4; i++) a[i] = EEPROM.read(EE_SENDTO + 3 + i);
  sendto_.mode = EEPROM.read(EE_SENDTO + 2); if (sendtoIpOk(a)) memcpy(sendto_.ip, a, 4);
}
void sendGps(const String &body) {   // a command to the GPS, without $ and *CS (e.g. "PAIR050,1000")
  uint8_t cs = 0; for (unsigned i = 0; i < body.length(); i++) cs ^= (uint8_t)body[i];
  char tail[6]; snprintf(tail, sizeof tail, "*%02X\r\n", cs);
  GpsSerial.print("$" + body + tail);
}

// ---------------------------------------------------------------- web pages
String htmlEsc(const String &s) { String o; for (unsigned i = 0; i < s.length(); i++) { char c = s[i]; if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else if (c == '"') o += "&quot;"; else o += c; } return o; }
const char *STYLE = "<meta name=viewport content='width=device-width,initial-scale=1'><style>body{font-family:sans-serif;max-width:460px;margin:24px auto;padding:0 16px}"
                    "input{width:100%;padding:10px;margin:6px 0 14px;font-size:16px;box-sizing:border-box}button{padding:12px 20px;font-size:16px}"
                    "td{padding:3px 10px 3px 0;vertical-align:top}code{font-size:12px;word-break:break-all}</style>";
String sendMsg;   // answer to the last "Save" of the setting below
String sendtoHtml() {   // "Send GPS data to": the choice, the Pi's address, and what happens now
  uint32_t now = millis(); bool ok = sendtoPiOk(now), ip = sendtoHasIp();
  String st;
  if (sendto_.mode == SEND_ALL) st = F("Sending to every device. No check that the Pi receives it.");
  else if (!ip) st = F("<b>No address set.</b> Sending to every device.");
  else if (ok) { st = F("Sending straight to the Pi. It answered "); st += String((now - sendto_.ackAt) / 1000); st += F(" s ago."); }
  else if (sendto_.mode == SEND_AUTO) st = F("<b>The Pi is not answering.</b> Sending to every device until it does.");
  else st = F("<b>The Pi is not answering.</b> Its GPS data may be lost.");
  String h = F("<form method=post action=/sendto>");
  const char *v[] = {"auto", "pi", "all"};
  for (int i = 0; i < 3; i++) {
    h += F("<label style='display:block;margin:0 0 8px'><input type=radio style='width:auto;margin:0 8px 0 0' name=mode value="); h += v[i]; if (sendto_.mode == i) h += F(" checked"); h += '>';
    h += i == 0 ? F("Automatic (recommended)<br><small>Straight to the Pi. To every device if the Pi stops answering.</small>") :
         i == 1 ? F("Only the Pi<br><small>Never to other devices.</small>") : F("Every device<br><small>Broadcast. A router may hold these back.</small>");
    h += F("</label>");
  }
  h += F("<label style='display:block;margin:0 0 8px'><input type=checkbox style='width:auto;margin:0 8px 0 0' name=pack value=1"); if (packOn) h += F(" checked");
  h += F(">Combine messages (recommended)<br><small>Off: one line per message, for equipment that needs it.</small></label>");
  h += F("Address of the Pi: <input name=ip inputmode=decimal placeholder=192.168.1.50 style='width:130px;padding:4px;margin:0' value='"); if (ip) h += piIp().toString();
  h += F("'> <button style='padding:4px 10px'>Save</button></form>"); if (sendMsg.length()) { h += F("<small>"); h += sendMsg; h += F("</small><br>"); }
  return h + st;
}
void handleSendto() {
  String m = web.arg("mode"), t = web.arg("ip"); t.trim(); uint8_t a[4];
  int mode = m == "auto" ? SEND_AUTO : m == "pi" ? SEND_PI : m == "all" ? SEND_ALL : -1;
  if (mode < 0) sendMsg = F("Not saved: choose where to send.");
  else if ((t.length() || mode != SEND_ALL) && !sendtoParse(t.c_str(), a)) sendMsg = F("Not saved: enter an address like 192.168.1.50.");
  else {
    sendto_.mode = mode; if (t.length()) memcpy(sendto_.ip, a, 4);
    packOn = web.hasArg("pack"); packPos.n = packSat.n = 0;
    sendto_.acked = false; sendto_.askAt = millis() - SENDTO_ASK_MS; sendtoSave(); sendMsg = F("Saved.");
  }
  web.sendHeader("Location", "/"); web.send(303, "text/plain", "");
}
void handleStatus() {
  const char *q[] = {"no fix", "GPS fix", "DGPS / SBAS fix", "PPS", "RTK", "float RTK", "estimated", "manual", "simulation"};
  bool live = gps.lastLine && millis() - gps.lastLine < 3000;
  String h = String("<!doctype html><title>FairSeas GPS</title>") + STYLE + F("<script>var e=0;['input','focusin'].forEach(function(t){addEventListener(t,function(v){if(v.target.name)e=1})});"
             "setInterval(function(){if(!e)location.reload()},") + (calRun.on ? "2000" : "5000") + F(")</script><h2>FairSeas GPS box</h2><table>");
  h += "<tr><td>GPS data</td><td>" + String(live ? "receiving" : "<b>none</b> (check the green wire on D25 and power)") + "</td></tr>";
  h += "<tr><td>Fix</td><td>" + String(gps.fixQ >= 0 && gps.fixQ <= 8 ? q[gps.fixQ] : "-") + "</td></tr>";
  h += "<tr><td>Satellites used</td><td>" + (gps.sats >= 0 ? String(gps.sats) : String("-")) + "</td></tr>";
  h += "<tr><td>HDOP</td><td>" + (isnan(gps.hdop) ? String("-") : String(gps.hdop, 1)) + "</td></tr>";
  String g;
  if (gps.lastGst && millis() - gps.lastGst < 3000) {   // $..GST,time,rms,major,minor,orient,latErr,lonErr,altErr
    String la = field(gps.lastGstLine, 6), lo = field(gps.lastGstLine, 7), al = field(gps.lastGstLine, 8);
    g = "lat &plusmn;" + (la.length() ? la : String("?")) + " m, lon &plusmn;" + (lo.length() ? lo : String("?")) + " m, alt &plusmn;" + (al.length() ? al : String("?")) + " m";
  } else g = gps.gst ? String("stopped") : String("not received yet");
  h += "<tr><td>Accuracy (GST)</td><td>" + g + "<br><small>" + String(gps.gst) + " GST, switch-on sent " + String(gps.gstTries) + "x" +
       (gps.lastAck.length() ? ", reply " + htmlEsc(gps.lastAck) : String("")) + "</small></td></tr>";
  h += "<tr><td>SBAS</td><td>search " + String(sbas.state == 1 ? "on" : sbas.state == 0 ? "<b>off</b>" : "unknown") +
       ", corrections source " + String(dgps.mode == 2 ? "SBAS" : dgps.mode == 0 ? "<b>none</b>" : dgps.mode == 1 ? "<b>RTCM</b>" : "unknown") +
       (gps.fixQ == 2 ? ", corrections in use" : ", no corrections in the fix yet") + "<br><small>switch-on sent " + String(sbas.tries) + "x" +
       (sbas.ack.length() ? ", reply " + htmlEsc(sbas.ack) : String("")) + "; source set " + String(dgps.tries) + "x" +
       (dgps.ack.length() ? ", reply " + htmlEsc(dgps.ack) : String("")) + "<br>SBAS satellite in view: " +
       (sbasSeen && millis() - sbasSeen < 10000 ? sbasSats : String("none")) + "</small></td></tr>";
  h += "<tr><td>GPS replies</td><td><small>";
  for (int i = 0; i < 4; i++) if (pairLog[i].length()) h += htmlEsc(pairLog[i]) + "<br>";
  h += "</small></td></tr>";
  h += "<tr><td>Send GPS data to</td><td>" + sendtoHtml() + "</td></tr>";
  // heading (item 92)
  float ho = hdgOut();
  String hd = isnan(ho) ? String("-") : String(ho, 1) + "&deg; magnetic";
  if (!isnan(ho) && devCount()) hd += "</b><br><small>card correction " + String(devAt(imu.hdg), 1) + "&deg; (box " + String(imu.hdg, 1) + "&deg;)</small><b>";
  h += "<tr><td><b>Heading</b></td><td><b style='font-size:22px'>" + hd + "</b><br><small>" +
       (cal.valid ? (calRun.on ? String("calibrating: not sent") : String("sent to the Pi (heading 5 times a second)")) : String("<b>compass not calibrated: not sent</b>")) +
       "<br>compass alone " + (isnan(imu.magHdg) ? String("-") : String(imu.magHdg, 1) + "&deg;") + ", field " + String(imu.field, 2) + " G, mounting offset " + String(cal.mount, 1) +
       "&deg;</small></td></tr>";
  h += "<tr><td>Heel / pitch</td><td>" + String(imu.roll, 1) + "&deg; / " + String(imu.pitch, 1) + "&deg;<br><small>rate of turn " + String(imu.rot, 0) +
       "&deg;/min; gyro bias " + (imu.biasOk ? String("learned") : String("learning (keep still)")) + "; " + String(imu.n) + " readings, " + String(imu.bad) + " failed</small></td></tr>";
  String cr;
  String secs = String((millis() - calRun.start) / 1000) + " s";
  if (calRun.on && calRun.is3d)
    cr = "<b>3D calibrating</b> (" + secs + "): hold the box at its mounting spot and turn it slowly in every direction - nose up and down, on each side, upside down. Coverage X <b>" +
         String(cal3dPct(0)) + "%</b> Y <b>" + String(cal3dPct(1)) + "%</b> Z <b>" + String(cal3dPct(2)) + "%</b> (all need 75%+). <a href='/cal?do=finish'>Finish and save</a> &middot; <a href='/cal?do=cancel'>Cancel</a>";
  else if (calRun.on)
    cr = "<b>Circle calibrating</b> (" + secs + "): turn the boat slowly, always the same way, at least one full circle (turned " + String((int)fabsf(calRun.turn)) +
         "&deg; so far). <a href='/cal?do=finish'>Finish and save</a> &middot; <a href='/cal?do=cancel'>Cancel</a>";
  else {
    cr = String("3D: <b>") + (cal.has3d ? "done" : "not done") + "</b> &middot; circle: <b>" + (cal.hasCircle ? "done" : "not done") + "</b>" + (cal.valid && cal.flip ? " (compass mirrored, fixed)" : "") +
         "<br>1. <a href='/cal?do=start3d'>Start 3D calibration</a> <small>(box in hand at its spot, turned every way)</small>"
         "<br>2. <a href='/cal?do=start'>Start circle calibration</a> <small>(box fixed, the boat turning a full circle)</small>";
  }
  if (calMsg.length()) cr += "<br><small>" + htmlEsc(calMsg) + "</small>";
  h += "<tr><td>Compass calibration</td><td>" + cr + "<form action=/mount style='margin-top:6px'>Real heading now: <input name=heading style='width:80px;padding:4px;margin:0' inputmode=decimal> <button style='padding:4px 10px'>Set</button></form>"
       "<small>sets the mounting offset so the heading matches (e.g. from the steering compass or a known course)</small></td></tr>";
  // deviation card (item 109)
  String dc = "<table style='margin:4px 0'><tr><td><b>Slot</b></td><td><b>Box</b></td><td><b>Deviation</b></td></tr>";
  for (int i = 0; i < 8; i++)
    dc += String("<tr><td>") + DEV_NAMES[i] + "</td><td>" + (dev.h[i] >= 0 ? String(dev.h[i] / 10.0f, 1) + "&deg;" : String("-")) + "</td><td>" +
          (dev.h[i] >= 0 ? String(dev.d[i] >= 0 ? "+" : "") + String(dev.d[i] / 10.0f, 1) + "&deg;" : String("-")) + "</td></tr>";
  dc += "</table><form action=/dev style='margin-top:4px'>On a known course, real magnetic heading: <input name=heading style='width:80px;padding:4px;margin:0' inputmode=decimal> <button style='padding:4px 10px'>Record</button></form>"
        "<small>fills the slot nearest the box's heading; between slots the correction is interpolated. Set the mounting offset first. " +
        String(devCount()) + " of 8 recorded. <a href='/dev?do=clear'>Clear card</a></small>";
  h += "<tr><td>Deviation card</td><td>" + dc + "</td></tr>";
  h += "<tr><td>Gyro / accel</td><td>" + htmlEsc(bmiText()) + "</td></tr>";
  h += "<tr><td>Compass</td><td>" + htmlEsc(qmcText()) + "</td></tr>";
  h += "<tr><td>I2C bus</td><td>" + (sens.found.length() ? sens.found : String("nothing answers")) + "<br><small>SCL D22, SDA D21; checked " + String((millis() - sens.at) / 1000) + " s ago</small></td></tr>";
  h += "<tr><td>Sentences</td><td>" + String(gps.lines) + " read, " + gps.bad + " bad checksum, " + gps.sent + " sent to UDP " + GPS_PORT + "<br><small>in messages, with the heading: " + String(sendto_.direct) + " straight to the Pi, " + String(sendto_.all) + " to every device</small></td></tr>";
  h += String("<tr><td>Last restart</td><td>") + resetWhy + (lastUpOk ? ", after running " + String(lastUp / 60) + " min" : String("")) + "<br><small>started " + String(boots) + " times in all</small></td></tr>";
  h += "<tr><td>Wi-Fi</td><td>" + htmlEsc(WiFi.SSID()) + ", " + WiFi.RSSI() + " dBm, up " + String(millis() / 60000) + " min</td></tr>";
  h += "<tr><td>Firmware</td><td>" + String(BUILD) + ", updates over Wi-Fi " + String(otaPw.length() ? "on" : "<b>off</b> (no OTA password set over USB)") + "</td></tr></table>";
  h += "<p><code>" + htmlEsc(gps.lastGga) + "<br>" + htmlEsc(gps.lastRmc) + "</code></p>";
  web.send(200, "text/html", h);
}
void handleSetupPage() {
  int n = WiFi.scanNetworks(); String opts;
  for (int i = 0; i < n; i++) opts += "<option value=\"" + htmlEsc(WiFi.SSID(i)) + "\">";
  String h = String("<!doctype html><title>FairSeas GPS</title>") + STYLE + "<h2>FairSeas GPS: Wi-Fi</h2><form method=post action=/save>"
             "<label>Wi-Fi network</label><input name=ssid list=nets autocomplete=off value=\"" + htmlEsc(ssid) + "\"><datalist id=nets>" + opts +
             "</datalist><label>Wi-Fi password</label><input name=pass type=password autocomplete=off><button>Save and restart</button></form>";
  web.send(200, "text/html", h);
}
void handleSave() {
  String s = web.arg("ssid"), p = web.arg("pass"); s.trim();
  if (!s.length()) { web.send(400, "text/plain", "Choose a Wi-Fi network first."); return; }
  web.send(200, "text/html", String(STYLE) + "<p>Saved. The GPS restarts and joins the network.</p>");
  prefs.begin("fsgps", false); prefs.putString("ssid", s); if (p.length() || s != ssid) prefs.putString("pass", p); prefs.end();   // empty keeps the saved one
  delay(1500); ESP.restart();
}
void startPortal() {
  portal = true;
  WiFi.disconnect(); WiFi.mode(WIFI_AP_STA); WiFi.softAP(AP_NAME);
  dns.start(53, "*", WiFi.softAPIP());
}
void startWeb() {   // one set of handlers: the page depends on the mode
  web.on("/", []() { if (portal) handleSetupPage(); else handleStatus(); });
  // /info: who this is, for update-all.ps1 (no secrets, no login)
  web.on("/info", []() {
    String j = String("{\"name\":\"GPS box\",\"host\":\"fairseas-gps32\",\"role\":\"gps\",\"build\":\"") + BUILD + "\",\"ip\":\"" + WiFi.localIP().toString() +
               "\",\"rssi\":" + WiFi.RSSI() + ",\"uptime_s\":" + (millis() / 1000) + ",\"ota\":" + (otaPw.length() ? "true" : "false") +
               ",\"free_heap\":" + ESP.getFreeHeap() + ",\"i2c\":\"" + sens.found + "\",\"bmi160\":" + (sens.bmiId == 0xD1 ? "true" : "false") +
               ",\"qmc5883p\":" + (sens.qmcId == 0x80 ? "true" : "false") +
               ",\"send_to\":\"" + (sendto_.mode == SEND_AUTO ? "auto" : sendto_.mode == SEND_PI ? "pi" : "all") + "\",\"direct_now\":" + (sendtoDirect(millis()) ? "true" : "false") +
               ",\"pi_answer_ms\":" + (sendto_.acked ? String(millis() - sendto_.ackAt) : String("null")) + ",\"sent_direct\":" + sendto_.direct + ",\"sent_all\":" + sendto_.all +
               ",\"switches\":" + sendto_.switches + ",\"combine\":" + (packOn ? "true" : "false") + ",\"lines_read\":" + gps.lines + ",\"lines_bad\":" + gps.bad + ",\"lines_sent\":" + gps.sent +
               ",\"min_heap\":" + ESP.getMinFreeHeap() + ",\"reset\":\"" + resetWhy + "\",\"boots\":" + boots + ",\"ran_before_s\":" + (lastUpOk ? String(lastUp) : String("null")) + "}";
    web.send(200, "application/json", j);
  });
  // compass calibration and mounting offset (item 92); /compass = the numbers as JSON
  web.on("/cal", []() {
    String d = web.arg("do");
    if (d == "start") { calStart(false); calMsg = "Circle calibration started."; }
    else if (d == "start3d") { calStart(true); calMsg = "3D calibration started."; }
    else if (d == "finish" && calRun.on) calMsg = calFinish();
    else if (d == "cancel") { calRun.on = false; calMsg = "Calibration cancelled, nothing changed."; }
    web.sendHeader("Location", "/"); web.send(302, "text/plain", "");
  });
  web.on("/dev", []() {   // deviation card (item 109)
    if (web.arg("do") == "clear") { devClear(); if (cal.valid) devSave(); calMsg = "Deviation card cleared."; }
    else if (web.hasArg("heading") && web.arg("heading").length()) calMsg = devRecord(wrap360(web.arg("heading").toFloat()));
    web.sendHeader("Location", "/"); web.send(302, "text/plain", "");
  });
  web.on("/sendto", HTTP_POST, handleSendto);   // item 403: mode=auto|pi|all, ip=<the Pi's address>
  web.on("/mount", []() {
    if (web.hasArg("heading") && !isnan(imu.hdg)) { float want = web.arg("heading").toFloat(); cal.mount = wrap180(cal.mount + wrap180(want - hdgOut())); imu.hdg = NAN; calMsg = "Mounting offset set to " + String(cal.mount, 1) + " degrees."; }
    else if (web.hasArg("deg")) { cal.mount = wrap180(web.arg("deg").toFloat()); imu.hdg = NAN; calMsg = "Mounting offset set to " + String(cal.mount, 1) + " degrees."; }
    if (cal.valid) saveCal(); else calMsg += " (kept until restart: calibrate the compass to store it)";
    web.sendHeader("Location", "/"); web.send(302, "text/plain", "");
  });
  web.on("/compass", []() {
    float ho = hdgOut();
    String dj = "["; for (int i = 0; i < 8; i++) { if (i) dj += ","; dj += dev.h[i] >= 0 ? "[" + String(dev.h[i] / 10.0f, 1) + "," + String(dev.d[i] / 10.0f, 1) + "]" : String("null"); } dj += "]";
    String j = "{\"heading\":" + (isnan(ho) ? String("null") : String(ho, 1)) + ",\"boxHeading\":" + (isnan(imu.hdg) ? String("null") : String(imu.hdg, 1)) +
               ",\"deviation\":" + (isnan(imu.hdg) ? String("0") : String(devAt(imu.hdg), 1)) + ",\"card\":" + dj + ",\"mag\":" + (isnan(imu.magHdg) ? String("null") : String(imu.magHdg, 1)) +
               ",\"roll\":" + String(imu.roll, 1) + ",\"pitch\":" + String(imu.pitch, 1) + ",\"rot\":" + String(imu.rot, 1) + ",\"field\":" + String(imu.field, 3) +
               ",\"accel\":[" + String(imu.a[0], 3) + "," + String(imu.a[1], 3) + "," + String(imu.a[2], 3) + "],\"gyro\":[" + String(imu.g[0], 2) + "," + String(imu.g[1], 2) + "," + String(imu.g[2], 2) +
               "],\"magRaw\":[" + String(imu.m[0], 0) + "," + String(imu.m[1], 0) + "," + String(imu.m[2], 0) + "],\"biasOk\":" + (imu.biasOk ? "true" : "false") +
               ",\"cal\":{\"valid\":" + (cal.valid ? "true" : "false") + ",\"flip\":" + cal.flip + ",\"mount\":" + String(cal.mount, 1) + ",\"running\":" + (calRun.on ? (calRun.is3d ? "\"3d\"" : "\"circle\"") : "false") + ",\"has3d\":" + (cal.has3d ? "true" : "false") + ",\"hasCircle\":" + (cal.hasCircle ? "true" : "false") +
               ",\"coverage\":[" + cal3dPct(0) + "," + cal3dPct(1) + "," + cal3dPct(2) + "]" +
               ",\"turned\":" + String(calRun.turn, 0) + "},\"n\":" + imu.n + ",\"bad\":" + imu.bad + "}";
    web.send(200, "application/json", j);
  });
  if (otaPw.length()) httpUpdater.setup(&web, "/update", "fairseas", otaPw);
  web.on("/save", HTTP_POST, []() { if (portal) handleSave(); else web.send(403, "text/plain", "Hold BOOT for 3 s first."); });
  web.onNotFound([]() { if (portal) { web.sendHeader("Location", "http://192.168.4.1/"); web.send(302, "text/plain", ""); } else web.send(404, "text/plain", "Not found"); });
  web.begin();
}

// ---------------------------------------------------------------- setup / loop
void setup() {
  Serial.begin(115200); delay(200);
  loadOtaPw(); bootNote();
  Serial.printf("\nFairSeas GPS box (ESP32) %s. OTA password %s.\nLast restart: %s; started %lu times.\n", BUILD, otaPw.length() ? "stored" : "NOT set", resetWhy, (unsigned long)boots);
  // item 98: I2C bus recovery. A reset of the ESP in the middle of a sensor read leaves the sensor holding SDA low
  // (the sensors keep their power); 9 clock pulses + a STOP free it. Also reports the line levels (both should be 1).
  pinMode(SDA_PIN, INPUT_PULLUP); pinMode(SCL_PIN, INPUT_PULLUP); delay(1);
  int sda0 = digitalRead(SDA_PIN), scl0 = digitalRead(SCL_PIN);
  for (int k = 0; k < 9 && digitalRead(SDA_PIN) == LOW; k++) { pinMode(SCL_PIN, OUTPUT); digitalWrite(SCL_PIN, LOW); delayMicroseconds(10); pinMode(SCL_PIN, INPUT_PULLUP); delayMicroseconds(10); }
  pinMode(SDA_PIN, OUTPUT); digitalWrite(SDA_PIN, LOW); delayMicroseconds(10); pinMode(SDA_PIN, INPUT_PULLUP); delayMicroseconds(10);   // STOP
  Serial.printf("I2C lines: SDA %d SCL %d before, SDA %d SCL %d after recovery\n", sda0, scl0, digitalRead(SDA_PIN), digitalRead(SCL_PIN));
  Wire.begin(SDA_PIN, SCL_PIN); Wire.setClock(400000);
  sensorCheck(); loadCal(); devLoad(); sendtoLoad(); imuInit();
  Serial.printf("I2C bus: %s\n", sens.found.length() ? sens.found.c_str() : "nothing answers");
  Serial.printf("Gyro / accel: %s\nCompass: %s\n", bmiText().c_str(), qmcText().c_str());
  Serial.printf("Compass calibration: %s, mounting offset %.1f\n", cal.valid ? "stored" : "NOT done (no heading sent)", cal.mount);
  Serial.printf("GPS on GPIO %d at 115200 baud, UDP port %d, messages %s.\n", GPS_RX, GPS_PORT, packOn ? "combined" : "one line each");
  GpsSerial.setRxBufferSize(4096);     // the GPS sends 1.3 kB a second; room for a slow web page
  GpsSerial.begin(115200, SERIAL_8N1, GPS_RX, GPS_TX);
  pinMode(LED_PIN, OUTPUT); digitalWrite(LED_PIN, LOW); pinMode(BTN_PIN, INPUT_PULLUP);
  WiFi.persistent(false); WiFi.setHostname("fairseas-gps32");
  if (!ssid.length()) { startPortal(); startWeb(); return; }
  WiFi.mode(WIFI_STA); WiFi.setSleep(false);
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN); WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);   // the strongest access point, not the first found
  WiFi.begin(ssid.c_str(), pass.c_str());
  startWeb();
}

void loop() {
  uint32_t now = millis();
  otaPwPoll();
  if (portal) dns.processNextRequest();
  web.handleClient();
  if (!portal) sendtoStep();
  rtcUp = now / 1000;

  static uint32_t lastRetry = 0;   // Wi-Fi gone for 30 s: join again from the start
  if (portal || WiFi.status() == WL_CONNECTED) lastRetry = now;
  else if (now - lastRetry > 30000) { lastRetry = now; WiFi.disconnect(); WiFi.begin(ssid.c_str(), pass.c_str()); }

  static uint32_t btnDown = 0;   // hold BOOT 3 s: Wi-Fi setup mode
  if (digitalRead(BTN_PIN) == LOW) { if (!btnDown) btnDown = now; else if (!portal && now - btnDown > 3000) startPortal(); }
  else btnDown = 0;

  static String line; static bool inLine = false; static uint32_t lastByte = 0;
  while (GpsSerial.available()) {
    char c = GpsSerial.read(); lastByte = millis();
    if (c == '$') { line = "$"; inLine = true; }
    else if (!inLine) continue;
    else if (c == '\r' || c == '\n') { if (line.length() > 6) handleLine(line); inLine = false; }
    else if (line.length() < 100) line += c; else inLine = false;
  }
  packStep(millis(), lastByte);

  now = millis();   // after reading: lastLine / lastGst may be newer than the first reading (no wrap-around)
  // GST: switch it on while the GPS talks but no GST has come for 10 s
  static uint32_t gstTry = 0;
  bool talking = gps.lastLine && now - gps.lastLine < 3000;
  if (talking && (!gps.lastGst || now - gps.lastGst > 10000) && (!gstTry || now - gstTry > (gps.gstTries < 10 ? 15000UL : 300000UL))) {
    sendGps(GST_ON); sendGps(SBAS_ON); sbas.tries++; sendGps(DGPS_SBAS); dgps.tries++;
    gstTry = now; if (!gstTry) gstTry = 1; gps.gstTries++;
  }
  // SBAS: ask 5 s after start-up, then every 5 min; switch on again if the GPS says off
  // every 5 min; every 15 s while an answer is still missing (e.g. after a restart; the first ask can go unanswered)
  uint32_t every = (sbas.state < 0 || dgps.mode < 0) && sbas.asks < 40 ? 15000UL : 300000UL;
  if (talking && now > 5000 && (!sbas.askAt || now - sbas.askAt > every)) {
    sendGps(SBAS_ASK); delay(20); sendGps(DGPS_ASK); sbas.asks++; sbas.askAt = now; if (!sbas.askAt) sbas.askAt = 1;
  }

  if (now - sens.at > 10000) {   // sensors: again every 10 s (a few ms); set up again if one came back
    sensorCheck();
    if ((sens.bmiId == 0xD1) != imu.bmiOk || (sens.qmcId == 0x80) != imu.qmcOk) imuInit();
  }
  imuStep(); headingOut();

  // LED: short blink per second with a fix, slow blink without, off without GPS data
  bool live = gps.lastLine && now - gps.lastLine < 3000, fix = live && gps.fixQ > 0;
  uint32_t ph = now % 1000;
  digitalWrite(LED_PIN, live && (fix ? ph < 60 : ph < 500));
  delay(1);
}
