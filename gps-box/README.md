# FairSeas GPS box

A small Wi-Fi box with a GPS, a compass and a motion sensor. It gives Signal K a backup position, and adds heading, rate of
turn, heel and pitch.

It comes with two web pages:

| Page | Open | Use it to | Code |
|---|---|---|---|
| [Satellites](#satellites-page) | `http://<signal-k-computer>:3011/` | See heading, heel, pitch and every satellite | [fairseas-gnss](../signalk-plugins/fairseas-gnss/index.js) plugin |
| [Status and calibration](#status-and-calibration-page) | `http://<box-address>/` | Check the box and calibrate the compass | [fairseas-gps.ino](fairseas-gps/fairseas-gps.ino), in the box itself |

<img src="screens/satellites.png" width="800" alt="Satellites page: compass with heel and pitch, sky plot and a table of satellites">

All pictures here show example values.

## Parts

| Part | Does |
|---|---|
| NodeMCU (ESP8266) | The computer, with Wi-Fi |
| REYAX RYS352A | GPS, GLONASS, Galileo, BeiDou and QZSS receiver |
| QMC5883P board | Compass |
| BMI160 board | Heel, pitch and turning; steadies the compass in waves |
| 5 V USB supply | Power |

## Wiring

<img src="wiring.svg" width="800" alt="Wiring diagram: GPS on D7 and D8, compass and motion sensor on D1 and D2">

| Part | Power | Signal | Ground |
|---|---|---|---|
| RYS352A | 3V3 (red) | TXD (green) to D7, RXD (white) to D8 | GND (black) |
| QMC5883P | 3V3 | SDA to D2, SCL to D1 | GND |
| BMI160 | 3V3, and CS to 3V3 | SDA to D2, SCL to D1 | GND, and SAO to GND |

- The GPS takes 3.3 V only. 5 V can damage it.
- Lay both sensor boards flat, parts facing up. The X arrow printed on the compass board points to the bow.
- Turn the BMI160 board so its X arrow points to port. For any other direction, change the axes in `imuStep()` in the code.

## Install the firmware

1. Open `fairseas-gps/fairseas-gps.ino` in the Arduino IDE.
2. Choose the board **NodeMCU 1.0 (ESP-12E Module)** and upload over USB. No extra libraries are needed.
3. Join the Wi-Fi network `FairSeas-GPS-setup` with a phone. A setup page opens; if not, browse to `192.168.4.1`.
4. Choose the boat's network, type its password and tap **Save and restart**.

The setup network has no password and is open only during setup. To change the network later, hold the **FLASH** button for
3 seconds.

The blue light blinks briefly once a second with a position, slowly without one, and stays off when the GPS is silent.

## Connect it to Signal K

1. In Signal K, add a data connection: **NMEA 0183**, source **UDP**, port **10112**.
2. Install the [fairseas-gnss](../signalk-plugins/fairseas-gnss) plugin and enter the box's address in its settings.
3. For true heading, run `npm install geomagnetism` in the plugin's folder. It works out the magnetic variation without
   internet.
4. If the boat already has a GPS, set the source priority in Signal K so that this one is the backup.

| Reading | Signal K path | From |
|---|---|---|
| Position, speed, course | `navigation.position`, `.speedOverGround`, `.courseOverGroundTrue` | Box |
| Heading, rate of turn | `navigation.headingMagnetic`, `.rateOfTurn` | Box, only after calibration |
| Heel and pitch | `navigation.attitude` | Plugin |
| Position accuracy | `navigation.gnss.horizontalAccuracy`, `.verticalAccuracy` | Plugin |
| Magnetic variation | `navigation.magneticVariation` | Plugin |

The plugin also keeps a simple anchor watch for the FairSeas displays. See the [display guide](../displays/GUIDE.md#anchor-watch).
Switch it off in the plugin's settings (**Anchor watch in this plugin**) if you use the
[anchor alarm service](../pi/anchor-alarm/README.md) instead. Never run both.

## Low power at anchor

At anchor you may not want plotters and instruments running all night just for position and wind. The GPS box and the
[weather station](../signalk-plugins/README.md#weather-station) are a low-power alternative. With the boat's instruments
switched off, they keep feeding the displays and the anchor watch.

| Keep on | It gives you |
|---|---|
| GPS box | Position for the anchor watch, and heading once it is calibrated |
| Weather station | Wind, gusts, rain and air pressure |
| The Signal K computer and the boat's Wi-Fi | Everything is connected through them, and the anchor watch runs here |
| One display with the **Monitor** role, dimmed | The anchor alarm, without sound. For sound, keep the [boat page](../boat-page/README.md#alarms) open on a tablet |

- **No depth:** it comes from the boat's own instruments, so the shallow alarm doesn't work while they are off.
- **Check the circle after switching over.** The box sits in another place than the boat's GPS antenna, so the position can
  move a few meters.
- **Try it in daylight first.** Switch the instruments off and check that position and wind keep coming.
- The power use hasn't been measured. To compare, read the battery monitor with the instruments on and off.

It is a convenience, not a replacement for an anchor watch on the boat's primary instruments when conditions call for one.

## Satellites page

Open `http://<signal-k-computer>:3011/`. It updates every 2 seconds and has nothing to set.

**Top line:** the type of fix, satellites used and in view, accuracy, altitude and time. HDOP, VDOP and PDOP show how well
the satellites are spread; lower is better, and under 2 is good.

**Compass:** your bow always points up and the card turns around it. Below are heel (seen from astern), yaw (how fast the
boat turns) and pitch (bow to the right). The scales end at 15°, but the numbers go on.

**Under the compass:**

| Text | Meaning |
|---|---|
| True, Variation | Heading corrected for the magnetic variation where you are |
| Compass alone | The compass without help from the gyro. Normally close to the main heading |
| Field | Magnetic strength. It should stay nearly the same on all headings; if not, calibrate again |
| Offset | The mounting offset you set |
| Calibration | Which calibrations are done, or the progress of one that is running |

**Sky plot:** the sky above you, north up. The middle is straight overhead and the edge is the horizon. Solid dots are used
for the position, rings are only in view, and bigger means a stronger signal. An empty side usually means that something
blocks the view there.

**Table:** every satellite with its height above the horizon, direction and signal. Around 40 dB-Hz is strong and below 25
is weak.

## Status and calibration page

Open `http://<box-address>/`. Your router's device list shows the address; the box is called `fairseas-gps`.

<img src="screens/box-page.png" width="360" alt="The box's own page with GPS status, heading, compass calibration and deviation card">

## Calibrate the compass

Metal and wiring on a boat pull a compass off. Until you have calibrated it, the box sends no heading. Do the steps in this
order.

### 1. 3D calibration

Do this before you fasten the box, at the spot where it will sit. It keeps the heading right when the boat heels.

<img src="screens/calibrate-3d.png" width="440" alt="3D calibration running, with coverage for X, Y and Z">

1. Tap **Start 3D calibration**.
2. Turn the box slowly every way: nose up, nose down, on each side and upside down.
3. When X, Y and Z all show 75% or more, tap **Finish and save**.

### 2. Circle calibration

Do this with the box fastened, in calm water with plenty of room and someone else steering.

<img src="screens/calibrate-circle.png" width="440" alt="Circle calibration running, with the degrees turned so far">

1. Tap **Start circle calibration**.
2. Turn the boat slowly, always the same way, through at least one full circle. Two is better.
3. Tap **Finish and save**.

### 3. Mounting offset

This corrects a box that doesn't point exactly at the bow. Hold a steady course you know, type its **magnetic** heading
under **Real heading now** and tap **Set**.

### 4. Deviation card

This takes out the small errors that remain, like the card beside a ship's compass.

<img src="screens/deviation-card.png" width="440" alt="Deviation card with eight headings and their corrections">

1. Steer a known magnetic heading near north, type it in and tap **Record**.
2. Do the same near NE, E, SE, S, SW, W and NW. The box fills the nearest slot and works out the headings in between.

You can record fewer, but a single one is applied on all headings.

### Good to know about calibration

- If something wasn't good enough, the page says **Not saved** and why. The old calibration stays.
- While a calibration runs, no heading is sent. **Cancel** changes nothing.
- A new 3D calibration means you need the circle again. After any new calibration or offset, tap **Clear card** and record it
  again.
- Calibrate again if you move the box, or place metal, a speaker or a power cable near it.
- The calibration is kept in the box and survives a power cut.

## Place the box

- Give the GPS a clear view of the sky. Fiberglass is fine; metal is not.
- Keep it at least a meter from the steering compass, speakers, motors, steel and cables with heavy current.
- Mount it level, with the arrow to the bow.

## Protect the box

Our box has its electronics coated with silicone conformal coating and is sealed with potting compound.
[How to do it](../README.md#protected-against-salt-and-moisture). For this box:

- Check that the GPS, compass and gyro all answer, and set the [update password](#update-over-wi-fi), before you seal it.
- Make sure both sensor boards lie flat and point the right way. They can't be moved afterwards.
- Keep the USB port and the **FLASH** button within reach. You need the button to change the network.
- Calibrate the compass after sealing, when the box is in its place.

## Update over Wi-Fi

This is off until you set a password. Open the Serial Monitor at 115200 baud, reset the box and send `otapw:<password>`
(8 to 40 characters, no spaces) within 1.5 seconds. Then upload new firmware at `http://<box-address>/update`, user
`fairseas`.

## For your own pages

These addresses give the same readings as JSON:

| Address | Gives |
|---|---|
| `http://<signal-k-computer>:3011/data` | Fix, satellites and heading |
| `http://<box-address>/compass` | Heading, heel, pitch, raw sensor values and calibration |
| `http://<box-address>/info` | Firmware date, Wi-Fi strength and which sensors answer |

These do the same as the buttons on the [status page](#status-and-calibration-page). They **change the compass**, and need no
login, so keep the box on your own network:

| Address | Does |
|---|---|
| `/cal?do=start`, `start3d`, `finish`, `cancel` | Circle or 3D calibration: start, finish or cancel |
| `/mount?heading=123` | Sets the mounting offset, so the box shows this magnetic heading now |
| `/mount?deg=5` | Sets the mounting offset itself, in degrees |
| `/dev?heading=90` | Records the real magnetic heading you are steering now in the deviation card |
| `/dev?do=clear` | Clears the deviation card |

## If something is wrong

| You see | Try |
|---|---|
| GPS data: none | Check power and the green wire on D7 |
| No fix | Move it to a clear view of the sky and wait a few minutes |
| Compass or gyro not found | Check D1, D2, 3V3 and, on the BMI160, CS to 3V3 |
| "GPS box not answering" on the satellites page | Check the box address in the plugin settings |
| "no heading arriving" on the satellites page | Check the UDP connection on port 10112 in Signal K |
| Gyro: learning | Keep the box still for a few seconds |

## Safety

- The pages have no password. Anyone on the boat's Wi-Fi can open them and change the calibration.
- The box sends nothing to the NMEA 2000 network. Do not use its heading to steer an autopilot.
- It is a backup. Navigate with the boat's own instruments.
