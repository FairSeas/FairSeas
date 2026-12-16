/*
  FairSeas sensor boxes -> Signal K.
  The ESP32 sensor boxes (sketch fairseas-sensor) broadcast on UDP 1459 every 10 s, and at once when motion starts/stops:
    $PFSEN,<name>,<uptime s>,<temp C>,<humidity %>,<motion now 0/1>,<motion events in 30 min>,<s since motion|-1>*CS
  This plugin listens to the same broadcasts (the displays keep theirs) and publishes, per box:
    environment.inside.<box>.temperature       K
    environment.inside.<box>.relativeHumidity  ratio 0..1
    environment.inside.<box>.motion            1 = motion now, 0 = quiet
    environment.inside.<box>.motionEvents      motion events in the last 30 minutes
  and from the engine-vibration sentence (MPU-6050, every 10 s):
    $PFSVB,<name>,<ok>,<rms>,<x>,<y>,<z>,<peak>,<f1>,<a1>,<f2>,<a2>,<low>,<mid>,<high>,<running>,<runTime s>*CS
    environment.inside.<box>.vibration.rms / .x / .y / .z    m/s2 rms, 5-400 Hz (all axes / per axis)
    environment.inside.<box>.vibration.peak                  m/s2, biggest shock in the 10 s
    environment.inside.<box>.vibration.frequency / .amplitude      strongest frequency (Hz) and its level (m/s2)
    environment.inside.<box>.vibration.frequency2 / .amplitude2    the next strongest
    environment.inside.<box>.vibration.bandLow / .bandMid / .bandHigh   5-40 / 40-120 / 120-400 Hz (m/s2)
    environment.inside.<box>.vibration.running               1 = engine running (level above the box's threshold)
    environment.inside.<box>.vibration.runTime               s, the box's engine hours meter
  and from the temperature-probe sentence (DS18B20 probes on the box's 1-Wire bus, every 10 s; 3 Dec 2026):
    $PFSTP,<name>,<id>:<temp C>,<id>:<temp C>,...*CS     id = the probe's 16-hex-digit ROM, temp empty = no reading
    environment.inside.<box>.probes.<id>.temperature   K, every probe (to tell them apart: warm one in your hand)
    and, for each probe assigned in the plugin settings (engine port / starboard + place):
      coolant    -> propulsion.<engine>.coolantTemperature
      exhaust    -> propulsion.<engine>.exhaustTemperature
      drive      -> propulsion.<engine>.transmission.oilTemperature
      alternator -> electrical.alternators.<engine>.temperature
    (the ENGINES / Engine room screens and the fairseas-engine-alerts rules read these). Assign a probe only once it
    is on the engine: the emulator publishes the same engine paths while it simulates engines.
  A box set in "Sensor box on an engine" (13 Dec 2026) also feeds that engine:
    propulsion.<engine>.vibration.rms / peak / shaft (5-40 Hz) / firing (40-120 Hz) / high (120-400 Hz)
    propulsion.<engine>.state  started | stopped (from the box's running flag), .revolutions 0 while stopped,
    propulsion.<engine>.runTime (s). No rpm while running: the box doesn't measure it.
  <box> is the box name in camelCase: "Engine room" -> engineRoom. Read-only: nothing is sent back to the boxes.
*/
const dgram = require('dgram')

