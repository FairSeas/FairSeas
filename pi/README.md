# Raspberry Pi extras

| Folder | Does |
|---|---|
| [`emulator`](emulator/README.md) | Simulates the boat's instruments, engines and autopilot in Signal K, for testing without sailing |
| [`anchor-alarm`](anchor-alarm/README.md) | Anchor watch that goes on without Signal K, with a page and a warning for boats close by. Tested, not yet used on a boat at anchor |
| [`finder`](finder/README.md) | Helps the displays and boxes find the Pi again when the router holds messages back |
| [`grafana`](#grafana-dashboards) | Builds dashboards from the InfluxDB history |
| [`signalk-health`](#signal-k-health-check) | Restarts Signal K if it stops answering for about three minutes |

Don't run the emulator while navigating: its values look like real ones.

## What Signal K needs

Install [Signal K](https://signalk.org/) on the Pi first. Then, in its admin page:

1. **Reading without a login:** under **Security > Settings**, switch on **Allow Readonly Access**. The displays and the boat
   page have no login of their own.
2. **Data connections:** add the ones you use. All are UDP.

   | For | Type | Port |
   |---|---|---|
   | The boat's own data, from a gateway | NMEA 0183 | 10110, or the port your gateway uses |
   | [GPS box](../gps-box/README.md#connect-it-to-signal-k) | NMEA 0183 | 10112, or 10114 with the [anchor alarm service](anchor-alarm/README.md#install) |
   | [Emulator](emulator/README.md#install) | NMEA 0183 and Signal K | 10113 and 10111 |

3. **Plugins:** see [how to install them](../signalk-plugins/README.md#install).

Set up the gateway to pass data from the boat to the Wi-Fi only, so nothing goes back to the boat's network.

## Commands for the Pi

The Pi needs no screen or keyboard. Connect from a laptop with `ssh pi@boatpi.local` (use your own user and name), then:

| To | Command |
|---|---|
| See if everything runs | `systemctl status signalk fairseas-emulator fairseas-bridge signalk-health.timer` |
| Restart Signal K | `sudo systemctl restart signalk` |
| Follow the Signal K log | `journalctl -u signalk -f` |
| See if Signal K was restarted by the health check | `journalctl -t signalk-health` |
| Start the emulator | `sudo systemctl start fairseas-emulator` |
| Stop the emulator | `curl "http://localhost:3010/set?mode=off"`, then `sudo systemctl stop fairseas-emulator` |
| Follow the emulator log | `journalctl -u fairseas-emulator -f` |
| Restart the boat page | `sudo systemctl restart fairseas-bridge` |
| See if the anchor alarm runs | `systemctl status fairseas-anchord`, if you [installed it](anchor-alarm/README.md#install) |
| See if the finder runs | `systemctl status fairseas-finder`, if you [installed it](finder/README.md#install) |
| Free disk space | `df -h /` |
| Temperature | `vcgencmd measure_temp` |
| Restart the Pi | `sudo reboot` |
| Switch off safely | `sudo shutdown now`, then wait for the green light to stop before you cut the power |

Press Ctrl+C to leave a log. Restarting Signal K or the Pi stops the data to all displays for a minute or so, and the
anchor watch in the GPS plugin with it. Don't do it while you depend on them.

## Web addresses on the Pi

| Address | Gives |
|---|---|
| `http://boatpi.local:3000/` | Signal K admin page |
| `http://boatpi.local:3000/signalk/v1/api/vessels/self` | All current values as JSON. May need a login |
| `http://boatpi.local:3000/plugins/fairseas-engine-alerts/status` | Active engine alerts, and how much normal vibration is learned. Sign in to Signal K first |
| `http://boatpi.local:3000/plugins/fairseas-engine-alerts/relearn?engine=port` | **Forgets** the normal vibration of that engine (`port` or `starboard`) and learns it again. Add `&emu=1` for the emulator's engines |
| `http://boatpi.local:3010/status` | [Emulator](emulator/README.md#commands) |
| `http://boatpi.local:3011/` | [Satellites page](../gps-box/README.md#satellites-page). `/data` gives the same as JSON |
| `http://boatpi.local:3080/` | [Boat page](../boat-page) |
| `http://boatpi.local:3080/api/history?m=environment.wind.speedApparent&min=15` | Recent values of up to 12 Signal K paths, separated by commas, for up to 180 minutes |
| `http://boatpi.local:3080/api/track?min=120` | Where the boat has been, for up to 720 minutes |
| `http://boatpi.local:3080/api/displays` | Shallow alarm and anchor watch settings from the displays |

The boat page and its addresses have no login (only an optional PIN for changing the anchor) and show the boat's position. Keep them on the boat's own network.

## Ports between the devices

Everything must be on the same network. These help if you use a firewall, or if something doesn't arrive.

| Port | Used for |
|---|---|
| UDP 1456 | NMEA 0183 straight to the displays |
| UDP 1457 | Buttons on the Auto screen to the simulated autopilot |
| UDP 1458 | Settings the displays share, and the anchor watch between the displays and the Pi |
| UDP 1459 | Readings from the engine box |
| UDP 10112, 10114 | GPS box to the anchor alarm service, and from there to Signal K |
| UDP 10113 | The service's answer to the GPS box. On the Pi itself, the emulator's data |
| TCP 3012, 3013 | Anchor alarm service and plugin, on the Pi itself only |
| TCP 80 | Web pages of the displays and the GPS box |
| TCP 45000 | The weather station's gateway, read by its plugin |

UDP 1458 and 1459 are broadcasts. A guest network, or a router that keeps devices apart, stops them.

## Signal K health check

Every minute it asks Signal K for an answer. After three misses in a row it restarts Signal K and writes it in the log. It
leaves Signal K alone while it is stopped on purpose, and for the first 3 minutes after a start.

On the Pi, in the `signalk-health` folder:

```bash
sudo install -m 755 signalk-health.sh /usr/local/bin/
sudo cp signalk-health.service signalk-health.timer /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now signalk-health.timer
```

It expects the Signal K service to be called `signalk`.

## Grafana dashboards

Needs Grafana, and InfluxDB with the history from Signal K.

1. Change the bucket name `FairSeas` in `build-dashboards.js` to yours.
2. On the Pi, in the `grafana` folder, run `bash install.sh`. It makes the dashboards and restarts Grafana.
3. Run `bash test-queries.sh` to try every query. It prints `ok` or `ERROR` for each one.

To open it: `http://boatpi.local:3001/`, then **Dashboards**. Grafana normally uses port 3000, like Signal K. If both run on the same Pi,
set `http_port = 3001` in `/etc/grafana/grafana.ini` and restart Grafana.
