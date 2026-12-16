/*
  FairSeas sensor box (ESP32 DevKit, ESP-WROOM-32): engine-room air temperature, humidity, motion and engine vibration.
  Feeds the Engine room screen on the FairSeas displays (Monitor role) and Signal K on the Pi over Wi-Fi.

  Wiring:
    DHT22 / AM2302 module:  +  -> 3V3    out -> D4 (GPIO 4)    -  -> GND
    Mini PIR (HW-740/AM312): VCC -> VIN (5 V; it takes 2.7-12 V)  OUT -> D27 (GPIO 27)  GND -> GND
                             (optional: GPIO 27 has a pull-down, so with the PIR unplugged it just reads "quiet")
    MPU-6050 (GY-521 / HW-123): VCC -> VIN (5 V, own regulator) or 3V3   GND -> GND   SDA -> D21   SCL -> D22
                             AD0, INT, XDA, XCL not connected. Engine vibration: see vibration.ino
    DS18B20 temperature probes (up to 8, all joined): red -> 3V3   black -> GND   yellow -> D32 (GPIO 32),
                             one 4.7 k resistor yellow <-> red. Engine temperatures: see probes.ino

  Network: every 10 s (and at once when motion starts or stops) a UDP broadcast on port 1459:
    $PFSEN,<name>,<uptime s>,<temp C>,<humidity %>,<motion 0/1>,<events in 30 min>,<s since motion|-1>*CS
    $PFSEH,<name>,<total>,<start>,<t>;<h>;<m>,...   last 30 minutes, newest first, one sample per 10 s,
            in packets of 90 samples (start 0, then 90)
    $PFSVB,<name>,<ok>,<rms>,...   engine vibration every 10 s (fields in vibration.ino; the displays ignore it)
    $PFSTP,<name>,<id>:<temp C>,...  temperature probes every 10 s (probes.ino; the displays ignore it)
  The box keeps the history, so a display that starts later shows the full 30 minutes at once.

  Wi-Fi setup: no network is stored in this file. With nothing saved (or after holding the BOOT button for 3 s)
  the box opens its own Wi-Fi "FairSeas-Sensor-setup"; join it with a phone, a setup page opens (or browse to
  192.168.4.1), pick the boat network, type its password and a name for the box. It is kept on the box only.

  Serial Monitor at 115200 baud shows readings and status.
*/
#include <WiFi.h>
#include <WiFiUdp.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>

const int DHT_PIN = 4, PIR_PIN = 27, LED_PIN = 2, BTN_PIN = 0;
const int SENS_PORT = 1459, SH_N = 180, SH_PKT = 90;   // 180 x 10 s = 30 minutes, sent 90 per packet
const uint32_t SAMPLE_MS = 10000;
const char *AP_NAME = "FairSeas-Sensor-setup";

Preferences prefs;
String ssid, pass, boxName;
WiFiUDP udp;
WebServer web(80);
DNSServer dns;
bool portal = false;

// ---------------------------------------------------------------- DHT22 (read directly, no library)
portMUX_TYPE dhtMux = portMUX_INITIALIZER_UNLOCKED;
static int waitWhile(int level, int timeoutUs) {
  uint32_t start = micros();
  while (digitalRead(DHT_PIN) == level) if ((int)(micros() - start) > timeoutUs) return -1;
  return (int)(micros() - start);
}
int readDht22(float &tempC, float &hum) {
  uint8_t d[5] = {0, 0, 0, 0, 0};
  pinMode(DHT_PIN, OUTPUT); digitalWrite(DHT_PIN, LOW); delay(2);
  int err = 0;
  portENTER_CRITICAL(&dhtMux);
  pinMode(DHT_PIN, INPUT_PULLUP); delayMicroseconds(30);
  if (waitWhile(HIGH, 100) < 0) err = 1;
  else if (waitWhile(LOW, 120) < 0) err = 2;
  else if (waitWhile(HIGH, 120) < 0) err = 3;
  else for (int i = 0; i < 40; i++) {
    if (waitWhile(LOW, 90) < 0) { err = 4; break; }
    int hi = waitWhile(HIGH, 120); if (hi < 0) { err = 5; break; }
    d[i / 8] <<= 1; if (hi > 45) d[i / 8] |= 1;
  }
  portEXIT_CRITICAL(&dhtMux);
  if (err) return err;
  if ((uint8_t)(d[0] + d[1] + d[2] + d[3]) != d[4]) return 6;
  hum = ((d[0] << 8) | d[1]) / 10.0f;
  int16_t t = ((d[2] & 0x7F) << 8) | d[3]; if (d[2] & 0x80) t = -t;
  tempC = t / 10.0f;
  return 0;
}

