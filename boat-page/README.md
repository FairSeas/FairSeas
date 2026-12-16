# FairSeas boat page

A navigation and monitoring web page for a tablet or laptop on board.

<img src="screens/sailing.png" width="800" alt="Boat page in the Sailing view: wind dial on the left, position, wind, speed and depth with logs on the right, engines and autopilot below">

All pictures here show example values and an invented position.

## The three views

Tap **Sailing**, **Motoring** or **Stationary** at the top. The right side and the bottom row stay the same.

| Motoring | Stationary |
|---|---|
| <img src="screens/motoring.png" width="400" alt="Motoring view with rpm, temperature and gear for both engines"> | <img src="screens/stationary.png" width="400" alt="Stationary view with the anchor, alarm circle, boat track, rode and scope"> |
| Rpm, coolant temperature and gear for both engines | Anchor, alarm circle and the boat's track. Drop the anchor on a [display](../displays/GUIDE.md#anchor-watch) |

In the Sailing view, the blue arrow is the apparent wind and the yellow arrow is the true wind.

- **Logs:** the last 15 minutes, with the newest on the left.
- **Bottom row:** tap a tile for more about that engine, the engine room or the autopilot. Tap **Back** to return.
- **Top right:** GPS, Pi and Wind are green while data arrives. Tap **Alerts** for the list, **Night** for night colors and
  **ft** to change the depth unit.

## Alarms

<img src="screens/alarm.png" width="600" alt="Anchor alarm: red frame, distance from the anchor and a Silence button">

An anchor alarm opens the Stationary view by itself. Shallow water and engine alarms show in the same red bar.

- **Sound:** tap **Sound off** to turn it on. After reloading the page, tap anywhere once so the browser allows it.
- **Silence** lasts 2 minutes, and only on this page.
- Keep the page open and the tablet charging. A sleeping tablet gives no alarm.

## Set it up

It runs on the Raspberry Pi with Node.js, on port 3080. Live values come from Signal K, and history comes from InfluxDB
through the `influx` command.

1. Set `DISPLAYS` to the addresses of your displays. The page reads the shallow alarm limit from them.
2. Change the InfluxDB bucket name (`BUCKET` in `server.js`) to yours.
3. Start `server.js`, or use `fairseas-bridge.service` to start it with the Pi. The
   service expects this folder at `/home/pi/fairseas-bridge`.
4. Open `http://<raspberry-pi>:3080/`.

## Safety

- View only: it sends nothing to Signal K, the displays or the boat network. It can't steer the autopilot.
- It has no login, so keep it on the boat's own network and don't open it to the internet.
- It is a supplement. Navigate with the boat's primary instruments.
