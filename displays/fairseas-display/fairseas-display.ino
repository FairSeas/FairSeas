/*
  FairSeas helm display - step 3: two swipeable screens (Guition ESP32-4848S040, 480x480)

  Look and colours follow the tablet Weather app (github.com/FairSeas/Weather).
    Screens, left to right (starts on Weather):
    "Forecast": next 15 hours every 3 h, and 5 days with rain, temperature, wind and waves
    "Weather": sky-gradient hero card + Wind, Rain, Visibility, Sun & Moon
    "Sea":      Waves and Tides, each on a large card
    "Settings": brightness, and choose Wi-Fi (scan + on-screen keyboard) and location (place search)
  Over Wi-Fi: firmware updates with ArduinoOTA (host "fairseas", password made on the device and
  printed only on USB serial) and a live log page at http://<board-ip>/.
  Swipe left/right to change screen, tap to refresh now. Settings are stored in
  NVS flash (Preferences), so they survive power-off and re-flashing.

  Data: Open-Meteo forecast + marine APIs (refreshed every 10 min). Moon phase and
  moonrise/moonset are computed on the board. Each frame is drawn into a PSRAM
  canvas and pushed in one go (no flicker).

  Arduino IDE setup
    Board:            ESP32S3 Dev Module   (ESP32 Arduino core 3.x)
    Flash size:       16MB      Partition scheme: 16M Flash (3MB APP / 9.9MB FATFS)
    PSRAM:            OPI PSRAM
    USB CDC On Boot:  Disabled  (Serial goes to the CH340 / UART port)
  Libraries (Library Manager): "GFX Library for Arduino" (moononournation),
    "ArduinoJson" v7, "U8g2" (fonts only)
*/
#include <U8g2lib.h>
#include <Arduino_GFX_Library.h>
#include <Wire.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <mbedtls/platform.h>          // secure downloads work in the external memory (item 392)
#include <freertos/idf_additions.h>    // task stacks in the external memory
#include <ArduinoJson.h>
#include <time.h>
#include <Preferences.h>
#include <ArduinoOTA.h>
#include <WebServer.h>
#include <WiFiUdp.h>
#include <HTTPUpdateServer.h>
#include <Update.h>
#include "ui_types.h"
#include "anchor_spot.h"
#include "anchor_guess.h"
#include "depth_calc.h"
#include "smooth.h"
#include "smooth_fonts.h"
volatile bool benchHold = false; uint32_t stripsDone = 0;
bool flushPart = false; uint8_t flushRow[60];   // flushPart: only the marked panel strips can have changed
int gfxMode = GFX_PARTS; bool benchOn = false, shotAlerts = false, partsStale = true; uint32_t rDraw = 0, rFlush = 0;   // smooth.ino, zparts.ino (item 176)
BenchStat live;   // the normal redraws since the mode was chosen
#include "panel_access.h"
// Flash (NVS) writes stall the RGB panel (this core's LCD driver isn't IRAM-safe), and the picture can stay shifted.
// The driver's own restart-in-VSYNC (and esp_lcd_rgb_panel_restart) doesn't clear it, so after a save we fully reset
// the LCD peripheral: esp_lcd_panel_reset + esp_lcd_panel_init (same frame buffer, transmission starts from the top).
// Tested 2026-11-24: a reset 0.15 s after the save didn't hold, a later one in a quiet moment did, so it runs twice:
// 0.5 s after the save and again at 2 s (after the confirmation message has been drawn and cleared).
uint32_t resyncAt[2] = {0, 0};   // pending full panel resets (millis), see loop()
void panelResyncSoon() { uint32_t n = millis(); resyncAt[0] = (n + 500) | 1; resyncAt[1] = (n + 2000) | 1; }

// ---------------------------------------------------------------- log: USB serial + the last 16 KB for the Wi-Fi log page
// Everything printed with Serial.* goes to the USB port as before and is also kept (timestamped)
// in PSRAM, served at http://<board-ip>/log. Use Serial0 directly for anything that must stay off Wi-Fi.
class TeeLog : public Print {
public:
  void begin(unsigned long baud) { Serial0.begin(baud); }
  size_t write(uint8_t c) override { put(c); return 1; }
  size_t write(const uint8_t *b, size_t n) override { for (size_t i = 0; i < n; i++) put(b[i]); return n; }
  String text() {   // oldest first
    String s; if (!buf) return s;
    s.reserve(N + 1);
    if (full) s.concat(buf + head, N - head);
    s.concat(buf, head);
    return s;
  }
private:
  static const int N = 16384; char *buf = nullptr; int head = 0; bool full = false, lineStart = true;
  void ring(char c) { if (!buf) buf = (char *)ps_malloc(N); if (!buf) return; buf[head++] = c; if (head == N) { head = 0; full = true; } }
  void put(uint8_t c) {
    Serial0.write(c);
    if (lineStart) {
      char st[16]; time_t t = time(nullptr);
      if (t > 1700000000) { struct tm lt; localtime_r(&t, &lt); strftime(st, sizeof st, "%H:%M:%S ", &lt); }
      else snprintf(st, sizeof st, "+%lus ", millis() / 1000);
      for (char *p = st; *p; p++) ring(*p);
      lineStart = false;
    }
    if (c != '\r') ring(c);
    if (c == '\n') lineStart = true;
  }
} Log;
#undef Serial
#define Serial Log

// ---- factory defaults: used only until something is saved on the Settings screen ----
// Wi-Fi is set on the device (Settings screen) and stored there, so no credentials live in this file.
// A new board with nothing saved boots to "No Wi-Fi connection"; tap it (or swipe to Settings) to choose a network.
const char* DEF_SSID = "";
const char* DEF_PASS = "";
const float DEF_LAT = 55.68, DEF_LON = 12.57;
const char* DEF_PLACE = "Copenhagen";
const int   DEF_TZOFF = 3600;   // seconds east of UTC; updated from the weather API
// --------------------------------------------------------------------------------------

struct Config {
  String ssid, pass, place; float lat, lon; int tzoff; int bright;
  int uLock;                // 1 = units locked: taps don't change units or the position format (item 224)
  int tu, wu, ru, vu, hu;   // units: temp C/F, wind kts/km/h/mph/m/s, rain mm/in, visibility km/nm, waves+tides m/ft
  int su;                   // boat speed unit: 0 kts, 1 mph, 2 km/h, 3 m/s (tap the Speed screen; Settings sets wind and boat speed together)
  int startPage;            // screen shown at power-on (press and hold a screen to choose it)
  float shallow;            // shallow-depth alarm, metres below keel
  int alarmOn;              // shallow alarm switched on (1) / off (0)
  int theme;                // Speed/Wind/Depth colours: 0 Normal, 1 Day, 2 Night (swipe up/down to change)
  int apView;               // AUTO screen view in standby: 0 WIND (wind vane), 1 HDG (compass); tap the title
  int windTrue;            // wind ring screen shows true wind (1) or apparent (0); tap "AWS"/"TWS"
  int hdgView;             // 1 = Combined + WIND show the heading compass (HDG); 2 = WIND shows the north-up compass (CMP)
                           // (WIND: AWS -> TWS -> HDG -> CMP; Combined: AWS -> TWS -> HDG)
  int roles;               // display roles, switched on/off one by one (bits, at least one): R_NAV instrument screens + NMEA,
                           // R_WX weather screens + download, R_MON engine room / sensor boxes
  int pageMask;            // screens shown on this display (bit = page number); Settings is always reachable
  String dname;            // display name, e.g. "Helm" (Wi-Fi host name fairseas-helm)
  int reefOn;              // reefing alarm on/off (sail-plan pop-up on the WIND / Combined screen)
  int sail;                // sail plan that is up now: 0 full .. 5 no main (set by the crew)
  int posFmt;            // POSITION screen: 0 = deg + decimal minutes, 1 = deg min sec, 2 = decimal degrees; tap the position
  int trendOff;            // trend line hidden on these screens (bit = page number); tap "10:00" / "log"
  int shot;               // /screen capture page allowed (1) / off (0); switch with /screen?on=0 or ?on=1
  int anchorOn;            // anchor watch (ANCHOR screen): 1 = anchor down, alarm armed (shared with the other displays)
  double aLat, aLon;       // where the anchor was dropped (GPS fix when the icon was held), decimal degrees
  float aRad;              // alarm radius (m; float so 5 ft steps stay exact)
  int aAhead;              // rode out, whole metres (the older sync field)
  float aRode;             // the same, exact (m): 80 ft stays 80 ft
  float aBow, aGps, aMarg; // bow above the water, GPS behind the bow, extra margin (m): set on the anchor page, sent by the Pi
  int aFrom;               // 1 = the alarm distance follows the rode
  int aSpot;               // 1 = the suggested anchor spot was answered at this anchoring (Move or Keep): not suggested again
  int aZoom;               // ANCHOR plot zoom, % bigger circle (test; 0..25)
  float aHdg;              // heading at the drop (NAN = none known: no nudge)
  String skHost;           // Signal K server (host name or IP) for live instrument data; "" = off, NMEA 0183 UDP only (signalk.ino)
  int rot;                 // picture turn on the panel, degrees clockwise: 0 / 90 / 180 / 270 (270 = -90); touch follows.
                           // For a display mounted turned (9 Dec 2026, item 57); set with /setup?rot=270
} cfg;

// ---- unit conversion (data is kept in C, kts, mm, km, m; converted only for display) ----
const char *WU_NAME[] = {"kts", "km/h", "mph", "m/s"}; const float WU_F[] = {1, 1.852, 1.15078, 0.514444};
const char *wuName() { return WU_NAME[cfg.wu]; }
const char *ruName() { return cfg.ru ? "in" : "mm"; }
const char *vuName() { return cfg.vu == 2 ? "mi" : cfg.vu ? "nm" : "km"; }   // visibility km / nm / mi (mi item 271)
const char *huName() { return cfg.hu ? "ft" : "m"; }
float tConv(float c) { return cfg.tu ? c * 9 / 5 + 32 : c; }
String windS(float kts) {
  if (isnan(kts)) return "-";
  float v = kts * WU_F[cfg.wu];
  return (cfg.wu == 3 && v < 9.95f && v >= 0.05f) ? String(v, 1) : String((int)lroundf(v));   // m/s gets a decimal when small; "0" not "0.0" (item 45)
}
const char *SU_NAME[] = {"kts", "mph", "km/h", "m/s"}; const float SU_F[] = {1, 1.15078, 1.852, 0.514444};   // m/s: one Speed unit in Settings (item 271)
const char *suName() { return SU_NAME[cfg.su]; }
float spdV(float kts) { return kts * SU_F[cfg.su]; }   // boat speed in the chosen unit
String rainS(float mm) { return cfg.ru ? String(mm / 25.4f, 1) : String((int)lroundf(mm)); }   // whole mm, inches to 0.1
String hgtS(float m, int dec) { return String(cfg.hu ? m * 3.28084f : m, dec); }
float hgtV(float m) { return cfg.hu ? m * 3.28084f : m; }   // live settings (see settings.ino)

#define PIN_BL  38
#define PIN_SDA 19
#define PIN_SCL 45

// Panel setup and timing for this exact board, as in the GFX library's
// ESP32_4848S040_86BOX_GUITION device definition (st7701 "type9" init).
Arduino_DataBus *bus = new Arduino_SWSPI(GFX_NOT_DEFINED /*DC*/, 39 /*CS*/, 48 /*SCK*/, 47 /*MOSI*/, GFX_NOT_DEFINED /*MISO*/);
Arduino_ESP32RGBPanel *rgb = new Arduino_ESP32RGBPanel(
    18 /*DE*/, 17 /*VSYNC*/, 16 /*HSYNC*/, 21 /*PCLK*/,
    11, 12, 13, 14, 0,            // R0..R4
    8, 20, 3, 46, 9, 10,          // G0..G5
    4, 5, 6, 7, 15,               // B0..B4
    1, 10, 8, 50,                 // hsync polarity, front porch, pulse, back porch
    1, 10, 8, 20,                 // vsync polarity, front porch, pulse, back porch
    0, 8000000,                   // pclk_active_neg, pixel clock (8 MHz = ~28 fps; 12 and 10 MHz left too little headroom:
                                  // a flash write during heavy drawing could leave the picture shifted, 2026-11-24)
    false, 0, 0,                  // big endian, de idle high, pclk idle high
    480 * 20);                    // bounce buffer: panel reads 20 lines at a time from internal RAM, so
                                  // (40 lines took ~77 KB of internal RAM and Wi-Fi / HTTPS started failing, 2026-11-24)
                                  // (tested 2026-11-24: without it the picture jitters on every redraw; with it a flash
                                  // write can leave the picture shifted until the driver is rebuilt, see panelRebuild())
                                  // Wi-Fi / flash / drawing traffic on PSRAM can't starve it (stutter, ghost lines)
Arduino_RGB_Display *gfx = new Arduino_RGB_Display(
    480, 480, rgb, 0, true, bus, GFX_NOT_DEFINED,
    st7701_type9_init_operations, sizeof(st7701_type9_init_operations));
