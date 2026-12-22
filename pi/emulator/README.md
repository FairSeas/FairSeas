# Boat emulator

Makes up a whole boat: wind, depth, speed, position, heading, two engines and an autopilot. Use it to test displays, alarms
and the anchor watch at home. It runs on the Raspberry Pi and puts its values into Signal K, so every display and page on
the network sees them.

> **Never run it while navigating.** Its values look like real ones. The displays show an orange **SIM** badge while it
> runs, but other Signal K apps may not. Switch it off when you finish.

The emulator has no login. Anyone on the boat's network can start it, so keep that network private.

<img src="../../displays/screens/emulator.png" width="300" alt="Emulate tab in a display's settings: mode, wind, current, engines, fault and anchor">

## Three ways to control it

| From | How |
|---|---|
| A display | **Settings > Emulate** |
| A browser | Open a command address, for example `http://boatpi.local:3010/set?mode=sail` |
| A command line | `curl "http://boatpi.local:3010/set?mode=sail"` |

`boatpi.local` stands for the name or address of your Pi. Keep the quotes: without them, `&` splits the command. In Windows
PowerShell, write `curl.exe` instead of `curl`.

## Commands

| Address | Does |
|---|---|
| `/status` | Shows the mode, the settings and the current values. Changes nothing |
| `/set?...` | Changes one or more settings, joined with `&` |
| `/restart` | Starts the same run again from the beginning |

All three answer with the status as JSON. Numbers outside the range are moved to the nearest limit, and unknown words are
ignored, so check the answer.

### Boat and weather

| Setting | Values | Meaning |
|---|---|---|
| `mode` | `off`, `sail`, `anchor` | A new mode starts a new run |
| `windBoost` | 0 to 20 | Extra knots on top of about 12 knots of true wind |
| `windDir` | 0 to 359 | Average true wind direction. Changes at once and ends a `veer` |
| `veer` | -180 to 180 | Turns the wind this many degrees over 2 minutes, from now. Negative turns it the other way |
| `current` | 0 to 9 | Tidal current in knots, at its peak |
| `currentDir` | 0 to 359 | The direction the current flows towards at first. If you switch the current on without it, the current runs across the wind |
| `tide` | `1` or `0` | `1`: the current starts at its peak, eases to slack, then runs the other way, and so on. `0`: steady at the peak. Normally `1` |
| `tideMin` | 1 to 400 | Minutes the tide runs each way. Normally 15, so a test shows a full turn. In real life it is often about 373 |
| `lat` and `lon` | degrees | Start position. Give both; used from the next run |

Before you change anything: `windBoost` 0, `windDir` 250, `current` 0 towards 160, `rode` 30, `chainOut` 0, engines `off`,
`rpm` 1800, `gear` `forward` and `faultEngine` `stbd`. After that it remembers your last settings.

### At anchor

| Setting | Values | Meaning |
|---|---|---|
| `rode` | 5 to 100 | Meters of chain and rope |
| `chainOut` | `1` or `0` | `1`: the chain is already out. `0`: it runs out over the first minute |
| `drag` | 0 to 100 | The anchor drags this many meters a minute, from now. `0` stops it |

### Engines

| Setting | Values | Meaning |
|---|---|---|
| `engines` | `off`, `port`, `stbd`, `both` | Which engines run. Needs mode `sail` or `anchor` |
| `rpm` | 800 to 3000 | Engine speed |
| `gear` | `forward`, `neutral` | |
| `faultEngine` | `port`, `stbd` | The engine that gets the fault |
| `fault` | see below | Starts a fault now. `none` clears it |

| Fault | What happens |
|---|---|
| `impeller` | No cooling water: the exhaust gets hot at about 12 °C a minute, the engine follows after 2 minutes |
| `overheat` | The engine slowly gets too hot |
| `alternator` | The alternator slowly gets too hot |
| `bilge` | Water rises 1 cm a minute. After `none`, it is pumped out at 2 cm a minute |
| `rope` | Sudden shaft vibration, as with a rope around the propeller |
| `misfire` | Vibration from one weak cylinder, growing over 2 minutes |
| `bearing` | High-frequency vibration, growing over 5 minutes |
| `knock` | Sharp vibration peaks |

