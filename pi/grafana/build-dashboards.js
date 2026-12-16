#!/usr/bin/env node
// Builds the FairSeas Grafana dashboards (Sailing, Anchor, Engine room, Autopilot, System health) as JSON files
// for Grafana's file provisioning. Data: InfluxDB 2 bucket "FairSeas", written by signalk-to-influxdb2 (SI units:
// m/s, rad, K, Pa, ratio). Every dashboard starts with a strip that shows when the boat emulator was running (SIM).
//   node build-dashboards.js <outdir>
const fs = require('fs'), path = require('path');
const out = process.argv[2] || path.join(__dirname, 'dashboards');
fs.mkdirSync(out, { recursive: true });

const DS = { type: 'influxdb', uid: 'influxdb-boat' };
const R = 'from(bucket: "FairSeas") |> range(start: v.timeRangeStart, stop: v.timeRangeStop)';
const f = n => (Number.isInteger(n) ? n + '.0' : String(n));   // Flux needs float literals
const KN = 1.94384, DEG = 57.29578;

// one numeric path -> one series called `name` (all sources merged)
function q(meas, name, { fn = 'mean', k = 1, off = 0, every = 'v.windowPeriod' } = {}) {
  return `${R}
  |> filter(fn: (r) => r._measurement == "${meas}" and r._field == "value")
  |> group()
  |> aggregateWindow(every: ${every}, fn: ${fn}, createEmpty: false)
  |> map(fn: (r) => ({_time: r._time, _value: float(v: r._value) * ${f(k)} + ${f(off)}, name: "${name}"}))
  |> group(columns: ["name"])`;
}
// every path matching a regex, one series per path part `part` (e.g. the engine name in propulsion.<name>.x)
function qMulti(re, part, { fn = 'mean', k = 1, off = 0 } = {}) {
  return `import "strings"
${R}
  |> filter(fn: (r) => r._measurement =~ /${re}/ and r._field == "value")
  |> group(columns: ["_measurement"])
  |> aggregateWindow(every: v.windowPeriod, fn: ${fn}, createEmpty: false)
  |> map(fn: (r) => ({_time: r._time, _value: float(v: r._value) * ${f(k)} + ${f(off)}, name: strings.split(v: r._measurement, t: ".")[${part}]}))
  |> group(columns: ["name"])`;
}
// string path -> state timeline
function qState(meas, name) {
  return `${R}
  |> filter(fn: (r) => r._measurement == "${meas}" and r._field == "value")
  |> group()
  |> aggregateWindow(every: v.windowPeriod, fn: last, createEmpty: false)
  |> map(fn: (r) => ({_time: r._time, _value: string(v: r._value), name: "${name}"}))
  |> group(columns: ["name"])`;
}
// true wind direction = true heading + true wind angle (no directionTrue in Signal K without derived-data)
const qTWD = `import "math"
${R}
  |> filter(fn: (r) => (r._measurement == "navigation.headingTrue" or r._measurement == "environment.wind.angleTrueWater") and r._field == "value")
  |> group(columns: ["_measurement"])
  |> aggregateWindow(every: v.windowPeriod, fn: last, createEmpty: false)
  |> group()
  |> pivot(rowKey: ["_time"], columnKey: ["_measurement"], valueColumn: "_value")
  |> filter(fn: (r) => exists r["navigation.headingTrue"] and exists r["environment.wind.angleTrueWater"])
  |> map(fn: (r) => ({_time: r._time, _value: math.mod(x: (r["navigation.headingTrue"] + r["environment.wind.angleTrueWater"]) * ${DEG} + 720.0, y: 360.0), name: "TWD"}))
  |> group(columns: ["name"])`;
// track: lat/lon rows for the Geomap
const qTrack = (every = 'v.windowPeriod') => `${R}
  |> filter(fn: (r) => r._measurement == "navigation.position" and (r._field == "lat" or r._field == "lon"))
  |> group(columns: ["_field"])
  |> aggregateWindow(every: ${every}, fn: last, createEmpty: false)
  |> group()
  |> pivot(rowKey: ["_time"], columnKey: ["_field"], valueColumn: "_value")
  |> keep(columns: ["_time", "lat", "lon"])`;
