# FairSeas engine box

A small Wi-Fi box that watches the engine room: air temperature and humidity, motion, engine vibration and up to eight
temperature probes. It only measures. Nothing is connected to the engine's own electronics.

<img src="../displays/screens/engine-room-normal.png" width="320" alt="Engine room screen with temperature, humidity, motion and four probes">

The Engine room screen on a FairSeas display, with real readings from the box.

## Parts

| Part | Measures |
|---|---|
| ESP32 DevKit (ESP-WROOM-32) | The computer, with Wi-Fi |
| DHT22 (AM2302) module | Air temperature and humidity |
| Mini PIR sensor (AM312) | Motion. Optional |
| MPU-6050 (GY-521) | Engine vibration |
| DS18B20 waterproof probes, up to 8 | Temperature at chosen points on the engine |
| 4.7 kΩ resistor | One for all the probes together |
| 5 V USB supply | Power |

## Wiring

<img src="wiring.svg" width="800" alt="Wiring diagram: DHT22 on D4, PIR on D27, MPU-6050 on D21 and D22, probes on D32">

| Sensor | Power | Signal | Ground |
|---|---|---|---|
| DHT22 | 3V3 | D4 | GND |
| PIR | VIN (5 V) | D27 | GND |
| MPU-6050 | VIN (5 V) | SDA to D21, SCL to D22 | GND |
| DS18B20 probes | 3V3 (red) | D32 (yellow) | GND (black) |

- The resistor goes between the probes' yellow and red wires. Use 2.2 to 3.3 kΩ if readings drop out on long cables.
- VIN suits the MPU-6050 boards that have their own regulator. Check yours, or use 3V3.

## Install the firmware

1. Open `fairseas-sensor/fairseas-sensor.ino` in the Arduino IDE.
2. Choose the board **ESP32 Dev Module** and upload over USB. No extra libraries are needed.
3. Join the Wi-Fi network `FairSeas-Sensor-setup` with a phone. A setup page opens; if not, browse to `192.168.4.1`.
4. Choose the boat's network, type its password and give the box a name, such as `Engine room`.

The setup network has no password and is open only during setup. To change the network later, hold the **BOOT** button for
3 seconds.

To try the sensors first, use `sensor-bench-test/`. It prints temperature, humidity and motion to the Serial Monitor at
115200 baud.

## Place the sensors

- **Vibration:** bolt the MPU-6050 to the engine or a solid bracket on it. Anywhere else it mostly feels the hull.
- **Probes:** strap them tight to the metal and cover them with insulation, so they measure the part and not the air. A
  probe on the outside reads lower than the coolant or oil inside.
- **Cables:** keep them away from belts, the shaft and the exhaust.

> **Gasoline engines:** this box is not ignition protected. Do not use it in a space with gasoline fumes.

## Protect the box

Our box has its electronics coated with silicone conformal coating and is sealed with potting compound.
[How to do it](../README.md#protected-against-salt-and-moisture). For this box:

- Join the Wi-Fi and test every sensor before you seal it.
- Keep the DHT22 and the motion sensor clear of both, or they stop working properly.
- Keep the USB port and the **BOOT** button within reach. You need the button to change the network.

## Connect it to Signal K

The box sends its readings to the whole boat network every 10 seconds (UDP port 1459). FairSeas displays show the Engine
room screen straight from that. The [fairseas-sensors](../signalk-plugins/fairseas-sensors) plugin puts the readings into
Signal K, where the Engines screen and the alerts use them.

In the plugin settings:

1. **Sensor box on an engine:** enter the box name and choose port or starboard.
2. **Temperature probes:** warm one probe in your hand and see which one rises. Give that one an engine and a place: coolant,
   exhaust, drive or alternator.

| Reading | Signal K path |
|---|---|
| Air temperature, humidity | `environment.inside.<box>.temperature`, `.relativeHumidity` |
| Motion | `environment.inside.<box>.motion`, `.motionEvents` |
| Each probe | `environment.inside.<box>.probes.<id>.temperature` |
| Vibration | `environment.inside.<box>.vibration.*` and `propulsion.<engine>.vibration.*` |
| Running or stopped, hours | `propulsion.<engine>.state`, `.runTime` |
| Coolant, exhaust, drive | `propulsion.<engine>.coolantTemperature`, `.exhaustTemperature`, `.transmission.oilTemperature` |
| Alternator | `electrical.alternators.<engine>.temperature` |

## Check the probes before you trust them

Cheap DS18B20 probes are often copies, and ours read 3.1 to 3.4 °C too low in ice water. Put yours in a glass of ice and
water (0 °C) and then near boiling, and write the corrections in `PROBE_CAL` at the top of `probes.ino`. The values there
now belong to our own four probes, so replace them.

The displays show a probe by the last 4 digits of its id. To show a number instead, such as the one on its tape, change
`PROBE_TAGS` in the display's `monitor.ino`. The ids there are ours too.

## Good to know

- **No rpm.** The box can tell that the engine is running from its vibration, but not how fast. Most vibration
  alerts need rpm from another source in Signal K; see [engine alerts](../signalk-plugins/README.md#engine-alerts).
- **The running limit needs tuning.** Set `RUN_RMS` in `vibration.ino` after measuring your engine stopped and running.
- **History:** the box keeps the last 30 minutes, so a display that starts later still shows the whole graph. The history
  starts again after a power cut.
- **If the box goes silent** while the engine runs, the displays say so after 45 seconds. See
  [engine alerts](../signalk-plugins/README.md#engine-alerts).
- **No encryption:** anyone on the boat's Wi-Fi can read the messages. Their formats are described at the top of each
  `.ino` file.
- This is an extra pair of eyes, not a replacement for the engine's own alarms.