// ---------------------------------------------------------------- readings and history
float tNow = NAN, hNow = NAN; uint32_t lastGood = 0;
bool motion = false, binMotion = false; uint32_t lastMotionAt = 0;   // binMotion: motion seen in the current 10 s
float th[SH_N], hh[SH_N]; uint8_t mh[SH_N]; int hn = 0;               // index 0 = newest
const int EV_MAX = 64; uint32_t evAt[EV_MAX]; int evCount = 0;        // motion start times (millis), oldest first

void pushHistory() {
  for (int k = min(hn, SH_N - 1); k > 0; k--) { th[k] = th[k - 1]; hh[k] = hh[k - 1]; mh[k] = mh[k - 1]; }
  bool ok = lastGood && millis() - lastGood < 15000;
  th[0] = ok ? tNow : NAN; hh[0] = ok ? hNow : NAN; mh[0] = binMotion || motion;
  if (hn < SH_N) hn++;
  binMotion = false;
}
int events30() {
  while (evCount && millis() - evAt[0] > 1800000UL) { memmove(evAt, evAt + 1, (evCount - 1) * sizeof evAt[0]); evCount--; }
  return evCount;
}
void addEvent() {
  if (evCount == EV_MAX) { memmove(evAt, evAt + 1, (EV_MAX - 1) * sizeof evAt[0]); evCount--; }
  evAt[evCount++] = millis();
}

// ---------------------------------------------------------------- network messages
String cleanName() { String s = boxName; s.replace(",", " "); s.replace("*", " "); s.replace("$", " "); s.trim(); return s.length() ? s : String("Engine room"); }
void sendLine(String body) {   // body without $ and *CS
  uint8_t cs = 0; for (unsigned i = 0; i < body.length(); i++) cs ^= (uint8_t)body[i];
  char tail[6]; snprintf(tail, sizeof tail, "*%02X\r\n", cs);
  String s = "$" + body + tail;
  if (WiFi.status() != WL_CONNECTED) return;
  udp.beginPacket(IPAddress(255, 255, 255, 255), SENS_PORT); udp.write((const uint8_t *)s.c_str(), s.length()); udp.endPacket();
}
String num1(float v) { return isnan(v) ? String("") : String(v, 1); }
void sendLive() {
  bool ok = lastGood && millis() - lastGood < 15000;
  long since = lastMotionAt ? (long)((millis() - lastMotionAt) / 1000) : -1;
  if (motion) since = 0;
  sendLine("PFSEN," + cleanName() + "," + String(millis() / 1000) + "," + (ok ? num1(tNow) : String("")) + "," + (ok ? num1(hNow) : String("")) +
           "," + (motion ? "1" : "0") + "," + events30() + "," + since);
}
void sendHistory() {   // in packets of SH_PKT samples (each well under one UDP packet)
  for (int start = 0; start == 0 || start < hn; start += SH_PKT) {
    String s = "PFSEH," + cleanName() + "," + hn + "," + start; s.reserve(1400);
    for (int k = start; k < hn && k < start + SH_PKT; k++) s += "," + num1(th[k]) + ";" + num1(hh[k]) + ";" + (mh[k] ? "1" : "0");
    sendLine(s);
  }
}

// ---------------------------------------------------------------- Wi-Fi setup page (only while in setup mode)
String htmlEsc(const String &s) { String o; for (unsigned i = 0; i < s.length(); i++) { char c = s[i]; if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else if (c == '"') o += "&quot;"; else o += c; } return o; }
void handleSetupPage() {
  int n = WiFi.scanNetworks();
  String opts;
  for (int i = 0; i < n; i++) opts += "<option value=\"" + htmlEsc(WiFi.SSID(i)) + "\">";
  String h = F("<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'><title>FairSeas sensor box</title>"
               "<style>body{font-family:sans-serif;max-width:420px;margin:24px auto;padding:0 16px}input{width:100%;padding:10px;margin:6px 0 14px;font-size:16px;box-sizing:border-box}"
               "button{padding:12px 20px;font-size:16px}</style><h2>FairSeas sensor box</h2><form method=post action=/save>"
               "<label>Wi-Fi network</label><input name=ssid list=nets autocomplete=off value=\"");
  h += htmlEsc(ssid) + "\"><datalist id=nets>" + opts + "</datalist>";
  h += F("<label>Wi-Fi password</label><input name=pass type=password autocomplete=off placeholder='leave empty to keep the saved one'>"
         "<label>Name of this box</label><input name=name maxlength=22 value=\"");
  h += htmlEsc(boxName.length() ? boxName : String("Engine room")) + F("\"><button>Save and restart</button></form>");
  web.send(200, "text/html", h);
}
void handleSave() {
  String s = web.arg("ssid"), p = web.arg("pass"), n = web.arg("name"); s.trim(); n.trim();
  if (!s.length()) { web.send(400, "text/plain", "Choose a Wi-Fi network first."); return; }
  prefs.begin("fssensor", false);
  prefs.putString("ssid", s);
  if (p.length() || s != ssid) prefs.putString("pass", p);   // empty keeps the saved password for the same network
  prefs.putString("name", n.length() ? n.substring(0, 22) : String("Engine room"));
  prefs.end();
  web.send(200, "text/html", "<meta name=viewport content='width=device-width'><p>Saved. The box restarts and joins the network.</p>");
  Serial.printf("Wi-Fi network \"%s\" and name saved, restarting\n", s.c_str());   // never the password
  delay(1500); ESP.restart();
}
void startPortal() {
  portal = true;
  WiFi.disconnect(); WiFi.mode(WIFI_AP_STA); WiFi.softAP(AP_NAME);
  dns.start(53, "*", WiFi.softAPIP());
  web.on("/", handleSetupPage); web.on("/save", HTTP_POST, handleSave);
  web.onNotFound([]() { web.sendHeader("Location", "http://192.168.4.1/"); web.send(302, "text/plain", ""); });   // phones open the page by themselves
  web.begin();
  Serial.printf("Setup mode: join Wi-Fi \"%s\" and open http://192.168.4.1/\n", AP_NAME);
}