// distance sailed: mean SOG per minute x 60 s (gap-safe), in nm
const qDist = `${R}
  |> filter(fn: (r) => r._measurement == "navigation.speedOverGround" and r._field == "value")
  |> group()
  |> aggregateWindow(every: 1m, fn: mean, createEmpty: false)
  |> sum()
  |> map(fn: (r) => ({_value: r._value * 60.0 / 1852.0}))`;
const qMax = (meas, k, cap = 1e9) => `${R}
  |> filter(fn: (r) => r._measurement == "${meas}" and r._field == "value" and float(v: r._value) < ${f(cap)})
  |> group()
  |> max()
  |> map(fn: (r) => ({_value: float(v: r._value) * ${f(k)}}))`;
// emulator strip: "SIM" while fairseas.emulator.mode is sail/anchor
const qSim = `${R}
  |> filter(fn: (r) => r._measurement == "fairseas.emulator.mode" and r._field == "value")
  |> group()
  |> aggregateWindow(every: v.windowPeriod, fn: last, createEmpty: false)
  |> map(fn: (r) => ({_time: r._time, _value: if r._value == "off" then "Real data" else "SIM (" + string(v: r._value) + ")", name: "Data"}))
  |> group(columns: ["name"])`;

// ------------------------------------------------------------------ panels
let pid = 0;
const targets = qs => qs.map((query, i) => ({ refId: String.fromCharCode(65 + i), datasource: DS, query }));
const base = (type, title, gridPos, qs, extra = {}) => ({ id: ++pid, type, title, datasource: DS, gridPos, targets: targets(qs), ...extra });
const NAME = '${__field.labels.name}';

function ts(title, gridPos, qs, { unit, min, max, decimals, colors = {}, desc, noValue, stepped, points, axisSoft } = {}) {
  return base('timeseries', title, gridPos, qs, {
    description: desc,
    fieldConfig: {
      defaults: {
        displayName: NAME, unit, min, max, decimals, noValue,
        custom: { lineWidth: 2, fillOpacity: 6, showPoints: points ? 'always' : 'never', pointSize: 3, spanNulls: 300000,
                  lineInterpolation: stepped ? 'stepAfter' : 'linear', drawStyle: points ? 'points' : 'line', axisSoftMin: axisSoft },
      },
      overrides: Object.entries(colors).map(([n, c]) => ({ matcher: { id: 'byName', options: n },
        properties: [{ id: 'color', value: { mode: 'fixed', fixedColor: c } }] })),
    },
    options: { legend: { displayMode: 'list', placement: 'bottom', calcs: ['lastNotNull', 'max'] }, tooltip: { mode: 'multi' } },
  });
}
function stat(title, gridPos, q, { unit, decimals = 1, color = 'blue', desc } = {}) {
  return base('stat', title, gridPos, [q], {
    description: desc,
    fieldConfig: { defaults: { unit, decimals, noValue: '-', color: { mode: 'fixed', fixedColor: color } }, overrides: [] },
    options: { reduceOptions: { calcs: ['lastNotNull'], fields: '' }, colorMode: 'value', graphMode: 'none', textMode: 'value', justifyMode: 'center' },
  });
}
function timeline(title, gridPos, qs, mappings, { desc, h } = {}) {
  return base('state-timeline', title, gridPos, qs, {
    description: desc,
    fieldConfig: { defaults: { displayName: NAME, mappings, color: { mode: 'thresholds' }, custom: { fillOpacity: 80, lineWidth: 0 } }, overrides: [] },
    options: { showValue: 'auto', mergeValues: true, rowHeight: 0.85, legend: { showLegend: false } },
  });
}
const valMap = obj => [{ type: 'value', options: Object.fromEntries(Object.entries(obj).map(([v, [text, color], ], i) => [v, { text, color, index: i }])) }];
const simStrip = y => timeline('Data source', { x: 0, y, w: 24, h: 3 }, [qSim],
  [{ type: 'value', options: { 'Real data': { color: 'transparent', index: 0 } } },
   { type: 'regex', options: { pattern: 'SIM.*', result: { color: '#ffb347', index: 1 } } }],
  { desc: 'Amber = the boat emulator on the Pi was running (simulated data). Set it to Off on the display: Settings > Emulator.' });

