# FairSeas Signal K plugins

| Plugin | Does |
|---|---|
| `fairseas-sensors` | Engine box readings into Signal K, including which engine each box belongs to |
| `fairseas-engine-alerts` | Alerts for temperatures, bilge water and vibration |
| `fairseas-gnss` | [Satellites page](../gps-box/README.md#satellites-page), heading, heel and pitch from the [GPS box](../gps-box), and the anchor watch |
| `fairseas-ecowitt` | Wind, rain and air pressure from the [weather station](#weather-station) |

Each folder is a normal Signal K server plugin. Set the addresses of your own devices in the plugin settings.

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
