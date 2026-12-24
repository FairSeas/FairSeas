# Track Viewer

See where you have sailed. Track Viewer opens the GPX track file from a plotter, tracker or phone, shows every trip on a
detailed map and turns the tracks into a logbook. It also counts sea service days and [fills in the US Coast
Guard's CG-719S](#sea-service-and-cg-719s), the Small Vessel Sea Service Form.

**[Open Track Viewer](https://fairseas.github.io/FairSeas/track-viewer/)**: it runs in the browser, nothing to install.

<img src="screens/map.png" width="800" alt="Detailed map with six trips, a green dot at each start and a red square at each end, and totals below">

The pictures show an invented cruise and boat.

**On this page:** [Getting started](#getting-started) · [Map](#map) · [Trips](#trips) · [Logbook](#logbook) ·
[Days recorded twice](#days-recorded-twice) · [Sea service and CG-719S](#sea-service-and-cg-719s) ·
[Saving](#saving) · [How it counts](#how-it-counts) · [If something looks wrong](#if-something-looks-wrong)

## Your tracks stay with you

- Files are read in your browser and are not uploaded.
- The last file, your changes and the boat details are kept in this browser only. Clearing the browser's site data deletes
  them, so use **Save logbook** to keep a copy.
- The detailed maps come from the map providers' servers. They can see which area you look at, but never your tracks.
  Choose **Simple (offline)** to load no maps.

## Getting started

1. Export your tracks as a GPX file from your plotter or navigation app.
2. Open Track Viewer and choose **Load GPX…**, or drop the file on the map. Large files can take a minute.
3. Filter by year, month or boat. **Draw box** or **Use view** shows only the days in one area.
4. If the day list says some days were [recorded twice](#days-recorded-twice), decide those first.
5. Choose **Save logbook** to keep a copy of everything.

Next time, **Open last** at the top brings back the same file with your changes.

## Map

Drag to move, and scroll or pinch to zoom. The ⤢ button fits all tracks. Choose the map at the top right:

| Map | Good for |
|---|---|
| Map + sea marks | Rivers, canals, harbors, towns, buoys and lights. Sea marks appear when you zoom in |
| Satellite | Coast and anchorages, to about 10 meters detail. Too coarse for single docks |
| US waters (NOAA) | Depths, buoys, bridges and the Intracoastal Waterway in the US. See [US waters](#us-waters) |
| Sea depth (Europe) | The shape of the sea floor, without depth numbers |
| Simple (offline) | Working without internet |

Without internet the viewer shows the simple map by itself.

### US waters

<img src="screens/us-waters.png" width="800" alt="The waterway near Stuart, Florida: blue depth colors, depth numbers, numbered red and green markers, and an invented trip">

This map draws the official NOAA chart data in a simple style. Depths and bridge heights are in feet. It shows more as you zoom in:

| Zoom | You see |
|---|---|
| Far out | Coast and depth colors |
| A stretch of coast | Towns and the marked waterway route |
| A few miles | Red and green markers, depth lines, and bridge heights. **Opens** marks an opening bridge |
| One inlet or harbor | Marker numbers, lights, single depths, dredged channels and place names |
| Close in | Bridge names, light signals and charted anchorages |

- **Depth** is measured from NOAA's chart level, about the average low tide. **Bridge heights** are rounded down, and
  opening bridges show the height when closed.
- **Depth not detailed** means that the chart gives only a wide range there, such as 0–18 ft. Zoom in for more.
- **Only red and green markers and lights are drawn.** Wrecks, rocks, warning areas and other marks are left out.
- **Outside the US**, zoomed far out, and on rivers NOAA does not chart, such as the Illinois River, you see the normal map.
- Areas you have looked at are kept in this browser for up to 30 days, so they open faster next time.

> The map is for looking back at old trips. It is not for navigation.

## Trips

<img src="screens/trip.png" width="800" alt="One trip highlighted with Start and End, the other trips faded, and its name, times, distance and speed below the map">

- **Green dot:** the trip starts. **Red square:** it ends. Black arrows show the direction.
- **Tap a track** to highlight that trip. The bar below the map shows its name, times, distance, hours and speed.
- **‹ and ›** go to the previous and next trip, and **All trips** shows them all again.
- **Zoomed far out**, the dots and squares of short trips are hidden. Zoom in to see them.
- **Year colors:** each year has its own color. Neighboring trips have a lighter and a darker shade.

A trip ends where the boat stopped for 2 hours or more, so it can run past midnight. The logbook counts by calendar day,
so trip and day numbers can differ.

Trip names come from the GPX file. A trip without a name shows its date.

### Anchor watches and night stops

| Zoomed out | Zoomed in | Meaning |
|---|---|---|
| Dark blue dot | Anchor | Anchor watch: the recorder kept running while the boat lay in one spot |
| Turquoise dot | Moon | Night stop: the boat lay still overnight, without an anchor watch |

Tap an anchor or a moon to see when the stay started and ended. Stays close together share one marker, so zoom in to
separate them.

In the logbook, only days without sailing (less than 1 NM) are labeled **Anchor watch**. If you sailed and anchored on the
same day, tap the track icon: the day window shows the times of the anchor watch.

The viewer goes by the positions only, so a night on a berth or a mooring with the recorder running also counts as an
anchor watch.

## Logbook

<img src="screens/logbook.png" width="800" alt="Days with distance and hours, one day recorded twice, sea service per month, and boat details">

| To | Do this |
|---|---|
| See one day on a map | Tap the track icon beside the day |
| Correct a day's distance or hours, or add a note | Tap ✎ beside the day |
| Join days, for example an overnight passage | **Edit**, tap the days, **Merge** |
| Cut one day in two | **Edit**, tap the day, **Split…** |
| Set the boat for some days | **Edit**, tap the days, choose the boat |
| Set the boat for all days shown | Filter first, then use **Tag all days shown as** |
| Leave a day out of the totals | Set its boat to **No boat** |
| Add a trip that was not recorded | **+ Add day**, with positions, distance and hours |
| Take back a change | **Edit**, **Undo** |

## Days recorded twice

If two devices recorded the same sail, for example a phone and a tablet, its hours and distance would count double. These
days are purple in the list and have a purple band on the map.

<img src="screens/compare.png" width="720" alt="One day with two recordings on top of each other, blue and orange, and a button for each to leave it out">

1. Choose **Show only these** above the list.
2. Choose **Compare on map** to see both tracks, blue and orange, on top of each other.
3. Choose **Don't count** beside the recording to leave out. The suggested one is an
   anchor watch, if only one of them is, or else the shorter one.

| Button | What it does |
|---|---|
| Don't count | Leaves out the time that the other recording also covers. Any extra part still counts |
| Count both | Keeps both in the totals, for example if they are different boats |
| Swap | Leaves out the other one instead |
| Undo choice | Makes the day undecided again |
| Accept all suggestions | Leaves out the suggested recording for all days shown. **Edit**, **Undo** takes it back |

Nothing changes in the totals until you choose, and no track is deleted.

## Sea service and CG-719S

Track Viewer fills in the US Coast Guard's **Small Vessel Sea Service Form (Optional CG-719S)** from your tracks. The
Coast Guard uses it to see whether an applicant meets the requirements for a Merchant Mariner Credential (MMC), for
example a captain's license.

<img src="screens/cg-719s.png" width="600" alt="First page of a CG-719S filled in for an invented boat, marked EXAMPLE">

### Is it the right form?

- It is only for service on vessels of less than 200 gross register tons.
- Complete one form per vessel.
- It is optional. The Coast Guard also accepts other evidence, such as sea service letters.
- Track Viewer uses edition 12/25 of the form, which expires on 09/30/2028. Compare it with the current one on the
  [National Maritime Center's forms page](https://www.dco.uscg.mil/Our-Organization/Assistant-Commandant-for-Prevention-Policy-CG-5P/National-Maritime-Center-NMC/forms/).

### Make the form

1. Decide the days marked [Recorded twice](#days-recorded-twice), or hours can be counted double.
2. Under **Sea service**, choose how many hours make a day. See [What counts as a day](#what-counts-as-a-day).
3. Choose **Add boat** and fill in the vessel. Set the boat for each day in the logbook, or make it the default boat.
4. In the boat, choose **Estimate from tracks** for the distance offshore and the kinds of water. Check the numbers, then
   choose **Save**.
5. Choose **Applicant…** and enter your name, and the owner, operator or master who attests to your service.
6. Choose **CG-719S** beside the boat, check the totals, then choose **Create PDF**.

All days on that boat count, unless you tick **Use the current filters**. The form has room for five years under each
month. With more, you get several forms in one zip file.

### What it fills in

| Section of the form | From Track Viewer |
|---|---|
| **I: Applicant Information** | Your name and reference number, and the vessel's name, official number, gross tons, size, propulsion, what you served as, and the bodies of water |
| **II: Record of Underway Service** | Days served per month and year, total days on this vessel, average hours underway per day and average distance offshore |
| **II**, kinds of water | Days on the Great Lakes, and shoreward and seaward of the boundary line as defined in 46 CFR Part 7 |
| **III: Signature and Verification** | Name, address, phone and email of the owner, operator or master. Signatures stay blank |

### What counts as a day

The rule is in [46 CFR 10.232](https://www.ecfr.gov/current/title-46/section-10.232):

- A day is normally 8 hours.
- On vessels of less than 100 gross register tons the Coast Guard may accept a shorter day, but never less than 4 hours.

Track Viewer starts at 4 hours. Choose 8 hours to see only the longer days. **Any time underway** also counts days under
4 hours, so don't use it for this form. The Coast Guard decides what it accepts.

### Who signs

| You are | You need |
|---|---|
| The owner of the vessel | You may attest to your own experience. Include proof of ownership |
| Not the owner | Letters or other evidence from licensed personnel or the owner of the vessel |

Sign and date the form by hand, both as the applicant and as, or by, the person attesting. Whoever signs certifies that
the service is as stated. A false statement can mean a fine or up to five years in prison (18 U.S.C. 1001).

### Before you send it

- **You are responsible for the numbers.** Compare them with your own logbook, and correct them with **Edit** on the boat.
- **Estimates are not official.** Distance offshore and boundary line days are worked out from a simple coastline, not from
  the lines in 46 CFR Part 7. Outside US waters, open water counts as seaward.
- **Social Security number:** it goes only into the PDF and is not stored in the browser or the logbook. Don't fill it in
  on a shared computer, and keep the PDF safe.

Track Viewer is not connected with the Coast Guard, and this page is not legal advice.

## Saving

| Save as | Use it for |
|---|---|
| Save logbook | Everything in one file: tracks, days, boats and choices. Open it in another browser with **Open logbook…** |
| Save GPX | The tracks shown now, in a zip file. Both recordings of a double day are included |
| Save CSV | The sea service table, for a spreadsheet |

A logbook file holds your positions and personal details. Share it only with people you trust.

## How it counts

- **Distance:** movements of 25 meters or more, so a GPS wandering at anchor adds almost nothing.
- **Underway:** time moving at 1 knot or more.
- **GPS jumps:** a position that jumps away faster than 40 knots and comes straight back is left out of the map and the
  totals. Your GPX file is not changed, but **Save GPX** and **Save logbook** save the track without the jump.
- **Average speed:** a dash means the boat hardly moved that day.
- **Sea service day:** 4 hours or more underway, unless you choose another limit. See
  [What counts as a day](#what-counts-as-a-day).
- **Anchor watch:** a recording of 1 hour or more that stayed within 0.1 NM of one spot for at least 85% of the time. The
  marker does not change any totals.
- **Open in Navily:** tap an anchor or a night stop to get this link. It opens the place on Navily's website in a new tab.
  Navily gets that position only when you tap the link.
- **Night stop:** the boat was between two trips at 3 in the morning, local time, and no anchor watch covers that stay.
- **Local time:** worked out from the longitude, so it can differ from the clock ashore, for example in summer time.

## If something looks wrong

| You see | Try this |
|---|---|
| "The detailed map can't be reached" | Check the internet connection. The simple map works without it |
| "NOAA's chart service can't be reached" | Check the internet connection, or try again later. The viewer shows another map meanwhile |
| **Map + sea marks** can't be chosen | You opened `index.html` from a folder. Use the web address at the top of this page |
| Trips have no names | The logbook was saved before December 2026, or the GPX file has none. Load the same GPX file once more, with the same file name; your changes stay |
| A day has too many hours | Look for **Recorded twice**, or correct the day with ✎ |
| A trip with an impossible speed | A phone was probably recording in a car or ferry. Set that day to **No boat** |
| Your boats and changes are gone | They stay in the browser where you made them. Use **Save logbook** there and **Open logbook…** here |

## For developers

No build step: copy the folder to a web server, or open `index.html` from the folder.

| File | What it is |
|---|---|
| `index.html` | The whole app |
| `data/land.topo.js` | Land, islands and lakes from [Natural Earth](https://www.naturalearthdata.com/), public domain |
| `data/cg719s.js` | The blank CG-719S, edition 12/25, a US government document |
| `lib/noaa-chart.js` | Loads and draws the US waters map |
| `lib/` | fflate, pdf-lib and topojson-client. [Licenses](lib/LICENSES.md) |

The detailed maps are loaded from these services. Keep their credits visible on the map:

| Map | Source |
|---|---|
| Map | [OpenStreetMap contributors](https://www.openstreetmap.org/copyright). For normal viewing only, not for bulk downloads |
| Sea marks | [OpenSeaMap](https://www.openseamap.org/) |
| Satellite | [EOxCloudless](https://cloudless.eox.at) by EOX IT Services GmbH. Free for non-commercial use only |
| US waters | [NOAA ENC Direct to GIS](https://encdirect.noaa.gov/), US government data. Not for navigation |
| Sea depth | [EMODnet Bathymetry](https://emodnet.ec.europa.eu/en/bathymetry) |