function geomap(title, gridPos, q, { zoom = 13, desc } = {}) {
  return base('geomap', title, gridPos, [q], {
    description: desc,
    fieldConfig: { defaults: { color: { mode: 'fixed', fixedColor: '#5ab0ff' } }, overrides: [] },
    options: {
      view: { id: 'fit', lat: 56.2, lon: 11.6, zoom, allLayers: true, lastOnly: false, padding: 15 },
      controls: { showZoom: true, mouseWheelZoom: true, showScale: true, showAttribution: true },
      basemap: { type: 'osm-standard', name: 'Map' },
      layers: [{ type: 'markers', name: 'Track', config: { showLegend: false, style: { size: { fixed: 3 }, color: { fixed: '#5ab0ff' }, opacity: 0.8,
                   symbol: { mode: 'fixed', fixed: 'img/icons/marker/circle.svg' } } },
                 location: { mode: 'coords', latitude: 'lat', longitude: 'lon' }, tooltip: true }],
      tooltip: { mode: 'details' },
    },
  });
}
const row = (title, y) => ({ id: ++pid, type: 'row', title, collapsed: false, gridPos: { x: 0, y, w: 24, h: 1 }, panels: [] });

function dashboard(uid, title, from, panels, desc) {
  return { uid, title, description: desc, tags: ['FairSeas'], timezone: 'browser', editable: true, graphTooltip: 1,
           refresh: '30s', time: { from, to: 'now' }, schemaVersion: 39, panels, templating: { list: [] },
           annotations: { list: [] }, links: [{ type: 'dashboards', tags: ['FairSeas'], asDropdown: true, title: 'FairSeas' }] };
}
function write(d) { fs.writeFileSync(path.join(out, d.uid + '.json'), JSON.stringify(d, null, 2)); console.log('wrote', d.uid, '(' + d.panels.length + ' panels)'); pid = 0; }