SCanvas *cv = new SCanvas(480, 480, gfx);   // framebuffer in PSRAM; draws smoothly when smooth drawing is on (smooth.ino)
// Copy the finished canvas to the panel's frame buffer in strips with short pauses, instead of cv->flush()'s
// single 460 KB burst. Without a bounce buffer the LCD DMA reads PSRAM directly, and a burst copy starves it
// (lines jitter left/right on every redraw); the pauses leave PSRAM bandwidth for the panel. ~60 strips x 150 us.
const int FLUSH_BAND = 8;           // rows per strip
const int FLUSH_PAUSE_US = 150;     // pause after each strip
// Partial update (2026-11-24): a strip is only written to the panel's frame buffer when it differs from what the panel
// shows already, so a screen where just a number or an arrow moved costs a few strips instead of 460 KB of PSRAM
// writes (less load on the shared PSRAM bus that the panel is fed from). flushForceAll forces a full copy.
bool flushForceAll = true;
uint32_t flushStrips = 0, flushChanged = 0, flushCalls = 0, flushStatAt = 0;
// Turned display (9 Dec 2026, item 57): with cfg.rot set, each panel strip is first built turned from the canvas into
// rotStrip (internal RAM), then compared / copied as before. The canvas, the screenshots and all drawing stay upright.
//   rot 270 (-90, picture turned anticlockwise): panel (px,py) <- canvas (479-py, px)
//   rot  90 (picture turned clockwise):          panel (px,py) <- canvas (py, 479-px)
//   rot 180:                                     panel (px,py) <- canvas (479-px, 479-py)
uint16_t *rotStrip = nullptr;
void buildRotStrip(const uint16_t *src, int y0) {   // panel rows y0 .. y0+FLUSH_BAND-1 into rotStrip
  if (cfg.rot == 180) {
    for (int r = 0; r < FLUSH_BAND; r++) { const uint16_t *s = src + (size_t)(479 - y0 - r) * 480 + 479; uint16_t *o = rotStrip + r * 480; for (int px = 0; px < 480; px++) o[px] = *s--; }
    return;
  }
  // 90 / 270: the strip's rows are FLUSH_BAND neighbouring canvas columns, so read them a short run per canvas row
  // (cache friendly) and spread them over the strip's rows
  for (int px = 0; px < 480; px++) {
    if (cfg.rot == 270) { const uint16_t *s = src + (size_t)px * 480 + (479 - y0); for (int r = 0; r < FLUSH_BAND; r++) rotStrip[r * 480 + px] = s[-r]; }
    else { const uint16_t *s = src + (size_t)(479 - px) * 480 + y0; for (int r = 0; r < FLUSH_BAND; r++) rotStrip[r * 480 + px] = s[r]; }   // 90
  }
}
void panelFlush() {
  uint16_t *src = cv->getFramebuffer(), *dst = gfx->getFramebuffer();
  if (!src || !dst) { cv->flush(); return; }
  const size_t n = (size_t)FLUSH_BAND * 480 * 2;
  if (cfg.rot && !rotStrip) rotStrip = (uint16_t *)heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  bool turn = cfg.rot && rotStrip;
  static int lastRot = -1; if (cfg.rot != lastRot) { lastRot = cfg.rot; flushForceAll = true; }   // turn changed: copy all
  for (int y = 0; y < 480; y += FLUSH_BAND) {
    size_t off = (size_t)y * 480;
    const uint16_t *from = src + off;
    if (flushPart && !flushForceAll && !flushRow[y / FLUSH_BAND]) continue;
    if (turn) { buildRotStrip(src, y); from = rotStrip; }
    flushStrips++;
    if (!flushForceAll && memcmp(dst + off, from, n) == 0) continue;   // unchanged: leave it
    flushChanged++; stripsDone++;
    memcpy(dst + off, from, n);
    Cache_WriteBack_Addr((uint32_t)(dst + off), n);   // push this strip out of the cache to PSRAM for the DMA
    delayMicroseconds(FLUSH_PAUSE_US);
  }
  flushForceAll = false; flushPart = false; flushCalls++;
  if (millis() - flushStatAt > 60000) {   // once a minute: how much of the screen really changed
    if (flushCalls) Serial.printf("Panel updates: %lu frames, %lu%% of strips written\n", (unsigned long)flushCalls,
                                  (unsigned long)(flushStrips ? flushChanged * 100 / flushStrips : 0));
    flushStatAt = millis(); flushStrips = flushChanged = flushCalls = 0;
  }
}
// Rebuild the RGB panel driver from scratch: delete it (frees its frame buffer and bounce buffers), create a new one,
// point the display at the new frame buffer and copy the picture back. Resets (esp_lcd_panel_reset/init, restart)
// didn't clear a shift left by a flash write with bounce buffers on; a fresh driver starts aligned. One short blink.
struct RgbDispAccess : Arduino_RGB_Display {   // reach the protected frame buffer pointer
  static uint16_t *&fb(Arduino_RGB_Display *d) { return static_cast<RgbDispAccess *>(d)->_framebuffer; }
};
void panelRebuild() {
  uint32_t t0 = millis();
  esp_err_t e = esp_lcd_panel_del(rgbPanelHandle(rgb));
  uint16_t *fb = rgb->getFrameBuffer(480, 480);   // new panel + frame buffer (aborts if memory runs out)
  RgbDispAccess::fb(gfx) = fb;
  flushForceAll = true;   // new, empty frame buffer: copy everything
  panelFlush();
  Serial.printf("Panel rebuilt (%s) in %lu ms, free internal RAM %u\n", esp_err_to_name(e), (unsigned long)(millis() - t0),
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
}
void panelHardResync() {   // full LCD peripheral reset, keeps the frame buffer (see panelResyncSoon)
  esp_lcd_panel_handle_t h = rgbPanelHandle(rgb);
  esp_err_t a = esp_lcd_panel_reset(h), b = esp_lcd_panel_init(h);
  Serial.printf("Panel reset: %s / %s\n", esp_err_to_name(a), esp_err_to_name(b));
}

// ---------------------------------------------------------------- colours
constexpr uint16_t C(uint32_t rgb) { return ((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F); }
uint32_t mix(uint32_t a, uint32_t b, float t) {
  if (t < 0) t = 0; if (t > 1) t = 1;
  int r = ((a >> 16) & 255) + (((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * t);
  int g = ((a >> 8) & 255) + (((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * t);
  int bl = (a & 255) + (((int)(b & 255) - (int)(a & 255)) * t);
  return (r << 16) | (g << 8) | bl;
}
const uint32_t BG = 0x0b111c, PANEL = 0x131b29, MUT = 0x8fa0b6, TXT = 0xf2f6fb, BLU = 0x5cb8ff, HSUB = 0xc3cfdf;
const uint32_t LINE = 0x232b38;   // rgba(255,255,255,.07) over PANEL
const uint32_t SUBT = 0xa9b8cb;   // slightly brighter than MUT for small text on the small screen

// ---------------------------------------------------------------- fonts / text
#define F_LAB   u8g2_font_helvB12_tf
#define F_LABR  u8g2_font_helvR12_tf
#define F_DIAL  u8g2_font_helvB10_tf
#define F_TICK  u8g2_font_helvR12_tf
#define F_HDR   u8g2_font_helvR10_tf
#define F_SUB   u8g2_font_fur14_tf
#define F_ROW   u8g2_font_fub17_tf
#define F_PLACE u8g2_font_fub17_tf
#define F_DATE  u8g2_font_fur14_tf
#define F_COND  u8g2_font_fub17_tf
#define F_PRES  u8g2_font_fub14_tf
#define F_VAL   u8g2_font_fub35_tf
#define F_BIG   u8g2_font_fub42_tf
#define F_TEMP  u8g2_font_fur42_tf
#define F_DEG   u8g2_font_fur20_tf
#define F_TITLE u8g2_font_fub20_tf        // screen titles (same as F_ITXT on SPEED / WIND)
#define F_TILE  u8g2_font_logisoso58_tn   // tile / card numbers (WIND, RAIN, VISIBILITY, WAVES, TIDES): same digits as ENGINE ROOM

int textW(const uint8_t *f, const String &s) {
  cv->setFont(f); int16_t x1, y1; uint16_t w, h;
  cv->getTextBounds(s.c_str(), 0, 0, &x1, &y1, &w, &h); return w;
}
// align: 0 left, 1 centre, 2 right. y is the baseline. Returns x after the text.
int txt(const uint8_t *f, uint32_t col, int x, int y, const String &s, int align = 0) {
  int w = textW(f, s);
  if (align == 1) x -= w / 2; else if (align == 2) x -= w;
  putText(f, col, x, y, s);
  return x + w;
}

// ---------------------------------------------------------------- drawing helpers
void tline(float x0, float y0, float x1, float y1, float w, uint32_t col) {   // thick line
  int r = (int)(w / 2);   // width drawn: 2r + 1 pixels
    if (aaOn()) { aaCapsule(x0, y0, x1, y1, r + 0.5f, C(col)); return; }
  int n = max(1, (int)max(fabsf(x1 - x0), fabsf(y1 - y0)));
  for (int i = 0; i <= n; i++) { float t = (float)i / n; cv->fillCircle(lroundf(x0 + (x1 - x0) * t), lroundf(y0 + (y1 - y0) * t), w / 2, C(col)); }
}
void tri(float ax, float ay, float bx, float by, float cx_, float cy_, uint32_t col) {
  if (aaOn()) { float xs[3] = {ax, bx, cx_}, ys[3] = {ay, by, cy_}; poly(xs, ys, 3, col); return; }
  cv->fillTriangle(lroundf(ax), lroundf(ay), lroundf(bx), lroundf(by), lroundf(cx_), lroundf(cy_), C(col));
}
void upTri(int x, int y, uint32_t col, int s = 6) { tri(x, y - 2 * s, x - s, y - 1, x + s, y - 1, col); }   // ▲ sitting on baseline y
void dnTri(int x, int y, uint32_t col, int s = 6) { tri(x - s, y - 2 * s, x + s, y - 2 * s, x, y - 1, col); }   // ▼
void arrowGlyph(int cx, int cy, float deg, uint32_t col) {   // small arrow pointing at deg (0 = up, 90 = right)
  float a = deg * DEG_TO_RAD, s = sinf(a), c = cosf(a);
  auto P = [&](float x, float y, float &ox, float &oy) { ox = cx + x * c - y * s; oy = cy + x * s + y * c; };
  float x0, y0, x1, y1; P(0, 8, x0, y0); P(0, -3, x1, y1); tline(x0, y0, x1, y1, 2.6, col);
  float ax, ay, bx, by, tx, ty; P(0, -9, tx, ty); P(-6, -1, ax, ay); P(6, -1, bx, by); tri(tx, ty, ax, ay, bx, by, col);
}
const int CARD_R = 12;   // card corner radius on Weather / Sea / Forecast / Engine room
void card(int x, int y, int w, int h, int r) {
  cv->fillRoundRect(x, y, w, h, r, C(LINE));
  cv->fillRoundRect(x + 1, y + 1, w - 2, h - 2, r - 1, C(PANEL));
}
bool inRR(int px, int py, int w, int h, int r) {   // inside rounded rect of size w x h at 0,0
  int dx = px < r ? r - px : (px >= w - r ? px - (w - r - 1) : 0);
  int dy = py < r ? r - py : (py >= h - r ? py - (h - r - 1) : 0);
  return dx * dx + dy * dy <= r * r;
}

// ---------------------------------------------------------------- weather data
const int SLN = 31, SLNOW = 6;   // sea-level series: 6 h back .. 24 h ahead
struct Ext { bool hi; float v; char t[6]; };
struct Wx {
  bool ok = false;
  float t, feels, hum, pres, pres3 = NAN, ws, wd, wg, vis = NAN, tmax, tmin, rain24 = 0; int code = 0, rainProb = 0; bool day = true;
  char sunrise[6] = "--:--", sunset[6] = "--:--";
  bool marine = false; float wh = NAN, wp = NAN, wdir = NAN, sst = NAN, whMax = NAN; char whMaxT[6] = "";
  bool hasSL = false; float sl[SLN]; int slHour[SLN]; Ext ext[2]; int nExt = 0;
  // forecast screen: 6 columns every 3 h from now, and 5 days
  struct { int hour, code, prob; bool day; float t, ws, wd, wg; } fh[6]; int nFh = 0;
  struct { char dow[6]; int code, prob; float tmin, tmax, rain, ws, wg, wd, wave; } fd[5]; int nFd = 0;
} W;
bool lastFetchOk = false;
// The weather download runs in its own task on core 0 (weatherTask) so a slow or hanging download never freezes the
// instrument screens, NMEA or touch. It fills wxNew; the main loop takes it over in weatherPoll().
Wx wxNew; volatile bool wxReady = false, wxOk = false, wxBusy = false; volatile int wxTz = 0;

const char *CARD16[] = {"N","NNE","NE","ENE","E","ESE","SE","SSE","S","SSW","SW","WSW","W","WNW","NW","NNW"};
const char *card16(float d) { return CARD16[(int)lroundf(d / 22.5f) % 16]; }

const char *wxName(int c) {
  switch (c) {
    case 0: return "Clear sky"; case 1: return "Mostly clear"; case 2: return "Partly cloudy"; case 3: return "Overcast";
    case 45: return "Fog"; case 48: return "Rime fog"; case 51: return "Light drizzle"; case 53: return "Drizzle"; case 55: return "Heavy drizzle";
    case 56: case 57: return "Freezing drizzle"; case 61: return "Light rain"; case 63: return "Rain"; case 65: return "Heavy rain";
    case 66: case 67: return "Freezing rain"; case 71: return "Light snow"; case 73: return "Snow"; case 75: return "Heavy snow";
    case 77: return "Snow grains"; case 80: return "Light showers"; case 81: return "Showers"; case 82: return "Heavy showers";
    case 85: case 86: return "Snow showers"; case 95: return "Thunderstorm"; case 96: case 99: return "Thunder, hail";
  } return "";
}
Kind kind(int c) {
  if (c == 0) return K_CLEAR; if (c <= 2) return K_PCLOUD; if (c == 3) return K_CLOUD; if (c <= 48) return K_FOG;
  if (c <= 67 || (c >= 80 && c <= 82)) return K_RAIN; if (c <= 77 || c == 85 || c == 86) return K_SNOW; return K_STORM;
}

// Weather, sea and place-search answers are parsed into the external memory (PSRAM): the parser asks for many small
// pieces, which would otherwise come from the internal RAM that the secure download itself needs at the same time.
struct PsramAllocator : ArduinoJson::Allocator {
  void *allocate(size_t n) override { void *p = ps_malloc(n); return p ? p : malloc(n); }
  void deallocate(void *p) override { free(p); }
  void *reallocate(void *p, size_t n) override { return ps_realloc(p, n); }
} psAlloc;
// The secure connection itself too (item 392, 26 Dec 2026): it took about 50 KB of internal RAM during every weather download.
// Set first thing in setup(), before anything encrypts; internal RAM only if the external memory has no room.
void *tlsCalloc(size_t n, size_t size) {
  void *p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); return p ? p : heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
}
void tlsFree(void *p) { heap_caps_free(p); }
// A task with its stack in the external memory. Only for tasks that never write to flash (settings are saved by the main loop):
// that memory can't be reached during a flash write.
BaseType_t taskExt(TaskFunction_t fn, const char *name, uint32_t stack, TaskHandle_t *h) {
  if (xTaskCreatePinnedToCoreWithCaps(fn, name, stack, nullptr, 1, h, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) return pdPASS;
  return xTaskCreatePinnedToCore(fn, name, stack, nullptr, 1, h, 0);
}
bool getJSON(const String &url, JsonDocument &d) {
  WiFiClientSecure cl; cl.setInsecure();
  HTTPClient h; h.setTimeout(15000);
  h.begin(cl, url);
  int code = h.GET();
  Serial.printf("GET %s -> HTTP %d\n", url.substring(8, 40).c_str(), code);
  if (code != 200) { h.end(); return false; }
  DeserializationError e = deserializeJson(d, h.getString()); h.end();
  if (e) Serial.printf("JSON error: %s\n", e.c_str());
  return !e;
}
const char *weekdayName(const char *ymd) {   // "2026-11-21" -> "Sat"
  static const char *N[] = {"Thu", "Fri", "Sat", "Sun", "Mon", "Tue", "Wed"};   // 1970-01-01 was a Thursday
  int y = atoi(ymd), m = atoi(ymd + 5), d = atoi(ymd + 8);
  y -= m <= 2; int era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long days = era * 146097L + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;   // days since 1970-01-01
  return N[((days % 7) + 7) % 7];
}
void hhmm(const char *iso, char *out) { strncpy(out, iso + 11, 5); out[5] = 0; }   // "2026-11-19T07:48" -> "07:48"

bool fetchWeather() {
  if (WiFi.status() != WL_CONNECTED) return false;
  String ll = String("latitude=") + String(cfg.lat, 4) + "&longitude=" + String(cfg.lon, 4);
  JsonDocument d(&psAlloc);   // in external memory (getJSON)
  if (!getJSON("https://api.open-meteo.com/v1/forecast?" + ll +
      "&current=temperature_2m,apparent_temperature,relative_humidity_2m,is_day,weather_code,pressure_msl,wind_speed_10m,wind_direction_10m,wind_gusts_10m,visibility"
      "&hourly=pressure_msl,precipitation,precipitation_probability,temperature_2m,weather_code,is_day,wind_speed_10m,wind_direction_10m,wind_gusts_10m"
      "&daily=sunrise,sunset,temperature_2m_max,temperature_2m_min,weather_code,precipitation_sum,precipitation_probability_max,wind_speed_10m_max,wind_gusts_10m_max,wind_direction_10m_dominant"
      "&wind_speed_unit=kn&timezone=auto&past_hours=3&forecast_hours=25&forecast_days=5", d)) return false;
  Wx n;
  wxTz = d["utc_offset_seconds"] | cfg.tzoff;   // local time of the chosen place (follows DST); applied by weatherPoll()
  JsonObject c = d["current"];
  const char *ct = c["time"] | "";
  n.t = c["temperature_2m"]; n.feels = c["apparent_temperature"]; n.hum = c["relative_humidity_2m"];
  n.day = (int)(c["is_day"] | 1) == 1; n.code = c["weather_code"] | 0; n.pres = c["pressure_msl"];
  n.ws = c["wind_speed_10m"]; n.wd = c["wind_direction_10m"]; n.wg = c["wind_gusts_10m"];
  if (!c["visibility"].isNull()) n.vis = (float)c["visibility"] / 1000.0f;
  JsonArray ht = d["hourly"]["time"]; int ci = -1;
  for (int i = 0; i < (int)ht.size(); i++) if (strncmp(ht[i] | "", ct, 13) == 0) { ci = i; break; }
  if (ci >= 3) n.pres3 = d["hourly"]["pressure_msl"][ci - 3] | NAN;
  if (ci >= 0) {
    for (int k = 0; k < 24 && ci + k < (int)ht.size(); k++) n.rain24 += d["hourly"]["precipitation"][ci + k] | 0.0f;
    n.rainProb = d["hourly"]["precipitation_probability"][min(ci + 1, (int)ht.size() - 1)] | 0;
  }
  n.tmax = d["daily"]["temperature_2m_max"][0]; n.tmin = d["daily"]["temperature_2m_min"][0];
  hhmm(d["daily"]["sunrise"][0] | "0000-00-00T--:--", n.sunrise); hhmm(d["daily"]["sunset"][0] | "0000-00-00T--:--", n.sunset);

  // forecast: every 3 h from the current hour
  JsonObject hh = d["hourly"];
  for (int k = 0; ci >= 0 && k < 6 && ci + k * 3 < (int)ht.size(); k++) {
    int j = ci + k * 3; auto &f = n.fh[n.nFh++];
    f.hour = atoi((ht[j] | "0000-00-00T00:00") + 11); f.code = hh["weather_code"][j] | 0; f.prob = hh["precipitation_probability"][j] | 0;
    f.day = (int)(hh["is_day"][j] | 1) == 1; f.t = hh["temperature_2m"][j] | NAN;
    f.ws = hh["wind_speed_10m"][j] | NAN; f.wd = hh["wind_direction_10m"][j] | 0.0f; f.wg = hh["wind_gusts_10m"][j] | NAN;
  }
  // 5 days (wave maxima are filled in from the marine request below)
  JsonObject dd = d["daily"]; JsonArray dt = dd["time"];
  for (int k = 0; k < 5 && k < (int)dt.size(); k++) {
    auto &f = n.fd[n.nFd++]; const char *ds = dt[k] | "2000-01-01";
    if (k == 0) strcpy(f.dow, "Today"); else strcpy(f.dow, weekdayName(ds));
    f.code = dd["weather_code"][k] | 0; f.tmin = dd["temperature_2m_min"][k] | NAN; f.tmax = dd["temperature_2m_max"][k] | NAN;
    f.rain = dd["precipitation_sum"][k] | 0.0f; f.prob = dd["precipitation_probability_max"][k] | 0; f.ws = dd["wind_speed_10m_max"][k] | NAN; f.wg = dd["wind_gusts_10m_max"][k] | NAN;
    f.wd = dd["wind_direction_10m_dominant"][k] | 0.0f; f.wave = NAN;
  }

  JsonDocument m(&psAlloc);   // in external memory (getJSON)
  if (getJSON("https://marine-api.open-meteo.com/v1/marine?" + ll +
      "&hourly=wave_height,wave_period,wave_direction,sea_surface_temperature,sea_level_height_msl"
      "&daily=wave_height_max&timezone=auto&past_hours=6&forecast_hours=30&forecast_days=5", m)) {
    JsonArray mdt = m["daily"]["time"];   // match days by date, not by position
    for (int k = 0; k < n.nFd; k++) for (int i = 0; i < (int)mdt.size(); i++)
      if (strcmp(mdt[i] | "", d["daily"]["time"][k] | "-") == 0) { JsonVariant v = m["daily"]["wave_height_max"][i]; if (!v.isNull()) n.fd[k].wave = v; break; }
    JsonObject mh = m["hourly"]; JsonArray mt = mh["time"]; int mi = -1, N = mt.size();
    for (int i = 0; i < N; i++) if (strncmp(mt[i] | "", ct, 13) == 0) { mi = i; break; }
    if (mi >= 0 && !mh["wave_height"][mi].isNull()) {
      n.marine = true; n.wh = mh["wave_height"][mi]; n.wp = mh["wave_period"][mi] | NAN; n.wdir = mh["wave_direction"][mi] | NAN;
      n.sst = mh["sea_surface_temperature"][mi] | NAN;
      for (int j = mi; j < min(N, mi + 24); j++) { JsonVariant v = mh["wave_height"][j];
        if (!v.isNull() && (isnan(n.whMax) || (float)v > n.whMax)) { n.whMax = v; hhmm(mt[j] | "0000-00-00T--:--", n.whMaxT); } }
    }
    if (mi >= SLNOW && mi - SLNOW + SLN <= N) {
      n.hasSL = true;
      for (int k = 0; k < SLN; k++) { int j = mi - SLNOW + k; JsonVariant v = mh["sea_level_height_msl"][j];
        if (v.isNull()) { n.hasSL = false; break; } n.sl[k] = v; n.slHour[k] = atoi((mt[j] | "0000-00-00T00:00") + 11); }
      // next turning points; ignore wiggles under 2 cm (the Baltic barely has a tide)
      float ref = n.hasSL ? n.sl[SLNOW] : 0;
      for (int k = SLNOW + 1; n.hasSL && k < SLN - 1 && n.nExt < 2; k++) {
        float a = n.sl[k - 1], b = n.sl[k], cc = n.sl[k + 1];
        bool hi = b >= a && b > cc, lo = b <= a && b < cc;
        if ((hi || lo) && fabsf(b - ref) >= 0.02f) {
          Ext &e = n.ext[n.nExt++]; e.hi = hi; e.v = b; hhmm(mt[mi - SLNOW + k] | "0000-00-00T--:--", e.t); ref = b;
        }
      }
    }
  }
  n.ok = true; wxNew = n;   // handed to the main loop by weatherPoll()
  for (int k = 0; k < n.nFd; k++) Serial.printf("  %-5s %4.1f..%4.1f C, rain %4.1f mm, wind %2.0f/%2.0f kts, waves %s m\n", n.fd[k].dow, n.fd[k].tmin, n.fd[k].tmax,
    n.fd[k].rain, n.fd[k].ws, n.fd[k].wg, isnan(n.fd[k].wave) ? "-" : String(n.fd[k].wave, 1).c_str());
  Serial.printf("Temp %.1f C (%s), wind %.0f kts %s gust %.0f, %.0f hPa, waves %.1f m from %s, sea level %s\n",
    n.t, wxName(n.code), n.ws, card16(n.wd), n.wg, n.pres, n.wh, isnan(n.wdir) ? "-" : card16(n.wdir), n.hasSL ? "ok" : "n/a");
  return true;
}

// ---------------------------------------------------------------- moon (same low-precision formulas as the tablet app)
const double RADc = PI / 180.0, OBL = RADc * 23.4397;
double jdays(double ms) { return ms / 86400000.0 - 0.5 + 2440588 - 2451545; }
double raOf(double l, double b) { return atan2(sin(l) * cos(OBL) - tan(b) * sin(OBL), cos(l)); }
double decOf(double l, double b) { return asin(sin(b) * cos(OBL) + cos(b) * sin(OBL) * sin(l)); }
void moonC(double d, double &ra, double &dec, double &dist) {
  double L = RADc * (218.316 + 13.176396 * d), M = RADc * (134.963 + 13.064993 * d), F = RADc * (93.272 + 13.22935 * d);
  double l = L + RADc * 6.289 * sin(M), b = RADc * 5.128 * sin(F);
  ra = raOf(l, b); dec = decOf(l, b); dist = 385001 - 20905 * cos(M);
}
void sunC(double d, double &ra, double &dec) {
  double M = RADc * (357.5291 + 0.98560028 * d), Cc = RADc * (1.9148 * sin(M) + 0.02 * sin(2 * M) + 0.0003 * sin(3 * M));
  double l = M + Cc + RADc * 102.9372 + PI; ra = raOf(l, 0); dec = decOf(l, 0);
}
double moonAlt(double ms, double lat, double lon) {
  double d = jdays(ms), ra, dec, dist; moonC(d, ra, dec, dist);
  double H = RADc * (280.16 + 360.9856235 * d) + RADc * lon - ra, phi = RADc * lat;
  double h = asin(sin(phi) * sin(dec) + cos(phi) * cos(dec) * cos(H));
  double hh = h < 0 ? 0 : h; return h + 0.0002967 / tan(hh + 0.00312536 / (hh + 0.08901179));
}
void moonTimes(double t0, double lat, double lon, double &rise, double &set) {   // hours after local midnight t0, NAN if none
  const double hc = 0.133 * RADc; auto at = [&](double i) { return moonAlt(t0 + i * 3600000.0, lat, lon) - hc; };
  double h0 = at(0); rise = NAN; set = NAN;
  for (int i = 1; i <= 24; i += 2) {
    double h1 = at(i), h2 = at(i + 1), a = (h0 + h2) / 2 - h1, b = (h2 - h0) / 2, xe = -b / (2 * a), ye = (a * xe + b) * xe + h1, dd = b * b - 4 * a * h1;
    int roots = 0; double x1 = 0, x2 = 0;
    if (dd >= 0) { double dx = sqrt(dd) / (fabs(a) * 2); x1 = xe - dx; x2 = xe + dx; if (fabs(x1) <= 1) roots++; if (fabs(x2) <= 1) roots++; if (x1 < -1) x1 = x2; }
    if (roots == 1) { if (h0 < 0) rise = i + x1; else set = i + x1; }
    else if (roots == 2) { rise = i + (ye < 0 ? x2 : x1); set = i + (ye < 0 ? x1 : x2); }
    if (!isnan(rise) && !isnan(set)) break; h0 = h2;
  }
}
double moonPhase(double ms) {   // 0 new, .25 first quarter, .5 full, .75 last quarter
  double d = jdays(ms), sra, sdec, mra, mdec, dist; sunC(d, sra, sdec); moonC(d, mra, mdec, dist); const double sd = 149598000;
  double phi = acos(sin(sdec) * sin(mdec) + cos(sdec) * cos(mdec) * cos(sra - mra));
  double inc = atan2(sd * sin(phi), dist - sd * cos(phi));
  double ang = atan2(cos(sdec) * sin(sra - mra), sin(sdec) * cos(mdec) - cos(sdec) * sin(mdec) * cos(sra - mra));
  return 0.5 + 0.5 * inc * (ang < 0 ? -1 : 1) / PI;
}
String hoursToHHMM(double h) {
  if (isnan(h)) return "--:--";
  int m = (int)lround(h * 60) % 1440; char b[6]; snprintf(b, 6, "%02d:%02d", m / 60, m % 60); return b;
}

// ---------------------------------------------------------------- icons & graphics
void icoSun(Ico &I, float x, float y, float r, float ray) {
  // disc with 8 long rays; ray width never below 2 px so the sun still reads as a sun at 26 px
  cv->fillCircle(I.X(x), I.Y(y), I.R(r), C(0xffc93c));
  float w = max(2.0f, 4.0f * I.s);
  for (int i = 0; i < 8; i++) { float a = i * PI / 4, r1 = r + 4, r2 = r + ray;
    tline(x * I.s + I.ox + cosf(a) * r1 * I.s, y * I.s + I.oy + sinf(a) * r1 * I.s, x * I.s + I.ox + cosf(a) * r2 * I.s, y * I.s + I.oy + sinf(a) * r2 * I.s, w, 0xffc93c); }
}
void crescent(int cx, int cy, int r, uint32_t col) {   // pixel-exact crescent, opening to the upper right
  float ox = cx + r * 0.42f, oy = cy - r * 0.38f, r2 = r * 0.82f;
  if (aaOn()) {   // smooth: share of the pixel inside the disc and outside the bite
    for (int y = -r - 1; y <= r + 1; y++) for (int x = -r - 1; x <= r + 1; x++) {
      float d1 = sqrtf((float)(x * x + y * y)), dx = cx + x - ox, dy = cy + y - oy, d2 = sqrtf(dx * dx + dy * dy);
      aaPix(cx + x, cy + y, C(col), aaClamp1(r + 0.5f - d1) * aaClamp1(d2 - r2 + 0.5f));
    }
    return;
  }
  for (int y = -r; y <= r; y++) for (int x = -r; x <= r; x++) {
    if (x * x + y * y > r * r) continue;
    float dx = cx + x - ox, dy = cy + y - oy; if (dx * dx + dy * dy < r2 * r2) continue;
    cv->drawPixel(cx + x, cy + y, C(col));
  }
}
void icoCloud(Ico &I, uint32_t f, float tx, float ty, float sc) {
  auto X = [&](float x) { return I.X(tx + x * sc); }; auto Y = [&](float y) { return I.Y(ty + y * sc); }; auto R = [&](float r) { return I.R(r * sc); };
  cv->fillCircle(X(22), Y(38), R(10), C(f)); cv->fillCircle(X(35), Y(30), R(14), C(f)); cv->fillCircle(X(48), Y(39), R(9), C(f));
  cv->fillRect(X(22), Y(38), X(48) - X(22), Y(48) - Y(38) + 1, C(f));
}
void weatherIcon(int ox, int oy, int size, int code, bool day) {
  Ico I{ox, oy, size / 64.0f}; Kind k = kind(code);
  uint32_t cf = day ? 0xeef3f9 : 0xb9c4d6, cd = day ? 0xb4c2d3 : 0x8794ab;
  switch (k) {
    case K_CLEAR: if (day) icoSun(I, 32, 32, 11, 18); else crescent(I.X(30), I.Y(32), I.R(22), 0xdfe6ff); break;
    case K_PCLOUD: if (day) icoSun(I, 24, 24, 9, 12); else crescent(I.X(20), I.Y(18), I.R(14), 0xdfe6ff); icoCloud(I, cf, 4, 6, .9); break;
    case K_CLOUD: icoCloud(I, cd, -2, 0, 1.05); icoCloud(I, cf, 6, 6, .95); break;
    case K_FOG: icoCloud(I, cf, 0, -4, 1); tline(I.X(14), I.Y(52), I.X(50), I.Y(52), 3.5 * I.s, 0xc9d4e2); tline(I.X(20), I.Y(59), I.X(56), I.Y(59), 3.5 * I.s, 0xc9d4e2); break;
    case K_RAIN: icoCloud(I, cd, 0, -6, 1); for (int i = 0; i < 3; i++) tline(I.X(26 + i * 10), I.Y(48), I.X(22 + i * 10), I.Y(58), 3.5 * I.s, BLU); break;
    case K_SNOW: icoCloud(I, cf, 0, -6, 1); cv->fillCircle(I.X(24), I.Y(52), I.R(3), C(0xffffff)); cv->fillCircle(I.X(35), I.Y(57), I.R(3), C(0xffffff)); cv->fillCircle(I.X(46), I.Y(52), I.R(3), C(0xffffff)); break;
    default: {
      icoCloud(I, 0x8794ab, 0, -8, 1); uint32_t y = 0xffd23c;
      tri(I.X(37), I.Y(40), I.X(27), I.Y(54), I.X(34), I.Y(54), y); tri(I.X(37), I.Y(40), I.X(34), I.Y(54), I.X(37), I.Y(48), y);
      tri(I.X(37), I.Y(40), I.X(37), I.Y(48), I.X(41), I.Y(40), y); tri(I.X(34), I.Y(54), I.X(31), I.Y(64), I.X(45), I.Y(48), y);
      tri(I.X(34), I.Y(54), I.X(45), I.Y(48), I.X(37), I.Y(48), y);
    }
  }
}
// arrow polygon of the tablet's dial, centred at (cx,cy): tip up before rotation
void dirArrow(int cx, int cy, float deg, float s, uint32_t col, bool tail) {
  float a = deg * DEG_TO_RAD, sn = sinf(a), cs = cosf(a);
  auto P = [&](float x, float y, float &ox, float &oy) { x *= s; y *= s; ox = cx + x * cs - y * sn; oy = cy + x * sn + y * cs; };
  float tx, ty, lx, ly, nx, ny, rx, ry; P(0, -22, tx, ty); P(-7, 6, lx, ly); P(0, 1, nx, ny); P(7, 6, rx, ry);
  tri(tx, ty, lx, ly, nx, ny, col); tri(tx, ty, nx, ny, rx, ry, col);
  if (tail) { float ax, ay, bx, by; P(0, 4, ax, ay); P(0, 20, bx, by); tline(ax, ay, bx, by, 3 * s, col); }
}
void dial(int cx, int cy, int R, float arrowDeg, uint32_t col) {   // compass ring with N/E/S/W and an arrow
  uint32_t ring = mix(PANEL, 0xffffff, .16);
  ringW(cx, cy, R, 2, C(ring));
  txt(F_DIAL, MUT, cx, cy - R + 14, "N", 1); txt(F_DIAL, MUT, cx, cy + R - 4, "S", 1);
  txt(F_DIAL, MUT, cx + R - 9, cy + 5, "E", 1); txt(F_DIAL, MUT, cx - R + 9, cy + 5, "W", 1);
  dirArrow(cx, cy, arrowDeg, R / 33.0f, col, true);
}
void rainDrop(int ox, int oy, int w, int prob) {   // drop filled to the chance of rain
  const float s = w / 34.0f; int h = lroundf(44 * s); float lvl = 43 - 40 * constrain(prob, 0, 100) / 100.0f;
  auto inside = [](float x, float y) { float dx = x - 17, dy = y - 29; if (dx * dx + dy * dy <= 14 * 14) return true; return y >= 3 && y <= 29 && fabsf(x - 17) <= (y - 3) / 26 * 14; };
  if (aaOn()) {   // smooth: share of 16 samples on the rim / in the water
    for (int py = -1; py <= h; py++) for (int px = -1; px <= w; px++) { int ne = 0, nf = 0;
      for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) { float x = (px - 0.375f + i * 0.25f) / s, y = (py - 0.375f + j * 0.25f) / s; if (!inside(x, y)) continue;
        if (!inside(x - 2.2f, y) || !inside(x + 2.2f, y) || !inside(x, y - 2.2f) || !inside(x, y + 2.2f)) ne++; else if (y >= lvl) nf++; }
      aaPix(ox + px, oy + py, C(mix(PANEL, 0xffffff, .5)), ne / 16.0f); aaPix(ox + px, oy + py, C(mix(PANEL, BLU, .9)), nf / 16.0f); }
    return;
  }
  for (int py = 0; py < h; py++) for (int px = 0; px < w; px++) {
    float x = px / s, y = py / s; if (!inside(x, y)) continue;
    bool edge = !inside(x - 2.2f, y) || !inside(x + 2.2f, y) || !inside(x, y - 2.2f) || !inside(x, y + 2.2f);
    if (edge) cv->drawPixel(ox + px, oy + py, C(mix(PANEL, 0xffffff, .5)));
    else if (y >= lvl) cv->drawPixel(ox + px, oy + py, C(mix(PANEL, BLU, .9)));
  }
}
uint32_t visCol(float k) { return k >= 5 ? 0x7bd56f : k >= 2 ? 0xf6d04d : k >= 1 ? 0xf6a23d : 0xf26b4f; }
const char *visWord(float k) { return k >= 5 ? "Good" : k >= 2 ? "Moderate" : k >= 1 ? "Poor" : "Very poor"; }
void visBar(int ox, int oy, int w, float k) {   // colour scale with marker, w wide, 30 high
  const float s = w / 84.0f; struct { uint32_t c; int a, w; } seg[] = {{0xf26b4f, 0, 20}, {0xf6a23d, 21, 20}, {0xf6d04d, 42, 26}, {0x7bd56f, 69, 15}};
  for (auto &g : seg) cv->fillRoundRect(ox + lroundf(g.a * s), oy + 17, max(4, (int)lroundf(g.w * s)), 9, 3, C(g.c));
  if (isnan(k)) return;
  float x = k < 1 ? k * 20 : k < 2 ? 21 + (k - 1) * 20 : k < 5 ? 42 + (k - 2) / 3 * 26 : 69 + min((k - 5) / 19, 1.0f) * 15;
  x = ox + x * s; tri(x - 6, oy + 3, x + 6, oy + 3, x, oy + 13, 0xffffff);
}
const char *seaWord(int l) { static const char *n[] = {"Glassy","Rippled","Smooth","Slight","Moderate","Rough","Very rough","High"}; return n[l]; }
int seaState(float hm) { return hm < 0.01 ? 0 : hm < 0.1 ? 1 : hm < 0.5 ? 2 : hm < 1.25 ? 3 : hm < 2.5 ? 4 : hm < 4 ? 5 : hm < 6 ? 6 : 7; }
uint32_t seaCol(int lvl) { return lvl >= 6 ? 0xf26b4f : lvl >= 5 ? 0xf6d04d : BLU; }
void waveGfx(int ox, int oy, int w, int h, float hm) {   // sea-state pictogram scaled into w x h
  const float sx = w / 56.0f, sy = h / 34.0f; int lvl = seaState(hm);
  const float AA[] = {0, .9, 2, 3.6, 5.6, 8, 10.5, 12.5}, LAM[] = {30, 28, 26, 24, 22, 20, 18, 17};
  float A = AA[lvl], lam = LAM[lvl], sk = lvl >= 4 ? .3 : .1, base = 23 - A * .3;
  uint32_t col = seaCol(lvl);
  auto Y = [&](float x) { float t = 2 * PI * x / lam; return base - A * (sinf(t) + sk * sinf(2 * t)) / (1 + sk); };
  for (int px = 0; px < w; px++) {
    float y0 = Y(px / sx) * sy;
    for (int py = (int)ceilf(y0); py < h; py++) cv->drawPixel(ox + px, oy + py, C(mix(PANEL, col, .5 - .45 * (py - y0) / (h - y0 + .01))));
  }
  float lw = max(2.5f, 2.5f * sy * 0.7f);
  for (int px = 0; px < w - 1; px++) tline(ox + px, oy + Y(px / sx) * sy, ox + px + 1, oy + Y((px + 1) / sx) * sy, lw, col);
  if (lvl >= 4) for (int k = 0; k < 6; k++) { float x = lam * (0.25 + k); if (x > 54) continue; float y = Y(x);
    cv->fillCircle(ox + lroundf((x - 1.5) * sx), oy + lroundf((y - 1.5) * sy), max(1, (int)lroundf(1.5 * sy)), C(0xffffff)); }
}
void moonDisc(int cx, int cy, int r, double p) {   // northern-hemisphere view
  cv->fillCircle(cx, cy, r, C(0x27324a)); cv->drawCircle(cx, cy, r, C(mix(PANEL, 0xffffff, .2)));
  bool waning = p > 0.5; double pp = waning ? 1 - p : p, k = cos(2 * PI * pp);
  if (aaOn()) {
    for (int y = -r + 1; y < r; y++) { float wv = sqrtf((float)r * r - y * y) - 0.5f;
      for (int x = -r + 1; x < r; x++) { float xn = waning ? -x : x, d = sqrtf((float)(x * x + y * y));
        aaPix(cx + x, cy + y, C(0xf1ecd2), aaClamp1(xn - k * wv + 0.5f) * aaClamp1(r - 0.5f - d)); } }
    return;
  }
  for (int y = -r + 1; y < r; y++) { float wv = sqrtf((float)r * r - y * y) - 0.5f;
    for (int x = -r + 1; x < r; x++) { if (x * x + y * y >= (r - 1) * (r - 1)) continue;
      float xn = waning ? -x : x; if (xn > k * wv) cv->drawPixel(cx + x, cy + y, C(0xf1ecd2)); } }
}
void rightArrow(int x, int y, uint32_t col) { tline(x, y, x + 9, y, 2, col); tri(x + 12, y, x + 7, y - 4, x + 7, y + 4, col); }

// ---------------------------------------------------------------- sky gradient (tablet's sky() colours, darkened a little for text contrast)
void skyColours(int code, bool day, uint32_t &a, uint32_t &b) {
  Kind k = kind(code);
  if (!day) { if (k == K_CLEAR || k == K_PCLOUD) { a = 0x0b1330; b = 0x2a3a78; } else { a = 0x10172b; b = 0x38455e; } return; }
  switch (k) {
    case K_CLEAR: a = 0x2b7fd8; b = 0x7ec8ff; break; case K_PCLOUD: a = 0x3a82c9; b = 0x97c4e6; break;
    case K_CLOUD: a = 0x55667b; b = 0x93a3b6; break; case K_FOG: a = 0x6b7786; b = 0xaeb8c3; break;
    case K_RAIN: a = 0x2f4057; b = 0x5d7189; break; case K_SNOW: a = 0x6d86a3; b = 0xc3d3e4; break;
    default: a = 0x252b44; b = 0x4d5578;
  }
}
void heroBg(int ox, int oy, int w, int h, int r, uint32_t a, uint32_t b, bool day) {
  float shade = day ? .38 : .12;   // keep white text readable on bright day skies
  for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
    float cov = 1;
    if (aaOn() && (x < r || x >= w - r) && (y < r || y >= h - r)) {   // smooth corners: distance from the corner circle
      float qx = x < r ? r - x : x - (w - r - 1), qy = y < r ? r - y : y - (h - r - 1);   // same circle as inRR
      cov = aaClamp1(r + 0.5f - sqrtf(qx * qx + qy * qy)); if (cov <= 0) continue;
    } else if (!inRR(x, y, w, h, r)) continue;
    float t = (0.94f * y / h + 0.34f * x / w) / 1.28f;           // ~160deg CSS gradient
    float edge = max(0.0f, 1 - y / (h * .34f)) * .3f + max(0.0f, (y / (float)h - .52f) / .48f) * .42f;   // tablet's top/bottom darkening
    uint16_t hc = C(mix(mix(a, b, t), 0x08162c, shade + edge * (1 - shade)));
    if (cov < 1) aaPix(ox + x, oy + y, hc, cov); else cv->drawPixel(ox + x, oy + y, hc);
  }
}

// ---------------------------------------------------------------- shared bits
// screen order, left to right; the device starts on Weather
// (27 Nov 2026: the separate "WIND compass" screen became the CMP view of WIND; screens after WIND moved down one)
const int P_AUTO = 0, P_COMBINED = 1, P_WIND = 2, P_SPEED = 3, P_DEPTH = 4, P_POS = 5,   // instruments (live NMEA data)
          P_FORECAST = 6, P_WEATHER = 7, P_SEA = 8,                                        // weather
          P_ENGROOM = 9, P_ANCHOR = 10,                                                    // monitor (sensor boxes, anchor watch)
          P_ENGINES = 11,                                                                  // monitor: the two engines (zengines.ino, 1 Dec 2026)
          P_COMPASS = 12,                                                                  // instruments: heading-up compass, heel, pitch, yaw (compass.ino, 13 Dec 2026)
          P_SETTINGS = 13,
          P_NOTIF = 14,                                                                    // NOTIFICATIONS as a screen, next to Settings (item 208, zalerts.ino)
          NPAGES = 15,
          NSCREENS = 13;   // screens a display can choose (Display setup, screen bits); Settings and NOTIFICATIONS are always there
int page = P_WEATHER;
bool isInstrumentPage(int p) { return p <= P_POS || p == P_COMPASS; }
bool isWeatherPage(int p) { return p >= P_FORECAST && p <= P_SEA; }
bool isMonitorPage(int p) { return p >= P_ENGROOM && p <= P_ENGINES; }
// Display role and screen list (Settings > Display setup): which screens this display shows. Settings always.
const char *const PAGE_NAME[] = {"AUTO", "COMBO", "WIND", "SPEED", "DEPTH", "POSITION", "FORECAST", "WEATHER", "SEA STATE", "ENGINE ROOM", "ANCHOR", "ENGINES", "BOAT"};   // all capitals (8 Dec 2026, item 42)
// Order on the display (swiping, page dots, Display setup list), grouped by role as Navigate, Monitor, Weather.
// Page numbers (P_..., saved start screen and screen bits, /screen?page=) stay as they are.
const int PAGE_ORDER[NPAGES] = {P_AUTO, P_COMBINED, P_WIND, P_COMPASS, P_SPEED, P_DEPTH, P_POS, P_ANCHOR, P_ENGINES, P_ENGROOM,
                                P_WEATHER, P_FORECAST, P_SEA, P_NOTIF, P_SETTINGS};
int pagePos(int p) { for (int i = 0; i < NPAGES; i++) if (PAGE_ORDER[i] == p) return i; return 0; }
const int R_NAV = 1, R_WX = 2, R_MON = 4, R_ALL = 7, NROLES = 3;   // role bits (saved in flash: keep the values)
const char *const ROLE_NAME[] = {"Navigate", "Weather", "Monitor"};  // by bit number
const int ROLE_ORDER[NROLES] = {0, 2, 1};                           // shown as Navigate, Monitor, Weather
String rolesText() { String s; for (int i = 0; i < NROLES; i++) { int r = ROLE_ORDER[i]; if (cfg.roles >> r & 1) { if (s.length()) s += "+"; s += ROLE_NAME[r]; } } return s; }
bool roleAllows(int p) {
  if (isInstrumentPage(p)) return cfg.roles & R_NAV;
  if (isWeatherPage(p)) return cfg.roles & R_WX;
  if (isMonitorPage(p)) return cfg.roles & R_MON;
  return true;
}
bool pageAllowed(int p) { return p == P_SETTINGS || p == P_NOTIF || (p >= 0 && p < NSCREENS && roleAllows(p) && ((cfg.pageMask >> p) & 1)); }
int nextPage(int p, int dir) { for (int i = pagePos(p) + dir; i >= 0 && i < NPAGES; i += dir) if (pageAllowed(PAGE_ORDER[i])) return PAGE_ORDER[i]; return p; }
int firstPage() { for (int i = 0; i < NPAGES; i++) if (pageAllowed(PAGE_ORDER[i])) return PAGE_ORDER[i]; return P_SETTINGS; }
bool wantsWeather() { return cfg.roles & R_WX; }    // only displays with the Weather role download weather
bool wantsNmea() { return cfg.roles & (R_NAV | R_MON); }   // Navigate and Monitor (anchor watch: GPS) listen for NMEA
bool wantsMonitor() { return cfg.roles & R_MON; }   // only displays with the Monitor role listen for sensor boxes
uint32_t toastUntil = 0; String toastMsg;   // short message over the screen (e.g. "Start screen set")
// UTF-8 aware text helpers
int utf8Len(const String &s) { int n = 0; for (unsigned i = 0; i < s.length(); i++) if (((uint8_t)s[i] & 0xC0) != 0x80) n++; return n; }
void popUtf8(String &s) { int i = s.length() - 1; while (i > 0 && ((uint8_t)s[i] & 0xC0) == 0x80) i--; s.remove(max(i, 0)); }
String fitText(const uint8_t *f, String s, int maxw) {   // cut with "..." to fit maxw pixels
  if (textW(f, s) <= maxw) return s;
  while (s.length() && textW(f, s + "...") > maxw) popUtf8(s);
  return s + "...";
}
void label(int x, int y, const char *l, const char *unit = nullptr) {
  int e = txt(F_LAB, MUT, x + 14, y + 24, l);   // card title baseline, same as Engine room
  if (unit) txt(F_LABR, MUT, e + 4, y + 24, unit);
}
void pageDots() {   // one dot per screen this display shows
  int n = 0; for (int i = 0; i < NPAGES; i++) if (pageAllowed(i)) n++;
  int k = 0;
  for (int j = 0; j < NPAGES; j++) { int i = PAGE_ORDER[j]; if (!pageAllowed(i)) continue; int cx = 240 + (k * 2 - (n - 1)) * 9; k++;
    if (i == page) disc(cx, 469, 4, dotColor(true)); else disc(cx, 469, 3, dotColor(false)); }   // themed on Speed/Wind/Depth
}
String nowHHMM() { time_t now = time(nullptr); if (now < 1700000000) return "--:--"; struct tm lt; localtime_r(&now, &lt); char b[6]; strftime(b, 6, "%H:%M", &lt); return b; }
String deg(float v) { return String((int)lroundf(tConv(v))) + "\xC2\xB0"; }   // follows the C/F setting
String tuLabel() { return cfg.tu ? "\xC2\xB0" "F" : "\xC2\xB0" "C"; }

// ---------------------------------------------------------------- screen 1: weather
const int HX = 8, HY = 8, HW = 464, HH = 150;
const int TW = 228, TH = 141;
int tX(int c) { return 8 + c * (TW + 8); }
int tY(int r) { return HY + HH + 8 + r * (TH + 8); }

void drawHero() {
  uint32_t a, b; skyColours(W.code, W.day, a, b);
  heroBg(HX, HY, HW, HH, CARD_R, a, b, W.day);
  txt(F_PLACE, TXT, HX + 14, HY + 30, fitText(F_PLACE, cfg.place, 280));
  time_t now = time(nullptr); struct tm lt; localtime_r(&now, &lt); char when[40];
  if (now > 1700000000) strftime(when, sizeof when, "%a %d %b \xC2\xB7 %H:%M", &lt); else strcpy(when, "Waiting for time\xE2\x80\xA6");
  int e = txt(F_DATE, HSUB, HX + 14, HY + 54, when);
  if (!lastFetchOk) txt(F_DATE, 0xff8a5c, e + 8, HY + 54, W.ok ? "\xC2\xB7 offline" : "");
  if (!W.ok) return;

  // pressure + trend (top right)
  float pd = isnan(W.pres3) ? 0 : W.pres - W.pres3; float ang = 90; const char *tt = "Steady";
  if (pd > 1) { ang = 45; tt = "Rising"; } else if (pd < -1) { ang = 135; tt = "Falling"; }
  if (fabsf(pd) > 3) { ang = pd > 0 ? 0 : 180; tt = pd > 0 ? "Rising fast" : "Falling fast"; }
  uint32_t pc = pd < -3 ? 0xff8a5c : pd < -1 ? 0xffc266 : pd > 1 ? 0x8fe3a8 : 0xdbe6f3;
  arrowGlyph(HX + HW - 22, HY + 22, ang, pc);
  txt(F_PRES, pc, HX + HW - 38, HY + 30, String((int)lroundf(W.pres)) + " hPa", 2);
  txt(F_DATE, HSUB, HX + HW - 14, HY + 54, tt, 2);

  // big temperature + icon
  int x = txt(F_TILE, TXT, HX + 14, HY + HH - 16, String((int)lroundf(tConv(W.t))));   // same digits as WIND / RAIN
  int dx = txt(F_DEG, TXT, x + 4, HY + HH - 54, tuLabel());                              // unit up by the top of the digits
  weatherIcon(dx + 8, HY + HH - 78, 66, W.code, W.day);

  // condition + feels / high / low (bottom right)
  txt(F_COND, TXT, HX + HW - 14, HY + HH - 46, wxName(W.code), 2);
  String lo = deg(W.tmin), hi = deg(W.tmax);
  int r = HX + HW - 14, y = HY + HH - 16;
  int lx = r - textW(F_SUB, lo); txt(F_SUB, HSUB, lx, y, lo); dnTri(lx - 10, y, 0x7cc4ff);
  int hx = lx - 26 - textW(F_SUB, hi); txt(F_SUB, HSUB, hx, y, hi); upTri(hx - 10, y, 0xffd23c);
  txt(F_SUB, HSUB, hx - 22, y, "Feels " + deg(W.feels), 2);
}
void tileWind(int x, int y) {
  card(x, y, TW, TH, CARD_R); label(x, y, "WIND", ("(" + String(wuName()) + ")").c_str());
  dial(x + TW - 52, y + TH / 2 + 4, 40, W.wd + 180, BLU);   // arrow shows where the wind blows toward
  txt(F_TILE, TXT, x + 14, y + 92, windS(W.ws));   // tile numbers: same digits as the Engine room screen
  txt(F_SUB, SUBT, x + 14, y + 124, "Gust " + windS(W.wg) + " \xC2\xB7 " + card16(W.wd));
}
void tileRain(int x, int y) {
  card(x, y, TW, TH, CARD_R); label(x, y, "RAIN", ("(" + String(ruName()) + ")").c_str());
  rainDrop(x + TW - 56, y + 14, 38, W.rainProb);
  int e = txt(F_TILE, TXT, x + 14, y + 92, W.rain24 < 0.05 ? "0" : rainS(W.rain24));
  txt(F_SUB, SUBT, e + 12, y + 92, "/ 24 h");
  txt(F_SUB, SUBT, x + 14, y + 124, W.rainProb >= 15 ? String(W.rainProb) + "% in 1 hr" : String((int)lroundf(W.hum)) + "% humidity");
}
void tileVis(int x, int y) {
  card(x, y, TW, TH, CARD_R); label(x, y, "VISIBILITY", ("(" + String(vuName()) + ")").c_str());
  visBar(x + TW - 110, y + 36, 96, W.vis);
  float vv = cfg.vu == 2 ? W.vis / 1.609344f : cfg.vu ? W.vis / 1.852f : W.vis;   // the colour scale stays in km
  String v = isnan(W.vis) ? "-" : W.vis >= 24 ? (cfg.vu == 2 ? "15+" : cfg.vu ? "13+" : "24+") : vv < 10 ? String(vv, 1) : String((int)lroundf(vv));
  uint32_t c = isnan(W.vis) ? TXT : visCol(W.vis);
  txt(F_TILE, c, x + 14, y + 92, v);
  txt(F_SUB, isnan(W.vis) ? SUBT : c, x + 14, y + 124, isnan(W.vis) ? "No data" : visWord(W.vis));
}
void tileSunMoon(int x, int y) {
  card(x, y, TW, TH, CARD_R); label(x, y, "SUN & MOON");
  time_t now = time(nullptr);
  int ry = y + 88; cv->fillCircle(x + 22, ry - 8, 8, C(0xffc93c));
  const uint8_t *F_TIME = u8g2_font_fur17_tf;   // regular weight for the times
  int e = txt(F_TIME, TXT, x + 40, ry, W.sunrise); rightArrow(e + 7, ry - 8, MUT); txt(F_TIME, TXT, e + 26, ry, W.sunset);
  if (now > 1700000000) {
    double ph = moonPhase(now * 1000.0);
    moonDisc(x + TW - 36, y + 38, 24, ph);
    static const char *PHASE[4] = {"New moon", "First quarter", "Full moon", "Third quarter"};   // nearest of the four main phases
    txt(F_SUB, SUBT, x + 14, y + 58, PHASE[(int)floor(ph * 4 + 0.5) % 4]);
    struct tm lt; localtime_r(&now, &lt); lt.tm_hour = lt.tm_min = lt.tm_sec = 0; double t0 = mktime(&lt) * 1000.0;
    double mr, ms; moonTimes(t0, cfg.lat, cfg.lon, mr, ms);
    ry = y + 122; crescent(x + 22, ry - 8, 9, 0xdfe6ff);
    e = txt(F_TIME, TXT, x + 40, ry, hoursToHHMM(mr)); rightArrow(e + 7, ry - 8, MUT); txt(F_TIME, TXT, e + 26, ry, hoursToHHMM(ms));
  }
}
// taps on the Weather screen: place name -> location search, hero -> C/F, tiles -> their unit, Sun & Moon -> refresh
void weatherTap(int x, int y) {
  if (x < 320 && y < HY + 64) { page = P_SETTINGS; settingsSetTab(5); openKeyboard(1, ""); return; }
  if (!W.ok && WiFi.status() != WL_CONNECTED && y >= HY + HH) { page = P_SETTINGS; settingsSetTab(4); render(); return; }   // "No Wi-Fi connection": go to Settings > Connect
  if (cfg.uLock && (y < HY + HH || x < tX(1) || y < tY(1))) return;   // units locked; Sun & Moon still refreshes
  if (y < HY + HH) cfg.tu ^= 1;
  else {
    bool right = x >= tX(1), lower = y >= tY(1);
    if (!right && !lower) cfg.wu = (cfg.wu + 1) % 4;   // kts -> km/h -> mph -> m/s
    else if (right && !lower) cfg.ru ^= 1;             // mm <-> in
    else if (!right && lower) cfg.vu = (cfg.vu + 1) % 3;   // km -> nm -> mi
    else { Serial.println("Tap: refreshing"); refresh(); return; }
  }
  Serial.printf("Units: %s, %s, %s, %s, %s\n", tuLabel().c_str(), wuName(), ruName(), vuName(), huName());
  render(); saveConfig();   // show it first, then store
}
void drawWeatherPage() {
  drawHero();
  if (!W.ok) {
    for (int r = 0; r < 2; r++) for (int c = 0; c < 2; c++) card(tX(c), tY(r), TW, TH, CARD_R);
    if (WiFi.status() == WL_CONNECTED) txt(F_COND, MUT, 240, 318, "Loading weather\xE2\x80\xA6", 1);
    else { txt(F_COND, MUT, 240, 306, "No Wi-Fi connection", 1); txt(F_SUB, SUBT, 240, 336, "Tap here to choose a network", 1); }
    return;
  }
  tileWind(tX(0), tY(0)); tileRain(tX(1), tY(0));
  tileVis(tX(0), tY(1)); tileSunMoon(tX(1), tY(1));
}

// ---------------------------------------------------------------- screen 2: sea
const int SX = 8, SW = 464, SHY = 8, SHH = 40, CH = 194;   // cards start at y 56 like Forecast / Engine room
int sY(int i) { return SHY + SHH + 8 + i * (CH + 8); }

// screen header shared by FORECAST and SEA STATE: upper-case title as on SPEED, then the place name; no clock, no box
void pageHeader(const String &title, const String &place) {
  int e = txt(F_TITLE, MUT, 16, 34, title);
  if (place.length()) txt(F_PLACE, HSUB, e + 14, 34, fitText(F_PLACE, place, 464 - (e + 14)));
}
void drawSeaHeader() { pageHeader("SEA STATE", cfg.place); }
void cardWaves(int x, int y) {
  card(x, y, SW, CH, CARD_R); label(x, y, "WAVES", ("(" + String(huName()) + ")").c_str());
  if (!W.marine) { txt(F_TILE, TXT, x + 14, y + 92, "-"); txt(F_SUB, SUBT, x + 14, y + 136, "No marine data here"); return; }
  int lvl = seaState(W.wh);
  int e = txt(F_TILE, TXT, x + 14, y + 92, hgtS(W.wh, 1));
  txt(F_ROW, seaCol(lvl), e + 12, y + 92, seaWord(lvl));
  String s1 = "Period " + (isnan(W.wp) ? String("-") : String((int)lroundf(W.wp))) + " s";
  if (!isnan(W.wdir)) s1 += " \xC2\xB7 from " + String(card16(W.wdir));
  txt(F_SUB, SUBT, x + 14, y + 132, s1);
  String s2 = isnan(W.whMax) ? String("") : "Max " + hgtS(W.whMax, 1) + " " + huName() + " at " + W.whMaxT;
  if (!isnan(W.sst)) s2 += (s2.length() ? " \xC2\xB7 " : "") + String("sea ") + deg(W.sst);
  txt(F_SUB, SUBT, x + 14, y + 164, s2);
  // graphics: direction dial (arrow = where the waves are going) above a large sea-state picture
  if (!isnan(W.wdir)) dial(x + SW - 52, y + 52, 38, W.wdir + 180, 0x9fd4ff);
  waveGfx(x + SW - 196, y + 104, 180, 66, W.wh);
}
void cardSeaLevel(int x, int y) {
  card(x, y, SW, CH, CARD_R); label(x, y, "TIDES", ("(" + String(huName()) + ")").c_str());
  if (!W.hasSL) { txt(F_TILE, TXT, x + 14, y + 92, "-"); txt(F_SUB, SUBT, x + 14, y + 136, "No tide data here"); return; }
  // current level + trend (trend in the same font and blue as the waves' sea-state word)
  float now = W.sl[SLNOW], d = W.sl[SLNOW + 1] - now;
  char v[10]; snprintf(v, sizeof v, "%+.2f", hgtV(now)); if (!strcmp(v, "-0.00")) strcpy(v, "0.00");
  int e = txt(F_TILE, TXT, x + 14, y + 92, v);   // same digits and baseline as WAVES above
  const char *tr = fabsf(d) < 0.005f ? "Slack" : d > 0 ? "Rising" : "Falling";
  txt(F_ROW, BLU, e + 12, y + 92, tr);
  // next turning points (top right)
  for (int i = 0; i < W.nExt; i++) {
    int ry = y + 30 + i * 28, rx = x + SW - 14; Ext &t = W.ext[i];
    char ev[10]; snprintf(ev, sizeof ev, "%+.2f", hgtV(t.v));
    int tx = rx - textW(F_ROW, t.t); txt(F_ROW, TXT, tx, ry, t.t);
    int vx = tx - 14 - textW(F_ROW, ev); txt(F_ROW, TXT, vx, ry, ev);
    if (t.hi) upTri(vx - 12, ry - 2, BLU); else dnTri(vx - 12, ry - 2, 0xffb347);
  }
  // 30 h curve: 6 h back .. 24 h ahead
  int gx = x + 14, gw = SW - 28, gy = y + 104, gh = 50;   // below the bigger number (was y + 92, 62 high)
  float mn = W.sl[0], mx = W.sl[0]; for (int i = 1; i < SLN; i++) { mn = min(mn, W.sl[i]); mx = max(mx, W.sl[i]); }
  float sp = max(mx - mn, 0.06f), mid = (mx + mn) / 2; mn = mid - sp / 2;
  auto X = [&](float i) { return gx + i / (SLN - 1) * (gw - 1); }; auto Y = [&](float val) { return gy + gh - 4 - (val - mn) / sp * (gh - 8); };
  for (int px = 0; px < gw; px++) {
    float fi = (float)px / (gw - 1) * (SLN - 1); int i = min((int)fi, SLN - 2); float yv = Y(W.sl[i] + (W.sl[i + 1] - W.sl[i]) * (fi - i));
    uint32_t base = px < X(SLNOW) - gx ? 0x1a2433 : PANEL;   // past hours slightly shaded
    for (int py = gy; py < gy + gh; py++) {
      if (py >= yv) cv->drawPixel(gx + px, py, C(mix(base, BLU, .45 - .4 * (py - yv) / (gy + gh - yv + .01))));
      else if (base != PANEL) cv->drawPixel(gx + px, py, C(base));
    }
  }
  for (int i = 0; i < SLN - 1; i++) tline(X(i), Y(W.sl[i]), X(i + 1), Y(W.sl[i + 1]), 3, BLU);
  for (int i = 0; i < SLN; i++) if (W.slHour[i] % 6 == 0 && i != SLNOW) {   // hour ticks every 6 h
    char hb[6]; snprintf(hb, 6, "%02d", W.slHour[i]);
    cv->drawFastVLine(lroundf(X(i)), gy + gh, 4, C(MUT)); txt(F_TICK, MUT, lroundf(X(i)), gy + gh + 19, hb, 1);
  }
  int nx = lroundf(X(SLNOW)), ny = lroundf(Y(W.sl[SLNOW]));
  cv->drawFastVLine(nx, gy, gh, C(mix(PANEL, 0xffffff, .35)));
  cv->fillCircle(nx, ny, 6, C(BLU)); cv->fillCircle(nx, ny, 3, C(0xffffff));
  txt(F_TICK, TXT, nx, gy + gh + 19, "now", 1);
}
void drawSeaPage() {
  drawSeaHeader();
  if (!W.ok) { card(SX, sY(0), SW, CH, CARD_R); card(SX, sY(1), SW, CH, CARD_R); txt(F_COND, MUT, 240, 270, "Loading sea data\xE2\x80\xA6", 1); return; }
  cardWaves(SX, sY(0)); cardSeaLevel(SX, sY(1));
}

// ---------------------------------------------------------------- screen: forecast (swipe right from Weather)
uint32_t windCol(float kts) { return kts >= 22 ? 0xf26b4f : kts >= 15 ? 0xf6d04d : 0; }   // 0 = normal
// "▸ 17 / 26" centred on cx, baseline y; arrow shows where the wind blows toward
void windPair(int cx, int y, float ws, float wg, float wd) {
  uint32_t wc = windCol(ws); String sp = windS(ws);   // colour thresholds stay in knots
  String gs = isnan(wg) ? String("") : " / " + windS(wg);
  int w = 22 + textW(F_PRES, sp) + textW(F_TICK, gs), x = cx - w / 2;
  dirArrow(x + 9, y - 7, wd + 180, 0.56, wc ? wc : BLU, false);   // bigger arrow (~20 px)
  int e = txt(F_PRES, wc ? wc : TXT, x + 22, y, sp);
  if (gs.length()) txt(F_TICK, SUBT, e, y, gs);
}
void waveGlyph(int x, int y, uint32_t col) {   // small sine, 16x8, top-left (x,y)
  for (int i = 0; i < 16; i++) tline(x + i, y + 4 - 3 * sinf(i * PI / 4), x + i + 1, y + 4 - 3 * sinf((i + 1) * PI / 4), 2.2, col);
}
void drawForecastPage() {
  // header
  pageHeader("FORECAST", cfg.place);
  int e;
  if (!W.ok) { card(8, 56, 464, 150, CARD_R); card(8, 214, 464, 242, CARD_R); txt(F_COND, MUT, 240, 250, "Loading forecast\xE2\x80\xA6", 1); return; }

  // next 15 hours, every 3 h
  const int hy = 56; card(8, hy, 464, 150, CARD_R);
  e = txt(F_LAB, MUT, 22, hy + 24, "NEXT 15 HOURS"); txt(F_LABR, MUT, e + 4, hy + 24, "(" + tuLabel() + ", " + wuName() + " / gust, % rain)");
  for (int i = 0; i < W.nFh; i++) {
    auto &f = W.fh[i]; int cx = 51 + i * 74;
    if (i == 0) txt(F_PRES, BLU, cx, hy + 52, "Now", 1);
    else { char hb[4]; snprintf(hb, 4, "%02d", f.hour); txt(F_SUB, SUBT, cx, hy + 52, hb, 1); }
    // icon, with the chance of rain to its right (icon centred when there's none)
    String pr = f.prob >= 10 ? String(f.prob) + "%" : String("");
    int pw = pr.length() ? 3 + textW(F_LAB, pr) : 0, ix = cx - (32 + pw) / 2;
    weatherIcon(ix, hy + 58, 32, f.code, f.day);
    if (pw) txt(F_LAB, 0x7fc4ff, ix + 35, hy + 79, pr);
    txt(F_ROW, TXT, cx, hy + 115, isnan(f.t) ? String("-") : deg(f.t), 1);
    windPair(cx, hy + 139, f.ws, f.wg, f.wd);
  }

  // next 5 days
  const int dy = 214; card(8, dy, 464, 242, CARD_R);
  txt(F_LAB, MUT, 22, dy + 24, "NEXT 5 DAYS");
  // columns: day | icon | % rain | temp low-high | wind / max | waves  (centres for the headings)
  const int RAIN_C = 134, TEMP_L = 164, TEMP_R = 276, WIND_C = 334, WAVE_C = 425;
  txt(F_HDR, 0x6f7f95, RAIN_C, dy + 46, "% rain", 1); txt(F_HDR, 0x6f7f95, (TEMP_L + TEMP_R) / 2, dy + 46, tuLabel() + " low - high", 1);
  txt(F_HDR, 0x6f7f95, WIND_C, dy + 46, String(wuName()) + " / max", 1); txt(F_HDR, 0x6f7f95, WAVE_C, dy + 46, String("waves ") + huName(), 1);
  float gmin = 99, gmax = -99;
  for (int k = 0; k < W.nFd; k++) { if (!isnan(W.fd[k].tmin)) gmin = min(gmin, W.fd[k].tmin); if (!isnan(W.fd[k].tmax)) gmax = max(gmax, W.fd[k].tmax); }
  float gsp = max(gmax - gmin, 1.0f);
  for (int k = 0; k < W.nFd; k++) {
    auto &f = W.fd[k]; int ry = dy + 52 + k * 36, by = ry + 24;
    if (k) cv->drawFastHLine(22, ry, 436, C(0x1c2534));
    txt(F_PRES, TXT, 22, by, f.dow);
    weatherIcon(78, ry + 5, 26, f.code, true);
    if (f.prob >= 10) txt(F_LAB, BLU, RAIN_C, by - 1, String(f.prob) + "%", 1);   // chance of rain; dry days stay blank
    // temperature: low, bar placed on the 5-day range, high
    txt(F_SUB, SUBT, TEMP_L, by, deg(f.tmin));
    txt(F_PRES, TXT, TEMP_R, by, deg(f.tmax), 2);
    int bx0 = TEMP_L + 30, bx1 = TEMP_R - 30, bw = bx1 - bx0, bty = by - 8;
    cv->fillRoundRect(bx0, bty, bw, 6, 3, C(0x222c3d));
    int s0 = bx0 + lroundf((f.tmin - gmin) / gsp * bw), s1 = bx0 + lroundf((f.tmax - gmin) / gsp * bw);
    if (s1 - s0 < 6) s1 = s0 + 6;
    for (int x = s0; x < s1; x++) {   // blue -> yellow across the segment, rounded ends
      int inset = (x - s0 < 3 || s1 - 1 - x < 3) ? 1 : 0;
      cv->drawFastVLine(x, bty + inset, 6 - 2 * inset, C(mix(0x7cc4ff, 0xffd23c, (float)(x - s0) / max(1, s1 - s0 - 1))));
    }
    windPair(WIND_C, by, f.ws, f.wg, f.wd);
    if (isnan(f.wave)) txt(F_PRES, MUT, WAVE_C, by, "-", 1);
    else {
      uint32_t wc = seaCol(seaState(f.wave)); String wv = hgtS(f.wave, 1);
      int w = 20 + textW(F_PRES, wv), x = WAVE_C - w / 2;
      waveGlyph(x, by - 11, wc); txt(F_PRES, wc == BLU ? TXT : wc, x + 20, by, wv);
    }
  }
}

bool bootHold = true;   // the splash stays up while setup() runs (Wi-Fi, time, first weather download)
void render() {
  if (bootHold) return;
  uint32_t t0 = micros(); drawFrame(); rDraw = micros() - t0;
  t0 = micros(); panelFlush(); rFlush = micros() - t0;
  if (!benchOn) live.add(rDraw, rFlush);   // every screen (live drawing load, /gfx)
}
void drawFrame() {
  if (partsShow()) return;   // SPEED and BOAT: only the parts that changed (zparts.ino)
  if (!benchOn && saverActive() && saverPage(page) && !settingsModal()) { drawSaver(); return; }   // saver.ino: instruments, Anchor (no anchor down), Engines / Engine room (engines off)
  cv->fillScreen(C(BG));
  // short confirmations (toast) go in the bottom lane where there is one (item 189): they borrow it from a watch or
  // forecast for 1.6 s, never from an alarm, and never float over the screen. Settings has no lane: the pill stays.
  bool toastLane = millis() < toastUntil && !settingsModal() && alLaneAllowed();
  if (settingsModal()) settingsDrawModal();   // Wi-Fi list, keyboard, place results, busy
  else {
    switch (page) {
      case P_AUTO:     drawAutoPage(); break;
      case P_COMBINED: drawCombinedPage(); break;
      case P_WIND:     drawWindPage(); break;
      case P_SPEED:    drawSpeedPage(); break;
      case P_DEPTH:    drawDepthPage(); break;
      case P_POS:      drawPositionPage(); break;
      case P_FORECAST: drawForecastPage(); break;
      case P_WEATHER:  drawWeatherPage(); break;
      case P_SEA:      drawSeaPage(); break;
      case P_ENGROOM:  drawEngineRoomPage(); break;
      case P_ANCHOR:   drawAnchorPage(); break;
      case P_ENGINES:  drawEnginesPage(); break;
      case P_COMPASS:  drawCompassPage(); break;
      case P_NOTIF:    alDrawPage(); break;   // zalerts.ino (item 208)
      default:        settingsDrawPage();
    }
    if (engThemedPage()) { themeFilterScreen(); engPillDraw(); }   // ENGINES / Engine room in Day or Night colours (instruments.ino)
    if (isInstrumentPage(page)) reefOverlay();   // sail-plan pop-up
    if (toastLane && !alertsLaneLoud()) toastDrawLane(toastMsg);   // a confirmation, in the lane (zalerts.ino)
    else if (!alertsDrawLane()) pageDots();   // unified alerts: the bottom lane holds the alert, else the page dots (zalerts.ino)
    if (!benchOn) drawSimBadge();   // amber SIM while the Pi's emulator feeds the data (simulator.ino)
    if (!benchOn || shotAlerts) alertsDrawOverlay();   // alert list, split-screen alarm, full-screen emergency (over any screen)
  }
  if (brPopShown() && !settingsModal()) brPopDraw();   // brightness bar over the screen (hold any screen)
  if (millis() < toastUntil && !toastLane) {   // Settings and its dialogs (no lane): short message pill near the bottom
    int w = textW(F_PRES, toastMsg) + 40;
    cv->fillRoundRect(240 - w / 2, 404, w, 44, 22, C(BLU));
    txt(F_PRES, 0x06121f, 240, 433, toastMsg, 1);
  }
}
void toast(const String &m) { toastMsg = m; toastUntil = millis() + 1600; msgLog(0, m); render(); }   // also kept in NOTIFICATIONS (items 191, 195)

// ---------------------------------------------------------------- touch (GT911): swipe = change screen, tap = refresh
uint8_t tAddr = 0;
bool i2cHas(uint8_t a) { Wire.beginTransmission(a); return Wire.endTransmission() == 0; }
// Remote finger from the screen mirror (/touch): pressed at x0,y0, moved to x1,y1 over ms, then lifted. It goes
// through pollGesture() like a real finger, so taps, swipes and press-and-hold all behave the same.
struct { bool on = false, end = false; int x0, y0, x1, y1; uint32_t t0, ms; } VT;
// returns 1 = finger down (x,y set), 0 = no finger, -1 = no new report yet
int readTouch(int &x, int &y) {
  if (VT.on) {
    uint32_t e = millis() - VT.t0;
    if (VT.end) { VT.on = false; return 0; }                                   // lifted, after the end point was seen
    if (e >= VT.ms) { VT.end = true; x = VT.x1; y = VT.y1; return 1; }        // always report the end point once

    x = VT.x0 + (VT.x1 - VT.x0) * (int)e / (int)VT.ms; y = VT.y0 + (VT.y1 - VT.y0) * (int)e / (int)VT.ms;
    return 1;
  }
  if (!tAddr) return 0;
  Wire.beginTransmission(tAddr); Wire.write(0x81); Wire.write(0x4E); Wire.endTransmission();
  Wire.requestFrom(tAddr, (uint8_t)1);
  if (!Wire.available()) return -1;
  uint8_t st = Wire.read();
  if (!(st & 0x80)) return -1;
  int res = 0;
  if (st & 0x0F) {
    Wire.beginTransmission(tAddr); Wire.write(0x81); Wire.write(0x50); Wire.endTransmission();
    Wire.requestFrom(tAddr, (uint8_t)4);
    if (Wire.available() >= 4) { uint8_t a = Wire.read(), b = Wire.read(), c = Wire.read(), d = Wire.read(); x = a | (b << 8); y = c | (d << 8); res = 1;
      // turned display (item 57): panel point -> canvas point (inverse of panelFlush's turn)
      int px = constrain(x, 0, 479), py = constrain(y, 0, 479);
      if (cfg.rot == 270) { x = 479 - py; y = px; } else if (cfg.rot == 90) { x = py; y = 479 - px; } else if (cfg.rot == 180) { x = 479 - px; y = 479 - py; }
    }
  }
  Wire.beginTransmission(tAddr); Wire.write(0x81); Wire.write(0x4E); Wire.write(0); Wire.endTransmission();
  return res;
}
struct { bool down = false, held = false; int sx, sy, lx, ly; uint32_t t0, seen; } T;
// 1 = swipe left (next), 2 = swipe right (previous), 3 = tap, 4 = press and hold (fires while held),
// 5 = swipe down, 6 = swipe up, 0 = nothing
int pollGesture() {
  int x, y, r = readTouch(x, y);
  if (r == 1) {
    if (!T.down) { T.down = true; T.held = false; T.sx = x; T.sy = y; T.t0 = millis(); }
    T.lx = x; T.ly = y; T.seen = millis();
    if (!T.held && millis() - T.t0 > 900 && abs(T.lx - T.sx) < 15 && abs(T.ly - T.sy) < 15) { T.held = true; return 4; }
    return 0;
  }
  if (T.down && (r == 0 || millis() - T.seen > 150)) {
    T.down = false; int dx = T.lx - T.sx, dy = T.ly - T.sy;
    if (!privateInput()) Serial.printf("Touch %d,%d -> %d,%d (%lu ms)\n", T.sx, T.sy, T.lx, T.ly, millis() - T.t0);
    if (T.held) return 0;   // the hold already acted
    if (abs(dx) > 60 && abs(dx) > abs(dy)) return dx < 0 ? 1 : 2;
    if (abs(dy) > 60 && abs(dy) > abs(dx)) return dy > 0 ? 5 : 6;   // 5 = swipe down (colours), 6 = swipe up (NOTIFICATIONS, item 208)
    if (abs(dx) < 20 && abs(dy) < 20 && millis() - T.t0 < 600) return 3;
  }
  return 0;
}

// ---------------------------------------------------------------- main
void applyTz(int off) {   // POSIX TZ has the sign reversed: UTC+1 is "UTC-1"
  char b[20]; int a = abs(off);
  if (a % 3600) snprintf(b, sizeof b, "UTC%c%d:%02d", off > 0 ? '-' : '+', a / 3600, (a % 3600) / 60);
  else snprintf(b, sizeof b, "UTC%c%d", off > 0 ? '-' : '+', a / 3600);
  setenv("TZ", b, 1); tzset();
}
// Wi-Fi host name: "fairseas" or "fairseas-<display name>" (e.g. fairseas-helm), so each display on the boat network
// can be told apart in the router and by the update script. A new name takes effect at the next start-up.
String hostName() {
  String s = "fairseas", n = cfg.dname; n.toLowerCase(); bool dash = true;
  for (unsigned i = 0; i < n.length() && s.length() < 31; i++) {
    char c = n[i];
    if (isalnum((uint8_t)c)) { if (dash) s += '-'; s += c; dash = false; } else dash = true;
  }
  return s;
}
// why the last connection failed or dropped (201 = network not found, 2 / 15 / 202 / 204 = password or handshake); logged from loop()
volatile int wifiWhy = 0;
void wifiWhyPoll() {
  static int last = 0; int r = wifiWhy;
  if (r != last) { last = r; if (r) Serial.printf("Wi-Fi down, reason %d\n", r); }
}
void connectWiFi() {
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t i) { wifiWhy = i.wifi_sta_disconnected.reason; }, ARDUINO_EVENT_WIFI_STA_DISCONNECTED);
  WiFi.onEvent([](WiFiEvent_t, WiFiEventInfo_t) { wifiWhy = 0; }, ARDUINO_EVENT_WIFI_STA_GOT_IP);
  WiFi.setHostname(hostName().c_str());
  WiFi.persistent(false);   // the network is kept in our own settings; don't let Wi-Fi write it to flash (flash writes shift the panel)
  WiFi.mode(WIFI_STA);
  // more than one access point with the same name: look on all channels and join the strongest, not the first one found (item 410)
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN); WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  if (!cfg.ssid.length()) { Serial.println("No Wi-Fi saved"); return; }
  WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
  for (int i = 0; i < 80 && WiFi.status() != WL_CONNECTED; i++) delay(250);
  if (WiFi.status() == WL_CONNECTED) Serial.printf("Wi-Fi connected, IP %s, RSSI %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  else Serial.printf("Wi-Fi not connected (status %d)\n", WiFi.status());
}

// ---------------------------------------------------------------- Wi-Fi services: OTA updates + log page
WebServer web(80);
HTTPUpdateServer httpUpdater;   // PC pushes firmware: curl -u fairseas:<pw> -F firmware=@app.bin http://<ip>/update
bool netUp = false, otaActive = false; uint32_t otaLast = 0;
String otaPw;   // random, made on first boot, kept in NVS; printed only on USB serial; "otapw:..." over USB changes it

bool otaPwOwn = false;   // the owner set a password over USB: then the log asks for it too (item 220); else the log is open

void loadOtaPassword() {   // before the display starts, so this flash write can't disturb the picture
  Preferences p; p.begin("fairseas", false);
  otaPw = p.getString("otapw", ""); otaPwOwn = p.getBool("otaown", false);
  if (otaPw.length() < 8) {
    const char *cs = "abcdefghjkmnpqrstuvwxyz23456789"; otaPw = "";
    for (int i = 0; i < 12; i++) otaPw += cs[esp_random() % 31];
    p.putString("otapw", otaPw);
  }
  p.end();
  Serial0.printf("OTA password: %s\n", otaPw.c_str());   // USB only, never in the Wi-Fi log
}
void drawOta(int pct) {
  partsStale = true;
  cv->fillScreen(C(BG));
  card(40, 170, 400, 140, 18);
  txt(F_COND, TXT, 240, 214, "Updating firmware", 1);
  cv->fillRoundRect(70, 236, 340, 14, 7, C(0x2a3448));
  if (pct > 0) cv->fillRoundRect(70, 236, max(14, 340 * pct / 100), 14, 7, C(BLU));
  txt(F_SUB, SUBT, 240, 282, pct >= 100 ? String("Restarting\xE2\x80\xA6") : String(pct) + "%  \xC2\xB7  keep the power on", 1);
  panelFlush();   // (was cv->flush(): goes through the turn too, item 57)
}
// Which software this is (item 230): the version belongs to the code (raise it with each release), the build date to this copy.
const char *FW_VERSION = "2026.12.30a";
const char *FW_BUILD = __DATE__ " " __TIME__;
String fwBuilt() { String d = __DATE__, t = __TIME__; String day = d.substring(4, 6); day.trim(); return day + " " + d.substring(0, 3) + " " + d.substring(7) + " " + t.substring(0, 5); }   // "18 Dec 2026 17:28"
String logPage();
const char LOG_PAGE[] PROGMEM = R"HTML(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>FairSeas log</title>
<style>body{margin:0;background:#0b111c;color:#dbe6f3;font:13px/1.45 ui-monospace,Consolas,monospace}
h1{font:600 16px system-ui,sans-serif;margin:0;padding:12px 16px;background:#131b29;border-bottom:1px solid #232b38}
h1 span{color:#8fa0b6;font-weight:400;margin-left:8px}pre{margin:0;padding:12px 16px;white-space:pre-wrap;word-break:break-word}</style></head>
<body><h1>FairSeas log<span>{{who}}</span><span id="s">live</span></h1><pre id="l">Loading...</pre><script>
let stick=true;addEventListener('scroll',()=>{stick=innerHeight+scrollY>=document.body.scrollHeight-40});
async function f(){try{const r=await fetch('/log',{cache:'no-store'});document.getElementById('l').textContent=await r.text();
document.getElementById('s').textContent='live';if(stick)scrollTo(0,document.body.scrollHeight)}catch(e){document.getElementById('s').textContent='offline'}}
f();setInterval(f,2000);</script></body></html>)HTML";
String logPage() {   // with the display's name and the version at the top
  String who = cfg.dname; who.replace("&", "&amp;"); who.replace("<", "&lt;");
  String h = FPSTR(LOG_PAGE); h.replace("{{who}}", (who.length() ? who + " \xC2\xB7 " : String("")) + FW_VERSION + " \xC2\xB7");
  return h;
}

// /screen?z=1: the picture run-length compressed. Format "FSZ1", width u16, height u16, then runs of
// (count u16, RGB565 pixel u16), little-endian, rows top to bottom. Flat instrument screens shrink 5-15x, so the
// capture holds up the main loop (and PSRAM / Wi-Fi) far shorter than the 460 KB BMP. Encoded into a PSRAM buffer
// first (~15 ms) so the length is known, then sent in 9.6 KB pieces.
uint8_t *rleBuf = nullptr;
uint32_t encodeRle(const uint16_t *fb) {   // returns the length, 0 = no memory
  const uint32_t W = 480, H = 480, N = W * H, MAXLEN = 8 + 4 * N;
  if (!rleBuf) rleBuf = (uint8_t *)ps_malloc(MAXLEN);
  if (!rleBuf) return 0;
  uint32_t len = 0;
  auto u16 = [&](uint16_t v) { rleBuf[len++] = v & 255; rleBuf[len++] = v >> 8; };
  rleBuf[len++] = 'F'; rleBuf[len++] = 'S'; rleBuf[len++] = 'Z'; rleBuf[len++] = '1'; u16(W); u16(H);
  for (uint32_t i = 0; i < N; ) {
    uint16_t v = fb[i]; uint32_t j = i + 1;
    while (j < N && fb[j] == v && j - i < 65535) j++;
    u16((uint16_t)(j - i)); u16(v); i = j;
  }
  return len;
}
void sendScreenRle(const uint16_t *fb) {
  const uint32_t N = 480 * 480;
  uint32_t t0 = millis(), len = encodeRle(fb);
  if (!len) { web.send(500, "text/plain", "No memory\n"); return; }
  uint32_t tEnc = millis() - t0;
  web.sendHeader("Cache-Control", "no-store");
  web.setContentLength(len);
  web.send(200, "application/octet-stream", "");
  WiFiClient c = web.client();
  for (uint32_t off = 0; off < len && c.connected(); ) { size_t n = c.write(rleBuf + off, min((uint32_t)9600, len - off)); if (!n) break; off += n; }
  Serial.printf("Screen capture (compressed): %u bytes (%u%% of BMP), encoded in %lu ms, sent in %lu ms\n",
                (unsigned)len, (unsigned)(len * 100 / (N * 2)), (unsigned long)tEnc, (unsigned long)(millis() - t0));
}
// /screen: the current picture as a 480x480 16-bit BMP straight from the PSRAM canvas (password = OTA login).
// Costs nothing unless someone asks for it; while switched off it answers 403. ?on=0 / ?on=1 switches it (saved).
// /touch?x=&y=[&x2=&y2=][&ms=]: a remote finger for the screen mirror (displays\tools\screen-mirror.ps1).
// Same login as /screen, and only while screen capture is on, so remote control is off unless capture was switched on.
void handleTouch() {
  if (!web.authenticate("fairseas", otaPw.c_str())) { web.requestAuthentication(); return; }
  if (!cfg.shot) { web.send(403, "text/plain", "Screen capture is off (use /screen?on=1)\n"); return; }
  if (!web.hasArg("x") || !web.hasArg("y")) { web.send(400, "text/plain", "x and y needed\n"); return; }
  int x = constrain(web.arg("x").toInt(), 0, 479), y = constrain(web.arg("y").toInt(), 0, 479);
  VT.x0 = x; VT.y0 = y;
  VT.x1 = web.hasArg("x2") ? constrain(web.arg("x2").toInt(), 0, 479) : x;
  VT.y1 = web.hasArg("y2") ? constrain(web.arg("y2").toInt(), 0, 479) : y;
  VT.ms = web.hasArg("ms") ? constrain(web.arg("ms").toInt(), 60, 3000) : 80;
  VT.t0 = millis(); VT.end = false; VT.on = true;
  Serial.println("Remote touch from the screen mirror");
  web.send(200, "text/plain", "ok\n");
}
bool docPic = false;   // /screen?doc=1: example Wi-Fi name, address and weather place in that one picture, so it can be shared
String docSsid() { return docPic ? String("Boat Wi-Fi") : cfg.ssid; }
String docIp() { return docPic ? String("192.168.1.50") : WiFi.localIP().toString(); }
String docPlace() { return docPic ? String("Friday Harbor, Washington") : String(cfg.place); }
void handleScreen() {
  if (!web.authenticate("fairseas", otaPw.c_str())) { web.requestAuthentication(); return; }
  if (web.hasArg("on")) {
    cfg.shot = web.arg("on") == "1" ? 1 : 0; saveConfig();
    Serial.printf("Screen capture %s\n", cfg.shot ? "on" : "off");
    web.send(200, "text/plain", cfg.shot ? "Screen capture on\n" : "Screen capture off\n"); return;
  }
  if (!cfg.shot) { web.send(403, "text/plain", "Screen capture is off (use /screen?on=1)\n"); return; }
  int keepHdg = cfg.hdgView;
  if (web.hasArg("hdg")) cfg.hdgView = constrain(web.arg("hdg").toInt(), 0, 2);   // ?hdg=0|1|2: preview the HDG / CMP view for this capture only (not saved)
  if (web.hasArg("page")) page = constrain(web.arg("page").toInt() - 1, 0, NPAGES - 1);   // ?page=1..11: show that screen first
  bool doc = web.hasArg("doc"); docPic = doc;
  bool pop = web.hasArg("reefpop");   // ?reefpop=1: preview the sail-plan pop-up for this capture only
  if (pop) reefPreviewPop();
  bool emu = web.hasArg("emu");        // ?emu=1: preview Settings > Emulator (with a fresh status from the Pi)
  int kb = web.hasArg("kb") ? constrain(web.arg("kb").toInt(), 1, 2) : 0;   // ?kb=1 Search location, ?kb=2 Display name
  bool loc = web.hasArg("loclist");    // ?loclist=1: Previous locations
  int tab = web.hasArg("tab") ? constrain(web.arg("tab").toInt(), 0, 5) : -1;   // ?tab=0..5: Settings tab (Display .. Emulate)
  bool bp = web.hasArg("brpop");       // ?brpop=1: the brightness bar (hold a screen) over this screen
  if (bp) brPopOpen();
  bool ds = web.hasArg("dispsetup") || emu || kb || loc || tab >= 0;   // ?dispsetup=1: preview Settings > Screens
  int keepPage = page;
  if (ds) { page = P_SETTINGS;
    if (emu) previewEmulator();
    else if (kb) openKeyboard(kb, kb == 2 ? cfg.dname : String(""));
    else if (loc) previewPlaceList();
    else if (tab >= 0) settingsSetTab(tab);
    else previewDisplaySetup(true); }
  if (web.hasArg("page") || web.hasArg("hdg") || pop || ds || bp || doc) render();
  struct RestoreBp { bool b; ~RestoreBp() { if (b) brPopClose(); } } restoreBp{bp};
  struct RestoreDs { bool d; int p; ~RestoreDs() { if (d) { previewDisplaySetup(false); page = p; render(); } } } restoreDs{ds, keepPage};   // back to the screen it was on
  struct RestoreDoc { bool d, r; ~RestoreDoc() { docPic = false; if (d && r) render(); } } restoreDoc{doc, !ds};   // runs before restoreDs draws the real screen again
  bool sv = web.hasArg("saver");   // ?saver=1: preview the screen saver (splash=1: the start-up splash) for this capture only
  bool sp = web.hasArg("splash");
  if (sv) drawSaver(); else if (sp) drawSplash();
  struct Restore { int k; bool p, s; ~Restore() { if (p) reefPopClose(); if (cfg.hdgView != k || p || s) { cfg.hdgView = k; render(); } } } restore{keepHdg, pop, sv || sp};
  uint16_t *fb = cv->getFramebuffer();
  if (!fb) { web.send(500, "text/plain", "No framebuffer\n"); return; }
  if (web.hasArg("z")) { sendScreenRle(fb); return; }   // ?z=1: run-length compressed (displays\tools\get-screen.ps1 decodes it)
  const uint32_t W = 480, H = 480, HDR = 66, DATA = W * H * 2;
  uint8_t h[HDR] = {0};
  auto u32 = [&](int o, uint32_t v) { h[o] = v; h[o + 1] = v >> 8; h[o + 2] = v >> 16; h[o + 3] = v >> 24; };
  h[0] = 'B'; h[1] = 'M'; u32(2, HDR + DATA); u32(10, HDR);
  u32(14, 40); u32(18, W); u32(22, (uint32_t)(-(int32_t)H));   // negative height = rows top to bottom
  h[26] = 1; h[28] = 16; u32(30, 3); u32(34, DATA);             // 1 plane, 16 bpp, BI_BITFIELDS
  u32(54, 0xF800); u32(58, 0x07E0); u32(62, 0x001F);            // RGB565 masks
  uint32_t t0 = millis();
  web.sendHeader("Cache-Control", "no-store");
  web.setContentLength(HDR + DATA);
  web.send(200, "image/bmp", "");
  WiFiClient c = web.client();
  c.write(h, HDR);
  const uint8_t *p = (const uint8_t *)fb;
  for (uint32_t off = 0; off < DATA && c.connected(); ) { size_t n = c.write(p + off, min((uint32_t)9600, DATA - off)); if (!n) break; off += n; }
  Serial.printf("Screen capture sent in %lu ms\n", (unsigned long)(millis() - t0));
}
// /resync?mode=N: try ways of clearing a shifted picture (diagnostics). 1 soft DMA restart, 2 LCD peripheral reset,
// 3 ST7701 display off/on, 4 ST7701 sleep in/out, 6 re-send the ST7701 init sequence. Shows "Resync N" on screen.
void st7701Cmd(uint8_t c) { bus->beginWrite(); bus->writeCommand(c); bus->endWrite(); }
void handleResync() {
  if (!web.authenticate("fairseas", otaPw.c_str())) { web.requestAuthentication(); return; }
  int m = web.hasArg("mode") ? web.arg("mode").toInt() : 2;
  switch (m) {
    case 1: esp_lcd_rgb_panel_restart(rgbPanelHandle(rgb)); break;
    case 3: st7701Cmd(0x28); delay(20); st7701Cmd(0x29); break;                       // display off / on
    case 4: st7701Cmd(0x10); delay(120); st7701Cmd(0x11); delay(120); break;          // sleep in / out
    case 6: bus->batchOperation(st7701_type9_init_operations, sizeof(st7701_type9_init_operations)); break;   // full ST7701 init
    case 7: panelRebuild(); break;                                                     // fresh panel driver
    default: m = 2; panelHardResync();
  }
  Serial.printf("Resync mode %d\n", m);
  toast(String("Resync ") + m);
  web.send(200, "text/plain", String("Resync mode ") + m + "\n");
}

// Why this display last started, kept over restarts (NVS namespace "boot"): the newest 6 reasons with their time,
// plus how many were unexpected (crash, watchdog, brownout). Shown in /info, so a restart nobody asked for can be found
// later even when the log has moved on.
String resetWhy, resetHist; uint32_t resetBad = 0;
// A planned restart (ESP.restart(): update, new password) sometimes hangs at its very end, until the chip's own 1 s
// watchdog finishes it: about 1 in 5, measured over USB. Harmless, but it counted as unexpected (items 222, 232). So every
// planned restart is noted first. A crash or a real watchdog doesn't come through here. The cause isn't known: stopping the
// panel driver first made no difference (4 of 20 still hung).
void beforeRestart() { Preferences p; p.begin("boot", false); p.putBool("plan", true); p.end(); }
void noteReset() {
  static const char *RR[] = {"unknown", "power-on", "external pin", "software restart", "crash (panic)", "interrupt watchdog",
                             "task watchdog", "other watchdog", "deep sleep", "brownout", "SDIO"};
  int rr = (int)esp_reset_reason();
  resetWhy = rr >= 0 && rr <= 10 ? RR[rr] : "?";
  Preferences p; p.begin("boot", false);
  bool planned = p.getBool("plan", false); if (planned) p.remove("plan");
  if (planned && rr == ESP_RST_WDT) resetWhy = "software restart, slow";   // it hung at the end and the watchdog finished it
  bool bad = rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT || rr == ESP_RST_TASK_WDT || (rr == ESP_RST_WDT && !planned) || rr == ESP_RST_BROWNOUT;
  char when[24] = "no time"; time_t now = time(nullptr);
  if (now > 1700000000) { struct tm u; gmtime_r(&now, &u); strftime(when, sizeof when, "%Y-%m-%d %H:%M UTC", &u); }
  resetBad = p.getUInt("bad", 0) + (bad ? 1 : 0); if (bad) p.putUInt("bad", resetBad);
  String h = String(when) + " " + resetWhy, old = p.getString("hist", "");
  if (old.length()) h += "; " + old;
  int cut = -1; for (int n = 0; n < 6; n++) { cut = h.indexOf(';', cut + 1); if (cut < 0) break; }   // keep the newest 6
  if (cut > 0) h = h.substring(0, cut);
  p.putString("hist", h); p.end(); resetHist = h;
  Serial.printf("Last reset: %s (%d), unexpected restarts so far %u\n", resetWhy.c_str(), rr, (unsigned)resetBad);
}

// /info: who this display is (no secrets; no login so the update script and the PC can find displays)
void handleInfo() {
  String s = "{\"name\":\"" + cfg.dname + "\",\"host\":\"" + hostName() + "\",\"role\":\"" + rolesText() +
             "\",\"version\":\"" + FW_VERSION + "\",\"build\":\"" + FW_BUILD + "\",\"ip\":\"" + WiFi.localIP().toString() + "\",\"rssi\":" + WiFi.RSSI() + ",\"wifi_channel\":" + WiFi.channel() +
             ",\"uptime_s\":" + (millis() / 1000) + ",\"nmea_age_s\":" + nmeaAgeS() +
             ",\"pi_link_ms\":" + syncPiLinkMs() + ",\"pi_sent\":" + syncPiSent() + ",\"signalk\":\"" + cfg.skHost + "\",\"signalk_state\":\"" + skStateText() + "\",\"signalk_ip\":\"" + skPeerText() +
             "\",\"signalk_age_s\":" + skAgeS() + ",\"signalk_values\":" + skValueCount() +
             ",\"free_internal\":" + heap_caps_get_free_size(MALLOC_CAP_INTERNAL) + ",\"min_internal\":" + heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) + ",\"big_internal\":" + heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) + ",\"page\":" + (page + 1) +
             ",\"screens\":\"0x" + String(cfg.pageMask, HEX) + "\",\"start\":" + (cfg.startPage + 1) + ",\"sail\":" + cfg.sail + ",\"reef_alarm\":" + cfg.reefOn + ",\"shallow_alarm\":" + cfg.alarmOn + ",\"shallow_m\":" + String(cfg.shallow, 1) + ",\"depth_waterline_m\":" + (isnan(waterDepth()) ? String("null") : String(waterDepth(), 2)) + ",\"rot\":" + cfg.rot + ",\"anchor_watch\":\"" + anWatchMode() +
             "\",\"anchor_spot\":\"" + spotText() + "\",\"anchor_adjust\":\"" + adjText() + "\",\"reset\":\"" + resetWhy + "\",\"unexpected_restarts\":" + resetBad + ",\"sk_notes_dropped\":" + skNoteDropped + ",\"restarts\":\"" + resetHist + "\"}\n";
  web.sendHeader("Cache-Control", "no-store"); web.send(200, "application/json", s);
}
// /setup?name=Helm&role=navigate,weather&screens=1,2,3&signalk=boatpi.local : set up a display from the PC (OTA login). role = one or more of
// navigate / weather / monitor, comma separated, or "all"; screens = screen numbers 1..10 to show (others hidden), or
// "all". Answers like /info.
// A new name becomes the Wi-Fi host name at the next start-up.
void handleSetup() {
  if (!web.authenticate("fairseas", otaPw.c_str())) { web.requestAuthentication(); return; }
  if (web.hasArg("name")) { String n = web.arg("name"); n.trim(); if (n.length() <= 20) cfg.dname = n; }
  if (web.hasArg("role")) {
    String r = web.arg("role"); r.toLowerCase();
    int v = 0;
    if (r == "all" || r == "both") v = R_ALL;
    else { if (r.indexOf("nav") >= 0) v |= R_NAV; if (r.indexOf("weather") >= 0) v |= R_WX; if (r.indexOf("mon") >= 0) v |= R_MON; }
    if (v) cfg.roles = v;
  }
  if (web.hasArg("screens")) {
    String s = web.arg("screens"); int m = 0;
    if (s == "all") m = (1 << NSCREENS) - 1;
    else for (int i = 0; i < (int)s.length(); ) { int j = s.indexOf(',', i); if (j < 0) j = s.length(); int p = s.substring(i, j).toInt(); if (p >= 1 && p <= NSCREENS) m |= 1 << (p - 1); i = j + 1; }
    if (m) cfg.pageMask = m;
  }
  if (web.hasArg("start")) { int s = web.arg("start").toInt(); if (s >= 1 && s <= NPAGES) cfg.startPage = s - 1; }   // start screen 1..12
  // rot=0|90|180|270 (or -90): turn the picture (and touch) for a display mounted turned (item 57)
  if (web.hasArg("rot")) { int r = web.arg("rot").toInt(); if (r < 0) r += 360; if (r == 0 || r == 90 || r == 180 || r == 270) cfg.rot = r; }
  // signalk=boatpi.local (host name or IP of the Signal K server) or signalk=off (NMEA 0183 over UDP only)
  if (web.hasArg("signalk")) { String h = web.arg("signalk"); h.trim(); if (h == "off") h = ""; if (h.length() < 64 && h.indexOf('"') < 0) { cfg.skHost = h; skSetHost(h); } }
  // anchor watch from the PC (same as holding the anchor icon / the radius pop-up): anchor=drop|up, aradius=10..150
  if (web.hasArg("aradius")) cfg.aRad = constrain(web.arg("aradius").toFloat(), 10.0f, 150.0f);
  if (web.hasArg("azoom")) cfg.aZoom = web.arg("azoom").toInt() ? 35 : 0;
  if (web.hasArg("anchor")) { if (web.arg("anchor") == "drop") anchorDrop(); else if (web.arg("anchor") == "up" && cfg.anchorOn) anchorRaise(); }
  // rode=N: N m of rode out, which sets the alarm distance (pop-up "Rode"); anchor=auto: best guess for the anchor, as the Adjust button (item 374): shown on the ANCHOR screen, nothing moves before Move
  if (web.hasArg("rode")) anchorSetRode(web.arg("rode").toFloat());
  if (web.hasArg("anchor") && web.arg("anchor") == "auto") adjStart();
  // the saved start screen is kept even if this role hides it (start-up then opens the first visible screen)
  if (!pageAllowed(page)) page = firstPage();
  if (wantsWeather() && !W.ok) refresh();
  Serial.printf("Setup from the PC: name \"%s\", roles %s, screens 0x%03X, start %d\n", cfg.dname.c_str(), rolesText().c_str(), cfg.pageMask, cfg.startPage + 1);
  saveConfig(); render();
  handleInfo();
}
bool logAllowed() {   // "/" and "/log": open, unless the owner set a password
  if (!otaPwOwn || web.authenticate("fairseas", otaPw.c_str())) return true;
  web.requestAuthentication(); return false;
}
void startNet() {   // once Wi-Fi is up (also after a later reconnect)
  if (netUp || WiFi.status() != WL_CONNECTED) return;
  ArduinoOTA.setHostname(hostName().c_str());
  ArduinoOTA.setPassword(otaPw.c_str());
  ArduinoOTA.onStart([]() { otaActive = true; otaLast = millis(); Serial.println("OTA update starting"); drawOta(0); });
  ArduinoOTA.onProgress([](unsigned int done, unsigned int total) {
    static int last = -1; int pct = total ? (int)((uint64_t)done * 100 / total) : 0;
    if (pct / 5 != last) { last = pct / 5; drawOta(pct); }
  });
  ArduinoOTA.onEnd([]() { Serial.println("OTA update received, restarting"); drawOta(100); });
  ArduinoOTA.onError([](ota_error_t e) { Serial.printf("OTA error %u\n", (unsigned)e); otaActive = false; render(); });
  ArduinoOTA.begin();
  // HTTP push update: works even where the network stops the board connecting back to the PC (espota needs that)
  httpUpdater.setup(&web, "/update", "fairseas", otaPw);
  Update.onProgress([](size_t done, size_t total) {   // shared by both update paths
    if (!otaActive) { otaActive = true; Serial.println("Firmware upload starting"); }
    otaLast = millis();
    static int last = -1;
    size_t ref = (total && total != UPDATE_SIZE_UNKNOWN) ? total : 1400000;   // HTTP uploads don't announce a size
    int pct = min(99, (int)((uint64_t)done * 100 / ref));
    if (pct / 5 != last) { last = pct / 5; drawOta(pct); }
  });
  web.on("/", []() { if (!logAllowed()) return; web.send(200, "text/html", logPage()); });
  web.on("/log", []() { if (!logAllowed()) return; web.sendHeader("Cache-Control", "no-store"); web.send(200, "text/plain; charset=utf-8", Log.text()); });
  web.on("/screen", handleScreen);
  web.on("/gfx", handleGfx); web.on("/bench", handleBench); web.on("/shot", handleShot);   // drawing test (zparts.ino)
  web.on("/touch", handleTouch);
  web.on("/resync", handleResync);
  web.on("/info", handleInfo);
  web.on("/notifications", handleNotifications);   // NOTIFICATIONS log as JSON (zalerts.ino, items 191, 195)
  web.on("/setup", handleSetup);
  web.begin();
  netUp = true;
  skStart();   // Signal K client (signalk.ino), after ArduinoOTA has started mDNS
  Serial.printf("Wireless updates and log ready: http://%s/\n", WiFi.localIP().toString().c_str());
}

uint32_t lastFetch = 0; int lastMinute = -1;
TaskHandle_t wxTask = nullptr;
void weatherTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    while (wxReady) vTaskDelay(pdMS_TO_TICKS(50));   // the main loop hasn't taken the last result yet
    wxBusy = true;
    bool ok = fetchWeather();
    wxOk = ok; wxBusy = false; wxReady = true;
  }
}
void refresh() {   // ask for a weather download (returns at once; weatherPoll() shows the result)
  lastFetch = millis();
  if (!wantsWeather()) return;
  if (!wxTask) taskExt(weatherTask, "weather", 20480, &wxTask);
  if (!wxBusy) xTaskNotifyGive(wxTask);
  render();
}
void weatherPoll() {   // from loop(): a finished download replaces the weather data
  if (!wxReady) return;
  if (wxOk) {
    W = wxNew;
    if (wxTz != cfg.tzoff) { cfg.tzoff = wxTz; saveConfig(); }
    applyTz(cfg.tzoff);
  }
  lastFetchOk = wxOk; wxReady = false;
  render();
}

