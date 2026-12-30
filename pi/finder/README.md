# Finder: helps the displays and boxes find the Pi

Some routers and access points hold back messages that are meant for every device. After a restart, a display then stays on
"connecting" although the Wi-Fi is fine: it asks where the Pi is, and the question never arrives.

This small program on the Pi works around that. It writes to each of your devices directly, which such routers do let through.

**Do you need it?** Only if a display often stays on "connecting", or a box is silent, after a restart. Fixing or replacing the
router is the better cure.

## What it does

| When | It does |
|---|---|
| Every 30 seconds | Asks each device "are you there?". By answering, the device learns where the Pi is |
| A display is there but not connected to Signal K | Sends it the Pi's name every half second until it is connected |
| A device doesn't answer | After about 2 minutes, and then every 10 minutes, looks for it at every address of the network, in case the router gave it a new one |

It talks only to the devices in your list, on the boat's own network, apart from that search. It changes no settings on them, and
sends nothing to the NMEA 2000 network.

## Install

You need a Raspberry Pi with Python 3 and a fixed address for each device in your router. No extra packages.

1. Copy this folder to the Pi. In it, make your own settings file and fill in your devices:

   ```bash
   mkdir -p ~/fairseas-finder
   cp fairseas-finder.py ~/fairseas-finder/
   cp config.example.json ~/fairseas-finder/config.json
   nano ~/fairseas-finder/config.json
   ```

2. Start it, now and after every restart:

   ```bash
   sudo cp fairseas-finder.service /etc/systemd/system/
   sudo systemctl daemon-reload
   sudo systemctl enable --now fairseas-finder
   ```

The service file expects the user `pi`. Change the user and both paths in it if yours has another name.

## Settings

| Setting | Meaning |
|---|---|
| `interface` | The Pi's network connection: `wlan0` for Wi-Fi, `eth0` for a cable |
| `name`, `ip` | A name you choose, and the device's address |
| `display` | `true` for a display. Only displays get the Pi's name |
| `mac` | The device's hardware address, optional. Left out, it is learned the first time the Pi hears the device at that address |
| `everySeconds` | Time between the questions, 30 if left out |
| `searchSeconds` | Time between searches for a missing device, 600 if left out |
| `signalkPort` | 3000 if left out |
| `hostname` | The name the displays look for, without `.local`. The Pi's own name if left out |

The last four go beside `interface`, not in the device list. Restart it after a change:
`sudo systemctl restart fairseas-finder`.

**Replaced a device?** Change its `ip`. If you had filled in `mac`, change that too. If it was learned, give the new device
another `name`, or the old hardware address stays in use.

Keep your own `config.json` private if you fill in hardware addresses.

## See how it is doing

| To | Command |
|---|---|
| Follow what it does | `journalctl -u fairseas-finder -f` |
| See every device | `cat /run/fairseas-finder/state.json` |
| Stop it for good | `sudo systemctl disable --now fairseas-finder` |

`there` and `not there` in the log say whether a device answered.

## Tests

| Test | Command |
|---|---|
| The parts that need no network | `python3 -I unit.py` |
| Everything, on a separate network inside the Pi. Nothing goes out on the boat's Wi-Fi | `sudo bash test.sh` |
