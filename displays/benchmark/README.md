# LVGL or Arduino GFX on a 4-inch ESP32 display: a benchmark

Three ways to draw the same two screens (BOAT and SPEED) on the same display, measured side by side in December 2026.
Arduino GFX is measured twice: as it is (the old drawing) and with our own smooth drawing added. The comparison with
LVGL is with the smooth version.

| | What it is |
|---|---|
| **Old drawing** | The current firmware: Arduino GFX shapes and U8g2 fonts, one color per pixel, whole screen redrawn each time |
| **New smooth drawing** | Our own code: shapes and letters get in-between shades on their edges, and only the parts of the screen that changed are redrawn |
| **LVGL 9.5** | The widely used graphics library, fed the same shapes, the same fonts and the same screen parts |

**Result:** the new smooth drawing looks as smooth as LVGL, without LVGL's seams, and is the fastest of the three.
Smooth edges do make the mirror pictures about twice as large. The smooth drawing is a **test build**: it is not in
the published firmware yet. [Why it turned out this way](#why), and [the limits of this test](#limits-of-this-test).

## How it was measured

- **Display:** Guition ESP32-4848S040 (ESP32-S3 at 240 MHz, 8 MB PSRAM, 480x480 RGB panel), turned 270 degrees.
  The panel itself refreshes about 28 times a second from its own memory, whatever the program does.
- **Same build for all three:** the version is chosen at run time, so the compiler, settings, screen and data are the same.
- **Made-up data:** a timing run of 200 redraws per case, the boat turning, heeling and pitching (moving), or holding
  steady (still). Live boat data is held back meanwhile. Each case ran 3 times, alternating between the versions;
  the rounds differed by 1 ms at most.
- **Normal running:** a demo mode feeds moving values while the program runs as usual (touch, Wi-Fi, Signal K,
  alarms), to count real redraws a second.
- **Mirror:** the screen mirror tool (`tools/screen-mirror.ps1`) and a browser on a Windows laptop over Wi-Fi, as it
  is normally used.

## Look

BOAT, normal colors:

![BOAT screen: old drawing, new smooth drawing and LVGL](boat-three.png)

SPEED, normal colors:

![SPEED screen: old drawing, new smooth drawing and LVGL](speed-three.png)

Enlarged 4 times. The old drawing has steps on every slanted edge and curve. LVGL fills shapes as triangles and
leaves faint lines where they meet, here across the hull:

![Boat hull enlarged: steps, smooth, and LVGL's seams](zoom-hull.png)

![Heel gauge enlarged](zoom-heel.png)

![Heading number enlarged](zoom-heading.png)

![Speed digits enlarged](zoom-digits.png)

The smooth letters are made from the same fonts as before, at the same positions and widths, so no screen layout
changed. The big speed digits are traced from the font's outline, which rounds their corners slightly.

Day and Night colors, smooth drawing:

![Smooth drawing in Day and Night colors](day-night.png)

Number of different colors in one picture (in-between shades on the edges make the difference):

| Screen | Old | Smooth | LVGL |
|---|---|---|---|
| BOAT, normal / day / night | 11 / 10 / 8 | 226 / 225 / 47 | 269 / 271 / 51 |
| SPEED, normal / day / night | 8 / 8 / 7 | 167 / 174 / 55 | 138 / 137 / 50 |

## Speed of drawing

Time for one redraw in milliseconds: drawing the picture, then copying the changed strips to the panel's memory.
Typical = half the redraws were faster; 95 % = 19 of 20 were faster.

| Screen and data | Old | Smooth | LVGL | Smooth, whole screen |
|---|---|---|---|---|
| BOAT, moving: typical | 129 | **119** | 155 | 142 |
| BOAT, moving: 95 % | 136 | **127** | 167 | 148 |
| BOAT, moving: slowest | 142 | **140** | 188 | 153 |
| BOAT, still: typical | 115 | **0** | **0** | 127 |
| SPEED, number changing: typical | 103 | **64** | 69 | 109 |
| SPEED, number changing: 95 % | 109 | **70** | 76 | 116 |
| SPEED, still: typical | 96 | **0** | **0** | 103 |

Of that, copying to the panel:

| Screen and data | Old | Smooth | LVGL |
|---|---|---|---|
| BOAT, moving | 57 | 57 | 56 |
| SPEED, number changing | 49 | 47 | 48 |
| Still | 42-43 | 0 | 0 |

- **Smooth edges alone cost time:** redrawing the whole screen, the smooth code is 10-17 % slower than the old one
  (last column). Redrawing only the parts that changed more than makes up for it.
- **LVGL is slower at drawing a lot at once** (BOAT moving). It does well on SPEED because it, too, redraws only
  the changed parts.
- **Still:** with nothing changed, the smooth code and LVGL do nothing at all; the old code redraws and compares
  the whole screen.
- **When BOAT moves, copying to the panel is now half the time.** That is the next thing worth making faster.

## Real redraws a second

With moving data, the program running normally:

| | Old | Smooth | LVGL | Smooth, whole screen |
|---|---|---|---|---|
| BOAT (asks for 10 a second while moving) | 7.1 | **8.2** | 6.3 | 6.5 |
| SPEED (2 a second by design) | 2.0 | 2.0 | 2.0 | 2.0 |
| SPEED: share of the time spent drawing | 21 % | **13 %** | 14 % | 22 % |
| BOAT, while the mirror is open | 5.4 | 5.4 | 4.1 | 4.6 |
| SPEED, while the mirror is open | 1.9 | 1.9 | 1.9 | 1.9 |

None of them reaches BOAT's 10 redraws a second: the display is busy about 90 % of the time on that screen.
Sending mirror pictures takes time from the drawing, so with the mirror open BOAT redraws less often.

## Mirror on a laptop

**Screen size:** the mirror page shows the 480x480 display as large as fits, up to 720 points across. Windows makes
a point larger when text scaling is on.

| Browser window | Mirror picture | Display pixel on the laptop |
|---|---|---|
| 1280 x 600 | 516 x 516 | 1.1x (1.3x at 125 % scaling) |
| 1366 x 657 (a 1366 x 768 laptop) | 566 x 566 | 1.2x (1.5x at 125 %) |
| 1920 x 969 (a full-HD laptop) | 720 x 720 | 1.5x (1.9x at 125 %) |

Each display pixel becomes a larger square on the laptop, so steps on edges show more there than on the display:

![Part of BOAT as the mirror shows it on a full-HD laptop: old and smooth drawing](mirror-laptop.png)

**Picture size and speed:** the display packs each picture by runs of equal pixels; the mirror tool turns it into
a PNG for the browser. Uncompressed, one picture is 450 KB.

| | Old | Smooth | LVGL |
|---|---|---|---|
| BOAT: packed on the display | 24 KB | 49 KB | 54 KB |
| BOAT: PNG in the browser | 12 KB | 21 KB | 21 KB |
| BOAT: time for one picture, typical | 241 ms | 308 ms | 377 ms |
| BOAT: pictures a second on the laptop | 1.54 | 1.50 | 1.41 |
| SPEED: packed on the display | 12 KB | 25 KB | 25 KB |
| SPEED: PNG in the browser | 8 KB | 13 KB | 12 KB |
| SPEED: time for one picture, typical | 189 ms | 175 ms | 186 ms |
| SPEED: pictures a second on the laptop | 1.96 | 1.76 | 1.86 |

The mirror page waits 0.3 s after each picture, so it shows at most about 2 pictures a second. Wi-Fi made single
pictures vary between about 0.1 and 0.6 s.

**Remote control:** a swipe in the mirror, until the laptop has a picture of the new screen (BOAT and SPEED, moving
data, 20 swipes each, none missed):

| | Old | Smooth | LVGL |
|---|---|---|---|
| Typical | 708 ms | 797 ms | 896 ms |
| 9 of 10 faster than | 798 ms | 901 ms | 1271 ms |

An earlier, shorter test with the boat lying still (8 swipes each) gave 621 / 506 / 580 ms, so treat these as rough:
they depend on Wi-Fi and on how busy the display is.

## Size of the program

| | Old | Smooth | Smooth + LVGL |
|---|---|---|---|
| Program (of 3 MB) | 1.65 MB | 1.83 MB | 2.13 MB |
| Free internal RAM, running | about 117 KB | about 108 KB | about 96 KB |

The smooth fonts take about 150 KB of the program. LVGL adds 0.3 MB and uses internal RAM that Wi-Fi also needs,
so it is not worth adding for these screens.

## Limits of this test

- **One display, one setup:** a single Guition 4-inch display, turned 270 degrees, with LVGL 9.5.0 and the ESP32
  Arduino core 3.3.12. Other boards, especially ones that are not turned or have faster memory, may come out
  differently.
- **Two screens:** BOAT and SPEED are gauges and big numbers. Screens made of buttons and lists, which LVGL is built
  for, were not tested.
- **LVGL was not tuned by an LVGL expert:** it used our fonts through a simple adapter and mostly default settings.
  A tuned setup would likely be faster.
- **We wrote the smooth drawing,** so we know it best, and it was made for exactly these screens.
- **Wi-Fi varies:** the mirror and swipe numbers depend on the network at the time, as the two swipe tests show.
- **A snapshot:** measured in December 2026 with a test build. Newer versions of either may change the result.

## Why

Measured = shown by the numbers above or the display's log. Likely and guess = our explanation, not proven.

**Why the smooth drawing is fastest**
- **Measured:** the speed comes from redrawing only what changed, not from the smooth drawing. Redrawing the whole
  screen, the smooth code is 10-17 % slower than the old one.
- **Measured:** the old code does a lot of work even when nothing changes. Each redraw paints the whole background,
  draws everything, then compares all 60 strips of the picture with what the panel shows: 96-115 ms for a screen that
  looks the same afterwards.
- **From the code:** the old code draws a thick line as a row of filled circles, one per pixel along the line, so
  most pixels are painted several times. The smooth code works out each pixel once.
- **Why smooth edges cost time:** an edge pixel has to be read, mixed with the new color and written back, instead
  of only written. The picture is kept in the external memory (PSRAM), where reads are slow.

**Why LVGL is slower when BOAT moves**
- **Likely:** LVGL is made for everything. Every line, triangle and letter becomes a separate drawing job with checks
  for clipping, see-through colors and layers. The smooth code is written for exactly these shapes and fills plain
  runs of pixels directly.
- **Likely, and partly our test's fault:** LVGL gets our fonts through a small adapter that unpacks every letter each
  time it is drawn. LVGL's own font format would probably be somewhat quicker, so its text times are a little
  pessimistic.
- **Likely:** LVGL drawing into a small buffer (20 rows) took about twice as long. It then draws the screen in bands,
  and each band works through every shape again.
- **Why LVGL's shapes show lines:** it fills a shape as triangles, and each triangle shades its own edges. Where two
  triangles meet, both edges are only partly covered, so a little background shows through. The smooth code works
  out how much of each pixel the whole shape covers, so there are no seams.

**Why BOAT never reaches 10 redraws a second**
- **Measured:** even the fastest version needs about 119 ms a redraw, more than the 100 ms that 10 a second allows.
  Copying to the panel alone takes 57 ms.
- **Likely:** this display is turned 270 degrees, so the copy reads the picture down columns instead of along rows,
  which is slow in this kind of memory. There is also a short pause after each strip, so the panel can keep reading
  its own memory without the picture jittering.

**Why mirror pictures are twice as large**
- **Certain:** the display packs a picture by runs of identical pixels. A smooth edge is a row of slightly different
  shades, and every shade starts a new run.

**Why the mirror slows the display**
- **Measured (display's log):** packing a picture takes about 27 ms and sending it about 140-275 ms. The main program
  waits during both: no drawing and no touch meanwhile.
- **Likely:** larger smooth pictures take longer to send, which is why BOAT's lead disappears with the mirror open.

**Why remote swipes came out slower**
- **Guess:** a swipe waits its turn in the same main program. With BOAT busy about 90 % of the time and larger mirror
  pictures being sent, it waits longer. With 20 swipes each over Wi-Fi, part of the difference may be chance: an
  earlier, shorter test went the other way.

**What could be improved next**
- The copy to the panel, now half of BOAT's time.
- Sending mirror pictures in the background, so the display keeps drawing meanwhile.
