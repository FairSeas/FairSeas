# Anchor alarm on the Raspberry Pi

The anchor watch as a program of its own on the Pi, with a page to set it up, and a warning when another boat comes too close.

> **Tested, but not yet used on a boat at anchor.** It passed its tests with simulated and recorded data. Test it at
> the dock first. It is an aid, not a replacement for an anchor watch by the crew.

<img src="pictures/page.jpg" width="700" alt="The anchor page: anchor down with 80 ft of rode, swing plot, boat measurements, alarm setup, checks and changes">

*Pictures from a test setup with an invented position and invented boats.*

## Which anchor watch do you need?

| | Where | Good for |
|---|---|---|
| On the display | Every display with the **Monitor** role | Always there. Works without the Pi's watch |
| Simple watch on the Pi | Built into the [`fairseas-gnss`](../../signalk-plugins) plugin, on by default | Nothing to set up. Stops when Signal K stops |
| **Anchor alarm service** | This folder | Goes on when Signal K stops, and after a crash or power cut. Adds the page and boats close by |

**Never run the last two together.** The displays keep their own check in all three cases.

## The parts

| File | Does |
|---|---|
| `fairseas-anchord.js` | The watch itself. A Node.js program without extra packages |
| `fairseas-anchord.service` | Starts it with the Pi, and again after a crash or a hang |
| `fairseas-anchor/` | Signal K plugin: the page, the alarm distance from the rode, chart apps and boats close by |
| `test/` | Tests that need no boat |

## The rules

| Rule | Value |
|---|---|
| Anchor alarm | Outside the alarm distance for 5 seconds |
| Clears | Back inside for 10 seconds |
| GPS lost | No position for 15 seconds |
| Silence | 2 minutes, from Signal K, the page or a display. A new alarm sounds at once |
| Boat closing | From the plugin. Held 3 minutes if the plugin stops, then "Not following other boats" |

