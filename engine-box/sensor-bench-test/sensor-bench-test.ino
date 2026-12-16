/*
  Sensor bench test for the engine-room sensor box (ESP32 DevKit, ESP-WROOM-32).

  Wiring (both sensors on 3.3 V):
    DHT22 / AM2302 module:  +  -> 3V3    out -> D4 (GPIO 4)    -  -> GND
    Mini PIR (AM312 type):  VCC -> 3V3   OUT -> D27 (GPIO 27)  GND -> GND

  Serial Monitor at 115200 baud. Every 2 s: temperature, humidity and motion.
  The blue on-board LED (GPIO 2) lights while the PIR sees motion.
  No libraries needed: the DHT22 is read directly.
*/

const int DHT_PIN = 4;
const int PIR_PIN = 27;
const int LED_PIN = 2;

portMUX_TYPE dhtMux = portMUX_INITIALIZER_UNLOCKED;

// Waits while the pin has the given level; returns microseconds waited, or -1 on timeout.
static int waitWhile(int level, int timeoutUs) {
  uint32_t start = micros();
  while (digitalRead(DHT_PIN) == level) {
    if ((int)(micros() - start) > timeoutUs) return -1;
  }
  return (int)(micros() - start);
}

// Reads the DHT22. Returns 0 on success, or an error code.
int readDht22(float &tempC, float &hum) {
  uint8_t data[5] = {0, 0, 0, 0, 0};

  pinMode(DHT_PIN, OUTPUT);
  digitalWrite(DHT_PIN, LOW);
  delay(2);                                  // start signal (at least 1 ms)

  int err = 0;
  portENTER_CRITICAL(&dhtMux);               // keep timing exact for ~5 ms
  pinMode(DHT_PIN, INPUT_PULLUP);
  delayMicroseconds(30);
  if (waitWhile(HIGH, 100) < 0) err = 1;     // sensor answers with low ~80 us
  else if (waitWhile(LOW, 120) < 0) err = 2; // then high ~80 us
  else if (waitWhile(HIGH, 120) < 0) err = 3;
  else {
    for (int i = 0; i < 40 && !err; i++) {
      if (waitWhile(LOW, 90) < 0) { err = 4; break; }   // ~50 us low before each bit
      int high = waitWhile(HIGH, 120);                  // 26-28 us = 0, ~70 us = 1
      if (high < 0) { err = 5; break; }
      data[i / 8] <<= 1;
      if (high > 45) data[i / 8] |= 1;
    }
  }
  portEXIT_CRITICAL(&dhtMux);
  if (err) return err;

  if ((uint8_t)(data[0] + data[1] + data[2] + data[3]) != data[4]) return 6;  // checksum

  hum = ((data[0] << 8) | data[1]) / 10.0f;
  int16_t t = ((data[2] & 0x7F) << 8) | data[3];
  if (data[2] & 0x80) t = -t;
  tempC = t / 10.0f;
  return 0;
}

uint32_t motionEvents = 0;
bool lastPir = false;

void setup() {
  Serial.begin(115200);
  delay(500);
  pinMode(PIR_PIN, INPUT);
  pinMode(LED_PIN, OUTPUT);
  Serial.println();
  Serial.println("Sensor bench test: DHT22 on GPIO 4, PIR on GPIO 27");
  Serial.println("PIR needs ~30-60 s to settle after power-up.");
}

void loop() {
  static uint32_t lastRead = 0;

  bool pir = digitalRead(PIR_PIN) == HIGH;
  digitalWrite(LED_PIN, pir ? HIGH : LOW);
  if (pir && !lastPir) {
    motionEvents++;
    Serial.printf("  motion detected (#%lu)\n", (unsigned long)motionEvents);
  }
  lastPir = pir;

  if (millis() - lastRead >= 2000) {         // DHT22 allows one reading per 2 s
    lastRead = millis();
    float t, h;
    int err = readDht22(t, h);
    if (err == 0)
      Serial.printf("Temp %.1f C   Humidity %.1f %%   Motion %s   (events %lu)\n",
                    t, h, pir ? "YES" : "no ", (unsigned long)motionEvents);
    else
      Serial.printf("DHT22 read failed (code %d): check wiring on GPIO 4   Motion %s\n",
                    err, pir ? "YES" : "no ");
  }
  delay(20);
}
