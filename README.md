# FairSeas

Homemade instruments for a cruising sailboat: touch displays, an engine-room sensor box, a GPS and compass box, and the
Signal K plugins and web pages that tie them together. Built with the help of Claude.

> **A supplement, not a replacement.** None of this is intended to replace the boat's primary instruments, and it is
> designed not to interfere with them: FairSeas listens to the boat's data and sends nothing back to its network. The
> primary instruments keep working just the same if every FairSeas device is switched off.
>
> What it adds is some redundancy, such as a second GPS and extra engine-room temperatures, a better view of what the boat
> and the weather are doing, and more fun sailing. If FairSeas and the primary instruments disagree, trust the primary
> instruments, your own eyes and good seamanship.

<img src="displays/screens/combo-normal.png" width="230" alt="Wind, speed and depth on a display"> <img src="displays/screens/anchor-day.png" width="230" alt="Anchor screen in day colors"> <img src="displays/screens/engines-normal.png" width="230" alt="Engines screen">

Simulated data. See every screen in the **[display guide](displays/GUIDE.md)**, or design your own with the
**[Marine Display Catalog](https://fairseas.github.io/marine-display-catalog/)**.

| Part | What it is | Folder |
|---|---|---|
| Displays | 4" touch displays (Guition ESP32-4848S040) | [displays](displays), [display guide](displays/GUIDE.md) |
| Engine box | Engine-room temperature, motion, vibration and temperature probes (ESP32) | [engine-box](engine-box) |
| GPS box | Second GPS with compass, heel and pitch (ESP8266), with satellites and calibration pages. A [low-power option at anchor](gps-box/README.md#low-power-at-anchor) | [gps-box](gps-box) |
| Weather station | Wind, rain and air pressure from an Ecowitt WS85. Keeps wind on the displays at anchor with the boat's instruments off | [signalk-plugins](signalk-plugins/README.md#weather-station) |
| Signal K plugins | Bring the boxes and the weather station into Signal K | [signalk-plugins](signalk-plugins) |
| Boat page | Navigation and monitoring page for a tablet or laptop on board | [boat-page](boat-page) |
| Raspberry Pi extras | Boat emulator, Grafana dashboards, Signal K health check | [pi](pi) |
| Weather app | Forecast, sea state and tides for phone and tablet. Runs in the browser, nothing to install: **[open the Weather app](https://fairseas.github.io/FairSeas/weather-app/)** | [weather-app](weather-app) |
| Track Viewer | Shows GPX tracks on a map, keeps a logbook and counts sea service days. Runs in the browser, nothing to install: **[open the Track Viewer](https://fairseas.github.io/FairSeas/track-viewer/)** | [track-viewer](track-viewer) |

## How it fits together

```
engine box ---+
GPS box ------+--> Signal K on a Raspberry Pi --> displays, boat page, Grafana
boat data ----+
```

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
licenses.