**The anchor mark never moves by itself.** The service only watches. It changes the mark when someone drops, moves or raises the
anchor on a display, on the page or in a chart app. A better spot is suggested by the
[displays](../../displays/GUIDE.md#adjust-anchor-location), and counts only after a tap on **Move**.

### Alarm distance

```
height         = depth + bow height
farthest reach = √(rode² − height²) + GPS to bow
alarm distance = rode + 20%, but at least farthest reach + 5 m
```

The [displays](../../displays/GUIDE.md#anchor-watch) and the boat page use the same rule. So 30 m of rode gives 36 m.

| Case | What happens |
|---|---|
| No rode given | Fixed distance, 40 m |
| Rode changed later | New alarm distance, the mark stays |
| Distance set by hand | Kept until the next rode is set |
| No depth from the boat | Counts as 0, which gives the longest reach. Or type the depth |
| No heading | The mark is put at the GPS instead of the bow |

The distance is in whole meters, 10 to 150.

### After a restart

| Situation | What happens |
|---|---|
| Boat inside the circle | The watch goes on |
| Boat outside the circle | Alarm at the first position |
| Alarm was on | Sounds again at once, unless it was silenced |
| Saved anchor over 24 hours old and over 500 m away | Asks whether to raise it, no alarm |
| Saved file damaged | Uses the copy before it, else asks the displays |

## Install

You need [Signal K](../README.md#what-signal-k-needs) and a position, for example from the [GPS box](../../gps-box). Do this
with **no anchor down**.

1. **Switch off the simple watch.** In Signal K, open **Server > Plugin Config > FairSeas GNSS** and switch off **Anchor watch in
   this plugin**. An older copy of the plugin without that switch must be updated first.
2. **Move the GPS box input.** The service needs UDP port 10112 for itself and passes everything on to 10114. In Signal K,
   change that data connection from 10112 to **10114**.
3. **Give Signal K an input for the results:** a data connection of type Signal K, UDP, port **10111**. The emulator uses the same one.
4. **Install the service.** Copy this folder to the Pi, then in it:

   ```bash
   mkdir -p ~/fairseas-anchor
   cp fairseas-anchord.js ~/fairseas-anchor/
   echo '{}' > ~/fairseas-anchor/config.json
   sudo cp fairseas-anchord.service /etc/systemd/system/
   sudo systemctl daemon-reload
   sudo systemctl enable --now fairseas-anchord
   ```

   The service file expects the user `pi`. Change it if yours has another name.
5. **Install the plugin** `fairseas-anchor` like the [other plugins](../../signalk-plugins/README.md#install). Never install the
   Signal K Anchor Alarm plugin beside it: both answer to the same name. Then switch on **FairSeas Anchor** under
   **Server > Plugin Config**. Its settings file is `anchoralarm.json`.
6. **Fill in your boat** on the page, under **Webapps > FairSeas Anchor**: bow height, distance from the GPS to the bow, depth sounder,
   length and MMSI.
7. **Test it.** Drop the anchor on a display, set the alarm distance to 10 m and carry the GPS box more than 10 m away. The alarm
   must come within seconds, and clear when you are back.

**Updating the service:** do it with no anchor down. Copy the new `fairseas-anchord.js` over the old one in `~/fairseas-anchor`, then
`sudo systemctl restart fairseas-anchord`.

**Set the GPS box to send straight to the Pi.** The service tells the [ESP32 GPS box](../../gps-box/README.md#choose-where-to-send) that
its data arrives. Enter the Pi's address on the box's page and choose **Automatic**. Less gets lost than when it sends to
every device.

**Going back:** `sudo systemctl disable --now fairseas-anchord`, switch the plugin off, change the port back to 10112 and switch the simple
watch on again.

`config.json` changes ports and folders. The names and defaults are at the top of `fairseas-anchord.js`.

## The page

Anyone who may read Signal K can look. Changing the anchor needs a login with write access, and the setup needs an administrator.

| On a phone | During an alarm |
|---|---|
| <img src="pictures/phone.jpg" width="240" alt="The anchor page on a phone"> | <img src="pictures/alarm.jpg" width="440" alt="The anchor page with the alarm banner and Silence button"> |

| Card | Contents |
|---|---|
| Anchor | Drop, rode, depth, alarm distance, scope. **Hold to raise** for 2 seconds |
| Swing since the drop | Alarm circle, boat and track. **Show boats** zooms out to the boats close by |
| Boats close by | Nearest risk first, with the distance hull to hull. **Ignore** and **Follow** |
| Check before you sleep | Service, position, heading, saved, displays |
| Changes | The last 8 changes, with where they came from |

## Boats close by

The plugin follows the AIS boats that Signal K already has, within 1,000 ft (305 m) while the anchor is down.

<img src="pictures/boats.jpg" width="700" alt="The anchor page with a boat closing from the north: banner, boats on the plot, list with Ignore, and the Other boats setup">

| Message | When |
|---|---|
| **Boat closing** (alarm) | A boat that lay still comes closer, and will be nearer than its limit within the time to act |
| Boat close | First time a boat is inside its limit. Once per boat |
| Neighbor moving | A boat is outside the area it used so far |
| No AIS, Not following other boats | AIS or Signal K has gone quiet |

- **Limit:** 4 times your boat's length, hull to hull. A boat that already lies closer gets a smaller limit of its own.
- **A new boat** counts for the alarm only after it has lain still for 15 minutes.
- **The alarm stays on** while a boat is inside its limit. **Dismiss** ends it, and it comes back if that boat gets 10 m (33 ft) closer.
- **Boats without AIS are not seen.** Keep looking out.
- **Privacy:** messages never name the other boat, because AIS websites would show your position with it. While the anchor is
  down, the boats are recorded on the Pi without names, and deleted after 30 days.

## Chart apps

The plugin answers as `anchoralarm`, the name Freeboard looks for, at `POST /plugins/anchoralarm/…`:

| Command | Contents |
|---|---|
| `dropAnchor` | `radius`, `rodeLength`, `depth`, all optional |
| `setRodeLength` | `length`, and optional `depth` |
| `setRadius` | `radius`. Without it: boat distance now plus the margin from the setup (4.6 m) |
| `setManualAnchor` | `rodeLength`, optional `anchorDepth`. Places the mark ahead of the boat. Needs a heading |
| `setAnchorPosition` | `position` with `latitude` and `longitude` |
| `raiseAnchor`, `silence` | Nothing |

Lengths in meters. `PUT` on `navigation.anchor.position`, `.maxRadius` and `.rodeLength` works too.

## Commands on the Pi

| To | Command |
|---|---|
| See if it runs | `systemctl status fairseas-anchord` |
| Follow its log | `journalctl -u fairseas-anchord -f` |
| See everything the watch knows | `curl http://localhost:3012/state` |
| Silence for 2 minutes | `curl -X POST http://localhost:3012/silence` |

Port 3012 answers only on the Pi itself. The log and `/state` hold the anchor's position: remove it before you share them.

## When something stops

| Stops | What happens |
|---|---|
| Signal K | The watch and the displays go on. Signal K gets the state again when it is back |
| The alarm service | Signal K sounds an alarm if the anchor is down. The displays use their own check |
| The Pi or the Wi-Fi | The displays use their own check, as long as they still get a position |

## Tests

They use their own ports on `127.0.0.1` and never reach displays, Signal K or the boat's network. On a Pi or another Linux computer:

| Command | Tests |
|---|---|
| `node test/rules-test.js rules` | Alarms, Silence, restarts, damaged files, busy port |
| `node test/boats-test.js` | The rules for boats close by, on invented anchorages |

Nothing here is ever sent to the boat's NMEA 2000 network.