// ------------------------------------------------------------------ 1. Sailing
write(dashboard('FairSeas-sailing', 'FairSeas · Sailing', 'now-6h', [
  simStrip(0),
  stat('Distance', { x: 0, y: 3, w: 6, h: 4 }, qDist, { unit: 'nmi', desc: 'Over the selected time range (mean SOG per minute).' }),
  stat('Top SOG', { x: 6, y: 3, w: 6, h: 4 }, qMax('navigation.speedOverGround', KN, 15.4), { unit: 'velocityknot', color: '#5ab0ff', desc: 'GPS glitches over 30 kn are left out.' }),
  stat('Max gust (TWS)', { x: 12, y: 3, w: 6, h: 4 }, qMax('environment.wind.speedTrue', KN), { unit: 'velocityknot', color: '#ffb347' }),
  stat('Max depth', { x: 18, y: 3, w: 6, h: 4 }, qMax('environment.depth.belowKeel', 1), { unit: 'lengthm', color: '#7bd56f' }),
  ts('Speed: SOG and STW', { x: 0, y: 7, w: 12, h: 8 }, [
    q('navigation.speedOverGround', 'SOG', { k: KN }), q('navigation.speedThroughWater', 'STW', { k: KN })],
    { unit: 'velocityknot', min: 0, colors: { SOG: '#5ab0ff', STW: '#7bd56f' }, desc: 'The gap between SOG and STW is the current.' }),
  ts('Wind speed: TWS, gusts, AWS', { x: 12, y: 7, w: 12, h: 8 }, [
    q('environment.wind.speedTrue', 'TWS', { k: KN }), q('environment.wind.speedTrue', 'Gust (5 min max)', { k: KN, fn: 'max', every: '5m' }),
    q('environment.wind.speedApparent', 'AWS', { k: KN })],
    { unit: 'velocityknot', min: 0, colors: { TWS: '#ffb347', 'Gust (5 min max)': '#ff8a80', AWS: '#9aa7bd' } }),
  ts('True wind direction', { x: 0, y: 15, w: 12, h: 8 }, [qTWD],
    { unit: 'degree', min: 0, max: 360, points: true, colors: { TWD: '#ffb347' }, desc: 'Heading + true wind angle. Shows wind shifts.' }),
  ts('Heading and COG', { x: 12, y: 15, w: 12, h: 8 }, [
    q('navigation.headingTrue', 'Heading (T)', { k: DEG, fn: 'last' }), q('navigation.courseOverGroundTrue', 'COG', { k: DEG, fn: 'last' })],
    { unit: 'degree', min: 0, max: 360, points: true, colors: { 'Heading (T)': '#7bd56f', COG: '#5ab0ff' }, desc: 'The difference is leeway plus set from the current.' }),
  geomap('Track', { x: 0, y: 23, w: 12, h: 12 }, qTrack()),
  ts('Depth below keel', { x: 12, y: 23, w: 12, h: 6 }, [q('environment.depth.belowKeel', 'Depth')],
    { unit: 'lengthm', min: 0, colors: { Depth: '#7bd56f' } }),
  ts('Water temperature', { x: 12, y: 29, w: 12, h: 6 }, [q('environment.water.temperature', 'Water', { off: -273.15 })],
    { unit: 'celsius', decimals: 1, colors: { Water: '#5ab0ff' } }),
], 'Passage overview: speed, wind, course, track and depth.'));

// ------------------------------------------------------------------ 2. Anchor
write(dashboard('FairSeas-anchor', 'FairSeas · Anchor', 'now-12h', [
  simStrip(0),
  geomap('Swing track', { x: 0, y: 3, w: 12, h: 16 }, qTrack(), { zoom: 17, desc: 'Where the boat swung around the anchor.' }),
  ts('True wind speed', { x: 12, y: 3, w: 12, h: 8 }, [
    q('environment.wind.speedTrue', 'TWS', { k: KN }), q('environment.wind.speedTrue', 'Gust (5 min max)', { k: KN, fn: 'max', every: '5m' })],
    { unit: 'velocityknot', min: 0, colors: { TWS: '#ffb347', 'Gust (5 min max)': '#ff8a80' } }),
  ts('Wind direction and heading', { x: 12, y: 11, w: 12, h: 8 }, [qTWD, q('navigation.headingTrue', 'Heading (T)', { k: DEG, fn: 'last' })],
    { unit: 'degree', min: 0, max: 360, points: true, colors: { TWD: '#ffb347', 'Heading (T)': '#7bd56f' },
      desc: 'If the heading does not follow the wind, the current is swinging the boat.' }),
  ts('Depth below keel', { x: 0, y: 19, w: 12, h: 7 }, [q('environment.depth.belowKeel', 'Depth')],
    { unit: 'lengthm', colors: { Depth: '#7bd56f' }, desc: 'Tide and swing.' }),
  ts('Water temperature', { x: 12, y: 19, w: 12, h: 7 }, [q('environment.water.temperature', 'Water', { off: -273.15 })],
    { unit: 'celsius', decimals: 1, colors: { Water: '#5ab0ff' } }),
], 'At anchor: swing track, wind, heading, depth.'));