void setup() {
  mbedtls_platform_set_calloc_free(tlsCalloc, tlsFree);   // before anything else (item 392)
  allocLists();     // big lists in external memory, before anything uses them (zparts.ino)
  Serial.begin(115200);
  Serial.printf("FairSeas %s, built %s\n", FW_VERSION, fwBuilt().c_str());
  histRestore();   // trend history kept over a software restart / OTA update (instruments.ino); before anything draws
  loadConfig();
  loadOtaPassword();
  Serial.printf("Settings: Wi-Fi \"%s\", place \"%s\" (%.4f, %.4f), UTC%+d s\n", cfg.ssid.c_str(), cfg.place.c_str(), cfg.lat, cfg.lon, cfg.tzoff);
  Serial.printf("Shallow alarm %s at %.1f m\n", cfg.alarmOn ? "on" : "off", cfg.shallow);
  ledcAttach(PIN_BL, 10000, 8); ledcWrite(PIN_BL, 0);   // PWM backlight, off until the first frame is drawn
  if (!cv->begin()) Serial.println("canvas/gfx begin failed");
  cv->setUTF8Print(true); cv->setTextWrap(false);
  Wire.begin(PIN_SDA, PIN_SCL, 400000);
  tAddr = i2cHas(0x5D) ? 0x5D : i2cHas(0x14) ? 0x14 : 0;
  Serial.printf("GT911 address: 0x%02X\n", tAddr);
  esp_register_shutdown_handler(beforeRestart);   // runs at ESP.restart() only
  drawSplash(); panelFlush(); setBacklight(cfg.bright);   // FairSeas logo splash while starting up (saver.ino)
  uint32_t splashAt = millis();

  connectWiFi(); startNet();
  configTime(0, 0, "pool.ntp.org", "time.google.com"); applyTz(cfg.tzoff);
  for (int i = 0; i < 40 && time(nullptr) < 1700000000; i++) delay(250);
  Serial.printf("Time %s\n", time(nullptr) > 1700000000 ? "synced" : "NOT synced");
  Serial.printf("Display \"%s\", roles %s\n", cfg.dname.c_str(), rolesText().c_str());
  refresh();   // background download; wait for it (up to 12 s) behind the splash so Weather opens filled in
  for (uint32_t t0 = millis(); wantsWeather() && !wxReady && millis() - t0 < 12000; ) delay(50);
  weatherPoll();
  while (millis() - splashAt < 2500) delay(20);   // show the splash for at least 2.5 s
  bootHold = false;
  page = constrain(cfg.startPage, 0, NPAGES - 1);   // this display's chosen start screen
  if (!pageAllowed(page)) page = firstPage();
  render();
  panelResyncSoon();   // fresh panel driver once start-up is done, in case anything during start-up shifted the picture
  noteReset();
  Serial.printf("Free internal RAM %u bytes (largest block %u), PSRAM %u bytes\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned)ESP.getFreePsram());
}

// USB only: the line "otapw:<new password>" (8-64 chars) sets this display's update password, so all displays can share
// one (displays\tools\set-ota-password.ps1). Physical access to the USB port is the authorisation; the new password
// is not echoed. The display restarts to use it.
void usbCommandPoll() {
  static String line;
  while (Serial0.available()) {
    char c = Serial0.read();
    if (c == '\r') continue;
    if (c != '\n') { if (line.length() < 80) line += c; continue; }
    if (line == "wifitest") {   // scan and report counts only: no network names or passwords
      WiFi.disconnect(); delay(300);
      int n = WiFi.scanNetworks(), same = 0, ch = 0, rs = 0;
      for (int i = 0; i < n; i++) if (WiFi.SSID(i) == cfg.ssid) { same++; ch = WiFi.channel(i); rs = WiFi.RSSI(i); }
      Serial0.printf("WIFITEST scan %d, saved network seen %d times (channel %d, %d dBm), mode %d, internal heap %u, largest %u\n", n, same, ch, rs, (int)WiFi.getMode(),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
      WiFi.scanDelete(); if (cfg.ssid.length()) WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str());
    }
    if (line.startsWith("otapw:")) {
      String pw = line.substring(6); pw.trim();
      if (pw == "none") {   // "otapw:none": forget the owner's password; a new random one is made at the restart, the log is open
        Preferences p; p.begin("fairseas", false); p.remove("otapw"); p.remove("otaown"); p.end();
        Serial0.println("OTA password removed, restarting"); Serial0.flush(); delay(200); ESP.restart();
      }
      if (pw.length() >= 8 && pw.length() <= 64) {
        Preferences p; p.begin("fairseas", false); p.putString("otapw", pw); p.putBool("otaown", true); p.end();
        Serial0.println("OTA password set, restarting"); Serial0.flush(); delay(200); ESP.restart();
      } else Serial0.println("OTA password not set: needs 8-64 characters");
    }
    line = "";
  }
}

void loop() {
  demoTick();
  usbCommandPoll();
  wifiWhyPoll();
  if (netUp) { ArduinoOTA.handle(); web.handleClient(); } else startNet();
  if (otaActive && millis() - otaLast > 15000) { otaActive = false; Serial.println("Firmware upload stopped"); render(); }   // aborted upload
  if (otaActive) return;   // an update is running: leave the screen and touch alone
  if (wantsNmea()) nmeaPoll();   // instrument data from the gateway (UDP); weather-only displays skip it
  if (wantsMonitor() && monitorPoll() && page == P_ENGROOM && !settingsModal()) render();   // sensor boxes (monitor.ino)
  reefUpdate();            // reefing alarm: advised sail plan from AWS / AWA
  anchorUpdate();          // anchor watch: distance from the anchor, track, alarm (watch.ino)
  weatherPoll();           // a finished background weather download
  syncPoll();              // sail plan / reef / shallow alarm shared with the other displays (sync.ino)
  emuPoll();               // EMULATOR page open: status from the Pi every 2 s (simulator.ino)
  { static bool simWas = false; bool sim = emuSimActive(); if (sim != simWas) { simWas = sim; render(); } }   // SIM badge on / off
  int g = pollGesture();
  // screen saver: a touch wakes it, and that whole touch does nothing else (no pilot button, no swipe)
  static bool wakeTouch = false;
  if (T.down && saverActive()) wakeTouch = true;
  if (T.down || g) saverTouch();   // any touch keeps the instrument screens awake for another 5 min
  if (wakeTouch) { g = 0; if (!T.down) wakeTouch = false; }
  saverPoll();
  alertsPoll();   // collect alerts (Signal K notifications, reef, anchor, shallow); redraw when they change
  g = adjTouch(g);   // ANCHOR: the purple circle is dragged by hand; no swipes meanwhile (item 374)
  if ((g == 1 || g == 2) && alertsSwipe(T.sx, T.sy)) g = 0;   // swipe over the lane / an ALERTS row: hide that alert
  if (alertsBlocking()) {   // split-screen alarm / emergency / alert list over any screen: only their buttons work
    if (g == 3) alertsOverlayTap(T.sx, T.sy);
    if (g == 4) alertsOverlayHold(T.sx, T.sy);
    g = 0;
  }
  if (g == 4 && alertsLaneHold(T.sx, T.sy)) g = 0;   // hold the alert lane: ALERTS list
  if (g == 4 && page == P_AUTO && autoHold(T.sx, T.sy)) g = 0;   // autopilot: hold wheel = engage/standby, hold Tack = tack
  if (g == 4 && page == P_ANCHOR && anchorHold(T.sx, T.sy)) g = 0;   // anchor: hold the icon = drop / raise
  if (autoHoldShowing() || anchorHoldShowing()) { static uint32_t lastHoldDraw = 0; if (millis() - lastHoldDraw > 60) { lastHoldDraw = millis(); render(); } }   // hold progress
  if (brPopShown()) { if (!wakeTouch) brPopTouch(T.down, T.sx, T.sy, g); g = 0; }   // brightness bar up: its touches only
  if (g == 4 && !settingsModal() && !brightnessZone(T.sx, T.sy) && !(page == P_DEPTH && depthPopupOpen())) { brPopOpen(); g = 0; }   // press and hold: brightness bar + start screen (item 271)
  bool slide = !wakeTouch && !alertsBlocking();   // not under an alarm, nor with the touch that wakes the screen
  if (slide && brightnessZone(T.sx, T.sy)) { brightnessTouch(); g = 0; }   // Settings > Display: brightness slider
  if (slide && !settingsModal() && page == P_ANCHOR && anchorSliderZone(T.sx, T.sy)) { anchorSliderTouch(); if (g != 3) g = 0; }   // radius slider drag
  if (slide && !settingsModal() && page == P_DEPTH && depthSliderZone(T.sx, T.sy)) { depthSliderTouch(); if (g != 3) g = 0; }   // alarm slider drag; no swipes or hold here (a tap is harmless)
  if (settingsModal()) { if (g == 3) settingsTap(T.sx, T.sy); }   // settings dialogs: taps only, no swiping
  else if (g == 5 && (themedPage() || engThemedPage())) cycleTheme();   // swipe down on the instrument, ENGINES and Engine room screens: Normal -> Day -> Night
  else if (g == 6 && page != P_NOTIF) alListOpenFromSwipe();            // swipe up on any screen: NOTIFICATIONS (Back returns; item 208)
  else if (g == 1 && nextPage(page, 1) != page) { speedCancelConfirm(); page = nextPage(page, 1); render(); Serial.printf("Swipe -> page %d\n", page + 1); }   // skips screens this display doesn't show
  else if (g == 2 && nextPage(page, -1) != page) { speedCancelConfirm(); page = nextPage(page, -1); render(); Serial.printf("Swipe -> page %d\n", page + 1); }
  else if (g == 3) {
    if (alertsLaneTap(T.sx, T.sy)) {}                                                        // the alert lane (zalerts.ino)
    else if (isInstrumentPage(page) && reefTap(T.sx, T.sy)) {}                               // sail icon, sail-plan pop-up
    else if (page == P_ENGINES) enginesTap(T.sx, T.sy);                                     // ring -> engine detail, Back
    else if (page == P_SETTINGS) settingsPageTap(T.sx, T.sy);
    else if (page == P_NOTIF) alListTap(T.sx, T.sy, true);                                 // tabs, Hide / Silence, paging (zalerts.ino)
    else if (page == P_WEATHER) weatherTap(T.sx, T.sy);
    else if (page == P_SEA) { if (!cfg.uLock) { cfg.hu ^= 1; saveConfig(); render(); } }                       // waves + tides: m <-> ft
    else if (page == P_ENGROOM) engineRoomTap(T.sx, T.sy);                                 // next sensor box, C / F
    else if (page == P_ANCHOR) anchorTap(T.sx, T.sy);                                     // radius / nudge pop-up
    else if (page == P_FORECAST) { Serial.println("Tap: refreshing"); refresh(); }
    else if (page == P_AUTO) autoTap(T.sx, T.sy);                                           // pilot buttons (not connected yet)
    else if (page == P_COMBINED) combinedTap(T.sx, T.sy);                                 // wind / speed / depth units, AWS-TWS
    else if (page == P_POS) positionTap(T.sx, T.sy);                                      // speed / depth units, AWS-TWS
    else if (themedPage() && !depthPopupOpen() && trendLabelHit(T.sx, T.sy)) trendToggle();     // "Log" / "15:00": trend on/off
    else if (page == P_WIND) windTap(T.sx, T.sy);                                          // title: wind unit
    else if (page == P_SPEED) speedTap(T.sx, T.sy);                                        // kts / mph / km/h
    else if (page == P_DEPTH) depthTap(T.sx, T.sy);                                         // m / ft, or alarm pop-up
  }
  // full panel reset shortly after a flash (NVS) write, once the write has settled
  saveConfigPoll();   // settings changed 3 s ago: write them now (one flash write for a burst of taps)
  dispRotTick();      // Settings > Display: Rotation countdown / automatic turn back (settings.ino)
  brPopPoll();        // brightness bar: closes 4 s after the last touch
  if (resyncAt[0] && (int32_t)(millis() - resyncAt[0]) >= 0) { resyncAt[0] = 0; resyncAt[1] = 0; panelRebuild(); }   // fresh panel driver after a save
  static uint32_t lastInst = 0; static bool toastShown = false;
  if (!settingsModal() && isInstrumentPage(page) && !saverActive() && millis() - lastInst >= (page == P_COMPASS && compassMoving() ? 100u : 500u)) { lastInst = millis(); render(); }   // live instruments, 2x a second (the saver redraws once a minute); COMPASS 10x while the card turns
  if (!settingsModal() && alertsBlocking() && millis() - lastInst >= 500) { lastInst = millis(); render(); }   // pulsing alarm
  if (!settingsModal() && ((page == P_ENGINES && !saverActive()) || alPageLive() || alertsLaneActive()) && millis() - lastInst >= 1000) { lastInst = millis(); render(); }   // engines live, lane countdowns
  if (!settingsModal() && !saverActive() && (page == P_ENGROOM || page == P_ANCHOR) && millis() - lastInst >= 2000) { lastInst = millis(); render(); }   // motion "now" fades, data ages
  if (millis() < toastUntil) toastShown = true; else if (toastShown) { toastShown = false; render(); }               // clear the toast
  if (!settingsModal()) {
    if (cfg.ssid.length() && WiFi.status() != WL_CONNECTED && millis() - lastFetch > 60000UL) { WiFi.begin(cfg.ssid.c_str(), cfg.pass.c_str()); lastFetch = millis(); }
    if (wantsWeather() && (millis() - lastFetch > 600000UL || (!W.ok && WiFi.status() == WL_CONNECTED && millis() - lastFetch > 15000UL))) refresh();
  }
  time_t now = time(nullptr); struct tm lt; localtime_r(&now, &lt);
  if (lt.tm_min != lastMinute) { lastMinute = lt.tm_min; render(); }
  delay(10);
}