## Recipes

| To test | Command after `http://boatpi.local:3010` |
|---|---|
| Sailing screens | `/set?mode=sail` |
| Reef alarm | `/set?mode=sail&windBoost=12` |
| Shallow alarm | `/set?mode=sail`, then wait: the depth drops to about 2.6 m for half a minute every 10 minutes. The first time is after about 5 minutes |
| Anchor watch | `/set?mode=anchor&chainOut=0`, then drop the anchor on the Anchor screen |
| Dragging anchor | `/set?drag=20` while the anchor watch is on |
| Wind shift at anchor | `/set?veer=90` |
| Tide turning at anchor | `/set?mode=anchor&current=3&currentDir=180&tideMin=5`: the boat swings round after about 2 to 3 minutes |
| Strong current under sail | `/set?mode=sail&current=8&tide=0`: compare speed through the water with speed over ground |
| Engine screens | `/set?mode=sail&engines=both&rpm=1800` |
| Engine alarm | `/set?faultEngine=port&fault=impeller` while the engines run |
| Back to the real boat | `/set?mode=off&engines=off&fault=none&windBoost=0&current=0` |

Alarms from the emulator look like real ones on the displays. Engine alarms need the
[engine alerts plugin](../../signalk-plugins/README.md#engine-alerts):

- Temperatures, `bilge` and `knock` need no preparation. For `rope`, let the engine run for a few minutes first.
- `misfire` and `bearing` grow slowly. The plugin finds them by comparing with normal, so let the engine run for 15 minutes at
  a steady speed before you start the fault.

## What it simulates

- **Sailing:** close-hauled, tacking every 4 minutes, with gusts. Boat speed follows the wind.
- **At anchor:** the boat swings with wind and current. When the tide turns, it takes a minute or two to swing round.
- **Tidal current:** builds, eases to slack and turns. For comparison: about 8 to 9 kts at Deception Pass and 5.5 kts in the Tacoma
  Narrows (Puget Sound), and often 3 kts in Elliott Cut on the Intracoastal Waterway.
- **Autopilot:** the display's Auto screen controls a simulated pilot. It never reaches a real autopilot.
- **Engines:** two engines with rpm, gear, temperatures, bilge water and vibration.

The settings are kept in `state.json`. If the Pi restarts in the middle of a run, the emulator carries on in the same mode
when its service starts.

## Install

1. In Signal K, under **Server > Data Connections**, add two inputs:

   | Input | Type | Port |
   |---|---|---|
   | `emulator` | NMEA 0183 over UDP | 10113 |
   | `signalk-udp` | Signal K over UDP | 10111 |

2. Copy this folder to `/home/pi/fairseas-emulator` on the Pi.
3. On the Pi, run `bash ~/fairseas-emulator/install.sh`. It needs Node.js, which Signal K already uses.
4. If real instruments are on at the same time, give the `emulator` source the highest priority in Signal K, or the values
   will jump between real and simulated.

The script also starts the emulator's service every time the Pi starts. To start it only when you need it:

```bash
sudo systemctl disable --now fairseas-emulator   # stop it, and don't start it with the Pi
sudo systemctl start fairseas-emulator           # start it for a test
```

When you finish, set the mode to `off` before you stop the service. Otherwise the next start continues the old run.

## If something looks wrong

| You see | Likely reason |
|---|---|
| No answer on port 3010 | The service is stopped: `systemctl status fairseas-emulator` |
| The status changes, but the displays don't | An input in Signal K is missing or has another port |
| Values jump back and forth | A real sensor sends the same value. Set the source priority, or switch the sensor off |
| An engine flashes "Off" | A real engine box is reporting that engine as stopped |

## Without a Raspberry Pi

[`nmea-emulator.ps1`](../../displays/tools/README.md#boat-data-from-the-pc) does the sailing, anchor and autopilot parts
from a Windows PC, straight to a display. It has no engines.