// ------------------------------------------------------------------ 3. Engine room
const ER = 'environment.inside.engineRoom', VB = ER + '.vibration';
const qDew = `import "math"
${R}
  |> filter(fn: (r) => (r._measurement == "${ER}.temperature" or r._measurement == "${ER}.relativeHumidity") and r._field == "value")
  |> group(columns: ["_measurement"])
  |> aggregateWindow(every: v.windowPeriod, fn: mean, createEmpty: false)
  |> group()
  |> pivot(rowKey: ["_time"], columnKey: ["_measurement"], valueColumn: "_value")
  |> filter(fn: (r) => exists r["${ER}.temperature"] and exists r["${ER}.relativeHumidity"] and r["${ER}.relativeHumidity"] > 0.0)
  |> map(fn: (r) => {
      t = r["${ER}.temperature"] - 273.15
      g = math.log(x: r["${ER}.relativeHumidity"]) + 17.62 * t / (243.12 + t)
      return {_time: r._time, _value: 243.12 * g / (17.62 - g), name: "Dew point"}
    })
  |> group(columns: ["name"])`;
const ENG_WAIT = 'No engine data yet (comes from the YDEG-04 aboard)';
write(dashboard('FairSeas-engine', 'FairSeas · Engine room', 'now-24h', [
  simStrip(0),
  row('Engine room sensor box', 3),
  ts('Temperature and dew point', { x: 0, y: 4, w: 12, h: 8 }, [q(`${ER}.temperature`, 'Temperature', { off: -273.15 }), qDew],
    { unit: 'celsius', decimals: 1, colors: { Temperature: '#ffb347', 'Dew point': '#5ab0ff' },
      desc: 'When the temperature gets close to the dew point, condensation forms on cold metal.' }),
  ts('Relative humidity', { x: 12, y: 4, w: 12, h: 8 }, [q(`${ER}.relativeHumidity`, 'Humidity', { k: 100 })],
    { unit: 'percent', min: 0, max: 100, colors: { Humidity: '#5ab0ff' } }),
  timeline('Motion', { x: 0, y: 12, w: 24, h: 4 }, [qState(`${ER}.motion`, 'Motion')],
    valMap({ '0': ['Quiet', 'transparent'], '1': ['Motion', '#ff8a80'] })),
  // engine vibration (MPU-6050 on the sensor box, 5-400 Hz): a slow rise in a level, or a new frequency, is the early warning
  row('Engine vibration (MPU-6050)', 16),
  ts('Vibration level', { x: 0, y: 17, w: 12, h: 8 }, [q(`${VB}.rms`, 'Overall'), q(`${VB}.x`, 'X'), q(`${VB}.y`, 'Y'), q(`${VB}.z`, 'Z')],
    { unit: 'accMS2', decimals: 2, min: 0, colors: { Overall: '#ffb347', X: '#5ab0ff', Y: '#7bd56f', Z: '#c792ea' },
      desc: 'RMS, 5-400 Hz (no gravity, no waves). Compare like with like: the same RPM. About 0.06 is the sensor itself (engine off).' }),
  ts('Frequency bands', { x: 12, y: 17, w: 12, h: 8 }, [q(`${VB}.bandLow`, '5-40 Hz shaft'), q(`${VB}.bandMid`, '40-120 Hz firing'), q(`${VB}.bandHigh`, '120-400 Hz bearings')],
    { unit: 'accMS2', decimals: 2, min: 0, colors: { '5-40 Hz shaft': '#5ab0ff', '40-120 Hz firing': '#ffb347', '120-400 Hz bearings': '#ff8a80' },
      desc: 'Shaft: imbalance, alignment, engine mounts. Firing: misfire, injection. Bearings: bearings, injectors, alternator.' }),
  ts('Strongest frequencies', { x: 0, y: 25, w: 12, h: 8 }, [q(`${VB}.frequency`, 'Strongest', { fn: 'median' }), q(`${VB}.frequency2`, 'Second', { fn: 'median' })],
    { unit: 'hertz', decimals: 1, min: 0, points: true, colors: { Strongest: '#ffb347', Second: '#9aa7bd' },
      desc: 'Should follow the RPM (4-cylinder 4-stroke: firing = 2 x RPM / 60). A new steady line is worth a look.' }),
  ts('Biggest shock (10 s)', { x: 12, y: 25, w: 12, h: 8 }, [q(`${VB}.peak`, 'Peak', { fn: 'max' })],
    { unit: 'accMS2', decimals: 1, min: 0, colors: { Peak: '#ff8a80' }, desc: 'Knocks, slamming in a seaway, something loose.' }),
  timeline('Engine running (from vibration)', { x: 0, y: 33, w: 18, h: 4 }, [qState(`${VB}.running`, 'Engine')],
    valMap({ '0': ['Off', 'transparent'], '1': ['Running', '#7bd56f'] }), { desc: 'Running = vibration above the threshold set on the box (0.3 m/s2 for now).' }),
  stat('Hours (vibration)', { x: 18, y: 33, w: 6, h: 4 }, `${R}
  |> filter(fn: (r) => r._measurement == "${VB}.runTime" and r._field == "value") |> group() |> last()
  |> map(fn: (r) => ({_value: float(v: r._value) / 3600.0}))`, { unit: 'h', decimals: 1, color: '#7bd56f', desc: "The sensor box's own engine hours meter." }),
  row('Engines (Volvo Penta via NMEA 2000)', 37),
  ts('RPM', { x: 0, y: 38, w: 12, h: 8 }, [qMulti('^propulsion\\.[^.]+\\.revolutions$', 1, { k: 60 })], { unit: 'rotrpm', min: 0, noValue: ENG_WAIT }),
  ts('Coolant temperature', { x: 12, y: 38, w: 12, h: 8 }, [qMulti('^propulsion\\.[^.]+\\.temperature$', 1, { off: -273.15 })], { unit: 'celsius', noValue: ENG_WAIT }),
  ts('Oil pressure', { x: 0, y: 46, w: 8, h: 8 }, [qMulti('^propulsion\\.[^.]+\\.oilPressure$', 1, { k: 0.00001 })], { unit: 'pressurebar', decimals: 1, min: 0, noValue: ENG_WAIT }),
  ts('Alternator voltage', { x: 8, y: 46, w: 8, h: 8 }, [qMulti('^propulsion\\.[^.]+\\.alternatorVoltage$', 1)], { unit: 'volt', decimals: 1, noValue: ENG_WAIT }),
  ts('Fuel rate', { x: 16, y: 46, w: 8, h: 8 }, [qMulti('^propulsion\\.[^.]+\\.fuel\\.rate$', 1, { k: 3600000 })], { unit: 'litreh', decimals: 1, min: 0, noValue: ENG_WAIT }),
  ts('Engine hours', { x: 0, y: 54, w: 24, h: 6 }, [qMulti('^propulsion\\.[^.]+\\.runTime$', 1, { fn: 'last', k: 1 / 3600 })], { unit: 'h', decimals: 1, noValue: ENG_WAIT, stepped: true }),
], 'Engine room sensor box (air, motion, engine vibration) now; both Volvo engines once NMEA 2000 is connected aboard.'));

