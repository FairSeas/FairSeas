<picture>
  <source media="(prefers-color-scheme: dark)" srcset="brand/fairseas-logo-normal.png">
  <img src="brand/fairseas-logo-day.png" height="72" alt="FairSeas">
</picture>

*Fair winds and following seas.*

# FairSeas

The code and guides for the [FairSeas](https://github.com/FairSeas) instruments: touch displays, sensor boxes, Signal K
plugins and web pages for a cruising sailboat. New here? Start with the **[welcome page](https://github.com/FairSeas)**.

> **A supplement, not a replacement.** FairSeas is not intended to replace the boat's primary instruments, and is designed
> not to interfere with them. If they disagree, trust the primary instruments, your own eyes and good seamanship.

<a href="displays/anchor-watch/README.md"><img src="displays/anchor-watch/anchor-replay.gif" width="400" alt="A recorded night at anchor in 30 seconds on a FairSeas display, ending with the drag alarm"></a>

*A real night at anchor in 30 seconds, until the anchor drags. [The story and the calibration](displays/anchor-watch/README.md).*

See every screen in the **[display guide](displays/GUIDE.md)**, or design your own with the
**[Marine Display Catalog](https://fairseas.github.io/marine-display-catalog/)**.

| Part | What it is | Folder |
|---|---|---|
| Displays | 4" touch displays (Guition ESP32-4848S040) | [displays](displays), [display guide](displays/GUIDE.md), [anchor watch](displays/anchor-watch/README.md) |
| Engine box | Engine-room temperature, motion, vibration and temperature probes (ESP32) | [engine-box](engine-box) |
| GPS box | Second GPS with compass, heel and pitch, for an ESP32 or an ESP8266, with satellites and calibration pages. A [low-power option at anchor](gps-box/README.md#low-power-at-anchor) | [gps-box](gps-box) |
| Weather station | Wind, rain and air pressure from an Ecowitt WS85. Keeps wind on the displays at anchor with the boat's instruments off | [signalk-plugins](signalk-plugins/README.md#weather-station) |
| Signal K plugins | Bring the boxes and the weather station into Signal K | [signalk-plugins](signalk-plugins) |
| Anchor alarm on the Pi | A watch that goes on when Signal K stops, with a page and a warning for boats close by. Tested, not yet used on a boat at anchor | [pi/anchor-alarm](pi/anchor-alarm/README.md) |
| Raspberry Pi extras | [Boat emulator](pi/emulator/README.md), Grafana dashboards, Signal K health check | [pi](pi) |
| Boat page | Navigation and monitoring page for a tablet or laptop on board | [boat-page](boat-page) |
| Weather app | Forecast, sea state and tides for phone and tablet. Runs in the browser, nothing to install: **[open the Weather app](https://fairseas.github.io/FairSeas/weather-app/)** | [weather-app](weather-app) |
| Track Viewer | Shows GPX tracks on a map, keeps a logbook, counts sea service days and fills in the US Coast Guard's CG-719S form. Runs in the browser, nothing to install: **[open the Track Viewer](https://fairseas.github.io/FairSeas/track-viewer/)** | [track-viewer](track-viewer) |

## How it fits together

```
engine box ---+
GPS box ------+--> Signal K on a Raspberry Pi --> displays, boat page, Grafana
boat data ----+
```

## Where to start

You don't need all of it. One display and a source of boat data is enough.

1. **Raspberry Pi with Signal K:** [what it needs](pi/README.md#what-signal-k-needs).
2. **Boat data without a boat:** the [boat emulator](pi/emulator/README.md#install).
3. **A display:** [build it](displays/README.md#build) and go through its [first start](displays/README.md#first-start).
4. **More, if you like:** the [engine box](engine-box), the [GPS box](gps-box), the
   [weather station](signalk-plugins/README.md#weather-station) and their [plugins](signalk-plugins/README.md#install).

## Test and control from a laptop

| To | Use |
|---|---|
| Test without sailing: wind, anchor, engines, faults | [Boat emulator](pi/emulator/README.md) |
| See and control a display from a laptop | [Screen mirror](displays/tools/README.md#screen-mirror) |
| Save pictures of the screens | [Pictures of a screen](displays/tools/README.md#pictures-of-a-screen) |
| Update the displays over Wi-Fi | [Update](displays/tools/README.md#update-over-wi-fi) |
| Set up a display from the PC, or write your own script | [All web commands](displays/tools/README.md#all-web-commands) |
| Run the Raspberry Pi without a screen | [Commands for the Pi](pi/README.md#commands-for-the-pi) |
| Get readings from the GPS box | [For your own pages](gps-box/README.md#for-your-own-pages) |

## Protected against salt and moisture

Off-the-shelf boards are not made for life on a boat, so all the hardware here has been protected:

- **Displays:** taken apart, and the circuit boards coated with silicone conformal coating.
- **Engine box and GPS box:** the electronics coated the same way, and the boxes sealed with potting compound.

If you do the same:

- Install the firmware, join the Wi-Fi and test everything first. A potted box can't be opened again.
- Keep coating and potting compound off USB ports, plugs, buttons and the front of the screen.
- Leave sensors that need air or a free view open, such as the humidity and motion sensors.
- Use electronics-grade products. Some household silicones give off acid that corrodes circuit boards.

This helps against damp and salt air. It does not make anything waterproof.

## Safety

- FairSeas only reads from the boat. It sends nothing to the NMEA 2000 network.
- The autopilot buttons on the displays talk to the included simulator only, in a message format of their own. They do
  not steer a real autopilot.
- This is a hobby project with no warranty. Use the boat's primary instruments for navigation and engine monitoring.

## Before you use it

- Wi-Fi details are entered on each device and are not in the code.
- Network addresses such as `192.168.1.x` and the default place are examples. Change them to your own.

## License

[MIT](LICENSE). Use it, change it and share it; keep the copyright notice. Libraries you install separately have their own
licenses, and so do the fonts in the displays' `smooth_fonts.h` ([which ones](displays/README.md#fonts)) and the logo's
font, Outfit ([SIL Open Font License](brand/fonts/OFL.txt), see [brand](brand)).
