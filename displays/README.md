# FairSeas displays

Firmware for the Guition ESP32-4848S040: ESP32-S3, 4" touch screen, 480x480.

**[Display guide](GUIDE.md):** every screen with pictures, units, wind views, logs, anchor watch, alarms and settings

**[LVGL or Arduino GFX: a benchmark](benchmark/README.md):** old drawing, new smooth drawing and LVGL compared: look, speed,
refresh rate and the mirror on a laptop

**[Anchor watch: a real night, and the calibration](anchor-watch/README.md):** a 30-second film, how the display finds the anchor,
and the test on 60 recorded stays

**Screens:** Auto, Combo, Wind, Speed, Depth, Position, Forecast, Weather, Sea state, Engine room, Anchor, Engines, Boat,
Notifications and Settings. Each display has one or more roles (Navigate, Weather, Monitor) that decide which screens it offers.

<img src="screens/wind-normal.png" width="230" alt="Wind screen, normal colors"> <img src="screens/depth-day.png" width="230" alt="Depth screen, day colors"> <img src="screens/anchor-night.png" width="230" alt="Anchor screen, night colors">

[See all screens in Normal, Day and Night colors](GUIDE.md#the-screens)

## Build

Open `fairseas-display/fairseas-display.ino` in the Arduino IDE.

| Setting | Value |
|---|---|
| Board | ESP32S3 Dev Module (ESP32 Arduino core 3.x) |
| Flash size | 16MB |
| Partition scheme | 16M Flash (3MB APP / 9.9MB FATFS) |
| PSRAM | OPI PSRAM |
| USB CDC On Boot | Disabled |

Libraries: GFX Library for Arduino 1.6.9, ArduinoJson 7.4.3, U8g2 2.36.19. LVGL is not needed: the benchmark chose
Arduino GFX with our own smooth drawing (`smooth.ino`).

### Fonts

`smooth_fonts.h` holds smooth (16-shade) versions of U8g2 fonts, made from these typefaces:

| Typeface | U8g2 fonts | Author | License |
|---|---|---|---|
| FreeUniversal | `fub*`, `fur*` | Stephen Wilson, after Sil-Sophia by SIL International | SIL Open Font License |
| Logisoso | `logisoso*` | Mathieu Gabiot | GPL v2 with font exception (listed as OFL on openfontlibrary.org) |
| Helvetica (X11) | `helv*` | Adobe Systems | X11 font license, see the U8g2 LICENSE file |

These fonts keep their own licenses; the MIT license of this project covers the code. Details:
[U8g2 font groups](https://github.com/olikraus/u8g2/wiki/fntgrp).

## First start

A new display has no Wi-Fi yet. On its Settings screen:

1. **Connect:** choose the Wi-Fi network (2.4 GHz only), then the address of your Signal K server.
2. **Display:** give it a name.
3. **Screens:** choose what this display shows.
4. **Units:** choose them once. All displays share them.
5. **Emulate > Weather place:** choose the place for the weather screens.

The Signal K server must allow reading without a login; see
[What Signal K needs](../pi/README.md#what-signal-k-needs). No Signal K? The displays also read NMEA 0183 over Wi-Fi: let your
gateway send it by UDP to port 1456.

## Protection

Our displays have been taken apart and their circuit boards coated with silicone conformal coating against salt and
moisture. [How to do it](../README.md#protected-against-salt-and-moisture).

## Tools (Windows PowerShell)

**[How to use them, and all the web commands](tools/README.md)**

| Script | Does |
|---|---|
| `tools/set-ota-password.ps1` | Sets or removes your own password on a display, over USB ([optional](tools/README.md#your-own-password-optional)) |
| `tools/update-all.ps1` | Updates all displays in `displays.txt` over Wi-Fi |
| `tools/get-screen.ps1` | Saves a picture of what a display shows |
| `tools/screen-mirror.ps1` | Shows a display live on the PC |
| `tools/make-splash.ps1` | Turns a 480x480 picture into a one-color start-up image (older; the displays now draw `logo_img.h`, made in [brand](../brand)) |
| `tools/nmea-emulator.ps1` | Sends simulated boat data for testing |
| `tools/sync-test.ps1` | Shows the settings the displays share with each other |

Keep the update password in a file outside this folder, so it is never uploaded. The scripts look for
`Documents\fairseas-ota-password.txt`.
