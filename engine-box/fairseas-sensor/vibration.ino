// ===================================================================================
//  Engine vibration (MPU-6050 accelerometer on I2C: SDA GPIO 21, SCL GPIO 22, address 0x68 with AD0 open / GND).
//  Goal: watch the engine's vibration over time, so a change (a loose mount, a worn bearing, a misfire, a bent
//  shaft) shows up as a trend long before it is heard. For real readings the MPU-6050 has to be bolted to the
//  engine (or its bracket); on the box itself it only feels the hull.
//
//  The accelerometer is read 1000 times a second (FIFO, in a task of its own). Every 1024 samples (~1 s) each axis
//  gets a Hann-windowed FFT; the power spectra are averaged over the 10 s between broadcasts. From that, 5..400 Hz
//  only (no gravity, no waves):
//    rms          overall vibration, m/s2 (all axes), and per axis x / y / z
//    peak         biggest shock in the 10 s, m/s2 (high-passed at ~5 Hz)
//    f1 / a1      strongest frequency (Hz) and its level (m/s2 rms); f2 / a2 the next one (at least 3 Hz away)
//    low / mid / high   level in 5-40 Hz (shaft turning), 40-120 Hz (firing, 2x / 3x), 120-400 Hz (bearings, injectors)
//    running      1 when the overall level is above RUN_RMS (the engine running); runTime = hours meter in s (kept)
//  Sent every 10 s next to $PFSEN:
//    $PFSVB,<name>,<ok>,<rms>,<x>,<y>,<z>,<peak>,<f1>,<a1>,<f2>,<a2>,<low>,<mid>,<high>,<running>,<runTime s>*CS
// ===================================================================================
#include <Wire.h>

const uint8_t MPU_ADDR = 0x68;
const int VB_FS = 1000, VB_N = 1024;          // sample rate (Hz), FFT length (~1 s)
const float VB_FMIN = 5, VB_FMAX = 400;       // analysis band (Hz)
const float RUN_RMS = 0.30f;                  // m/s2: above this the engine counts as running (to be tuned aboard)
const float G = 9.80665f, ACC_LSB = 8192.0f;  // +-4 g range

struct VibResult {
  bool ok = false; float rms = NAN, x = NAN, y = NAN, z = NAN, peak = NAN, f1 = NAN, a1 = NAN, f2 = NAN, a2 = NAN,
  low = NAN, mid = NAN, high = NAN; bool running = false;
};
VibResult finishPeriod();   // declared here, after VibResult (the IDE's own declarations would come before it)
VibResult vib; portMUX_TYPE vibMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool mpuOk = false; uint8_t mpuWho = 0;
uint32_t runSecs = 0;   // engine hours meter (s), saved now and then

// ---------------------------------------------------------------- MPU-6050 registers
void mpuW(uint8_t r, uint8_t v) { Wire.beginTransmission(MPU_ADDR); Wire.write(r); Wire.write(v); Wire.endTransmission(); }
int mpuR(uint8_t r, uint8_t *b, int n) {
  Wire.beginTransmission(MPU_ADDR); Wire.write(r); if (Wire.endTransmission(false)) return 0;
  int got = Wire.requestFrom((int)MPU_ADDR, n); for (int i = 0; i < got; i++) b[i] = Wire.read(); return got;
}
void mpuFifoReset() { mpuW(0x6A, 0x04); delay(2); mpuW(0x6A, 0x40); }   // clear the FIFO, then keep it on
bool mpuInit() {
  uint8_t w = 0; if (mpuR(0x75, &w, 1) != 1) return false;   // WHO_AM_I (0x68 for a real MPU-6050; clones differ)
  mpuWho = w;
  mpuW(0x6B, 0x80); delay(100);      // reset
  mpuW(0x6B, 0x01); delay(10);       // wake, clock from the gyro PLL
  mpuW(0x1A, 0x01);                  // DLPF 1: accel ~184 Hz bandwidth, 1 kHz internal rate
  mpuW(0x19, 0x00);                  // sample rate 1 kHz / (1 + 0)
  mpuW(0x1C, 0x08);                  // accel +-4 g
  mpuW(0x23, 0x08);                  // FIFO: accelerometer only (6 bytes a sample)
  mpuFifoReset();
  return true;
}

