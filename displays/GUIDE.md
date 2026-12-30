# FairSeas display guide

Every screen, with how to move around, change units, read the logs and set the alarms. To build and install a display, see
the [displays page](README.md). To design your own screen, start from the
[Marine Display Catalog](https://fairseas.github.io/marine-display-catalog/).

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
| Swipe down | Change colors: Normal, Day, Night. Not on the weather screens |
| Swipe up | NOTIFICATIONS over the screen you are on. **Back** returns |
| Tap | Change a unit or view, or open a pop-up. See the numbered pictures below |
| Press and hold about 1 second | Brightness bar, and a button to make this the [start screen](#settings). Buttons with their own hold keep it |

The numbers in the pictures mark what you can tap. All pictures with an orange **SIM** badge show simulated data.

## Units

Tap a value or its title to change its unit. The display remembers it, and changes it on every screen that shows the same
kind of value.

| Value | Units, in order | Where to tap |
|---|---|---|
| Wind speed | kts, km/h, mph, m/s | Title on Wind or Combo; Wind on Weather |
| Boat speed | kts, mph, km/h, m/s | Title on Speed; the speed on Combo or Position |
| Depth, anchor distances, waves, tides | m, ft | Title on Depth; the depth on Combo, Position or Anchor; anywhere on Sea state |
| Temperature | °C, °F | The large card on Weather; temperature or probes on Engine room. Engines is always °C |
| Rain | mm, in | Rain on Weather |
| Visibility | km, nm, mi | Visibility on Weather |
| Position | 48° 28.779', then 48° 28' 46.7", then 48.47965° | The position |

All displays share the same units: change one, and the others follow. They need to be on the same Wi-Fi network and have this
version or newer.

You can also choose every unit in one place: [**Settings > Units**](#units-tab).

**Done choosing? Lock them.** In **Settings > Units**, set **Tap to switch units on screens** to **Off**, so a stray tap can't
turn meters into feet. This also holds the position format, and applies to all displays. Wind views, logs and alarm settings
still work by tapping, and you can still change units in Settings.

### How numbers are shown

Big numbers keep a decimal only where it helps: below 10 it tells you more, from 10 on it only takes room.

| Value | Shown as | Examples |
|---|---|---|
| Boat speed | One decimal below 10, whole from 10. Standing still is `0`, not `0.0` | `5.4` · `12` · `0` |
| Depth | One decimal below 10, whole from 10 (in m and in ft) | `6.6` · `10` · `31` |
| Wind speed | Whole numbers in kts, km/h and mph. In m/s one decimal below 10, whole from 10 | `13` · `6.7 m/s` · `12 m/s` |
| Angles, heading, heel, pitch, yaw | Whole degrees | `122°` · `29°` · `1°` · `0°/s` |
| Min and max on the logs | As the value they belong to | `6.6` / `4.4` |
| Depth trend | One decimal below 10 | `Getting shallower, 0.4 m/min` |
| Anchor: rode, alarm radius, distance | Whole m or ft | `30` · `40 m` |
| Anchor: scope | Rounded down, so it never shows more scope than there is | `4:1` |
| Anchor: current drift | One decimal, in the wind unit | `0.6 kts` |
| Position | Fixed width: latitude 2 digits, longitude 3, with leading zeros | `48° 28.779'` · `007° 05' 04.2"` · `48.47965°` |
| Engines: rpm | Rounded to 10 | `2030` |
| Engines: coolant | Whole degrees | `82°` |
| Engines: bilge | `dry` below 0.5 cm, then one decimal | `1.5 cm` |
| Engine room: temperature, humidity | Whole numbers; probes, ranges and changes one decimal | `20` · `45` · `19.6` |
| Weather: temperature, pressure | Whole numbers | `8°` · `1014 hPa` |
| Weather: rain | Whole mm, or inches with one decimal | `5` · `0.2 in` |
| Weather: visibility | One decimal below 10, whole from 10, `24+` (`13+` nm) when clear | `9.4` · `20` · `24+` |
| Waves | One decimal, in m or ft | `0.8` · `2.6` |
| Wave period | Whole seconds | `4 s` |
| Tide | Two decimals with a sign | `+0.49` · `-1.67` |
| Missing value | Dashes, never an old number | `--` |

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

<img src="screens/wind-aws-turn.gif" width="400" alt="Wind screen in the AWS view while the boat tacks: the arrows A and T move from the green sector, past the heading, to the red sector, and the N badge moves round the ring"> <img src="screens/wind-hdg-turn.gif" width="400" alt="Wind screen in the HDG view while the boat tacks back: the numbers and N, E, S and W turn round the ring, and the arrows A and T move past the heading">

*The boat tacks through the wind, in the AWS view and in the HDG view. Simulated, at four times the real speed.*

**The arrows** (from 2026.12.29d) point in from where the wind comes. The letter says which wind it is:

| Arrow | Wind | Large in |
|---|---|---|
| **A**, blue | Apparent | AWS and HDG |
| **T**, yellow (orange in Day colors) | True | TWS and CMP |

The other wind is the small arrow on the ring. CMP has only the large T.

**N, E, S and W** sit on the ring. N is always a badge, so you find north at a glance.

<img src="screens/wind-aws-day.png" width="300" alt="Wind screen in the AWS view, day colors: the wind angle from the bow, red and green sectors, the large blue arrow A at 30 degrees to starboard, the small arrow T at about 40 degrees and the N badge">

In the AWS and TWS views (on Wind and Combo):

- **The ring is the wind angle from the bow**: 0 at the top, 180 at the bottom, 30, 60 ... on each side.
- **Close-hauled sectors from 35° to 65°**: red to port, green to starboard. That suits a cruising catamaran; most
  single-hulled boats point higher. Up to 2026.12.27 they went from 20° to 60°.
- **The N badge** shows where north is. It turns with the boat's heading, and is left out while there is no heading.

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

Pick a screen to see how it looks and works.

| | | | |
|---|---|---|---|
| <a href="#wind"><img src="screens/wind-normal.png" width="170" alt=""></a><br>[Wind](#wind) | <a href="#combo"><img src="screens/combo-normal.png" width="170" alt=""></a><br>[Combo](#combo) | <a href="#speed"><img src="screens/speed-normal.png" width="170" alt=""></a><br>[Speed](#speed) | <a href="#depth"><img src="screens/depth-normal.png" width="170" alt=""></a><br>[Depth](#depth) |
| <a href="#position"><img src="screens/position-normal.png" width="170" alt=""></a><br>[Position](#position) | <a href="#boat"><img src="screens/boat-normal.png" width="170" alt=""></a><br>[Boat](#boat) | <a href="#auto"><img src="screens/auto-normal.png" width="170" alt=""></a><br>[Auto](#auto) | <a href="#anchor-watch"><img src="screens/anchor-normal.png" width="170" alt=""></a><br>[Anchor](#anchor-watch) |
| <a href="#engines"><img src="screens/engines-normal.png" width="170" alt=""></a><br>[Engines](#engines) | <a href="#engine-room"><img src="screens/engine-room-normal.png" width="170" alt=""></a><br>[Engine room](#engine-room) | <a href="#weather"><img src="screens/weather.png" width="170" alt=""></a><br>[Weather](#weather) | <a href="#forecast"><img src="screens/forecast.png" width="170" alt=""></a><br>[Forecast](#forecast) |
| <a href="#sea-state"><img src="screens/sea-state.png" width="170" alt=""></a><br>[Sea state](#sea-state) | <a href="#start-up-and-screensaver"><img src="screens/startup.png" width="170" alt=""></a><br>[Start-up](#start-up-and-screensaver) | <a href="#settings"><img src="screens/settings.png" width="170" alt=""></a><br>[Settings](#settings) | |

A display shows the screens of its [roles](#settings): Navigate, Monitor and Weather.

### Wind

| Normal | Day | Night |
|---|---|---|
| <img src="screens/wind-normal.png" width="240" alt="Wind screen, normal colors"> | <img src="screens/wind-day.png" width="240" alt="Wind screen, day colors"> | <img src="screens/wind-night.png" width="240" alt="Wind screen, night colors"> |

<img src="screens/taps-wind.png" width="300" alt="Wind screen with numbered tap areas">

| Tap | What it does |
|---|---|
| 1 | Changes the [wind unit](#units) |
| 2 | Changes the [wind view](#wind-views) |
| 3 | Opens the [sail plan and reef alarm](#reef-alarm) |
| 4 | Turns the [log](#logs) on or off |

### Combo

Wind, speed and depth together.

| Normal | Day | Night |
|---|---|---|
| <img src="screens/combo-normal.png" width="240" alt="Combo screen, normal colors"> | <img src="screens/combo-day.png" width="240" alt="Combo screen, day colors"> | <img src="screens/combo-night.png" width="240" alt="Combo screen, night colors"> |

<img src="screens/taps-combo.png" width="300" alt="Combo screen with numbered tap areas">

| Tap | What it does |
|---|---|
| 1 | Changes the [wind unit](#units) |
| 2 | Changes the [wind view](#wind-views) |
| 3 | Opens the [sail plan and reef alarm](#reef-alarm) |
| 4 | Changes the speed unit |
| 5 | Changes the depth unit |

### Speed

| Normal | Day | Night |
|---|---|---|
| <img src="screens/speed-normal.png" width="240" alt="Speed screen, normal colors"> | <img src="screens/speed-day.png" width="240" alt="Speed screen, day colors"> | <img src="screens/speed-night.png" width="240" alt="Speed screen, night colors"> |

Speed over ground from the GPS. Tap the title for the unit, or `Log` for the [log](#logs). Under 1 knot the display checks
whether the boat has really moved, so a GPS that wanders at the dock shows 0. The number in the satellite is how many
satellites the GPS uses.

### Depth

| Normal | Day | Night |
|---|---|---|
| <img src="screens/depth-normal.png" width="240" alt="Depth screen, normal colors"> | <img src="screens/depth-day.png" width="240" alt="Depth screen, day colors"> | <img src="screens/depth-night.png" width="240" alt="Depth screen, night colors"> |

<img src="screens/taps-depth.png" width="300" alt="Depth screen with numbered tap areas">

| Tap | What it does |
|---|---|
| 1 | Changes the [depth unit](#units) |
| 2 | Opens the [shallow alarm](#shallow-alarm) |
| 3 | Turns the [log](#logs) on or off |

### Position

| Normal | Day | Night |
|---|---|---|
| <img src="screens/position-normal.png" width="240" alt="Position screen, normal colors"> | <img src="screens/position-day.png" width="240" alt="Position screen, day colors"> | <img src="screens/position-night.png" width="240" alt="Position screen, night colors"> |

<img src="screens/taps-position.png" width="300" alt="Position screen with numbered tap areas">

| Tap | What it does |
|---|---|
| 1 | Changes the [position format](#units) |
| 2 | Switches between apparent and true wind |
| 3 | Changes the speed unit |
| 4 | Changes the depth unit |

### Boat

| Normal | Day | Night |
|---|---|---|
| <img src="screens/boat-normal.png" width="240" alt="Boat screen, normal colors"> | <img src="screens/boat-day.png" width="240" alt="Boat screen, day colors"> | <img src="screens/boat-night.png" width="240" alt="Boat screen, night colors"> |

Heading at the top, rate of turn (yaw) in the middle, and heel and pitch at the bottom. The large heading is **true**, as
on Wind, Combo, Auto and Anchor; the magnetic heading is shown small under the title ("Mag 205°"). True is magnetic
heading plus variation. While no variation is known, the screen shows magnetic and says "Magnetic" under the title.
Nothing to tap. The [GPS box](../gps-box) supplies the readings.

<img src="screens/boat-disturbed.png" width="300" alt="Boat screen with the word Disturbed under the title and an orange compass icon">

**The compass icon** (from 2026.12.29d) shows whether you can trust the heading:

| Icon | Meaning |
|---|---|
| Green | The heading is good |
| Orange, with "Disturbed" | Something magnetic is near the GPS box, or it needs a new [calibration](../gps-box/README.md#calibrate-the-compass). The heading may be wrong |
| Grey | No heading |

The warning needs the [fairseas-gnss plugin](../signalk-plugins/README.md) from 29 December 2026 or later.

### Auto

> **Simulated autopilot only.** The buttons work with the [boat emulator](../pi/emulator/README.md). They don't steer a real autopilot; the
> screen can only show its state.

| Normal | Day | Night |
|---|---|---|
| <img src="screens/auto-normal.png" width="240" alt="Auto screen, normal colors"> | <img src="screens/auto-day.png" width="240" alt="Auto screen, day colors"> | <img src="screens/auto-night.png" width="240" alt="Auto screen, night colors"> |

<img src="screens/taps-auto.png" width="300" alt="Auto screen with numbered tap areas">

| | Do this | What happens |
|---|---|---|
| 1 | Tap the title in standby | Switch between wind angle (WIND) and heading (HDG) |
| 1 | Hold the title while engaged | Switch the pilot between WIND and HDG |
| 2 | Hold the wheel 1 second | Engage, or go to standby |
| 3 | Hold Tack 1 second | Tack. Only upwind, and only the way that goes through the wind |
| 4 | Tap -10, -1, +1 or +10 | Change the course or wind angle. Only while engaged |

While the pilot steers, a white mark on the ring shows what it holds: a short line for a wind angle, a small triangle for a
heading. It is black in Day colors.

### Engines

| Normal | Day | Night |
|---|---|---|
| <img src="screens/engines-normal.png" width="240" alt="Engines screen, normal colors"> | <img src="screens/engines-day.png" width="240" alt="Engines screen, day colors"> | <img src="screens/engines-night.png" width="240" alt="Engines screen, night colors"> |

Tap an engine for its temperatures, bilge and vibration. Tap **Back** to return. Temperatures are always in °C. See
[Alerts](#alerts) for the engine and bilge alerts.

### Engine room

| Normal | Day | Night |
|---|---|---|
| <img src="screens/engine-room-normal.png" width="240" alt="Engine room screen, normal colors"> | <img src="screens/engine-room-day.png" width="240" alt="Engine room screen, day colors"> | <img src="screens/engine-room-night.png" width="240" alt="Engine room screen, night colors"> |

These pictures show real readings from the [engine box](../engine-box).

- Tap the temperature or a probe for °C or °F. With more than one box, tap the title to switch.
- The graph shows the last 30 minutes.
- The engine icon is green while the box reports, grey when it doesn't.

### Weather

The three weather screens have one set of colors. They update every 10 minutes and need internet.

<img src="screens/weather.png" width="300" alt="Weather screen">

| Tap | What happens |
|---|---|
| Place name | Search for another place |
| Large card, Wind, Rain or Visibility | Change its [unit](#units) |
| Sun & Moon | Update now |

### Forecast

<img src="screens/forecast.png" width="300" alt="Forecast screen">

The next 15 hours and the next 5 days. Tap anywhere to update now.

### Sea state

<img src="screens/sea-state.png" width="300" alt="Sea state screen">

Tap anywhere for meters or feet.

### Start-up and screensaver

| Start-up | Screensaver |
|---|---|
| <img src="screens/startup.png" width="240" alt="Start-up screen with the FairSeas logo"> | <img src="screens/screensaver.png" width="240" alt="Dim screensaver with the FairSeas logo"> |

Start-up shows the [FairSeas logo](../brand) in the display's colors: Day, Normal or Night, with the display's name
below. The screensaver shows it dim on black, or dark red in Night. To change the logo, see [brand](../brand).

The screensaver starts after 5 minutes without data or touch, or 2 minutes after a start if no data has come at all. The first tap only wakes the display, and an alert wakes it
too. The Anchor screen stays on while the anchor is down, Engines and Engine room stay on while an engine runs, and the
weather screens always stay on.

## Anchor watch

| Normal | Day | Night |
|---|---|---|
| <img src="screens/anchor-normal.png" width="240" alt="Anchor screen, normal colors"> | <img src="screens/anchor-day.png" width="240" alt="Anchor screen, day colors"> | <img src="screens/anchor-night.png" width="240" alt="Anchor screen, night colors"> |

<img src="screens/taps-anchor.png" width="300" alt="Anchor screen with numbered tap areas"> <img src="screens/anchor-down.png" width="300" alt="Anchor down pop-up with sliders for rode and zone, the scope and the depth, and the buttons Later and OK"> <img src="screens/alarm-anchor.png" width="300" alt="Anchor alarm pop-up with sliders for rode and zone, and the buttons Adjust anchor and Zoom view">

1. **Drop:** hold the **anchor icon (1)** for 1 second as the anchor goes down. The anchor is marked at the bow: the GPS
   position, moved forward by the distance from the GPS to the bow when the heading is known.
   **On version 2026.12.25f, wait a minute after the display has started or reconnected:** it can briefly show an old
   position as current. Later versions leave out old values when they connect.
2. **"Anchor down"** comes up at once, with the rode you used last time. Slide **Rode** to what is out from the bow to the
   anchor, bridle included. The **Zone** (the alarm distance) follows, and the scope and depth show below. Tap **OK**. With
   **Later** the watch runs with the alarm distance it had, and the rode stays unknown.
3. **The zone** is the rode plus 20%, and always at least 5 m more than the farthest the GPS can get from the anchor:

   farthest = √(rode² − (depth + bow height)²) + GPS to bow

   So 30 m of rode gives a zone of 36 m. The defaults are bow height 5 ft (1.5 m) and GPS to bow 6 ft (1.8 m). Depth is
   from the waterline; without a depth the longest reach is used. If the rode is shorter than the depth, the pop-up says so
   and doesn't save it. The [anchor alarm on the Pi](../pi/anchor-alarm/README.md) uses the same rule. Up to 2026.12.25f the zone was the
   farthest reach plus a margin of 15 ft (4.6 m).
4. **Change it later:** tap **the plot (2)**. Slide **Rode**, and the **Zone** follows. Or slide the
   zone yourself, 10 to 150 m, and tap **OK**. The rode never moves the anchor mark. [How the sliders work](#sliders).
5. **Adjust the anchor mark:** the display suggests a better spot in purple by itself, or tap **Adjust anchor** in the same
   pop-up when you like. Nothing moves until you tap **Move**. More [below](#adjust-anchor-location).
6. **Raise:** hold the icon again. This also stops the watch.

Tap **the rode (3)** or **the depth (4)** for meters or feet. **Zoom view** in the pop-up makes the circle larger.

| On the screen | Meaning |
|---|---|
| Dashed red circle | Alarm distance |
| Blue boat and line | The boat and its track |
| Thin, dim line | The track of the whole stay |
| Purple circle and anchor | Suggested new spot for the anchor mark |
| Yellow arrow, **T** | True wind |
| Small blue-green arrow, **C** | Estimated current, shown when the current holds the boat |
| Scope | Rode divided by (depth + bow height), rounded down |
| `+ 1.5 bow` under the depth | The bow height, which the scope counts too. In feet or meters |
| Other boats | Boats close by on AIS, when the Pi follows them: green at their place, yellow on the move, red coming closer, grey when no longer heard |

**It alarms when** the boat is outside the circle for 5 seconds, or the GPS position has been gone for about 15 seconds. It
clears after 10 seconds back inside. **Silence** lasts 2 minutes. On displays from 2026.12.20 it silences the other
displays and the Pi too.

Without an anchor down, the screen shows the track of the last 30 minutes and the circle is only a distance ring.

> Only displays with the **Monitor** role show the anchor alarm. Leave at least one switched on, and test it before you
> rely on it.

### Adjust anchor location

<a href="anchor-watch/README.md"><img src="anchor-watch/anchor-replay.gif" width="400" alt="A recorded night at anchor in 30 seconds: a new anchor location is suggested and accepted, and the drag alarm comes on when the anchor creeps"></a>

*A recorded night, played back on a display. [What happens in the film](anchor-watch/README.md#a-real-night-in-30-seconds).*

A boat at anchor swings along an arc with the anchor at its center. If the mark was set in the wrong place, the arc shows it.
The suggestion comes between 07:00 and 23:00, from an hour after the drop, and once for each anchoring.

- **Move** puts the mark at the new spot. **Keep** leaves it. One answer counts for all displays.
- **The mark never moves by itself.** Without an answer it stays where it is.
- **During a drag alarm** there is no suggestion and Move is blocked, so the watch can't follow a dragging anchor.
- **Before you tap Move,** make sure the anchor isn't dragging: a slow drag can look like a swing.
- At 22:00, "Anchor mark not checked" means the swing was too small or unclear. The drag alarm works as usual.

**Adjust anchor, when you want it** (from 2026.12.25f; it replaces the Auto button)

<img src="screens/adjust-anchor.png" width="300" alt="Anchor screen with a purple anchor and circle, the text Good fit, drag it, 23 m from the mark, and the buttons Move and Keep">

1. Tap the plot, then **Adjust anchor**. The display shows its best guess in purple after a second or so.
2. **Drag the purple anchor** if you know better.
3. Tap **Move** or **Keep**. After a minute without a touch it closes, and the mark stays.

| It says | Meaning |
|---|---|
| Good fit | The swing shows the anchor clearly |
| Best guess | Likely, but check it |
| Rough guess | Little to go on yet |
| Place it yourself | Not enough swing. Drag the anchor to where you dropped it |

Move is refused if the boat would be outside the new circle. The first minutes at anchor give a rough guess; it gets better as
the boat swings, and with a heading from a compass.

The suggestion that comes by itself was tuned on 60 recorded stays: about half got a suggestion, and most, not all, were better than the old mark. It has not been
tested on a boat at anchor yet, and neither has Adjust anchor. [How it works, and the calibration](anchor-watch/README.md).

> **Depth and scope:** the scope needs the depth from the waterline. If the boat only sends depth below the keel, the scope
> reads higher than it is.

### Boats close by

**Boats close by** need the [anchor alarm on the Pi](../pi/anchor-alarm/README.md), which follows the boats on AIS. It has
not been used on a boat at anchor yet; everything else on this page works without it. With it: when another boat comes
closer and will soon be within its limit, the display gives a red **OTHER BOAT** alarm with its distance, direction and
the minutes until it is here. While the boat is inside its limit, the alarm stays on, also when it moves away again; it
ends once the boat is outside its limit. **Silence** (2 minutes) or **Dismiss** (from 2026.12.20c): Dismiss ends that
alarm, and it comes back if the boat gets 10 m (33 ft) closer.

## Shallow alarm

<img src="screens/alarm-shallow.png" width="300" alt="Shallow alarm pop-up with the depth in the middle of a sideways slider">

On Depth, tap the **bell**, [slide](#sliders) to the depth you want and tap **OK**. The range is 0.1 to 10 m, and below that it
says **Off**. The
bell is red when the alarm is on and grey when it is off.

The alarm opens the Depth screen with a red frame. It clears when the depth has been 0.3 m deeper than the limit for 10
seconds. **Silence** lasts 2 minutes.

- **Know what your depth is measured from.** The display uses depth below the keel if the boat sends it, otherwise depth
  below the transducer. The scope on the Anchor screen needs the depth from the waterline. If your boat only sends depth
  below the keel, set the draft in Signal K (`design.draft`), or the scope shows `--`.
- **Depth lost during an alarm:** the alarm stays on with the last depth, `Depth lost, last 2.6 m`, until a deeper reading
  comes in. If another alarm opens at the same time, the depth stays in red beside it.
- **No depth data, no new alarm.** The alarm can't start while the depth shows `--`.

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
| Hold the row, or tap `+2` | NOTIFICATIONS: **Now** lists the active alerts, **Today** the last 120 notifications with their time |
| Swipe up, anywhere | NOTIFICATIONS, also when no alert is showing: **Now** if something is active, else **Today** |
| Swipe the row sideways | Hides an amber alert for 10 minutes. An alarm can't be hidden |
| Tap Silence | Anchor and shallow: 2 minutes. Engine: 5 minutes. Reef: 10 minutes |
| Hold the screen | Silences an emergency, which fills the whole screen |

Engine and bilge alerts come from Signal K and need the [engine alerts plugin](../signalk-plugins/README.md#engine-alerts).
That page has the limits.

Short confirmations, such as "Saved", show in a blue box in the same row when no alert is using it.

NOTIFICATIONS is also a screen of its own, just before Settings: swipe sideways to it like any other screen. It is always
there and is not in the list under **Settings > Screens**.

**Today** keeps every alert as it starts, gets worse, eases off or ends, and every confirmation. An alert that ends and
comes back within 2 minutes counts once. In Today, the **All** / **Alerts** button switches the confirmations on or off, and **Newer** and **Older**
page through the list. The same list is at `http://<display>/notifications` (login as for updates).

An alarm puts an open settings dialog aside, with what you typed, and brings it back when the alarm is over or silenced.

## Settings

Settings is always the last screen. The six tabs on the left stay in place, so everything is one tap away.

**New display?** Go through it in this order: **Connect** (Wi-Fi, then the Signal K address), **Display** (name), **Screens**,
**Units**, and **Weather place** on the Emulate tab.

| | | |
|---|---|---|
| <img src="screens/settings.png" width="230" alt="Display tab: name, brightness, colors, rotation, start screen and version"><br>[Display](#display-tab) | <img src="screens/settings-screens.png" width="230" alt="Screens tab: the screens in three groups, with the chosen ones marked"><br>[Screens](#screens-tab) | <img src="screens/settings-units.png" width="230" alt="Units tab: speed, depth, temperature, rain, visibility and position"><br>[Units](#units-tab) |
| <img src="screens/settings-alarms.png" width="230" alt="Alarms tab: depth, reef and anchor alarm"><br>[Alarms](#alarms-tab) | <img src="screens/settings-connect.png" width="230" alt="Connect tab: Wi-Fi and where the boat data comes from"><br>[Connect](#connect-tab) | <img src="screens/emulator.png" width="230" alt="Emulate tab: mode, wind, current, engines, fault and anchor"><br>[Emulate](#emulate-tab) |

### Display tab

- **Name:** for example Helm or Saloon. It is also the display's name on the network after a restart.
- **Brightness:** [slide](#sliders). It never goes below 5%, so you can always read the screen.
- **Colors:** Normal, Day or Night, the same as swiping down.
- **Rotation:** turns the picture 90° per tap, for a display mounted on its side. Tap **Keep** within 10 seconds, or it turns
  back.
- **Start screen:** the first screen after a start. Each tap picks the next one.
- **Version:** see [Which version it runs](#which-version-it-runs).

**Brightness from any screen:** press and hold about 1 second. The slider closes 4 seconds after your last touch.

<img src="screens/brightness.png" width="300" alt="Brightness slider over the Position screen, with a button for the start screen">

### Sliders

From 2026.12.25f, the zone, rode, shallow alarm and brightness use the same slider. The number stands in the middle and the scale
moves under your finger, like a tape: **slide left for more, right for less**. Lift and slide again to go further. From 2026.12.29b the scale moves more slowly, so it is
easier to stop at the number you want.

### Screens tab

Tap a screen to show or hide it on this display. **All** and **None** switch a whole group. **Some** lights up when only part
of a group is on. At least one screen always stays.

The groups are the display's roles. A role is on while any of its screens is on.

| Role | Screens |
|---|---|
| Navigate | Auto, Combo, Wind, Boat, Speed, Depth, Position |
| Monitor | Anchor, Engines, Engine room |
| Weather | Weather, Forecast, Sea state |

### Units tab

Changes the [units](#units) on all displays at once. **Speed** sets the wind and the boat speed together. If you gave them
different units by tapping on the screens, no choice is marked here.

**Tap to switch units on screens:** set it to **Off** when you are done choosing.

### Alarms tab

Shows the alarms in one place. The reef alarm is switched here. The depth alarm is set on the [Depth](#depth) screen and the
anchor alarm on the [Anchor](#anchor-watch) screen.

### Connect tab

- **Wi-Fi:** the network, with the display's address in green when it is connected. **Change** shows the networks nearby.
- **Data sources:** where the boat data comes from. The first one that is live is used: Signal K, then NMEA 0183 over UDP.
  **Change** sets the address of the Signal K server, or `off`.
- **Sensor boxes:** for example the [engine box](../engine-box). They need no setting: a box on the same network shows up by
  itself.
- **Password:** see [Password (optional)](#password-optional).

> **Network not in the list?** The display only finds 2.4 GHz networks. Phone hotspots often use 5 GHz: choose 2.4 GHz in the
> phone's hotspot settings.

### Emulate tab

Controls the [boat emulator](../pi/emulator/README.md) on the Raspberry Pi. The tab is grey when no emulator answers.

- **Wind:** extra wind on top of about 12 kts, and the direction it comes from.
- **Current:** the strongest current of the tide, and the direction it flows then. **now** shows the current at this moment.
  It eases to slack, then runs the other way, every 15 minutes.
- **Directions:** each tap turns them 30°. The arrows show which way the wind and the water move, with north up. The current
  arrow turns when the tide does.

**Weather place** at the bottom always works. It is the place for the weather, and where the emulated boat starts.

### Which version it runs

The version is a date, such as `2026.12.18`. You find it at the bottom of **Settings > Display**, at the top of the display's
[log page](tools/README.md#all-web-commands) and in the first line of the log after a start. Mention it when you report a
problem.

### Password (optional)

A display works without you setting any password. If you want more protection, set your own from a PC, once, with a USB
cable. The display's log then asks for it too. Pictures, remote control and updates from a PC always need a password.
[How to set it, log in and remove it](tools/README.md#your-own-password-optional).

## What the displays share

| The same on all displays | Separate on each display |
|---|---|
| Anchor: dropped or raised, position, circle, rode, and the answer to Adjust anchor location | Colors and brightness |
| Shallow alarm: on or off, depth | Wind view, and log on or off |
| Sail plan, and reef alarm on or off | Name, roles, screens and start screen |
| Silence for the reef alarm, the anchor alarm and the boat alarm | Silence for other alarms |
| Units, position format, and whether a tap changes them | |

They must be on the same Wi-Fi network. From 2026.12.27, the displays also send these messages through the
[anchor alarm on the Pi](../pi/anchor-alarm/README.md) when it runs, because some routers hold back messages meant for every device.

## Messages and missing data

| You see | Meaning |
|---|---|
| `--` | No value in the last few seconds. The display never keeps showing an old number |
| No instrument data | Nothing arrives from the boat. Check the Signal K server and the Wi-Fi |
| No depth data, No speed data | Only that value is missing |
| No data from the Pi | The connection to Signal K is lost. Engine alerts may be out of date |
| SIM | The numbers come from the emulator, not the boat |
| Dim FairSeas logo | [Screensaver](#start-up-and-screensaver). Tap to wake the display |

**Activity log:** for troubleshooting, open `http://` followed by the display's address in a browser on the same network.
The address is in **Settings > Connect**. The log shows connections, updates and errors. Anyone on the network can read it,
and it can include the weather position, so look through it before you share it.
