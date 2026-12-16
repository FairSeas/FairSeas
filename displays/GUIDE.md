# Using a FairSeas display

How to move around, change units, read the logs and set the alarms. To build and install a display, see the
[displays page](README.md).

**On this page:** [Moving around](#moving-around) · [Units](#units) · [Wind views](#wind-views) ·
[Logs](#logs) · [Screens](#the-screens) · [Anchor watch](#anchor-watch) · [Shallow alarm](#shallow-alarm) ·
[Reef alarm](#reef-alarm) · [Alerts](#alerts) · [Settings](#settings) · [What is shared](#what-the-displays-share) ·
[Messages](#messages-and-missing-data)

> **An extra, not a replacement.** Keep using the boat's own instruments and a proper lookout. The displays have **no
> sound**: every alarm is only visible on the screen.

## Moving around

| Do this | What happens |
|---|---|
| Swipe left or right | Next or previous screen. The dots at the bottom show where you are |
| Swipe up or down | Change colors: Normal, Day, Night. Not on the weather screens |
| Tap | Change a unit or view, or open a pop-up. See the numbered pictures below |
| Press and hold about 1 second | Make this the start screen, unless you hold a button that has its own use |

The numbers in the pictures mark what you can tap. All pictures with an orange **SIM** badge show simulated data.

## Units

Tap a value or its title to change its unit. The display remembers it, and changes it on every screen that shows the same
kind of value.

| Value | Units, in order | Where to tap |
|---|---|---|
| Wind speed | kts, km/h, mph, m/s | Title on Wind or Combo; Wind on Weather |
| Boat speed | kts, mph, km/h | Title on Speed; the speed on Combo or Position |
| Depth, anchor distances, waves, tides | m, ft | Title on Depth; the depth on Combo, Position or Anchor; anywhere on Sea state |
| Temperature | °C, °F | The large card on Weather; temperature or probes on Engine room. Engines is always °C |
| Rain | mm, in | Rain on Weather |
| Visibility | km, nm | Visibility on Weather |
| Position | 48° 28.779', then 48° 28' 46.7", then 48.47965° | The position |

Each display has its own units, so the helm can show feet while the saloon shows meters.

## Wind views

Tap the letters inside the ring on Wind or Combo to change the view.

| View | Large number | Ring |
|---|---|---|
| AWS | Apparent wind speed | Wind angle from the bow, with close-hauled sectors in red and green |
| TWS | True wind speed | The same ring, with the true wind as the main arrow |
| HDG | Apparent wind speed | Compass that turns with the boat, heading at the top |
| CMP | True wind speed | Compass with north at the top. Only on Wind |

Blue is apparent wind, yellow is true wind. If the boat doesn't send true wind, the display works it out from apparent
wind and speed through the water.

## Logs

Wind, Speed and Depth show a log along the bottom: a line with the last 15 minutes.

<img src="screens/depth-normal.png" width="300" alt="Depth screen with the log, the alarm line and shallow parts in red">

- **The newest value is on the left**, at the white dot. `15:00` on the right means 15 minutes ago.
- The small numbers are the highest and lowest value in the log. One point is saved every 10 seconds.
- **Tap `Log` or `15:00`** to hide or show the line. Each screen remembers its own choice.
- Wind logs the kind of wind shown: apparent or true.
- Speed shows no line while the boat has been still for the whole 15 minutes.
- Depth is drawn with more room for shallow water. The dashed line is the alarm depth, and parts below it are thick and
  red.
- A software update keeps the log. Switching the power off clears it.

Engine room shows 30 minutes instead. The [engine box](../engine-box) keeps that history, so it is complete even on a
display that was just switched on.

## The screens

A display shows the screens of its [roles](#settings): Navigate, Monitor and Weather.

### Wind and Combo

<img src="screens/taps-wind.png" width="300" alt="Wind screen with numbered tap areas"> <img src="screens/taps-combo.png" width="300" alt="Combo screen with numbered tap areas">

| Tap | Wind | Combo |
|---|---|---|
| 1 | Wind unit | Wind unit |
| 2 | Wind view | Wind view |
| 3 | Sail plan and reef alarm | Sail plan and reef alarm |
| 4 | Log on or off | Speed unit |
| 5 | | Depth unit |

### Depth and Position

<img src="screens/taps-depth.png" width="300" alt="Depth screen with numbered tap areas"> <img src="screens/taps-position.png" width="300" alt="Position screen with numbered tap areas">

| Tap | Depth | Position |
|---|---|---|
| 1 | Depth unit | Position format |
| 2 | Shallow alarm | Apparent or true wind |
| 3 | Log on or off | Speed unit |
| 4 | | Depth unit |

### Speed

Speed over ground from the GPS. Tap the title for the unit, or `Log` for the log. Under 1 knot the display checks whether
the boat has really moved, so a GPS that wanders at the dock shows 0. The number in the satellite is how many satellites
the GPS uses.

### Boat

Heading at the top, rate of turn (yaw) in the middle, and heel and pitch at the bottom. The heading is magnetic; the true
heading is shown small under the title. Nothing to tap.

### Auto

> **Simulated autopilot only.** The buttons work with the [boat emulator](../pi). They don't steer a real autopilot; the
> screen can only show its state.

<img src="screens/taps-auto.png" width="300" alt="Auto screen with numbered tap areas">

| | Do this | What happens |
|---|---|---|
| 1 | Tap the title in standby | Switch between wind angle (WIND) and heading (HDG) |
| 1 | Hold the title while engaged | Switch the pilot between WIND and HDG |
| 2 | Hold the wheel 1 second | Engage, or go to standby |
| 3 | Hold Tack 1 second | Tack. Only upwind, and only the way that goes through the wind |
| 4 | Tap -10, -1, +1 or +10 | Change the course or wind angle. Only while engaged |

### Engines and Engine room

- **Engines:** tap an engine for its temperatures, bilge and vibration. Tap **Back** to return.
- **Engine room:** tap the temperature or a probe for °C or °F. With more than one box, tap the title to switch.
- The engine icon on Engine room is green while the box reports, grey when it doesn't.

### Weather, Forecast and Sea state

| Screen | Tap | What happens |
|---|---|---|
| Weather | Place name | Search for another place |
| Weather | Large card, Wind, Rain or Visibility | Change its unit |
| Weather | Sun & Moon | Update now |
| Forecast | Anywhere | Update now |
| Sea state | Anywhere | Meters or feet |

Forecasts update every 10 minutes and need internet.

## Anchor watch

<img src="screens/taps-anchor.png" width="300" alt="Anchor screen with numbered tap areas"> <img src="screens/alarm-anchor.png" width="300" alt="Anchor alarm pop-up with radius, zoom and rode">

1. **Drop:** hold the **anchor icon (1)** for 1 second as the anchor goes down. The boat's GPS position becomes the
   anchor position.
2. **Set the circle:** tap **the plot (2)**, drag the slider to the alarm distance (10 to 150 m) and tap **OK**.
3. **Move the anchor to where it really is,** in the same pop-up:
   - **Rode:** set the length with -5 and +5. The anchor is placed that far ahead of the boat.
   - **Auto:** works out the position from how the boat swings. Available after 10 minutes at anchor.
4. **Raise:** hold the icon again. This also stops the watch.

Tap **the rode (3)** or **the depth (4)** for meters or feet. **Zoom** in the pop-up makes the circle larger.

| On the screen | Meaning |
|---|---|
| Dashed red circle | Alarm distance |
| Blue boat and line | The boat and its track |
| Yellow arrow | True wind |
| Teal arrow | Estimated current, shown when the current holds the boat |
| Scope | Rode divided by depth, rounded down |

**It alarms when** the boat is outside the circle for 5 seconds, or the GPS position has been gone for about 15 seconds. It
clears after 10 seconds back inside. **Silence** lasts 2 minutes.

Without an anchor down, the screen shows the track of the last 30 minutes and the circle is only a distance ring.

> Only displays with the **Monitor** role show the anchor alarm. Leave at least one switched on, and test it before you
> rely on it.

## Shallow alarm

<img src="screens/alarm-shallow.png" width="300" alt="Shallow alarm pop-up with a slider">

On Depth, tap the **bell**, drag the slider and tap **OK**. The range is 0.1 to 10 m; all the way to the left is off. The
bell is red when the alarm is on and grey when it is off.

The alarm opens the Depth screen with a red frame. It clears when the depth has been 0.3 m deeper than the limit for 10
seconds. **Silence** lasts 2 minutes.

- **Know what your depth is measured from.** The display uses depth below the keel if the boat sends it, otherwise depth
  below the transducer.
- **No depth data, no alarm.** The alarm can't warn you while the depth shows `--`.

## Reef alarm

<img src="screens/sail-plan.png" width="300" alt="Sail plan pop-up with six sail plans and reef alarm on or off">

The display can't see your sails. Tap the **sail icon** on Wind or Combo, choose what is up now and tap **OK**. The
fractions are how much of the genoa is out. It then tells you when the wind calls for less sail.

Default limits in knots of apparent wind:

| Reduce to | Upwind | Downwind |
|---|---|---|
| Reef 1, genoa 2/3 | 18 | 15 |
| Reef 2, genoa 1/2 | 25 | 20 |
| Reef 3, genoa 1/3 | 30 | 25 |
| Reef 3, genoa 1/5 | 35 | 30 |
| No main, genoa 1/10 | 40 | 35 |

The wind must stay above a limit for 30 seconds. One step behind gives an amber notice; two steps or more, or No main,
gives a red alarm. Tap **Done** when you have reefed, and the new sail plan is saved.

> **The limits are for a Lucia 40 catamaran.** For another boat, change `REEF_UP` and `REEF_DN` in `reef.ino` to the
> limits in its manual, or switch the reef alarm off.

## Alerts

Alerts from every source look the same and use the row at the bottom of the screen.

| Looks like | Meaning |
|---|---|
| Amber | Something to keep an eye on |
| Dashed amber | A forecast: it may become a problem |
| Half the screen in red, or a blinking red frame | Alarm. Act now |
| Red outline with a countdown | A silenced alarm. It comes back if the cause is still there |
| Green | Back to normal |

| Do this | What happens |
|---|---|
| Tap the row | Opens the screen the alert belongs to |
| Hold the row, or tap `+2` | List of all alerts, with the earlier ones below |
| Swipe the row sideways | Hides an amber alert for 10 minutes. An alarm can't be hidden |
| Tap Silence | Anchor and shallow: 2 minutes. Engine: 5 minutes. Reef: 10 minutes |
| Hold the screen | Silences an emergency, which fills the whole screen |

Engine and bilge alerts come from Signal K and need the [engine alerts plugin](../signalk-plugins).

> **Close the settings when you are done.** Alarms don't show on a display while one of its settings dialogs, such as Display
> setup or Change Wi-Fi, is open.

## Settings

Settings is always the last screen.

| Part | What it does |
|---|---|
| Change Wi-Fi | Choose a network and type its password |
| Change location | Search for the place used for weather, or pick a previous one |
| Slider on the right | Brightness |
| Display setup | Name, direction, roles and screens |
| Emulator | Simulated boat data from the [boat emulator](../pi) on the Raspberry Pi |

<img src="screens/setup.png" width="300" alt="Display setup with name, turn button, roles and screens">

- **Name:** for example Helm or Saloon. It is also the display's name on the network after a restart.
- **Turn:** rotates the picture 90° per tap, for a display mounted on its side. Tap **Keep** within 10 seconds, or it
  turns back.
- **Roles:** decide which screens are available.
- **Screens:** hide the ones you don't need on this display.

| Role | Screens |
|---|---|
| Navigate | Auto, Combo, Wind, Boat, Speed, Depth, Position |
| Monitor | Anchor, Engines, Engine room |
| Weather | Weather, Forecast, Sea state |

## What the displays share

| The same on all displays | Separate on each display |
|---|---|
| Anchor: dropped or raised, position, circle, rode | Units, colors and brightness |
| Shallow alarm: on or off, depth | Wind view, and log on or off |
| Sail plan, and reef alarm on or off | Name, roles, screens and start screen |
| Silence for the reef alarm | Silence for other alarms |

They must be on the same Wi-Fi network.

## Messages and missing data

| You see | Meaning |
|---|---|
| `--` | No value in the last few seconds. The display never keeps showing an old number |
| No instrument data | Nothing arrives from the boat. Check the Signal K server and the Wi-Fi |
| No depth data, No speed data | Only that value is missing |
| No data from the Pi | The connection to Signal K is lost. Engine alerts may be out of date |
| SIM | The numbers come from the emulator, not the boat |
| Dim boat drawing | Screensaver, after 5 minutes without data or touch. The first tap only wakes the display |

An alert wakes the display. The Anchor screen stays on while the anchor is down, Engines and Engine room stay on while an
engine runs, and the weather screens always stay on.

**Activity log:** for troubleshooting, open `http://` followed by the display's address in a browser on the same network.
The address is on the Settings screen. The log shows connections, updates and errors. Anyone on the network can read it,
and it can include the weather position, so look through it before you share it.