module.exports = function (app) {
  let sock = null
  const metaSent = new Set()
  const plugin = {
    id: 'fairseas-sensors',
    name: 'FairSeas sensor boxes',
    description: 'Engine-room sensor boxes (UDP 1459, $PFSEN) into Signal K'
  }
  const PLACES = {
    coolant: (e) => [`propulsion.${e}.coolantTemperature`, 'engine coolant temperature'],
    exhaust: (e) => [`propulsion.${e}.exhaustTemperature`, 'wet exhaust temperature (after the mixing elbow)'],
    drive: (e) => [`propulsion.${e}.transmission.oilTemperature`, 'saildrive temperature'],
    alternator: (e) => [`electrical.alternators.${e}.temperature`, 'alternator temperature']
  }
  plugin.schema = {
    type: 'object',
    properties: {
      port: { type: 'number', title: 'UDP port the boxes broadcast on', default: 1459 },
      engineBoxes: {
        type: 'array',
        title: 'Sensor box on an engine (vibration and run state into that engine)',
        description: 'Box name as the box sends it (e.g. "Engine room"). Its vibration, running / stopped and run time also go to propulsion.<engine>.* for the ENGINES screen and the engine alerts.',
        default: [],
        items: {
          type: 'object',
          required: ['box', 'engine'],
          properties: {
            box: { type: 'string', title: 'Box name' },
            engine: { type: 'string', title: 'Engine', enum: ['port', 'starboard'], default: 'starboard' }
          }
        }
      },
      probes: {
        type: 'array',
        title: 'Temperature probes (DS18B20 on the sensor boxes)',
        description: 'Every probe shows as environment.inside.<box>.probes.<id>.temperature. Warm one probe in your hand to find its id, then assign it here.',
        default: [],
        items: {
          type: 'object',
          required: ['id', 'engine', 'place'],
          properties: {
            id: { type: 'string', title: 'Probe id (16 hex digits)' },
            engine: { type: 'string', title: 'Engine', enum: ['port', 'starboard'], default: 'port' },
            place: { type: 'string', title: 'Place', enum: Object.keys(PLACES), default: 'coolant' }
          }
        }
      }
    }
  }
  let probeMap = new Map()   // id (upper case) -> { engine, place }
  let boxEngine = new Map()  // box key (camelCase) -> 'port' | 'starboard' (13 Dec 2026)
  // the box sends its running flag only about once a minute while the engine is off; the displays want a fresh state /
  // rpm every 10 s, so the last one is repeated every 5 s for up to 150 s after the box last sent it
  const lastRun = new Map()  // engine -> { at, run, key }
  let repeatTimer = null
  function repeatRun () {
    for (const [eng, r] of lastRun) {
      if (Date.now() - r.at > 150000) { lastRun.delete(eng); continue }
      const values = [{ path: `propulsion.${eng}.state`, value: r.run ? 'started' : 'stopped' }]
      if (!r.run) values.push({ path: `propulsion.${eng}.revolutions`, value: 0 })
      app.handleMessage(plugin.id, { updates: [{ $source: `fairseas-sensors.${r.key}`, values }] })
    }
  }
  // box figure -> engine vibration figure the engine-alerts plugin and the displays know (no rpm, so no half / order1)
  const ENG_VIB = [['rms', 'rms'], ['peak', 'peak'], ['bandLow', 'shaft'], ['bandMid', 'firing'], ['bandHigh', 'high']]

  const camel = (s) => {
    const w = s.replace(/[^A-Za-z0-9 ]/g, ' ').trim().split(/\s+/).filter(Boolean)
    if (!w.length) return 'sensorBox'
    return w.map((x, i) => (i ? x[0].toUpperCase() + x.slice(1).toLowerCase() : x.toLowerCase())).join('')
  }

  const VIB = [   // $PFSVB field index -> path, units, description
    [2, 'rms', 'm/s2', 'engine vibration, overall level 5-400 Hz (rms, all axes)'],
    [3, 'x', 'm/s2', 'engine vibration, x axis (rms)'], [4, 'y', 'm/s2', 'engine vibration, y axis (rms)'],
    [5, 'z', 'm/s2', 'engine vibration, z axis (rms)'], [6, 'peak', 'm/s2', 'engine vibration, biggest shock in 10 s'],
    [7, 'frequency', 'Hz', 'engine vibration, strongest frequency'], [8, 'amplitude', 'm/s2', 'engine vibration, level at the strongest frequency'],
    [9, 'frequency2', 'Hz', 'engine vibration, second strongest frequency'], [10, 'amplitude2', 'm/s2', 'engine vibration, level at the second frequency'],
    [11, 'bandLow', 'm/s2', 'engine vibration 5-40 Hz (shaft)'], [12, 'bandMid', 'm/s2', 'engine vibration 40-120 Hz (firing)'],
    [13, 'bandHigh', 'm/s2', 'engine vibration 120-400 Hz (bearings, injectors)']
  ]
  function checked (s) {   // the fields between "$PFSxx," and "*", or null when the checksum is wrong
    const star = s.lastIndexOf('*')
    if (star < 0) return null
    let cs = 0
    for (let i = 1; i < star; i++) cs ^= s.charCodeAt(i)
    if (parseInt(s.slice(star + 1, star + 3), 16) !== cs) return null
    return s.slice(7, star).split(',')
  }
  function handleVib (f) {
    if (f.length < 16 || !f[0]) return
    const key = camel(f[0]), base = `environment.inside.${key}.vibration`, values = []
    if (f[1] === '1') for (const [i, p] of VIB) if (f[i] !== '' && !isNaN(+f[i])) values.push({ path: `${base}.${p}`, value: +f[i] })
    if (f[1] === '1') values.push({ path: `${base}.running`, value: f[14] === '1' ? 1 : 0 })
    if (!isNaN(+f[15])) values.push({ path: `${base}.runTime`, value: +f[15] })
    const eng = boxEngine.get(key)
    if (eng) {   // the box sits on this engine: feed the engine paths too
      const pb = `propulsion.${eng}`
      if (f[1] === '1') {
        for (const [from, to] of ENG_VIB) { const v = values.find((x) => x.path === `${base}.${from}`); if (v) values.push({ path: `${pb}.vibration.${to}`, value: v.value }) }
        const run = f[14] === '1'
        values.push({ path: `${pb}.state`, value: run ? 'started' : 'stopped' })
        if (!run) values.push({ path: `${pb}.revolutions`, value: 0 })   // stopped: 0 rpm (no rpm source while running)
        lastRun.set(eng, { at: Date.now(), run, key })
      }
      if (!isNaN(+f[15])) values.push({ path: `${pb}.runTime`, value: +f[15] })
    }
    if (!values.length) return
    const update = { $source: `fairseas-sensors.${key}`, values }
    if (!metaSent.has(key + '.vib')) {
      metaSent.add(key + '.vib')
      update.meta = VIB.map(([, p, units, d]) => ({ path: `${base}.${p}`, value: { units, description: `${f[0]}: ${d}` } }))
        .concat([{ path: `${base}.running`, value: { description: `${f[0]}: engine running (1) from vibration` } },
                 { path: `${base}.runTime`, value: { units: 's', description: `${f[0]}: engine hours from vibration` } }])
    }
    app.handleMessage(plugin.id, { updates: [update] })
  }

  function handleProbes (f) {
    if (f.length < 2 || !f[0]) return
    const key = camel(f[0]), values = [], meta = []
    for (const item of f.slice(1)) {
      const [id, t] = item.split(':')
      if (!/^[0-9A-Fa-f]{16}$/.test(id || '') || t === undefined || t === '' || isNaN(+t)) continue
      const ID = id.toUpperCase(), k = +t + 273.15
      const own = `environment.inside.${key}.probes.${ID}.temperature`
      values.push({ path: own, value: k })
      if (!metaSent.has(own)) { metaSent.add(own); meta.push({ path: own, value: { units: 'K', description: `${f[0]}: temperature probe ${ID}` } }) }
      const m = probeMap.get(ID)
      if (m && PLACES[m.place]) {
        const [path, d] = PLACES[m.place](m.engine)
        values.push({ path, value: k })
        if (!metaSent.has(path)) { metaSent.add(path); meta.push({ path, value: { units: 'K', description: `${m.engine} engine: ${d} (probe ${ID})` } }) }
      }
    }
    if (!values.length) return
    const update = { $source: `fairseas-sensors.${key}`, values }
    if (meta.length) update.meta = meta
    app.handleMessage(plugin.id, { updates: [update] })
  }

  function handle (s) {
    if (s.startsWith('$PFSVB,')) { const f = checked(s); if (f) handleVib(f); return }
    if (s.startsWith('$PFSTP,')) { const f = checked(s); if (f) handleProbes(f); return }
    if (!s.startsWith('$PFSEN,')) return
    const f = checked(s)
    if (!f) return
    if (f.length < 7 || !f[0]) return
    const [name, , t, h, m, ev] = f
    const key = camel(name)
    const base = `environment.inside.${key}`
    const values = []
    if (t !== '' && !isNaN(+t)) values.push({ path: `${base}.temperature`, value: +t + 273.15 })
    if (h !== '' && !isNaN(+h)) values.push({ path: `${base}.relativeHumidity`, value: +h / 100 })
    values.push({ path: `${base}.motion`, value: m === '1' ? 1 : 0 })
    if (!isNaN(+ev)) values.push({ path: `${base}.motionEvents`, value: +ev })
    const update = { $source: `fairseas-sensors.${key}`, values }
    if (!metaSent.has(key)) {
      metaSent.add(key)
      update.meta = [
        { path: `${base}.temperature`, value: { units: 'K', description: `${name}: air temperature (FairSeas sensor box)` } },
        { path: `${base}.relativeHumidity`, value: { units: 'ratio', description: `${name}: relative humidity` } },
        { path: `${base}.motion`, value: { description: `${name}: motion now (1) or quiet (0), PIR sensor` } },
        { path: `${base}.motionEvents`, value: { description: `${name}: motion events in the last 30 minutes` } }
      ]
      app.debug(`sensor box "${name}" -> ${base}`)
    }
    app.handleMessage(plugin.id, { updates: [update] })
  }

  plugin.start = function (opts) {
    const port = (opts && opts.port) || 1459
    probeMap = new Map()
    for (const p of (opts && opts.probes) || []) {
      if (p && /^[0-9A-Fa-f]{16}$/.test((p.id || '').trim()) && PLACES[p.place] && /^(port|starboard)$/.test(p.engine)) probeMap.set(p.id.trim().toUpperCase(), { engine: p.engine, place: p.place })
    }
    boxEngine = new Map()
    for (const b of (opts && opts.engineBoxes) || []) {
      if (b && (b.box || '').trim() && /^(port|starboard)$/.test(b.engine)) boxEngine.set(camel(b.box), b.engine)
    }
    lastRun.clear()
    repeatTimer = setInterval(repeatRun, 5000)
    sock = dgram.createSocket({ type: 'udp4', reuseAddr: true })
    sock.on('message', (buf) => {
      for (const line of buf.toString('ascii').split(/\r?\n/)) {
        try { handle(line.trim()) } catch (e) { app.debug(e.message) }
      }
    })
    sock.on('error', (e) => app.setPluginError(e.message))
    sock.bind(port, () => app.setPluginStatus(`Listening for sensor boxes on UDP ${port}` + (probeMap.size ? `, ${probeMap.size} probe(s) assigned` : '') +
      (boxEngine.size ? ', ' + [...boxEngine].map(([k, e]) => `${k} -> ${e} engine`).join(', ') : '')))
  }
  plugin.stop = function () {
    if (repeatTimer) { clearInterval(repeatTimer); repeatTimer = null }
    if (sock) { try { sock.close() } catch (e) {} sock = null }
  }
  return plugin
}