// ---------------------------------------------------------------- setup / loop
void setup() {
  Serial.begin(115200); delay(300);
  pinMode(PIR_PIN, INPUT_PULLDOWN); pinMode(LED_PIN, OUTPUT); pinMode(BTN_PIN, INPUT_PULLUP);   // PIR unplugged: reads quiet
  prefs.begin("fssensor", true);
  ssid = prefs.getString("ssid", ""); pass = prefs.getString("pass", ""); boxName = prefs.getString("name", "Engine room");
  prefs.end();
  Serial.printf("\nFairSeas sensor box \"%s\": DHT22 on GPIO %d, PIR on GPIO %d, MPU-6050 on GPIO 21/22, UDP port %d\n", boxName.c_str(), DHT_PIN, PIR_PIN, SENS_PORT);
  vibStart();   // engine vibration (vibration.ino); keeps looking for the MPU-6050 if it isn't there
  probesStart();   // DS18B20 probes on GPIO 32 (probes.ino); searched again every 60 s
  WiFi.persistent(false);
  if (!ssid.length()) { startPortal(); return; }
  WiFi.mode(WIFI_STA); WiFi.setHostname("fairseas-sensor"); WiFi.begin(ssid.c_str(), pass.c_str());
  Serial.printf("Joining Wi-Fi \"%s\"...\n", ssid.c_str());
}

void loop() {
  uint32_t now = millis();
  if (portal) { dns.processNextRequest(); web.handleClient(); }

  // hold BOOT for 3 s: Wi-Fi setup mode
  static uint32_t bootDown = 0;
  if (digitalRead(BTN_PIN) == LOW) { if (!bootDown) bootDown = now; else if (!portal && now - bootDown > 3000) startPortal(); }
  else bootDown = 0;

  // Wi-Fi status changes
  static wl_status_t lastSt = WL_IDLE_STATUS; static uint32_t lastRetry = 0;
  if (!portal) {
    wl_status_t st = WiFi.status();
    if (st != lastSt) {
      lastSt = st;
      if (st == WL_CONNECTED) Serial.printf("Wi-Fi connected, IP %s, signal %d dBm\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
    }
    if (st != WL_CONNECTED && now - lastRetry > 30000) { lastRetry = now; WiFi.disconnect(); WiFi.begin(ssid.c_str(), pass.c_str()); }
  }

  // motion
  bool m = digitalRead(PIR_PIN) == HIGH;
  digitalWrite(LED_PIN, m);
  if (m) { binMotion = true; lastMotionAt = now; }
  if (m != motion) {
    motion = m;
    if (m) addEvent();
    Serial.printf("Motion %s\n", m ? "started" : "stopped");
    sendLive();
  }

  // DHT22 every 2.5 s
  static uint32_t lastDht = 0;
  if (now - lastDht >= 2500) {
    lastDht = now; float t, h;
    if (readDht22(t, h) == 0) { tNow = t; hNow = h; lastGood = now; }
  }

  // every 10 s: history sample + broadcast
  static uint32_t lastSample = 0;
  bool sampleNow = now - lastSample >= SAMPLE_MS;
  probesLoop(sampleNow);   // temperature probes: convert now, read and send 800 ms later
  if (sampleNow) {
    lastSample = now;
    pushHistory();
    sendLive(); sendHistory(); vibSend();
    Serial.printf("Temp %s C  Humidity %s %%  Motion %s  (%d in 30 min)  Wi-Fi %s\n", num1(tNow).c_str(), num1(hNow).c_str(),
                  motion ? "YES" : "no", events30(), portal ? "setup mode" : WiFi.status() == WL_CONNECTED ? "OK" : "not connected");
  }
  delay(20);
}
