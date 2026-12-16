# FairSeas weather app

Weather, sea state, tides and currents for sailors, on one screen. It runs in the browser on a phone, tablet or
computer; there is nothing to install and no account.

**[Open the app](https://fairseas.github.io/FairSeas/weather-app/)**

<img src="screens/hourly.png" width="800" alt="Weather app with current conditions, the hourly forecast and favorite places">

## Getting started

1. Open the app. It asks for your location; say no if you would rather choose a place yourself.
2. Tap the **place name** to search for a place or tap the map, then **Set location**.
3. Tap the **star** to keep the place under Favorites.
4. Add the page to the home screen to use it full screen, like an app.

The layout is made for a screen held sideways (landscape).

## What it shows

| Area | Shows |
|---|---|
| Large card | Temperature, conditions, feels like, today's high and low, air pressure and its trend |
| Wind | Speed, gust and direction |
| Rain | Amount over 24 hours and humidity |
| Visibility | Distance on a scale from red (very poor) to green (good) |
| Waves | Height, period, direction, sea state and water temperature |
| Tides | Rising or falling, next high and low water, current direction |
| Sun & Moon | Rise and set times, moon phase |
| Forecast | Rain, visibility, temperature, wind and gusts, waves, tide and current on one time line |
| Favorites | Your places with temperature and wind; tap one to switch |

## Forecast views

Tap the view name at the top left of the forecast (**Hourly**) to change it. Swipe the forecast sideways to see further
ahead.

**Hourly, 3-Hours, 6-Hours:** the same rows with longer steps.

**Daily:** one column per day.

<img src="screens/daily.png" width="800" alt="Daily forecast with wind, waves and tides">

**Almanac:** today's date in earlier years: 1 to 5, 10, 15, 20 and 25 years ago. Years whose data can't be loaded are
left out.

<img src="screens/almanac.png" width="800" alt="Almanac comparing today with earlier years">

## Choosing a place

Search by name, or tap the map to move the pin. **Use GPS** goes back to following the device's own position.

<img src="screens/choose-place.png" width="800" alt="Map for choosing a place">

## Units and other taps

Tap **Help** to see everything that can be tapped.

<img src="screens/help.png" width="800" alt="Help view with numbered tap areas">

| Tap | Changes |
|---|---|
| Temperature | °C / °F |
| Wind | kts / km/h / mph / m/s |
| Rain | mm / in |
| Visibility | km / nm |
| Waves, or the Tides title | m / ft |
| The hours above the forecast | 12 / 24 hour clock |

Press and hold a favorite, then drag it to change the order. Tap its star to remove it.

## Good to know

- **Updates:** the app fetches new data every 10 minutes while it is open.
- **Offline:** after the first visit the app opens without internet and shows the last forecast it received, for your
  four most recent places. The map needs internet.
- **Tides and currents:** near a NOAA station in the United States they come from NOAA's predictions. Elsewhere they are
  a model estimate, which can be well off in harbors and narrow waters.
- **Heights differ:** NOAA tide heights are above the chart datum (mean lower low water). Model heights are relative to
  mean sea level, so don't add them to charted depths.
- **Privacy:** places, favorites and units are stored only in your browser. The chosen position is sent to the weather,
  tide and map services below to fetch data for it.

> **Planning only.** Forecasts can be wrong. Check official forecasts, warnings and tide tables before you sail.

## Open it at a fixed place

Add a position and name to the address, for example for a tablet on the wall:

```
https://fairseas.github.io/FairSeas/weather-app/?lat=48.53&lon=-123.01&name=Friday%20Harbor
```

Add `?demo` to see the app with made-up data.

## Data sources

| Data | Source |
|---|---|
| Weather, waves, earlier years, place search | [Open-Meteo](https://open-meteo.com/) |
| Tides and currents, United States | [NOAA Tides & Currents](https://tidesandcurrents.noaa.gov/) |
| Maps and place names | [OpenStreetMap](https://www.openstreetmap.org/copyright) contributors, [Leaflet](https://leafletjs.com/) |
| Place names, backup | [BigDataCloud](https://www.bigdatacloud.com/) |

Each service has its own terms of use. Check them before using the app for anything commercial or with many users.

## For developers

No build step: copy the folder to any web server with HTTPS.

| File | What it is |
|---|---|
| `index.html` | The whole app: layout, styles and code |
| `sw.js` | Keeps the offline copy. Raise the number in `CACHE` when app files change |
| `manifest.webmanifest`, icons | Name, icon and full-screen mode on the home screen |
| `screens/` | The pictures on this page |
