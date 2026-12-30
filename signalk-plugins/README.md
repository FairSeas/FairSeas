# FairSeas Signal K plugins

| Plugin | Does |
|---|---|
| `fairseas-sensors` | Engine box readings into Signal K, including which engine each box belongs to |
| `fairseas-engine-alerts` | [Alerts](#engine-alerts) for temperatures, bilge water and vibration |
| `fairseas-gnss` | [Satellites page](../gps-box/README.md#satellites-page), heading, heel and pitch from the [GPS box](../gps-box), a warning when something disturbs the compass, and the anchor watch |
| `fairseas-ecowitt` | Wind, rain and air pressure from the [weather station](#weather-station) |

Each folder is a normal Signal K server plugin. They only read, and put what they find into Signal K. Nothing goes to the
boat's network or the engines.

## Install

For example `fairseas-sensors`, on a Raspberry Pi where Signal K keeps its settings in `~/.signalk`:

1. Copy the plugin's folder to `~/signalk-local/` on the Pi, and keep it there.
2. Run:

   ```bash
   cd ~/.signalk
   npm install ../signalk-local/fairseas-sensors
   sudo systemctl restart signalk
   ```

3. In Signal K, open **Server > Plugin Config**, switch the plugin on and fill in the addresses of your own devices.

The restart stops the data to the displays for a minute or so, and the anchor watch on the Pi with it. For true heading,
`fairseas-gnss` needs [one more package](../gps-box/README.md#connect-it-to-signal-k).

## Engine alerts

`fairseas-engine-alerts` compares the readings from the [engine box](../engine-box) with these limits. They were chosen for a
Volvo D1-30 with a 130S saildrive. For another engine, check its manual and change `TEMP` near the top of the plugin's
`index.js`.

| | Amber | Red alarm |
|---|---|---|
| Coolant | 90 °C | 95 °C |
| Exhaust | 70 °C | 85 °C, or 10 °C up in a minute from 50 °C |
| Saildrive | 65 °C | 80 °C |
| Alternator | 90 °C | 105 °C |
| Bilge water | 2 cm | 5 cm, or 2 cm and rising 1 cm in 10 minutes |
| Vibration, compared with normal | 2 times for 3 minutes | 4 times for 30 seconds, or a sudden jump to 4 times |
| Knocking | | Peaks 8 times the average |

- **Forecast** (dashed amber): a temperature that rises fast enough to reach the red limit within 15 minutes, or bilge water
  that starts to rise.
- **Two engines** are compared: amber when one is 8 °C warmer or vibrates twice as much as the other at about the same speed.
- **Learning normal vibration** takes 20 running hours, 15 minutes with the emulator. Sudden jumps and knocking are found
  without it.
- An alert goes down a level after 60 seconds below its limit. Coolant, exhaust and vibration are only judged while the
  engine runs.
- **Without rpm:** the engine box doesn't measure rpm, but it reports whether the engine runs. That is enough for the coolant,
  exhaust and knocking alerts. Vibration compared with normal, sudden jumps and the comparison of two engines need rpm from
  another source in Signal K.
- **Lost contact with the engine box:** if the box sends nothing for 45 seconds while the engine runs, an alert that is showing
  stays on and says "no contact". Without one, an amber "no contact" alert appears. It ends when the box is back, or after an
  hour. With the engine stopped there is no alert, so you can switch the box off.

## Weather station

An Ecowitt WS85 wind and rain sensor with a GW1200 gateway. The sensor is wireless and charges from its own small solar
panel, with a battery as backup. The gateway runs from USB power and also measures air pressure.

**A low-power option at anchor:** you can switch off the boat's wind instrument and still have wind on the displays. After
about a minute without the boat's own wind, the plugin sends the WS85's wind instead. It steps aside again when the boat's
wind returns. Together with the GPS box, this keeps position, wind and the anchor watch going; see
[low power at anchor](../gps-box/README.md#low-power-at-anchor).

| Setting | Use |
|---|---|
| Gateway IP address | The address of your GW1200 |
| WS85 mark points at | **bow**, with the mark on the sensor lined up with the bow. **north** is only for a boat lying still at a dock |
| Use the GPS box compass heading | Turn on once the GPS box is mounted and calibrated. At anchor with the instruments off, true wind direction needs this heading |
