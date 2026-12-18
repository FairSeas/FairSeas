# Display tools and web commands

See a display on your laptop, control it, take pictures, update it and test it, without touching it.

- [Before you start](#before-you-start)
- [Screen mirror](#screen-mirror)
- [Pictures of a screen](#pictures-of-a-screen)
- [Update over Wi-Fi](#update-over-wi-fi)
- [Boat data from the PC](#boat-data-from-the-pc)
- [Test the shared settings](#test-the-shared-settings)
- [All web commands](#all-web-commands)

The scripts are for Windows PowerShell. The [web commands](#all-web-commands) work from any computer.

## Before you start

- The PC must be on the same network as the display.
- Most commands need a login: user `fairseas` and the display's update password.
- Save that password, and nothing else, in `Documents\fairseas-ota-password.txt`. The scripts read it and never show it.
  Use `-PasswordFile` if you keep it somewhere else.
- To give all displays the same password, connect each one by USB once and run `.\set-ota-password.ps1`.
- The addresses here are examples. Find a display's own address in your router, or open `http://<display>/info`.
- The connection is not encrypted. Use it on your own network only, and never open a display to the internet.

## Screen mirror

Shows a display live in the browser and lets you control it with the mouse.

```powershell
.\screen-mirror.ps1 -Display 192.168.1.50
```

Then open `http://localhost:8765/`. Press Ctrl+C in PowerShell to stop it.

| Mouse | On the display |
|---|---|
| Click | Tap |
| Drag | Swipe |
| Hold about 1 second | Press and hold |

- **It is real control.** A click does the same as a finger: it can silence an alarm or drop the anchor watch. Look before
  you click, and tell the people on board.
- For two displays, run it twice and give the second one `-Port 8766`.
- The password stays in the script. The browser never gets it.
- **No picture?** The display may be off, or the mirror may be [switched off](#see-and-control).

A picture usually takes less than a second. See the [benchmark](../benchmark/README.md) for measurements.

## Pictures of a screen

```powershell
.\get-screen.ps1 -Display 192.168.1.50 -Out wind.png              # what it shows now
.\get-screen.ps1 -Display 192.168.1.50 -Page 3 -Out wind.png      # change to Wind first
.\get-screen.ps1 -Display 192.168.1.50 -Extra "saver=1" -Out saver.png
```

`-Page` takes a [screen number](#screen-numbers), and the display stays on that screen. `-Extra` takes any option from the
[preview table](#previews). Pictures can show your position and Wi-Fi name, so look before you share them.

## Update over Wi-Fi

1. In Arduino IDE, choose **Sketch > Export Compiled Binary**.
2. Put the addresses of your displays in `displays.txt`, one on each line.
3. Run:

```powershell
.\update-all.ps1 -List                                            # what each display runs now
.\update-all.ps1 -Bin C:\path\fairseas-display.ino.bin            # update them all, one after the other
.\update-all.ps1 -Bin C:\path\fairseas-display.ino.bin -Displays 192.168.1.50
```

Try a new version on one display first. Each display restarts, so don't update while you depend on it or while the anchor
watch is on. Settings are kept.

From a Mac or Linux computer, curl does the same and asks for the password:

```bash
curl -u fairseas -F firmware=@fairseas-display.ino.bin http://192.168.1.50/update
```

## Boat data from the PC

`nmea-emulator.ps1` makes up a sailing or anchored boat, with a simulated autopilot. It needs no Raspberry Pi. For engines
and faults, use the [boat emulator on the Pi](../../pi/emulator/README.md).

> **Never run it while navigating.** Its values look like real ones, and the displays **don't** show the SIM badge for data
> from the PC.

```powershell
.\nmea-emulator.ps1 -Target 192.168.1.50                  # sailing, to one display
.\nmea-emulator.ps1 -Broadcast                            # to every display
.\nmea-emulator.ps1 -Target 192.168.1.50 -WindBoost 8     # more wind, for the reef alarm
.\nmea-emulator.ps1 -Target 192.168.1.50 -Anchor -Drag 20 # at anchor, dragging after 2 minutes
```

| Option | Does |
|---|---|
| `-Target`, `-Broadcast` | One display, or all of them |
| `-SignalK -SignalKHost <pi>` | Sends through Signal K on the Pi instead |
| `-WindBoost`, `-WindDir` | Extra knots of wind, and its average direction |
| `-Anchor`, `-Rode`, `-ChainOut` | At anchor, meters of rode, and chain already out |
| `-Drag`, `-DragAfter` | Meters a minute, and seconds before it starts |
| `-Shift`, `-ShiftAt`, `-ShiftSecs` | Wind shift in degrees, when it starts and how long it takes |
| `-Seconds` | Stops by itself after this time |

A display that gets its data from Signal K ignores data sent straight to it. Use `-SignalK` for that one.

## Test the shared settings

Displays share the sail plan, the alarm settings and more with each other. `sync-test.ps1` listens in, or acts as one more
display.

```powershell
.\sync-test.ps1 -Listen 60 -Broadcast 192.168.1.255       # show the messages for 60 seconds
.\sync-test.ps1 -Ask -Broadcast 192.168.1.255             # ask all displays for their settings
```

With `-Sail`, `-Reef`, `-Mute`, `-Alarm` or `-Shallow`, it **changes the settings on every display**, alarms included. Use
those only for testing.

## All web commands

Open them in a browser, or use curl. It asks for the password:

```bash
curl -u fairseas "http://192.168.1.50/notifications"
```

In Windows PowerShell, write `curl.exe` instead of `curl`.

### Read only

| Address | Login | Gives |
|---|---|---|
| `/info` | No | Name, version, data source, alarm settings, memory, restarts |
| `/` | No | The display's log, live |
| `/log` | No | The same log as plain text |
| `/notifications` | Yes | Alerts now and today, as JSON |

The log includes the Wi-Fi name and the place you chose, and anyone on the network can read it. Remove them before you
share a log.

### See and control

| Address | Does |
|---|---|
| `/screen` | The picture as a BMP file. `?z=1` gives the compact format the scripts use |
| `/screen?page=3` | Changes to that screen first, and stays there |
| `/screen?on=0`, `?on=1` | Switches pictures and remote touch off or on. The choice is kept |
| `/touch?x=240&y=240` | Taps at that point. The screen is 480 by 480, from the top left |
| `/touch?x=400&y=240&x2=80&y2=240&ms=300` | Swipes from one point to the other |
| `/touch?x=240&y=240&ms=1000` | Presses and holds |

### Previews

Add one of these to `/screen`. It shows in that one picture, and the display then goes back.

| Option | Shows |
|---|---|
| `saver=1` | Screen saver |
| `splash=1` | Start-up screen |
| `dispsetup=1` | Display setup |
| `emu=1` | Emulator page |
| `kb=1`, `kb=2` | Keyboard for a place, or for the display's name |
| `loclist=1` | Previous locations |
| `reefpop=1` | Sail plan |
| `hdg=0`, `1`, `2` | The different heading views |

### Set up

`/setup` changes settings and keeps them. Join several with `&`. The answer is the same as `/info`.

| Setting | Example | Does |
|---|---|---|
| `name` | `name=Helm` | Display name, up to 20 characters. The network name follows after a restart |
| `role` | `role=navigate,weather` | `navigate`, `weather`, `monitor` or `all` |
| `screens` | `screens=1,3,5` | Shows only these [screens](#screen-numbers), or `all` |
| `start` | `start=3` | First screen after a start |
| `rot` | `rot=90` | Turns the picture: 0, 90, 180 or 270 |
| `signalk` | `signalk=boatpi.local` | Address of the Signal K server, or `off` |
| `anchor` | `anchor=drop` | `drop` starts the anchor watch here, **`up` ends it**, `auto` finds the center from the track |
| `aradius` | `aradius=40` | Alarm circle, 10 to 150 m |
| `rode` | `rode=30` | Puts the anchor this many meters ahead of the boat |
| `azoom` | `azoom=1` | Zooms the anchor plot in. `0` zooms out |

### Update and tests

| Address | Does |
|---|---|
| `/update` | Page for uploading new firmware |
| `/gfx?theme=1` | Colors until the next change: 0 Normal, 1 Day, 2 Night |
| `/gfx?page=5` | Changes screen |
| `/gfx` | Drawing times and free memory |
| `/gfx?demo=1` | Made-up moving values, for measuring. `demo=0` ends it |
| `/bench?page=4&n=50` | Draws a screen 50 times with made-up values and gives the times. The display waits meanwhile |
| `/shot?page=3` | Old and new drawing of the same moment, in the compact format |
| `/resync?mode=2` | Restarts the panel if the picture has shifted sideways |

Use `demo`, `bench` and `shot` for testing only, not while you depend on the display.

### Screen numbers

| | | | |
|---|---|---|---|
| 1 Auto | 2 Combo | 3 Wind | 4 Speed |
| 5 Depth | 6 Position | 7 Forecast | 8 Weather |
| 9 Sea state | 10 Engine room | 11 Anchor | 12 Engines |
| 13 Boat | 14 Settings | 15 Notifications | |

Settings and Notifications are always there, so `screens` only takes 1 to 13.

### Over USB

Send `otapw:<new password>` (8 to 64 characters) at 115200 baud to change the update password. The display restarts.

## Other files

| File | Is for |
|---|---|
| `fairseas-rle.ps1` | Reads the compact picture format, for the other scripts |
| `make-splash.ps1` | Older tool for a one-color start-up picture. The logo is now made in [brand](../../brand) |