// ------------------------------------------------------------------ 4. Autopilot
const qTarget = `${R}
  |> filter(fn: (r) => r._measurement == "steering.autopilot.target.headingMagnetic" and r._field == "value")
  |> group()
  |> aggregateWindow(every: v.windowPeriod, fn: last, createEmpty: true)
  |> fill(usePrevious: true)
  |> filter(fn: (r) => exists r._value)
  |> map(fn: (r) => ({_time: r._time, _value: r._value * ${DEG}, name: "Target (M)"}))
  |> group(columns: ["name"])`;
write(dashboard('FairSeas-autopilot', 'FairSeas · Autopilot', 'now-6h', [
  simStrip(0),
  timeline('Pilot state', { x: 0, y: 3, w: 24, h: 4 }, [qState('steering.autopilot.state', 'Pilot')],
    valMap({ standby: ['Standby', '#56637a'], auto: ['Auto (heading)', '#5ab0ff'], wind: ['Wind vane', '#ffb347'], route: ['Track', '#7bd56f'] })),
  ts('Heading against pilot target', { x: 0, y: 7, w: 24, h: 10 }, [q('navigation.headingMagnetic', 'Heading (M)', { k: DEG, fn: 'last' }), qTarget],
    { unit: 'degree', min: 0, max: 360, points: true, colors: { 'Heading (M)': '#7bd56f', 'Target (M)': '#ffb347' },
      desc: 'How closely the pilot holds the set course.' }),
  ts('Wind during pilot use', { x: 0, y: 17, w: 12, h: 7 }, [q('environment.wind.speedTrue', 'TWS', { k: KN })],
    { unit: 'velocityknot', min: 0, colors: { TWS: '#ffb347' } }),
  ts('Speed during pilot use', { x: 12, y: 17, w: 12, h: 7 }, [q('navigation.speedThroughWater', 'STW', { k: KN })],
    { unit: 'velocityknot', min: 0, colors: { STW: '#7bd56f' } }),
], 'Pilot state and how well it holds its course.'));

