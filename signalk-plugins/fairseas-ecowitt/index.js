/*
  FairSeas: Ecowitt GW1200 gateway (+ WS85 wind & rain sensor) -> Signal K.  (3 Dec 2026)
  Reads the gateway's binary data interface on TCP port 45000 (read-only commands, nothing is changed on it):
    0x27 live data      every 5 s   indoor temp / humidity, pressure, wind direction / speed / gust / day max
    0x57 rain data      every 30 s  piezo rain (the WS85): rate, event, day, week, month, year
    0x3C sensor list    every 60 s  the WS85's battery voltage and signal (0-4)
  and, every 60 s, its local web page /get_livedata_info for the WS85's solar storage (capacitor) voltage.

  Signal K paths (SI units):
    environment.outside.pressure                     Pa   (the gateway's barometer, relative = sea-level)
    environment.inside.ecowittGateway.temperature    K    (the gateway's own sensor, where it is mounted)
    environment.inside.ecowittGateway.relativeHumidity  ratio
    environment.outside.ws85.windSpeed / windGust / windGustDailyMax   m/s
    environment.outside.ws85.windDirection / windDirectionAvg10min     rad, as the WS85 reports it: relative to the
                                                     arrow / north mark on the sensor (aligned to the bow: = apparent
                                                     wind angle; to north: = true direction)
    environment.outside.ws85.rainRate                m/s
    environment.outside.ws85.rainEvent / rainDay / rainWeek / rainMonth / rainYear   m
    environment.outside.ws85.batteryVoltage / capacitorVoltage   V
    environment.outside.ws85.signal                  0-4 bars
  The WS85's wind has its own paths, so it can always be compared with the Raymarine masthead wind. Since 8 Dec 2026
  it is also the backup on environment.wind.* (see windOut): only while neither the Raymarine nor the emulator sends
  wind. Signal K only receives from the boat network, so this never reaches the autopilot or Raymarine instruments.
*/
const net = require('net')
const http = require('http')

