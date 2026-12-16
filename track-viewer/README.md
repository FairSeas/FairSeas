# Track Viewer

See where you have sailed. Track Viewer opens the GPX track file from a plotter, tracker or phone, shows the tracks on a
map and turns them into a logbook. It also counts sea service days and fills in the US Coast Guard's Small Vessel Sea
Service Form (CG-719S).

**[Open Track Viewer](https://fairseas.github.io/FairSeas/track-viewer/)**

<img src="screens/map.png" width="800" alt="Map with an invented cruise in two colors, one per year, and totals below">

The pictures show an invented cruise and boat.

## Your tracks stay with you

Files are read in your browser and are not uploaded. The last file, your changes and the boat details are kept in this
browser only. Clearing the browser's site data deletes them, so use **Save logbook** to keep a copy.

## Getting started

1. Open Track Viewer and choose **Load GPX…**, or drop the file on the map. Large files can take a minute.
2. Filter by year or month, or use **Draw box** to see only the days in one area.
3. Tap a track, or a day in the list, to look closer.

## Logbook and sea service

<img src="screens/logbook.png" width="800" alt="Days with distance and hours, sea service per month, and boat details">

| Part | What you can do |
|---|---|
| Days | See distance, hours underway and average speed per day. **Edit** merges, splits or corrects days |
| Add day | Add a trip that was not recorded, by position, distance and hours |
| Boats | Add boats and choose which one each day belongs to |
| Sea service | Count the days with enough hours underway, per month and year |
| CG-719S | Make the Coast Guard form as a PDF for one boat |

| Save as | Use it for |
|---|---|
| Save logbook | Moving everything to another browser or device |
| Save GPX | The tracks shown now, in a zip file |
| Save CSV | The sea service table, for a spreadsheet |

## How it counts

- **Distance:** movements of 25 meters or more, so a GPS wandering at anchor adds nothing.
- **Underway:** time moving at 1 knot or more.
- **Sea service day:** 4 hours or more underway, unless you choose another limit.

## Before you send the form

- Check every number. **Estimate from tracks** gives estimates for distance offshore and boundary lines, not official
  figures.
- Sign it by hand. The form leaves the signatures blank, and the owner or master must sign too.
- A Social Security number goes only into the PDF. It is not stored in the browser or the logbook. Don't fill it in on a
  shared computer.
- The Coast Guard can change the form. Compare it with the current version on the Coast Guard's website.

> The map is for looking back at old trips. It is not for navigation.

## For developers

No build step: copy the folder to a web server, or open `index.html` from the folder.

| File | What it is |
|---|---|
| `index.html` | The whole app |
| `data/land.topo.js` | Land, islands and lakes from [Natural Earth](https://www.naturalearthdata.com/), public domain |
| `data/cg719s.js` | The blank form, a US government document |
| `lib/` | fflate, pdf-lib and topojson-client. [Licenses](lib/LICENSES.md) |
