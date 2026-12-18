# FairSeas logo

*Fair winds and following seas.* A sail running before the wind, the sea following, and the sun. One set of shapes in
three color sets, the same as the displays: **Day**, **Normal** and **Night**.

<img src="fairseas-logo-day.png" height="80" alt="FairSeas logo, Day colors"> <img src="icon-512-normal.png" height="80" alt="FairSeas mark, Normal colors"> <img src="icon-512-night.png" height="80" alt="FairSeas mark, Night colors">

## Colors

| | Background | Sails, sea and name | Sun |
|---|---|---|---|
| Day | `#ffffff` | `#0b1620` | `#d8321e` |
| Normal | `#0b1620` | `#f2f4f7` | `#e8473b` |
| Night | `#000000` | `#b3170f` | `#b3170f` |
| Screen saver | `#000000` | `#808a95` (Night: `#6a0c09`) | as the sails |

Day and Normal swap ink and background. Night is red only, to keep night vision. The screen saver is always on black.

## Files

| File | Use |
|---|---|
| `fairseas-logo-day.png`, `-normal.png`, `-night.png` | Mark and name side by side, transparent. Day on light pages, Normal on dark pages |
| `fairseas-mark-day.svg`, `-normal.svg`, `-night.svg` | The mark alone, as vector shapes, transparent |
| `icon-512-day.png`, `-normal.png`, `-night.png` | Square app icons, for example for Android |
| `github-avatar-460.png` | The picture for the FairSeas organization on GitHub |
| `favicon-64.png` | Browser tab icon |
| `display-startup-preview.png` | How the displays show it at start-up (Normal) |

The displays draw the logo from [`logo_img.h`](../displays/fairseas-display/logo_img.h): the mark and the name as one
small picture (about 9 KB), colored while drawing, so the font is not needed on the display.

## Font

The name is set in **Outfit**, weight 500, by the Outfit Project Authors, under the
[SIL Open Font License 1.1](fonts/OFL.txt). It is free to use in pages, apps and on the displays, and works the same
in the browser (Google Fonts or the file in [`fonts`](fonts)) and on Android.

## Making the files again

1. Run `tools\serve.ps1` (Windows PowerShell). It serves this folder on `http://localhost:8765/`.
2. Open that address in a browser and press **Make all files**.
3. The files land in `brand\out`, including `logo_img.h` for the displays. Stop the script afterwards.

The shapes and colors are at the top of [`tools/make-logo.html`](tools/make-logo.html).