module.exports = function (app) {
  const plugin = { id: 'fairseas-ecowitt', name: 'FairSeas Ecowitt gateway', description: 'Ecowitt GW1200 + WS85 (TCP 45000) into Signal K' }
  plugin.schema = {
    type: 'object',
    properties: {
      host: { type: 'string', title: 'Gateway IP address', default: '192.168.1.173' },
      liveSeconds: { type: 'number', title: 'Live data every (s)', default: 5 },
      // 8 Dec 2026 (item 28): TEMPORARY "north" while the WS85 is mounted with its mark facing north at the dock and there
      // is no compass. REMINDER: set back to "bow" when the digital compass is installed (or the WS85 is turned to the bow).
      mark: { type: 'string', title: 'WS85 mark points at', enum: ['bow', 'north'], default: 'bow' },
      // 12 Dec 2026 (item 104): the GPS box (source gps2) now sends a compass heading and Signal K has a magnetic
      // variation, but the box isn't mounted yet (it lies on a desk, not lined up with the bow). Off = its heading is
      // ignored here, so the wind stays as before. Turn on once the box is mounted and lined up (with mark = bow).
      useBoxHeading: { type: 'boolean', title: 'Use the GPS box compass heading (only once the box is mounted)', default: false }
    }
  }
  let timers = [], metaSent = false, busy = Promise.resolve(), lastOk = 0, lastErr = ''

  // ---- binary protocol: FF FF <cmd> <size> ... <checksum>; checksum = sum of cmd..last data byte
  function request (host, cmd) {
    const req = Buffer.from([0xff, 0xff, cmd, 0x03, (cmd + 3) & 0xff])
    return new Promise((resolve, reject) => {
      const sock = net.createConnection({ host, port: 45000 })
      let buf = Buffer.alloc(0), done = false
      const finish = (err, val) => { if (done) return; done = true; sock.destroy(); err ? reject(err) : resolve(val) }
      sock.setTimeout(4000, () => finish(new Error('timeout')))
      sock.on('error', finish)
      sock.on('connect', () => sock.write(req))
      sock.on('data', (d) => {
        buf = Buffer.concat([buf, d])
        if (buf.length < 5) return
        const size = buf.readUInt16BE(3)   // the long commands (0x27, 0x57, 0x3C) have a 2-byte size
        if (buf.length < size + 2) return
        const pkt = buf.subarray(0, size + 2)
        if (pkt[0] !== 0xff || pkt[1] !== 0xff || pkt[2] !== cmd) return finish(new Error('bad header'))
        let cs = 0; for (let i = 2; i < pkt.length - 1; i++) cs = (cs + pkt[i]) & 0xff
        if (cs !== pkt[pkt.length - 1]) return finish(new Error('bad checksum'))
        finish(null, pkt.subarray(5, pkt.length - 1))
      })
    })
  }
  // queue: one connection at a time (the gateway is small)
  const q = (fn) => { busy = busy.then(fn, fn); return busy }

  // item id -> length (bytes) for the items these commands return; parsing stops at an unknown id
  const LEN = {
    0x01: 2, 0x02: 2, 0x03: 2, 0x04: 2, 0x05: 2, 0x06: 1, 0x07: 1, 0x08: 2, 0x09: 2, 0x0a: 2, 0x0b: 2, 0x0c: 2,
    0x0d: 2, 0x0e: 2, 0x0f: 2, 0x10: 2, 0x11: 2, 0x12: 4, 0x13: 4, 0x14: 4, 0x15: 4, 0x16: 2, 0x17: 1, 0x18: 6, 0x19: 2,
    0x6c: 4, 0x6d: 2, 0x7a: 1, 0x7b: 1, 0x7c: 4,
    0x80: 2, 0x81: 2, 0x82: 2, 0x83: 4, 0x84: 4, 0x85: 4, 0x86: 4, 0x87: 20, 0x88: 3
  }
  // the rain reply (0x57) uses 4 bytes for 0x10-0x13 (day / week / month / year) and 2 for 0x0e (rate) (item 35)
  const LEN57 = { ...LEN, 0x0e: 2, 0x10: 4, 0x11: 4, 0x12: 4, 0x13: 4 }
  const unknownSeen = new Set()
  function items (data, len = LEN) {
    const out = {}
    for (let i = 0; i < data.length;) {
      const id = data[i], n = len[id]
      if (n === undefined) { if (!unknownSeen.has(id)) { unknownSeen.add(id); app.debug(`unknown item 0x${id.toString(16)}, rest skipped`) } break }
      out[id] = data.subarray(i + 1, i + 1 + n); i += 1 + n
    }
    return out
  }
  const s16 = (b) => b.readInt16BE(0), u16 = (b) => b.readUInt16BE(0), u32 = (b) => b.readUInt32BE(0)
  const rad = (deg) => deg * Math.PI / 180

  function send (values) {
    if (!values.length) return
    const update = { $source: 'fairseas-ecowitt.gw1200', values }
    if (!metaSent) {
      metaSent = true
      const m = (path, units, description) => ({ path, value: { units, description } })
      const w = 'environment.outside.ws85.'
      update.meta = [
        m('environment.outside.pressure', 'Pa', 'Air pressure (Ecowitt GW1200 barometer, sea-level)'),
        m('environment.inside.ecowittGateway.temperature', 'K', 'Ecowitt gateway: temperature where it is mounted'),
        m('environment.inside.ecowittGateway.relativeHumidity', 'ratio', 'Ecowitt gateway: humidity where it is mounted'),
        m(w + 'windSpeed', 'm/s', 'WS85 wind speed'), m(w + 'windGust', 'm/s', 'WS85 gust'),
        m(w + 'windGustDailyMax', 'm/s', 'WS85 highest gust today'),
        m(w + 'windDirection', 'rad', 'WS85 wind direction, relative to the mark on the sensor'),
        m(w + 'windDirectionAvg10min', 'rad', 'WS85 wind direction, 10-minute average'),
        m(w + 'rainRate', 'm/s', 'WS85 rain rate'), m(w + 'rainEvent', 'm', 'WS85 rain this event'),
        m(w + 'rainDay', 'm', 'WS85 rain today'), m(w + 'rainWeek', 'm', 'WS85 rain this week'),
        m(w + 'rainMonth', 'm', 'WS85 rain this month'), m(w + 'rainYear', 'm', 'WS85 rain this year'),
        m(w + 'batteryVoltage', 'V', 'WS85 backup battery'), m(w + 'capacitorVoltage', 'V', 'WS85 solar storage (capacitor)'),
        { path: w + 'signal', value: { description: 'WS85 radio signal at the gateway, 0-4 bars' } }
      ]
    }
    app.handleMessage(plugin.id, { updates: [update] })
  }
  function ok () { lastOk = Date.now(); if (lastErr) { lastErr = ''; } app.setPluginStatus(`Reading ${host} (last data ${new Date().toLocaleTimeString()})`) }
  function fail (what, e) {
    const msg = `${what}: ${e.message}`
    if (msg !== lastErr) { lastErr = msg; app.debug(msg) }
    if (Date.now() - lastOk > 30000) app.setPluginError(`No data from the gateway at ${host} (${e.message})`)
  }

  let host = '192.168.1.173'
  async function live () {
    try {
      const it = items(await request(host, 0x27)), v = [], w = 'environment.outside.ws85.'
      if (it[0x01]) v.push({ path: 'environment.inside.ecowittGateway.temperature', value: s16(it[0x01]) / 10 + 273.15 })
      if (it[0x06]) v.push({ path: 'environment.inside.ecowittGateway.relativeHumidity', value: it[0x06][0] / 100 })
      if (it[0x09]) v.push({ path: 'environment.outside.pressure', value: u16(it[0x09]) / 10 * 100 })   // relative (sea-level) hPa x10
      if (it[0x0a]) v.push({ path: w + 'windDirection', value: rad(u16(it[0x0a])) })
      if (it[0x6d]) v.push({ path: w + 'windDirectionAvg10min', value: rad(u16(it[0x6d])) })
      if (it[0x0b]) v.push({ path: w + 'windSpeed', value: u16(it[0x0b]) / 10 })   // m/s x10
      if (it[0x0c]) v.push({ path: w + 'windGust', value: u16(it[0x0c]) / 10 })
      if (it[0x19]) v.push({ path: w + 'windGustDailyMax', value: u16(it[0x19]) / 10 })
      if (it[0x0a] && it[0x0b]) { ws.aws = u16(it[0x0b]) / 10; ws.dir = rad(u16(it[0x0a])); ws.awa = wrapPi(ws.dir); ws.at = Date.now() }
      send(v); ok()
    } catch (e) { fail('live data', e) }
  }
  async function rain () {
    try {
      const it = items(await request(host, 0x57), LEN57), v = [], w = 'environment.outside.ws85.', mm = 0.001
      if (it[0x80]) v.push({ path: w + 'rainRate', value: u16(it[0x80]) / 10 * mm / 3600 })   // mm/h x10
      if (it[0x81]) v.push({ path: w + 'rainEvent', value: u16(it[0x81]) / 10 * mm })
      if (it[0x83]) v.push({ path: w + 'rainDay', value: u32(it[0x83]) / 10 * mm })
      if (it[0x84]) v.push({ path: w + 'rainWeek', value: u32(it[0x84]) / 10 * mm })
      if (it[0x85]) v.push({ path: w + 'rainMonth', value: u32(it[0x85]) / 10 * mm })
      if (it[0x86]) v.push({ path: w + 'rainYear', value: u32(it[0x86]) / 10 * mm })
      send(v)
    } catch (e) { fail('rain data', e) }
  }
  async function sensors () {
    try {
      const d = await request(host, 0x3c)
      for (let i = 0; i + 7 <= d.length; i += 7) {
        if (d[i] !== 49) continue   // type 49 = WS85
        if (d.readUInt32BE(i + 1) >= 0xfffffffe) break   // not paired
        const v = [{ path: 'environment.outside.ws85.signal', value: d[i + 6] }]
        if (d[i + 5] !== 0xff) v.push({ path: 'environment.outside.ws85.batteryVoltage', value: d[i + 5] / 50 })   // 157 = 3.14 V
        send(v); break
      }
    } catch (e) { fail('sensor list', e) }
  }
  function capacitor () {   // only on the web page: "ws85cap_volt"
    const req = http.get({ host, path: '/get_livedata_info', timeout: 5000 }, (res) => {
      let body = ''; res.on('data', (c) => { body += c }); res.on('end', () => {
        try {
          const j = JSON.parse(body)
          for (const r of j.piezoRain || []) if (r.ws85cap_volt !== undefined && !isNaN(+r.ws85cap_volt)) send([{ path: 'environment.outside.ws85.capacitorVoltage', value: +r.ws85cap_volt }])
        } catch (e) { app.debug('capacitor: ' + e.message) }
      })
    })
    req.on('timeout', () => req.destroy()); req.on('error', (e) => app.debug('capacitor: ' + e.message))
  }

  // ---- WS85 as backup wind on the standard paths (8 Dec 2026). The WS85's mark points at the bow, so its direction is
  // the apparent wind angle. Published as source fairseas-ecowitt.ws85 only while no other source (Raymarine, emulator)
  // has sent apparent wind for 60 s; priorities.json also ranks it last. Every 2 s (displays treat wind > 5 s as gone),
  // as long as the WS85 reading is < 20 s old.
  //   environment.wind.speedApparent / angleApparent   the WS85
  //   environment.wind.speedTrue / angleTrueWater      minus the boat's own motion: speed through water if fresh,
  //                                                    else GPS speed over ground (below 1 kn = standing still: 0)
  //   environment.wind.directionTrue                   true heading (or magnetic + variation) if fresh, else the GPS
  //                                                    course while moving >= 2 kn; otherwise not sent (at anchor
  //                                                    without a compass the bow's direction is unknown)
  //
  // Setting mark = "north" (TEMPORARY, 8 Dec 2026, item 28; REMINDER: back to "bow" once the compass is installed): the
  // mark faces north, so the WS85's direction is already the wind direction relative to north (right only while the
  // boat lies still at the dock - the mark turns with the boat). Item 33: with no real heading the bow is taken to point
  // north (heading 0, used only in these sums, never sent), and no boat speed counts as standing still; so apparent
  // angle = true angle = true direction = the WS85 direction, true speed = WS85 speed. A real heading (Raymarine,
  // compass) is used as soon as it arrives: angle = direction - heading.
  const WS_SRC = 'fairseas-ecowitt.ws85', KN = 0.514444
  let mark = 'bow', useBoxHeading = false
  const ws = { aws: NaN, awa: NaN, dir: NaN, at: 0 }
  const wrapPi = (a) => Math.atan2(Math.sin(a), Math.cos(a))
  function fresh (path, maxMs, skipOwn, skipBox) {   // value of a Signal K path if some source updated it within maxMs
    const p = app.getSelfPath(path)
    if (!p) return undefined
    const now = Date.now(), list = p.values ? Object.entries(p.values).map(([s, x]) => ({ s, ...x })) : [{ s: p.$source, value: p.value, timestamp: p.timestamp }]
    for (const x of list) {
      if (skipOwn && x.s === WS_SRC) continue
      if (skipBox && String(x.s || '').startsWith('gps2')) continue   // item 104: the GPS box's compass, until mounted
      if (x.timestamp && now - Date.parse(x.timestamp) < maxMs && x.value !== null && x.value !== undefined) return x.value
    }
    return undefined
  }
  function windOut () {
    const now = Date.now()
    if (!ws.at || now - ws.at > 20000 || isNaN(ws.aws)) return
    if (fresh('environment.wind.speedApparent', 60000, true) !== undefined) return   // Raymarine or emulator wind: step aside
    let boat = fresh('navigation.speedThroughWater', 5000)
    const sog = fresh('navigation.speedOverGround', 10000)
    if (boat === undefined && sog !== undefined) boat = sog < 1 * KN ? 0 : sog
    let hdg = fresh('navigation.headingTrue', 5000, false, !useBoxHeading)
    if (hdg === undefined) {
      const hm = fresh('navigation.headingMagnetic', 5000, false, !useBoxHeading), mv = fresh('navigation.magneticVariation', 3600000)
      if (hm !== undefined && mv !== undefined) hdg = hm + mv
    }
    let awa = ws.awa
    if (mark === 'north') {   // item 33: at the dock, bow = north = the WS85 mark, unless a real heading arrives
      if (hdg === undefined) { hdg = 0; if (boat === undefined) boat = 0 }   // used only here, never sent as a heading
      awa = wrapPi(ws.dir - hdg)
    }
    const v = [{ path: 'environment.wind.speedApparent', value: ws.aws }, { path: 'environment.wind.angleApparent', value: awa }]
    if (boat !== undefined) {
      const u = ws.aws * Math.cos(awa) - boat, s = ws.aws * Math.sin(awa)
      const tws = Math.hypot(u, s), twa = tws < 0.05 ? awa : Math.atan2(s, u)
      v.push({ path: 'environment.wind.speedTrue', value: tws }, { path: 'environment.wind.angleTrueWater', value: twa })
      if (hdg === undefined && mark !== 'north' && sog !== undefined && sog >= 2 * KN) hdg = fresh('navigation.courseOverGroundTrue', 10000)
      if (hdg !== undefined) v.push({ path: 'environment.wind.directionTrue', value: (hdg + twa + 4 * Math.PI) % (2 * Math.PI) })
    }
    app.handleMessage(plugin.id, { updates: [{ $source: WS_SRC, values: v }] })
  }

  plugin.start = function (opts) {
    host = (opts && opts.host) || '192.168.1.173'
    const liveMs = Math.max(2, (opts && opts.liveSeconds) || 5) * 1000
    mark = opts && opts.mark === 'north' ? 'north' : 'bow'
    useBoxHeading = !!(opts && opts.useBoxHeading)
    if (mark === 'north') app.debug('WS85 mark = north (temporary; set back to bow when the compass is installed)')
    metaSent = false; lastOk = Date.now()
    app.setPluginStatus(`Connecting to ${host}`)
    const every = (ms, fn) => { q(fn); timers.push(setInterval(() => q(fn), ms)) }
    every(liveMs, live); every(30000, rain); every(60000, sensors)
    capacitor(); timers.push(setInterval(capacitor, 60000))
    timers.push(setInterval(windOut, 2000))
  }
  plugin.stop = function () { timers.forEach(clearInterval); timers = [] }
  return plugin
}
