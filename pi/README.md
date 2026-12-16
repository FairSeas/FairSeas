# Raspberry Pi extras

| Folder | Does |
|---|---|
| `emulator` | Simulates the boat's instruments and autopilot in Signal K, for testing without sailing |
| `grafana` | Builds dashboards from the InfluxDB history. Change the bucket name `FairSeas` to yours |
| `signalk-health` | Restarts Signal K if it stops answering for about three minutes |

Don't run the emulator while navigating: its values look like real ones.