// ------------------------------------------------------------------ 5. System health
const qLast = `from(bucket: "FairSeas") |> range(start: -7d)
  |> filter(fn: (r) => r._field == "value" or r._field == "lat")
  |> keep(columns: ["_time", "source"])
  |> group(columns: ["source"])
  |> last(column: "_time")
  |> group()
  |> map(fn: (r) => ({Source: r.source, "Last data": r._time, "Seconds ago": float(v: uint(v: now()) - uint(v: r._time)) / 1000000000.0}))
  |> sort(columns: ["Seconds ago"])`;
const qRate = `${R}
  |> filter(fn: (r) => r._field == "value" or r._field == "lat")
  |> map(fn: (r) => ({_time: r._time, _start: r._start, _stop: r._stop, name: r.source, _value: 1}))
  |> group(columns: ["name"])
  |> aggregateWindow(every: 5m, fn: count, createEmpty: false)
  |> map(fn: (r) => ({r with _value: float(v: r._value) / 5.0}))`;
write(dashboard('FairSeas-health', 'FairSeas · System health', 'now-24h', [
  simStrip(0),
  base('table', 'Sources: last data', { x: 0, y: 3, w: 10, h: 10 }, [qLast], {
    description: 'Every source that wrote to the database in the last 7 days. Red = silent for more than 2 minutes.',
    fieldConfig: { defaults: {}, overrides: [{ matcher: { id: 'byName', options: 'Seconds ago' }, properties: [
      { id: 'unit', value: 's' }, { id: 'decimals', value: 0 }, { id: 'custom.cellOptions', value: { type: 'color-background', mode: 'basic' } },
      { id: 'thresholds', value: { mode: 'absolute', steps: [{ color: 'green', value: null }, { color: 'orange', value: 30 }, { color: 'red', value: 120 }] } }] }] },
    options: { showHeader: true },
  }),
  ts('Values per minute by source', { x: 10, y: 3, w: 14, h: 10 }, [qRate],
    { unit: 'short', min: 0, desc: 'Drops to zero when an instrument, the engine box or the emulator stops sending.' }),
  timeline('Emulator mode', { x: 0, y: 13, w: 24, h: 4 }, [qState('fairseas.emulator.mode', 'Emulator')],
    valMap({ off: ['Off', '#56637a'], sail: ['Sailing', '#ffb347'], anchor: ['At anchor', '#ffb347'] })),
  ts('Engine room sensor box: motion events counter', { x: 0, y: 17, w: 24, h: 6 }, [q(`${ER}.motionEvents`, 'Events', { fn: 'last' })],
    { unit: 'short', stepped: true, desc: 'Steps up on every motion event; a drop to 0 means the box restarted.' }),
], 'Is everything sending? Last data per source, data rates, emulator periods.'));