// ---------------------------------------------------------------- FFT (radix 2, in place)
void fft(float *re, float *im, int n) {
  for (int i = 1, j = 0; i < n; i++) {
    int bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit;
    if (i < j) { float t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
  }
  for (int len = 2; len <= n; len <<= 1) {
    float ang = -2 * PI / len, wr = cosf(ang), wi = sinf(ang);
    for (int i = 0; i < n; i += len) {
      float cr = 1, ci = 0;
      for (int k = 0; k < len / 2; k++) {
        int a = i + k, b = a + len / 2;
        float tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
        re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
        float nr = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = nr;
      }
    }
  }
}

// ---------------------------------------------------------------- analysis
float sx[VB_N], sy[VB_N], sz[VB_N]; int sn = 0;                 // one window of samples (m/s2)
float fre[VB_N], fim[VB_N], hann[VB_N], hannS2 = 0;
float psd[VB_N / 2], psdAx[3][VB_N / 2]; int nWin = 0;          // power per bin, summed over the windows of this 10 s
float hpPrev[3], hpOut[3], peakAcc = 0;                         // ~5 Hz high-pass for the peak
const float HP_A = 0.969f;                                      // RC / (RC + dt), fc ~5 Hz at 1 kHz

void addWindow() {
  float *ax[3] = {sx, sy, sz};
  for (int a = 0; a < 3; a++) {
    float m = 0; for (int i = 0; i < VB_N; i++) m += ax[a][i]; m /= VB_N;
    for (int i = 0; i < VB_N; i++) { fre[i] = (ax[a][i] - m) * hann[i]; fim[i] = 0; }
    fft(fre, fim, VB_N);
    for (int k = 1; k < VB_N / 2; k++) {   // one-sided mean-square per bin (Parseval with the window's power)
      float p = 2 * (fre[k] * fre[k] + fim[k] * fim[k]) / (VB_N * hannS2);
      psdAx[a][k] += p; psd[k] += p;
    }
  }
  nWin++;
}
// called every 10 s: turn the averaged spectrum into the numbers above, then start a new average
VibResult finishPeriod() {
  VibResult r; r.ok = mpuOk && nWin > 0;
  if (r.ok) {
    const float df = (float)VB_FS / VB_N; int k0 = ceilf(VB_FMIN / df), k1 = min(VB_N / 2 - 1, (int)(VB_FMAX / df));
    auto band = [&](const float *p, float f0, float f1) { double s = 0; int a = max(k0, (int)ceilf(f0 / df)), b = min(k1, (int)(f1 / df));
      for (int k = a; k <= b; k++) s += p[k]; return (float)sqrt(s / nWin); };
    r.rms = band(psd, VB_FMIN, VB_FMAX);
    r.x = band(psdAx[0], VB_FMIN, VB_FMAX); r.y = band(psdAx[1], VB_FMIN, VB_FMAX); r.z = band(psdAx[2], VB_FMIN, VB_FMAX);
    r.low = band(psd, VB_FMIN, 40); r.mid = band(psd, 40, 120); r.high = band(psd, 120, VB_FMAX);
    // strongest two peaks: level = the bins around the peak (a Hann window spreads a tone over ~3 bins);
    // frequency refined between bins (parabola through the log powers)
    auto peakAt = [&](int skipK, float &f, float &a) {
      int best = -1; for (int k = k0 + 1; k < k1; k++) {
        if (skipK >= 0 && abs(k - skipK) * df < 3) continue;
        if (psd[k] >= psd[k - 1] && psd[k] >= psd[k + 1] && (best < 0 || psd[k] > psd[best])) best = k; }
      if (best < 0) { f = NAN; a = NAN; return -1; }
      float l = logf(psd[best - 1] + 1e-12f), c = logf(psd[best] + 1e-12f), rr = logf(psd[best + 1] + 1e-12f);
      float d = (l - 2 * c + rr) != 0 ? 0.5f * (l - rr) / (l - 2 * c + rr) : 0;
      f = (best + constrain(d, -0.5f, 0.5f)) * df;
      double s = 0; for (int k = max(k0, best - 2); k <= min(k1, best + 2); k++) s += psd[k]; a = sqrt(s / nWin);
      return best;
    };
    int b1 = peakAt(-1, r.f1, r.a1); peakAt(b1, r.f2, r.a2);
    r.peak = peakAcc;
    r.running = r.rms >= RUN_RMS;
  }
  memset(psd, 0, sizeof psd); memset(psdAx, 0, sizeof psdAx); nWin = 0; peakAcc = 0;
  return r;
}

// ---------------------------------------------------------------- the sampling task
volatile bool vibTake = false;   // set by loop() every 10 s: publish this period
volatile uint32_t dbgReads = 0, dbgBytes = 0, dbgOvf = 0, dbgMaxCnt = 0;   // diagnostics, printed every 10 s
void vibTask(void *) {
  uint8_t buf[120];   // the ESP32 Wire buffer takes 128 bytes a request: 20 samples at a time
  for (;;) {
    if (!mpuOk) {   // not found (yet): try again every 5 s
      if (mpuInit()) { mpuOk = true; Serial.printf("MPU-6050 found (WHO_AM_I 0x%02X): engine vibration on\n", mpuWho); }
      else { vTaskDelay(pdMS_TO_TICKS(5000)); continue; }
    }
    uint8_t c[2];
    if (mpuR(0x72, c, 2) != 2) { mpuOk = false; Serial.println("MPU-6050 lost"); continue; }
    int cnt = (c[0] << 8) | c[1];
    dbgReads = dbgReads + 1; dbgBytes = dbgBytes + cnt; if ((uint32_t)cnt > dbgMaxCnt) dbgMaxCnt = cnt;
    // overflow (FIFO full: 1024 bytes on a genuine MPU-6050, 512 on clones like this one): start the window again
    uint8_t ist = 0; mpuR(0x3A, &ist, 1);
    if ((ist & 0x10) || cnt >= 1000 || (mpuWho != 0x68 && cnt >= 510)) { dbgOvf = dbgOvf + 1; mpuFifoReset(); sn = 0; vTaskDelay(pdMS_TO_TICKS(2)); continue; }
    cnt -= cnt % 6;
    while (cnt > 0) {
      int n = min(cnt, (int)sizeof buf); if (mpuR(0x74, buf, n) != n) break; cnt -= n;
      for (int i = 0; i < n; i += 6) {
        float v[3];
        for (int a = 0; a < 3; a++) v[a] = (int16_t)((buf[i + a * 2] << 8) | buf[i + a * 2 + 1]) / ACC_LSB * G;
        sx[sn] = v[0]; sy[sn] = v[1]; sz[sn] = v[2];
        static bool hpInit = false;   // start the high-pass from the first reading (no 1 g step at start-up)
        if (!hpInit) { for (int a = 0; a < 3; a++) { hpPrev[a] = v[a]; hpOut[a] = 0; } hpInit = true; }
        float pk2 = 0;
        for (int a = 0; a < 3; a++) { hpOut[a] = HP_A * (hpOut[a] + v[a] - hpPrev[a]); hpPrev[a] = v[a]; pk2 += hpOut[a] * hpOut[a]; }
        float pk = sqrtf(pk2); if (pk > peakAcc) peakAcc = pk;
        if (++sn == VB_N) { addWindow(); sn = 0; }
      }
    }
    if (vibTake) { VibResult r = finishPeriod(); portENTER_CRITICAL(&vibMux); vib = r; portEXIT_CRITICAL(&vibMux); vibTake = false; }
    vTaskDelay(pdMS_TO_TICKS(10));   // ~60 bytes in the FIFO by the next read (512 = 85 ms on a clone)
  }
}
void vibStart() {
  for (int i = 0; i < VB_N; i++) { hann[i] = 0.5f - 0.5f * cosf(2 * PI * i / (VB_N - 1)); hannS2 += hann[i] * hann[i]; }
  Wire.begin(21, 22, 400000);
  prefs.begin("fssensor", true); runSecs = prefs.getUInt("runsecs", 0); prefs.end();
  xTaskCreatePinnedToCore(vibTask, "vib", 4096, nullptr, 2, nullptr, 1);
}

// from loop() every 10 s: close the period, count the hours meter, broadcast
String num3(float v) { return isnan(v) ? String("") : String(v, 3); }
void vibSend() {
  if (mpuOk) { vibTake = true; for (uint32_t t0 = millis(); vibTake && millis() - t0 < 200; ) delay(5); }   // close this 10 s period
  VibResult r; portENTER_CRITICAL(&vibMux); r = vib; portEXIT_CRITICAL(&vibMux);
  if (!mpuOk) r.ok = false;
  if (dbgOvf) Serial.printf("MPU-6050: FIFO overflowed %lu times in 10 s\n", (unsigned long)dbgOvf);   // samples lost
  dbgReads = 0; dbgBytes = 0; dbgMaxCnt = 0; dbgOvf = 0;
  static uint32_t lastSave = 0, savedSecs = 0;
  if (r.ok && r.running) runSecs += SAMPLE_MS / 1000;
  if (runSecs != savedSecs && millis() - lastSave > 600000UL) {   // save at most every 10 minutes (flash wear)
    prefs.begin("fssensor", false); prefs.putUInt("runsecs", runSecs); prefs.end(); savedSecs = runSecs; lastSave = millis();
  }
  if (!r.ok) { sendLine("PFSVB," + cleanName() + ",0,,,,,,,,,,,,,0," + String(runSecs)); return; }
  sendLine("PFSVB," + cleanName() + ",1," + num3(r.rms) + "," + num3(r.x) + "," + num3(r.y) + "," + num3(r.z) + "," + num3(r.peak) + "," +
           num1(r.f1) + "," + num3(r.a1) + "," + num1(r.f2) + "," + num3(r.a2) + "," + num3(r.low) + "," + num3(r.mid) + "," + num3(r.high) +
           "," + (r.running ? "1" : "0") + "," + String(runSecs));
  Serial.printf("Vibration %.3f m/s2 (x %.3f y %.3f z %.3f) peak %.2f  %.1f Hz %.3f / %.1f Hz %.3f  %s\n", r.rms, r.x, r.y, r.z, r.peak,
                r.f1, r.a1, r.f2, r.a2, r.running ? "RUNNING" : "quiet");
}
