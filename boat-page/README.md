# FairSeas boat page

A navigation and monitoring web page for a tablet, laptop or phone on board.

<img src="screens/sailing.png" width="800" alt="Boat page in the Sailing view: wind dial on the left, position, wind, speed and depth with logs on the right, engines and autopilot below">

All pictures here show example values and an invented position.

## The three views

Tap **Sailing**, **Motoring** or **Stationary** at the top. The bottom row stays the same.

| Motoring | Stationary |
|---|---|
| <img src="screens/motoring.png" width="400" alt="Motoring view with rpm, temperature and gear for both engines"> | <img src="screens/stationary.jpg" width="400" alt="Stationary view: anchor, alarm circle and boats close by on a sea chart, rode, alarm distance and scope on the right"> |
| Rpm, coolant temperature and gear for both engines | The [anchor watch](#stationary-the-anchor-watch) on a sea chart |

In the Sailing view, the blue arrow is the apparent wind and the yellow arrow is the true wind.

- **Logs:** the last 15 minutes, with the newest on the left.
- **Bottom row:** tap a tile for more about that engine, the engine room or the autopilot. Tap **Back** to return.
- **Top right:** GPS, Pi and Wind are green while data arrives. Tap **Alerts** for the list, **Night** for night colors and
  **ft** to change the depth unit.

## Stationary: the anchor watch

This view needs the [anchor alarm for the Pi](../pi/anchor-alarm). Without it the view says so, and the rest of the page works.
It has been tested with invented boats and positions, **not yet on a boat at anchor**.

| On a phone | A boat closing in |
|---|---|
| <img src="screens/stationary-phone.jpg" width="220" alt="The same view on a phone: chart above, anchor card below"> | <img src="screens/stationary-alarm.jpg" width="560" alt="Boat alarm: the boat on the chart, the alarm in the card and at the bottom, with Silence"> |

| Part | What it does |
|---|---|
| Swing, Boats, Bay | Zoom to the swing, the boats close by or the whole bay |
| Chart, Plain | Plain is the same picture without the chart. Without internet it switches to Plain by itself |
| Satellite | Opens Google Maps at the anchor, in a new tab |
| Rode out | **-5** and **+5**, then **Set**. Shows the new alarm distance before you set it |
| Alarm distance | Type it and press **Set** |
| Drop anchor here | Puts the mark at the bow |
| Hold to raise anchor | Hold for 2 seconds |
| Move the mark | Press the anchor on the chart, drag it and confirm |
| Boats close by | Nearest risk first, with **Ignore** and **Follow** |
| Changes | The last 8 changes, with where they came from |

### PIN

Without a PIN, anyone on the boat's Wi-Fi can change the anchor. To set or remove one, run this in the page's folder on the Pi:

```bash
node server.js set-pin
node server.js clear-pin
```

The PIN has 4 to 8 digits. The page asks for it at the first change and stays unlocked for 5 minutes after the last one.
**Silence never needs the PIN.**

## Alarms

<img src="screens/alarm.png" width="600" alt="Anchor alarm: red frame, distance from the anchor and a Silence button">

An anchor alarm opens the Stationary view by itself. Shallow water, engine and boat alarms show in the same red bar.

- **Sound:** tap **Sound off** to turn it on. After reloading the page, tap anywhere once so the browser allows it.
- **Silence** lasts 2 minutes. For the anchor and boats close by it also silences the displays and Signal K. For other alarms it
  counts only on this page.
- **Dismiss** ends a boat alarm. It comes back if that boat gets 10 m (33 ft) closer.
- Keep the page open and the tablet charging. A sleeping tablet gives no alarm.

## Set it up

It runs on the Raspberry Pi with Node.js, on port 3080. Live values come from Signal K, and history comes from InfluxDB
through the `influx` command.

1. Set `DISPLAYS` to the addresses of your displays. The page reads the shallow alarm limit from them.
2. Change the InfluxDB bucket name (`BUCKET` in `server.js`) to yours.
3. For the anchor watch, install the [anchor alarm](../pi/anchor-alarm/README.md#install) first.
4. Start `server.js`, or use `fairseas-bridge.service` to start it with the Pi. The
   service expects this folder at `/home/pi/fairseas-bridge`.
5. Open `http://<raspberry-pi>:3080/`.

| Variable | Default | |
|---|---|---|
| `PORT` | 3080 | Port of the page |
| `SK_PORT` | 3000 | Signal K |
| `ANCHOR_PORT` | 3013 | The anchor plugin |
| `INFLUX` | on | `off`: no history |
| `DISPLAYS` | example addresses | Empty: ask no displays |

## Safety

- **It can change only the anchor watch.** It sends nothing else to Signal K, and nothing to the boat network. It can't steer the autopilot.
- **No login, only the PIN.** Everyone on the Wi-Fi sees the page and the boat's position. Don't open it to the internet.
- **The chart loads from the internet** around your position, so its supplier can see roughly where you are. Choose **Plain**
  to avoid that. **Satellite** sends the position to Google.
- The chart is [Open Waters](https://openwaters.io) Seamap, drawn with [MapLibre](https://maplibre.org) (BSD license, in `www/lib`). It is not for navigation.
- It is a supplement. Navigate with the boat's primary instruments.
