/*
  FairSeas: GNSS satellites page.  (7 Dec 2026)
  Listens to the raw NMEA 0183 the server receives (the GPS on UDP 10112: GSV, GSA, GGA, RMC), keeps every
  satellite in view with its elevation, azimuth and signal strength per signal band, marks those the receiver
  uses in its fix (GSA), and serves a page with a sky plot and a table:
    http://<pi>:3011/        the page (refreshes itself every 2 s)
    http://<pi>:3011/data    the same as JSON
  Its own small web server, since Signal K's /plugins/ pages need a login. It sends nothing to the GPS.
  GST (8 Dec 2026, item 48): the GPS's position error estimate (1 sigma, metres; switched on by the GPS box) goes to
  Signal K as navigation.gnss.horizontalAccuracy (sqrt(lat err^2 + lon err^2)) and navigation.gnss.verticalAccuracy,
  once per GST; Signal K's own NMEA parser has no GST. Also on the page and in /data.
  Anchor watch (9 Dec 2026, item 71): the displays share their anchor watch with each other as UDP broadcasts on
  port 1458 ($PFSSY: ..., anchor 0/1, lat x1e7, lon x1e7, radius m, rode m, drop heading x10). This plugin listens
  to them (read-only; it only asks once in a while "$PFSRQ" so a display answers with its state) and publishes
  navigation.anchor.position (null when raised), maxRadius, rodeLength and currentRadius (boat -> anchor, metres).
  Inside Signal K only; nothing to the boat network.
  Anchor watch on the Pi (11 Dec 2026, item 74): the Pi is now the main anchor watch, with the displays' rules (raw
  GPS = navigation.position; outside the circle 5 s -> drag alarm, back inside 10 s -> clear; no position for 10 s + 5 s
  -> GPS-lost alarm, clears when the position is back). It publishes notifications.navigation.anchor (state "alarm",
  for phone apps; "normal" when all is well) and every 2 s broadcasts a heartbeat on UDP 1458:
    $PFSAW,SKPI00,<seq>,<anchor 0/1>,<lat x1e7>,<lon x1e7>,<radius m>,<flags: 1 drag, 2 no GPS>,<dist dm | -1>,<gps age s | -1>*cs
  The displays sound the Pi's alarm while the heartbeat comes and matches their anchor; if it stops they use their own
  check and say "Pi not responding". A display that sees the Pi with another anchor state sends it
  $PFSAN,<from>,<anchor 0/1>,<lat x1e7>,<lon x1e7>,<radius m>,<rode m>*cs (only the Pi reads it).
*/
const http = require('http')
const dgram = require('dgram')
const os = require('os')
module.exports = function (app) {
  const plugin = { id: 'fairseas-gnss', name: 'FairSeas GNSS satellites', description: 'Satellites in view / used in the fix, as a web page' }
  plugin.schema = { type: 'object', properties: { port: { type: 'number', title: 'Web page port', default: 3011 },
    anchorWatch: { type: 'boolean', title: 'Anchor watch in this plugin (switch off when the anchor alarm service runs)', default: true },
    boxUrl: { type: 'string', title: 'GPS box address (heading)', default: 'http://192.168.1.140' } } }
  // Heading (12 Dec 2026, item 93): the GPS box (NodeMCU) also works out the heading from its compass + gyro (item 92).
  // Its /compass JSON is read every 2 s (read only) for this page; the heading itself reaches Signal K as NMEA HDM
  // from the box (once its compass is calibrated), shown here as "in Signal K".
  let compass = null, compassAt = 0, compassErr = '', compassTimer = null, boxUrl = 'http://192.168.1.140'
  async function compassPoll () {
    try {
      const r = await fetch(boxUrl.replace(/\/$/, '') + '/compass', { signal: AbortSignal.timeout(3000) })
      compass = await r.json(); compassAt = Date.now(); compassErr = ''
      attitudeOut(compass); fieldOut(compass)
    } catch (e) { compassErr = 'GPS box not answering' }
  }
  // Heel / pitch to Signal K (13 Dec 2026, item 123, for the displays' COMPASS screen): navigation.attitude from the
  // box's gyro / accelerometer, radians, roll + = starboard down, pitch + = bow up (Signal K's own convention).
  // Read only from the box; inside Signal K only, nothing to the boat network.
  let attMeta = false
  function attitudeOut (c) {
    if (!c || typeof c.roll !== 'number' || typeof c.pitch !== 'number') return
    const r = Math.PI / 180, value = { roll: c.roll * r, pitch: c.pitch * r, yaw: typeof c.heading === 'number' ? c.heading * r : null }
    const upd = { $source: 'fairseas-gnss.attitude', values: [{ path: 'navigation.attitude', value }] }
    if (!attMeta) { upd.meta = [{ path: 'navigation.attitude', value: { description: 'Heel (roll, + starboard down) and pitch (+ bow up) from the GPS box gyro / accelerometer' } }]; attMeta = true }
    app.handleMessage('fairseas-attitude', { updates: [upd] })
  }
  // Magnetic disturbance (29 Dec 2026, item 436, for the compass icon on the displays' BOAT screen): the box measures how
  // strong the magnetic field at its compass is. The world magnetic model says how strong it should be here (magvarStep);
  // more than 25 % off for 3 s = something magnetic is near and the heading may be wrong; good again within 20 % for 3 s.
  // Published: navigation.compass.disturbed (1 or 0), .magneticField and .expectedField (tesla). No position yet: the
  // limits are the weakest and strongest field on earth (0.22 to 0.67 gauss).
  let fieldBad = false, fieldSince = 0, fieldMeta = false
  function fieldOut (c) {
    if (!c || typeof c.field !== 'number' || !(c.field > 0) || !c.cal || !c.cal.valid || c.cal.running) return   // not calibrated: no heading either
    const want = magvar && magvar.gauss, k = fieldBad ? 0.20 : 0.25
    const off = want ? Math.abs(c.field / want - 1) > k : c.field < 0.22 || c.field > 0.67
    if (off === fieldBad) fieldSince = 0
    else { const now = Date.now(); if (!fieldSince) fieldSince = now; if (now - fieldSince >= 3000) { fieldBad = off; fieldSince = 0 } }
    const values = [{ path: 'navigation.compass.disturbed', value: fieldBad ? 1 : 0 }, { path: 'navigation.compass.magneticField', value: c.field * 1e-4 }]
    if (want) values.push({ path: 'navigation.compass.expectedField', value: want * 1e-4 })
    const upd = { $source: 'fairseas-gnss.compass', values }
    if (!fieldMeta) {
      fieldMeta = true; upd.meta = [
        { path: 'navigation.compass.disturbed', value: { description: '1 = something magnetic near the compass of the GPS box, the heading may be wrong; 0 = fine' } },
        { path: 'navigation.compass.magneticField', value: { units: 'T', description: 'Magnetic field measured by the GPS box' } },
        { path: 'navigation.compass.expectedField', value: { units: 'T', description: 'Magnetic field of the earth here (world magnetic model)' } }]
    }
    app.handleMessage('fairseas-compass', { updates: [upd] })
  }
  function headingSnap () {
    const now = Date.now(), sk = app.getSelfPath('navigation.headingMagnetic'), rot = app.getSelfPath('navigation.rateOfTurn')
    const skT = sk && sk.timestamp ? Date.parse(sk.timestamp) : NaN, skFresh = sk && typeof sk.value === 'number' && now - skT < 5000
    return {
      variation: magvar ? magvar.deg : null,
      box: compass && now - compassAt < 10000 ? compass : null, error: compassErr || (compass && now - compassAt >= 10000 ? 'GPS box data old' : ''),
      signalk: skFresh ? { deg: Math.round(sk.value * 1800 / Math.PI) / 10, source: sk.$source || '', rotDegMin: rot && typeof rot.value === 'number' ? Math.round(rot.value * 180 / Math.PI * 60 * 10) / 10 : null } : null
    }
  }

  const SYS = { GP: 'GPS', GL: 'GLONASS', GA: 'Galileo', GB: 'BeiDou', BD: 'BeiDou', GQ: 'QZSS', QZ: 'QZSS', GI: 'NavIC' }
  const GSA_SYS = { 1: 'GP', 2: 'GL', 3: 'GA', 4: 'GB', 5: 'GQ', 6: 'GI' }
  const SIG = {   // NMEA 4.11 signal ids
    GP: { 1: 'L1 C/A', 5: 'L2C-M', 6: 'L2C-L', 7: 'L5-I', 8: 'L5-Q' },
    GL: { 1: 'G1 C/A', 3: 'G2 C/A' },
    GA: { 1: 'E5a', 2: 'E5b', 3: 'E5 AltBOC', 6: 'E6', 7: 'E1' },
    GB: { 1: 'B1I', 2: 'B1Q', 3: 'B1C', 4: 'B1A', 5: 'B2a', 6: 'B2b', 8: 'B3I', 11: 'B2I' },
    GQ: { 1: 'L1 C/A', 7: 'L5-I', 8: 'L5-Q' }
  }
  const STALE = 10000
  let gsv = {}     // "GP/1" -> { t, sats: [{prn, el, az, snr}] }   one complete GSV cycle per talker + signal
  let part = {}    // GSV cycle being collected
  let gsa = {}     // "GP" -> { t, prns: [] }
  let fix = {}     // from GGA / GSA / RMC
  let onNmea = null, lines = 0

  const num = s => (s === undefined || s === '' ? null : Number(s))

  function handle (line) {
    if (typeof line !== 'string') return
    line = line.trim()
    if (line.startsWith('\\')) line = line.slice(line.indexOf('\\', 1) + 1)   // tag block
    if (line[0] !== '$') return
    const star = line.indexOf('*')
    const f = (star > 0 ? line.slice(1, star) : line.slice(1)).split(',')
    const talker = f[0].slice(0, 2), type = f[0].slice(2), now = Date.now()
    lines++
    if (type === 'GSV') {
      const total = +f[1], n = +f[2]
      const nf = f.length - 4                     // fields after "count"
      const sig = nf % 4 === 1 ? f[f.length - 1] : '1'   // NMEA 4.10+: signal id last
      const key = talker + '/' + sig
      if (n === 1) part[key] = []
      if (!part[key]) return
      for (let i = 4; i + 3 < f.length; i += 4) {
        if (f[i] === '') continue
        part[key].push({ prn: +f[i], el: num(f[i + 1]), az: num(f[i + 2]), snr: num(f[i + 3]) })
      }
      if (n === total) { gsv[key] = { t: now, sats: part[key] }; delete part[key] }
    } else if (type === 'GSA') {
      const sysId = f[18] !== undefined && f[18] !== '' ? GSA_SYS[+f[18]] : null
      const prns = f.slice(3, 15).filter(x => x !== '').map(Number)
      const sys = sysId || (talker !== 'GN' ? talker : 'GP')
      gsa[sys] = { t: now, prns }
      fix.mode = +f[2]; fix.pdop = num(f[15]); fix.hdop = num(f[16]); fix.vdop = num(f[17]); fix.tGsa = now
    } else if (type === 'GGA') {
      fix.time = f[1]; fix.quality = num(f[6]); fix.used = num(f[7]); fix.hdopGga = num(f[8])
      fix.alt = num(f[9]); fix.geoid = num(f[11]); fix.tGga = now
    } else if (type === 'RMC') {
      fix.status = f[2]; fix.date = f[9]; fix.tRmc = now
    } else if (type === 'GST') {   // GST,time,rms,major,minor,orient,latErr,lonErr,altErr (metres, 1 sigma)
      const lat = num(f[6]), lon = num(f[7]), alt = num(f[8])
      if (lat === null || lon === null || isNaN(lat) || isNaN(lon)) return
      const h = Math.round(Math.sqrt(lat * lat + lon * lon) * 100) / 100
      fix.gst = { lat, lon, alt, h, rms: num(f[2]), major: num(f[3]), minor: num(f[4]), orient: num(f[5]), t: now }
      const values = [{ path: 'navigation.gnss.horizontalAccuracy', value: h }]
      if (alt !== null && !isNaN(alt)) values.push({ path: 'navigation.gnss.verticalAccuracy', value: alt })
      const upd = { values }
      if (!metaSent) {
        upd.meta = [{ path: 'navigation.gnss.horizontalAccuracy', value: { units: 'm', description: 'GNSS horizontal position error estimate, 1 sigma (from GST)' } },
                    { path: 'navigation.gnss.verticalAccuracy', value: { units: 'm', description: 'GNSS vertical position error estimate, 1 sigma (from GST)' } }]
        metaSent = true
      }
      app.handleMessage(plugin.id, { updates: [upd] })
    }
  }
  let metaSent = false

  function snapshot () {
    const now = Date.now(), sats = {}
    for (const key in gsv) {
      if (now - gsv[key].t > STALE) { delete gsv[key]; continue }
      const [talker, sig] = key.split('/')
      const sys = talker === 'BD' ? 'GB' : talker === 'QZ' ? 'GQ' : talker
      for (const s of gsv[key].sats) {
        const id = sys + '-' + s.prn
        const o = sats[id] || (sats[id] = { sys, system: SYS[sys] || sys, prn: s.prn, el: null, az: null, signals: [], used: false })
        if (s.el !== null) o.el = s.el
        if (s.az !== null) o.az = s.az
        o.signals.push({ band: (SIG[sys] && SIG[sys][sig]) || ('signal ' + sig), snr: s.snr })
      }
    }
    for (const sys in gsa) {
      if (now - gsa[sys].t > STALE) { delete gsa[sys]; continue }
      for (const prn of gsa[sys].prns) {
        const id = sys + '-' + prn
        if (sats[id]) sats[id].used = true
        else sats[id] = { sys, system: SYS[sys] || sys, prn, el: null, az: null, signals: [], used: true }
      }
    }
    const list = Object.values(sats).map(s => {
      s.snr = s.signals.reduce((m, x) => (x.snr !== null && x.snr > m ? x.snr : m), null)
      return s
    })
    const order = ['GP', 'GL', 'GA', 'GB', 'GQ', 'GI']
    list.sort((a, b) => order.indexOf(a.sys) - order.indexOf(b.sys) || (b.used - a.used) || ((b.snr || 0) - (a.snr || 0)) || a.prn - b.prn)
    const fresh = fix.tGga && now - fix.tGga < STALE
    return {
      ok: !!fresh, at: new Date(now).toISOString(), lines,
      fix: {
        time: fix.time, date: fix.date, quality: fix.quality, mode: fix.mode, status: fix.status,
        used: fix.used, inView: list.filter(s => s.signals.length).length,
        pdop: fix.pdop, hdop: fix.hdop !== undefined ? fix.hdop : fix.hdopGga, vdop: fix.vdop,
        altitude: fix.alt, geoidalSeparation: fix.geoid,
        accuracy: fix.gst && now - fix.gst.t < STALE ? { horizontal: fix.gst.h, lat: fix.gst.lat, lon: fix.gst.lon, vertical: fix.gst.alt } : null
      },
      satellites: list,
      heading: headingSnap()
    }
  }

  // ---------------------------------------------------------------- anchor watch from the displays (item 71)
  const SYNC_PORT = 1458, ANCHOR_SRC = 'fairseas-anchor'
  let anc = null, ancSock = null, ancTimer = null, ancAsk = null, ancMeta = false, ancLast = ''
  const nmeaCs = body => { let c = 0; for (let i = 0; i < body.length; i++) c ^= body.charCodeAt(i); return ('0' + c.toString(16).toUpperCase()).slice(-2) }
  function ancPublish (values) {
    const upd = { values }
    if (!ancMeta) {
      upd.meta = ['maxRadius', 'rodeLength', 'currentRadius'].map(p => ({ path: 'navigation.anchor.' + p, value: { units: 'm' } }))
      ancMeta = true
    }
    app.handleMessage(ANCHOR_SRC, { updates: [upd] })
  }
  function ancDistance () {   // boat (GPS) -> anchor, metres
    const p = app.getSelfPath('navigation.position.value')
    if (!anc || !anc.on || !p || typeof p.latitude !== 'number') return null
    const R = 6371000, toR = Math.PI / 180
    const dLa = (p.latitude - anc.lat) * toR, dLo = (p.longitude - anc.lon) * toR
    const a = Math.sin(dLa / 2) ** 2 + Math.cos(anc.lat * toR) * Math.cos(p.latitude * toR) * Math.sin(dLo / 2) ** 2
    return Math.round(2 * R * Math.asin(Math.sqrt(a)) * 10) / 10
  }
  function ancMessage (buf) {
    const s = buf.toString('ascii').trim()
    const star = s.lastIndexOf('*')
    if (s[0] !== '$' || star < 0 || nmeaCs(s.slice(1, star)) !== s.slice(star + 1, star + 3).toUpperCase()) return
    const f = s.slice(1, star).split(',')
    let st   // [from, on, lat e7, lon e7, radius, rode] as sent
    if (f[0] === 'PFSSY' && f.length >= 14) st = [f[1], f[8], f[9], f[10], f[11], f[12]]
    else if (f[0] === 'PFSAN' && f.length >= 7) st = f.slice(1, 7)   // a display correcting the Pi (item 74)
    else return
    const on = st[1] === '1', lat = Number(st[2]) / 1e7, lon = Number(st[3]) / 1e7, radius = Number(st[4]), rode = Number(st[5])
    if (on && (!isFinite(lat) || !isFinite(lon) || Math.abs(lat) > 90 || Math.abs(lon) > 180 || (lat === 0 && lon === 0))) return
    const key = [on, st[2], st[3], st[4], st[5]].join(',')
    const was = anc
    anc = { on, lat, lon, radius, rode, latS: on ? st[2] : '0', lonS: on ? st[3] : '0', radS: st[4], from: st[0], t: Date.now() }
    if (key === ancLast) return   // same state again (every display answers an ask; UDP is sent twice)
    ancLast = key
    if (f[0] === 'PFSAN') app.debug('anchor state corrected by display ' + st[0])
    // a new anchor (dropped, moved, raised): the watch starts afresh, like on the displays
    if (!was || was.on !== on || was.lat !== lat || was.lon !== lon) watchReset()
    const values = [{ path: 'navigation.anchor.position', value: on ? { latitude: lat, longitude: lon } : null }]
    if (isFinite(radius) && radius > 0) values.push({ path: 'navigation.anchor.maxRadius', value: radius })
    if (isFinite(rode)) values.push({ path: 'navigation.anchor.rodeLength', value: on && rode > 0 ? rode : null })
    values.push({ path: 'navigation.anchor.currentRadius', value: ancDistance() })
    ancPublish(values)
  }
  // the displays (ESP32) don't take 255.255.255.255: send to each subnet's own broadcast address (e.g. 192.168.1.255),
  // as the displays do (item 74; before this, the Pi's ask never reached them)
  function bcastAddrs () {
    const out = []
    for (const list of Object.values(os.networkInterfaces())) for (const a of list || []) {
      if (a.family !== 'IPv4' && a.family !== 4) continue
      if (a.internal) continue
      const ip = a.address.split('.').map(Number), m = a.netmask.split('.').map(Number)
      out.push(ip.map((b, i) => (b | (~m[i] & 255))).join('.'))
    }
    return out.length ? out : ['255.255.255.255']
  }
  function ancSend (line) { if (ancSock) for (const b of bcastAddrs()) ancSock.send(line, SYNC_PORT, b, () => {}) }
  function ancAskDisplays () {
    const body = 'PFSRQ,SKPI00'
    ancSend('$' + body + '*' + nmeaCs(body) + '\r\n')
  }
  // ---- the watch itself (item 74): same rules and timings as the displays (watch.ino)
  const W_OUT_MS = 5000, W_IN_MS = 10000, W_GPS_MAX = 10000, W_NOGPS_MS = 5000
  let w = { drag: false, noGps: false, outSince: 0, inSince: 0, noGpsSince: 0, dist: null, gpsAge: null }
  let awSeq = 0, noteKey = '', noteTimer = null
  function watchReset () { w = { drag: false, noGps: false, outSince: 0, inSince: 0, noGpsSince: 0, dist: null, gpsAge: null } }
  function gpsAgeMs () {
    const p = app.getSelfPath('navigation.position')
    if (!p || !p.value || typeof p.value.latitude !== 'number' || !p.timestamp) return null
    const t = Date.parse(p.timestamp); return isNaN(t) ? null : Math.max(0, Date.now() - t)
  }
  function watchStep () {
    const now = Date.now()
    if (!anc || !anc.on) { if (w.drag || w.noGps || w.outSince || w.noGpsSince) watchReset(); return }
    const age = gpsAgeMs(); w.gpsAge = age
    if (age === null || age > W_GPS_MAX) {   // no position: keep the drag alarm as it is, GPS-lost after 5 s more
      w.dist = null; w.outSince = w.inSince = 0
      if (!w.noGpsSince) w.noGpsSince = now
      if (!w.noGps && now - w.noGpsSince >= W_NOGPS_MS) { w.noGps = true; app.debug('ANCHOR ALARM: GPS lost') }
      return
    }
    if (w.noGps) app.debug('anchor GPS alarm cleared')
    w.noGps = false; w.noGpsSince = 0
    w.dist = ancDistance()
    if (w.dist === null) return
    if (w.dist > anc.radius) {
      w.inSince = 0; if (!w.outSince) w.outSince = now
      if (!w.drag && now - w.outSince >= W_OUT_MS) { w.drag = true; app.debug('ANCHOR ALARM: ' + w.dist + ' m from the anchor (limit ' + anc.radius + ' m)') }
    } else {
      w.outSince = 0; if (!w.inSince) w.inSince = now
      if (w.drag && now - w.inSince >= W_IN_MS) { w.drag = false; app.debug('anchor alarm cleared: back inside') }
    }
  }
  function notePublish (force) {   // notifications.navigation.anchor: phone apps (WilhelmSK, Freeboard ...)
    const on = anc && anc.on
    let state = 'normal', message = on ? 'Anchor watch: inside the circle' : 'Anchor up', method = []
    if (on && w.noGps) { state = 'alarm'; method = ['visual', 'sound']; message = 'Anchor watch: no GPS, drag alarm blind' }
    if (on && w.drag) {
      state = 'alarm'; method = ['visual', 'sound']
      message = 'Anchor dragging? ' + (w.dist !== null ? Math.round(w.dist) + ' m from the anchor' : 'no GPS now') + ' (circle ' + Math.round(anc.radius) + ' m)'
    }
    const key = state + '|' + (state === 'alarm' ? message : on)
    if (!force && key === noteKey) return
    noteKey = key
    app.handleMessage(ANCHOR_SRC, { updates: [{ values: [{ path: 'notifications.navigation.anchor', value: { state, method, message } }] }] })
  }
  function heartbeat () {   // $PFSAW: the displays use the Pi's verdict while this keeps coming
    if (!ancSock) return
    const on = !!(anc && anc.on)
    const flags = (on && w.drag ? 1 : 0) | (on && w.noGps ? 2 : 0)
    const body = ['PFSAW', 'SKPI00', ++awSeq, on ? 1 : 0, on ? anc.latS : 0, on ? anc.lonS : 0, anc ? anc.radS : 0, flags,
      on && w.dist !== null ? Math.round(w.dist * 10) : -1, w.gpsAge !== null ? Math.round(w.gpsAge / 1000) : -1].join(',')
    ancSend('$' + body + '*' + nmeaCs(body) + '\r\n')
  }
  function startAnchor () {
    ancSock = dgram.createSocket({ type: 'udp4', reuseAddr: true })
    ancSock.on('message', ancMessage)
    ancSock.on('error', e => app.error('anchor sync UDP ' + SYNC_PORT + ': ' + e.message))
    ancSock.bind(SYNC_PORT, () => { ancSock.setBroadcast(true); setTimeout(ancAskDisplays, 2000) })
    ancAsk = setInterval(ancAskDisplays, 5 * 60000)   // displays send only on a change: ask now and then
    let tick = 0
    ancTimer = setInterval(() => {   // every second: watch, notification; every 2 s: currentRadius + heartbeat
      try {
        watchStep(); notePublish(false)
        if (++tick % 2 === 0) {
          if (anc && anc.on) ancPublish([{ path: 'navigation.anchor.currentRadius', value: ancDistance() }])
          if (anc) heartbeat()   // only once the displays' anchor state is known
        }
      } catch (e) { app.error('anchor watch: ' + e.message) }
    }, 1000)
    noteTimer = setInterval(() => { try { if (anc) notePublish(true) } catch (e) {} }, 60000)   // fresh timestamp for apps
  }
  function stopAnchor () {
    if (ancTimer) clearInterval(ancTimer); if (ancAsk) clearInterval(ancAsk); if (noteTimer) clearInterval(noteTimer)
    ancTimer = ancAsk = noteTimer = null
    if (ancSock) { try { ancSock.close() } catch (e) {} ancSock = null }
    anc = null; ancMeta = false; ancLast = ''; noteKey = ''; watchReset()
  }

  // ---------------------------------------------------------------- magnetic variation (12 Dec 2026, item 104)
  // The GPS's RMC leaves the variation empty, so it's worked out here from the GPS position and today's date with the
  // world magnetic model (npm "geomagnetism", WMM2025, offline; installed in this plugin's folder). Published as
  // navigation.magneticVariation (radians, east +) once a minute, so headingTrue = headingMagnetic + variation.
  const MAGVAR_SRC = 'fairseas-magvar'
  let magvarTimer = null, magvarRetry = null, magvar = null, magvarMeta = false
  function magvarStep () {
    try {
      const p = app.getSelfPath('navigation.position.value')
      if (!p || typeof p.latitude !== 'number' || typeof p.longitude !== 'number') return
      const geomag = require('geomagnetism')
      const pt = geomag.model(new Date(), { allowOutOfBoundsModel: true }).point([p.latitude, p.longitude])
      if (typeof pt.decl !== 'number' || !isFinite(pt.decl)) return
      magvar = { deg: Math.round(pt.decl * 10) / 10, gauss: pt.f > 0 ? pt.f * 1e-5 : null, t: Date.now() }
      // $source named explicitly: without it Signal K's priority check sees an unknown source and the GPS's empty value wins
      const upd = { $source: 'fairseas-gnss.magvar', values: [{ path: 'navigation.magneticVariation', value: pt.decl * Math.PI / 180 }] }
      if (!magvarMeta) { upd.meta = [{ path: 'navigation.magneticVariation', value: { units: 'rad', description: 'Magnetic variation from the world magnetic model (WMM) at the GPS position, east positive' } }]; magvarMeta = true }
      app.handleMessage(MAGVAR_SRC, { updates: [upd] })
    } catch (e) { app.error('magnetic variation: ' + e.message) }
  }

  plugin.start = function (opts) {
    // item 121b: every 5 s until the first variation (the GPS position arrives a few seconds after start), then once a minute
    const magvarFirst = () => { magvarRetry = null; magvarStep(); if (!magvar) magvarRetry = setTimeout(magvarFirst, 5000) }
    magvarRetry = setTimeout(magvarFirst, 2000); magvarTimer = setInterval(magvarStep, 60000)
    onNmea = handle
    app.on('nmea0183', onNmea)
    startServer((opts && opts.port) || 3011)
    if (!opts || opts.anchorWatch !== false) startAnchor()   // off when fairseas-anchord keeps the watch: never two at once
    boxUrl = (opts && opts.boxUrl) || 'http://192.168.1.140'
    compassPoll(); compassTimer = setInterval(compassPoll, 1000)   // 1 s since item 123 (heel / pitch to the displays)
  }
  plugin.stop = function () {
    stopAnchor()
    if (compassTimer) clearInterval(compassTimer); compassTimer = null; compass = null
    if (magvarTimer) clearInterval(magvarTimer); magvarTimer = null; if (magvarRetry) clearTimeout(magvarRetry); magvarRetry = null; magvar = null; magvarMeta = false; fieldBad = false; fieldSince = 0; fieldMeta = false
    if (server) { server.close(); server = null }
    if (onNmea) app.removeListener('nmea0183', onNmea)
    onNmea = null; gsv = {}; part = {}; gsa = {}; fix = {}; metaSent = false
  }

  // own small web server (Signal K's /plugins/ pages need a login): GET / = page, GET /data = JSON; nothing else
  let server = null
  function startServer (port) {
    server = http.createServer((req, res) => {
      const u = (req.url || '/').split('?')[0]
      if (req.method !== 'GET') { res.writeHead(405); return res.end() }
      if (u === '/data') { res.writeHead(200, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' }); return res.end(JSON.stringify(snapshot())) }
      if (u === '/') { res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8', 'Cache-Control': 'no-store' }); return res.end(PAGE) }
      res.writeHead(404); res.end()
    })
    server.on('error', e => app.setPluginError('Web page port ' + port + ': ' + e.message))
    server.listen(port, () => app.setPluginStatus('Page on port ' + port))
  }

  const PAGE = `<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Compass and GNSS Satellites</title>
<style>
  :root { --bg:#0b131c; --card:#121d29; --line:#24313f; --txt:#e8edf3; --mut:#8b97a8;
          --GP:#4ea3ff; --GL:#ff6b6b; --GA:#3ccf7a; --GB:#f5b83d; --GQ:#c58cff; --GI:#5fd6d6; }
  * { box-sizing: border-box }
  body { margin:0; background:var(--bg); color:var(--txt); font:14px/1.4 system-ui,-apple-system,"Segoe UI",sans-serif }
  header { padding:14px 20px; border-bottom:1px solid var(--line); display:flex; gap:24px; align-items:baseline; flex-wrap:wrap }
  h1 { font-size:18px; margin:0 }
  .kv { color:var(--mut) } .kv b { color:var(--txt); font-weight:600; margin-left:4px }
  .stale { color:#ff6b6b; font-weight:600 }
  main { display:grid; grid-template-columns: minmax(300px,420px) 1fr; gap:20px; padding:20px }
  @media (max-width:900px) { main { grid-template-columns:1fr } }
  .card { background:var(--card); border:1px solid var(--line); border-radius:10px; padding:14px }
  .legend { display:flex; gap:14px; flex-wrap:wrap; margin-top:10px; color:var(--mut); font-size:13px }
  .legend i { display:inline-block; width:10px; height:10px; border-radius:50%; margin-right:5px; vertical-align:-1px }
  table { width:100%; border-collapse:collapse; font-variant-numeric:tabular-nums }
  th { text-align:left; color:var(--mut); font-weight:500; font-size:12px; text-transform:uppercase; letter-spacing:.04em; padding:6px 8px; border-bottom:1px solid var(--line) }
  td { padding:5px 8px; border-bottom:1px solid #18232f; vertical-align:middle }
  td.n { text-align:right }
  tr.off td { color:var(--mut) }
  .dot { display:inline-block; width:9px; height:9px; border-radius:50%; margin-right:7px }
  .bar { display:inline-block; height:8px; border-radius:4px; vertical-align:middle; margin-right:6px }
  .sig { color:var(--mut); font-size:12px; white-space:nowrap }
  .used { font-weight:600 }
  .sys td { background:#0f1924; color:var(--mut); font-size:12px; text-transform:uppercase; letter-spacing:.05em; padding-top:10px }
  .lbl { color:var(--mut); font-size:12px; letter-spacing:.05em }
  #rose { display:block; max-width:430px; margin:-6px auto 0 }
  .big { font-size:34px; font-weight:600; line-height:1.1; font-variant-numeric:tabular-nums }
  .mid { font-size:22px; font-weight:600; font-variant-numeric:tabular-nums }
  .sub { color:var(--mut); font-size:11px }
  .hinfo { color:var(--mut); font-size:13px; line-height:1.6; margin-top:10px; border-top:1px solid var(--line); padding-top:8px } .hinfo b { color:var(--txt); font-weight:600; margin-left:4px }
  .warn { color:#f5b83d } .ok { color:#3ccf7a }
</style></head><body>
<header><h1>Compass and GNSS Satellites</h1><span id="sum" class="kv"></span></header>
<main>
  <div>
  <div class="card" id="hcard">
    <svg id="rose" viewBox="-150 -113 300 253" width="100%"></svg>
    <div id="hinfo" class="hinfo"></div></div>
  <div class="card" style="margin-top:20px"><svg id="sky" viewBox="-110 -110 220 220" width="100%"></svg>
    <div class="legend" id="legend"></div>
    <div class="legend" style="flex-wrap:nowrap;white-space:nowrap"><span>&#9679; Solid: used</span><span>&#9675; Ring: in view</span><span>Size: strength</span></div></div>
  </div>
  <div class="card"><table><thead><tr><th>System</th><th class="n">ID</th><th>Fix</th><th class="n">Elev</th><th class="n">Azim</th><th>Signal (dB-Hz)</th><th>Bands</th></tr></thead>
    <tbody id="rows"></tbody></table></div>
</main>
<script>
const COL = s => getComputedStyle(document.documentElement).getPropertyValue('--' + s).trim() || '#aaa';
const NAMES = { GP:'GPS', GL:'GLONASS', GA:'Galileo', GB:'BeiDou', GQ:'QZSS', GI:'NavIC' };
const FIXQ = { 0:'no fix', 1:'GPS fix', 2:'DGPS fix', 4:'RTK fixed', 5:'RTK float', 6:'estimated' };
const MODE = { 1:'no fix', 2:'2D', 3:'3D' };
const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&':'&amp;', '<':'&lt;', '>':'&gt;', '"':'&quot;' }[c]));
const f = (v, d = 0) => v === null || v === undefined || isNaN(v) ? '–' : Number(v).toFixed(d);
function sky(list) {
  let s = '';
  for (const e of [0, 30, 60]) { const r = 100 * (90 - e) / 90; s += '<circle r="' + r + '" fill="none" stroke="#24313f"/>'; }
  s += '<line x1="-100" y1="0" x2="100" y2="0" stroke="#24313f"/><line x1="0" y1="-100" x2="0" y2="100" stroke="#24313f"/>';
  for (const [t, x, y] of [['N', 0, -103], ['E', 104, 4], ['S', 0, 110], ['W', -104, 4]])
    s += '<text x="' + x + '" y="' + y + '" fill="#8b97a8" font-size="8" text-anchor="middle">' + t + '</text>';
  for (const e of [30, 60]) s += '<text x="2" y="' + (-100 * (90 - e) / 90 + 7) + '" fill="#4a5868" font-size="6">' + e + '°</text>';
  for (const p of list) {
    if (p.el === null || p.az === null) continue;
    const r = 100 * (90 - p.el) / 90, a = p.az * Math.PI / 180, x = r * Math.sin(a), y = -r * Math.cos(a);
    const c = COL(p.sys), rad = 3 + Math.max(0, Math.min(45, p.snr || 0)) / 9;
    s += p.used ? '<circle cx="' + x + '" cy="' + y + '" r="' + rad + '" fill="' + c + '"/>'
                : '<circle cx="' + x + '" cy="' + y + '" r="' + rad + '" fill="none" stroke="' + c + '" stroke-width="1.2" opacity="' + (p.snr ? 1 : .5) + '"/>';
    s += '<text x="' + (x + rad + 1.5) + '" y="' + (y + 2.5) + '" fill="#c8d0da" font-size="6">' + p.prn + '</text>';
  }
  document.getElementById('sky').innerHTML = s;
}
// item 112: one drawing - heading number at the bow, yaw at the stern, heel gauge bottom-left, pitch gauge bottom-right
const T = (x, y, txt, size, col, w) => '<text x="' + x + '" y="' + y + '" fill="' + col + '" font-size="' + size + '"' + (w ? ' font-weight="' + w + '"' : '') +
  ' text-anchor="middle" stroke="var(--card)" stroke-width="4" paint-order="stroke" style="font-variant-numeric:tabular-nums">' + esc(txt) + '</text>';
// item 115: the drawing is built once and then only moved, so the card can turn smoothly (CSS transition, shortest way
// round) and the gauges can swing; the bottom of the ring is cut off (heading-up: astern isn't needed) and HEEL / YAW /
// PITCH sit larger in that space.
const TI = (id, ...a) => T(...a).replace('<text ', '<text id="' + id + '" ');
// item 128: a degree sign of its own, placed just right of the digits (numDeg), so the digits are centred on their marker
const DEG = (id, y, size) => '<text id="' + id + '" x="0" y="' + y + '" fill="#e8eef5" font-size="' + size + '" font-weight="700" stroke="var(--card)" stroke-width="4" paint-order="stroke">°</text>';
function numDeg(id, txt) {
  const t = document.getElementById(id), d = document.getElementById(id + 'D'), deg = /°$/.test(txt);
  t.textContent = deg ? txt.slice(0, -1) : txt; d.style.display = deg ? '' : 'none';
  if (deg) { try { const b = t.getBBox(); d.setAttribute('x', b.x + b.width) } catch (e) {} }
}
const TURN = 'transition:transform 1.9s ease-out, opacity .6s';
const R = { built: false, cont: null };   // cont: the heading unwrapped (359 -> 361, not back to 1) so the turn takes the short way
const CARD_LABELS = [];   // [element, card angle, radius, kind]
function roseBuild() {
  let s = '<defs><clipPath id="rclip"><rect x="-130" y="-130" width="260" height="160"/></clipPath></defs>';   // ring shown above y = 30, where the gauges start (item 120)
  s += '<g clip-path="url(#rclip)"><g id="rcard" style="' + TURN + '"><circle r="100" fill="none" stroke="#24313f" stroke-width="2"/>';
  for (let a = 0; a < 360; a += 10) {
    const big = a % 30 === 0, r0 = big ? 88 : 94, t = a * Math.PI / 180;
    s += '<line x1="' + (r0 * Math.sin(t)) + '" y1="' + (-r0 * Math.cos(t)) + '" x2="' + (100 * Math.sin(t)) + '" y2="' + (-100 * Math.cos(t)) + '" stroke="' + (big ? '#8b97a8' : '#3a4757') + '" stroke-width="' + (big ? 2 : 1) + '"/>';
  }
  const lab = (a, r, kind, inner) => { const t = a * Math.PI / 180; return '<g class="rlab" data-a="' + a + '" data-r="' + r + '" data-k="' + kind + '" style="transform:translate(' + (r * Math.sin(t)) + 'px,' + (-r * Math.cos(t)) + 'px);' + TURN + '">' + inner + '</g>'; };
  for (const [t, a] of [['N', 0], ['E', 90], ['S', 180], ['W', 270]])
    s += lab(a, 78, 'c', '<text y="6" fill="' + (t === 'N' ? '#ff6b6b' : '#8b97a8') + '" font-size="17" font-weight="600" text-anchor="middle">' + t + '</text>');
  for (let a = 30; a < 360; a += 30) if (a % 90) s += lab(a, 108, 'n', '<text y="4" fill="#6b7888" font-size="12.6" text-anchor="middle">' + a + '</text>');
  s += '</g></g>';
  s += '<g id="rboat"><path d="M0,-101 L-6,-111 L6,-111 Z" fill="#4ea3ff"/>' +   // lubber mark: the heading on the card
    // item 128 (as the displays, items 124-127): boat smaller (.8 -> .67), stern longer (to y 52), placed midway between
    // the heading and yaw numbers (measured: about 20 clear above and below; the web yaw number sits lower than the display's)
    '<g transform="translate(0,1) scale(.67)"><path d="M0,-56 C14,-36 17,-8 15,18 C14,34 11.5,46 9.5,52 L-9.5,52 C-11.5,46 -14,34 -15,18 C-17,-8 -14,-36 0,-56 Z" fill="#4ea3ff" fill-opacity=".85" stroke="#cfe4ff" stroke-width="1.5"/>' +
    '<line x1="0" y1="-30" x2="0" y2="30" stroke="#0b131c" stroke-width="1.5" opacity=".6"/><circle r="3" fill="#0b131c"/></g></g>';
  s += TI('rHdg', 0, -56, '–', 24, '#e8eef5', 700) + DEG('rHdgD', -56, 24);   // 2 lower (item 128); digits on the lubber mark, ° hanging right
  // bottom row: HEEL gauge (left), YAW (middle), PITCH gauge (right)
  // item 119: larger gauges, the number rides at the masthead; no value row - yaw's direction is in its label
  s += '<g transform="translate(-88,100) scale(1.4)">' + gaugeBuild('heel') + '</g>' + T(-88, 137, 'HEEL', 10, '#8b97a8');
  s += '<g transform="translate(88,100) scale(1.4)">' + gaugeBuild('pitch') + '</g>' + T(88, 137, 'PITCH', 10, '#8b97a8');
  s += TI('rYawV', 0, 72, '–', 22, '#e8eef5', 700) + TI('rYawD', 0, 88, 'YAW', 10, '#8b97a8');
  const el = document.getElementById('rose'); el.innerHTML = s;
  for (const g of el.querySelectorAll('.rlab')) CARD_LABELS.push([g, +g.dataset.a, +g.dataset.r, g.dataset.k]);
  R.built = true;
}
function gaugeBuild(kind) {   // heel: boat seen from astern; pitch: boat seen from the side (bow right)
  let s = '<path d="M-44,0 A44,44 0 0 1 44,0" fill="none" stroke="#24313f" stroke-width="2"/>';
  // item 117: scale ±15° across the arc - each degree drawn GAUGE_X times (15° -> 75°); ticks every 5°, "15" at the ends
  for (const d of [-15, -10, -5, 0, 5, 10, 15]) {
    const t = d * GAUGE_X * Math.PI / 180, big = d % 15 === 0, r0 = big ? 37 : 40;
    s += '<line x1="' + (r0 * Math.sin(t)) + '" y1="' + (-r0 * Math.cos(t)) + '" x2="' + (46 * Math.sin(t)) + '" y2="' + (-46 * Math.cos(t)) + '" stroke="' + (big ? '#8b97a8' : '#4a5868') + '" stroke-width="' + (big ? 2 : 1) + '"/>';
    if (d && big) s += '<text id="g15_' + kind + (d > 0 ? 'R' : 'L') + '" style="transition:opacity .4s" x="' + (30 * Math.sin(t)) + '" y="' + (-30 * Math.cos(t) + 3) + '" fill="#6b7888" font-size="9" text-anchor="middle">15</text>';
  }
  s += '<line x1="-44" y1="12" x2="44" y2="12" stroke="#24313f" stroke-dasharray="3 3"/>';
  // the boat turns about the arc's centre, so the mast points at the reading on the ticks; mast centred on both boats
  // pitch boat (item 119): stern near-vertical (left), bow raked (right); mast shortened to leave room for the number
  // item 128: masts 1.5 shorter (-13.5) so the masthead stays clear of the lowered number
  const shape = kind === 'heel' ? '<path d="M-18,6 L18,6 L12,16 L-12,16 Z M0,6 L0,-13.5" fill="#4ea3ff" stroke="#4ea3ff" stroke-width="2"/>'
                                : '<path d="M-23,5 L26,5 L14,15 L-22,15 Z M0,5 L0,-13.5" fill="#4ea3ff" stroke="#4ea3ff" stroke-width="2"/>';
  // the number at the masthead: carried round on the mast's angle, turned back so it stays upright; 1.5 lower (item 128),
  // digits centred on the mast, ° hanging right
  const num = '<g id="gn_' + kind + '" style="transform:rotate(0deg) translate(0px,-26px) rotate(0deg);transition:transform .8s ease-out, opacity .4s">' +
    '<text id="gt_' + kind + '" y="7.5" fill="#e8eef5" font-size="17" font-weight="700" text-anchor="middle" stroke="var(--card)" stroke-width="4" paint-order="stroke">–</text>' +
    DEG('gt_' + kind + 'D', 7.5, 17) + '</g>';
  return s + '<g id="g_' + kind + '" style="transform:rotate(0deg);transition:transform .8s ease-out, opacity .4s">' + shape + '</g>' + num;
}
const GAUGE_X = 5;
function gaugeSet(kind, deg) {
  const g = document.getElementById('g_' + kind), ok = deg !== null && deg !== undefined && !isNaN(deg);
  g.style.opacity = ok ? 1 : 0;   // beyond 15° the boat stops just past the end mark
  const n = document.getElementById('gn_' + kind); n.style.opacity = ok ? 1 : 0;
  const a = ok ? Math.max(-17, Math.min(17, kind === 'heel' ? deg : -deg)) * GAUGE_X : 0;
  if (ok) { g.style.transform = 'rotate(' + a + 'deg)'; n.style.transform = 'rotate(' + a + 'deg) translate(0px,-26px) rotate(' + (-a) + 'deg)'; }
  numDeg('gt_' + kind, ok ? (Math.abs(deg) < 0.5 ? '0' : f(Math.abs(deg), 0)) + '°' : '–');
  // the '15' at an end hides while the number is there
  document.getElementById('g15_' + kind + 'R').style.opacity = a > 50 ? 0 : 1; document.getElementById('g15_' + kind + 'L').style.opacity = a < -50 ? 0 : 1;
}
function rose(h, hTxt, yaw, heel, heelTxt, pitch, pitchTxt) {   // heading-up (item 114): the boat stays bow-up, the card turns
  if (!R.built) roseBuild();
  const has = h !== null && h !== undefined && !isNaN(h), w180 = d => ((d % 360) + 540) % 360 - 180;
  if (has) R.cont = R.cont === null ? h : R.cont + w180(h - R.cont);
  const c = R.cont === null ? 0 : R.cont;
  document.getElementById('rcard').style.transform = 'rotate(' + (-c) + 'deg)';
  for (const [g, a, r, k] of CARD_LABELS) {   // labels turn back by the same amount, so they stay upright all the way
    const t = a * Math.PI / 180, rel = Math.abs(w180(a - c));
    g.style.transform = 'translate(' + (r * Math.sin(t)) + 'px,' + (-r * Math.cos(t)) + 'px) rotate(' + c + 'deg)';
    // hidden where the ring is cut off; cardinal under the heading number faded, degree number under the lubber mark hidden
    g.style.opacity = rel > (k === 'c' ? 112 : 100) ? 0 : k === 'c' ? (has && rel < 28 ? .18 : 1) : (has && rel < 10 ? 0 : 1);
  }
  document.getElementById('rboat').style.display = has ? '' : 'none';
  numDeg('rHdg', hTxt);
  const ok = yaw !== null && yaw !== undefined && !isNaN(yaw), still = ok && Math.abs(yaw) < 0.5;   // whole degrees (item 121)
  document.getElementById('rYawV').textContent = ok ? (still ? '0' : f(Math.abs(yaw), 0)) + '°/s' : '–';   // label stays "YAW" (item 128)
  gaugeSet('heel', heel); gaugeSet('pitch', pitch);
}
function headingCard(H) {
  const b = H && H.box, sk = H && H.signalk;
  const hTxt = b && b.heading !== null ? (Math.round(b.heading) % 360) + '°' : '–';
  const heelTxt = b ? (Math.abs(b.roll) < 0.5 ? '0°' : f(Math.abs(b.roll), 0) + '° ' + (b.roll > 0 ? 'stbd' : 'port')) : '–';
  const pitchTxt = b ? (Math.abs(b.pitch) < 0.5 ? '0°' : f(Math.abs(b.pitch), 0) + '° ' + (b.pitch > 0 ? 'up' : 'down')) : '–';
  const yaw = b ? b.rot / 60 : null;
  rose(b && b.heading !== null ? b.heading : null, hTxt, yaw, b ? b.roll : null, heelTxt, b ? b.pitch : null, pitchTxt);
  let i = '';
  if (!b) i = '<span class="stale">' + esc((H && H.error) || 'No data from the GPS box') + '</span>';
  else {
    if (H.variation !== null && H.variation !== undefined && b.heading !== null)
      i += 'True<b>' + f(((b.heading + H.variation) % 360 + 360) % 360, 1) + '°</b> &nbsp; Variation<b>' + f(Math.abs(H.variation), 1) + '° ' + (H.variation >= 0 ? 'E' : 'W') + '</b><br>';
    i += 'Compass alone<b>' + f(b.mag, 1) + '°</b> &nbsp; Field<b>' + f(b.field, 2) + ' G</b> &nbsp; Offset<b>' + f(b.cal.mount, 1) + '°</b>' + (b.biasOk ? '' : ' &nbsp; Gyro<b class="warn">learning, keep still</b>') + '<br>';
    i += 'Calibration<b class="' + (b.cal.valid ? 'ok' : 'warn') + '">' + (b.cal.running === '3d' ? '3D running, coverage ' + (b.cal.coverage || []).map(v => v + '%').join(' / ') : b.cal.running ? 'circle running, turned ' + f(Math.abs(b.cal.turned)) + '°' :
      b.cal.valid ? '3D ' + (b.cal.has3d ? 'done' : 'not done') + ', circle ' + (b.cal.hasCircle ? 'done' : 'not done') + (b.cal.flip ? ' (mirrored, fixed)' : '') : 'not done (not sent to Signal K)') + '</b>';
    // the Signal K line only when it matters: calibrated (so it should be sent) but Signal K isn't getting it
    if (b.cal.valid && !b.cal.running && !sk) i += '<br>In Signal K<b class="stale">no heading arriving</b>';
  }
  document.getElementById('hinfo').innerHTML = i;
}
async function tick() {
  try {
    const d = await (await fetch('data', { cache: 'no-store' })).json(), x = d.fix;
    headingCard(d.heading);
    const t = x.time ? x.time.slice(0, 2) + ':' + x.time.slice(2, 4) + ':' + x.time.slice(4, 6) + ' UTC' : '–';
    document.getElementById('sum').innerHTML = (d.ok ? '' : '<span class="stale">No GPS data &nbsp;</span>') +
      'Fix<b>' + esc(FIXQ[x.quality] || '–') + (MODE[x.mode] ? ', ' + MODE[x.mode] : '') + '</b> &nbsp; Used<b>' + f(x.used) +
      '</b> &nbsp; In view<b>' + x.inView + '</b> &nbsp; HDOP<b>' + f(x.hdop, 2) + '</b> &nbsp; VDOP<b>' + f(x.vdop, 2) +
      '</b> &nbsp; PDOP<b>' + f(x.pdop, 2) + '</b> &nbsp; Accuracy<b>' + (x.accuracy ? '±' + f(x.accuracy.horizontal, 1) + ' m (alt ±' + f(x.accuracy.vertical, 1) + ' m)' : '–') + '</b> &nbsp; Altitude<b>' + f(x.altitude, 1) + ' m</b> &nbsp; Time<b>' + t + '</b>';
    sky(d.satellites);
    const per = {};
    for (const p of d.satellites) (per[p.sys] = per[p.sys] || { n: 0, u: 0 }), per[p.sys].n++, p.used && per[p.sys].u++;
    document.getElementById('legend').innerHTML = Object.keys(per).map(k =>
      '<span><i style="background:' + COL(k) + '"></i>' + esc(NAMES[k] || k) + ' ' + per[k].u + '/' + per[k].n + '</span>').join('');
    let rows = '', last = '';
    for (const p of d.satellites) {
      if (p.sys !== last) { last = p.sys; rows += '<tr class="sys"><td colspan="7">' + esc(NAMES[p.sys] || p.sys) + ' &nbsp; ' + per[p.sys].u + ' used of ' + per[p.sys].n + '</td></tr>'; }
      const w = Math.max(2, Math.min(50, p.snr || 0)) * 2.4;
      rows += '<tr class="' + (p.used ? '' : 'off') + '"><td><span class="dot" style="background:' + COL(p.sys) + ';opacity:' + (p.used ? 1 : .35) + '"></span>' + esc(p.system) + '</td>' +
        '<td class="n">' + p.prn + '</td><td class="' + (p.used ? 'used' : '') + '">' + (p.used ? 'used' : 'in view') + '</td>' +
        '<td class="n">' + f(p.el) + '°</td><td class="n">' + f(p.az) + '°</td>' +
        '<td>' + (p.snr ? '<span class="bar" style="width:' + w + 'px;background:' + COL(p.sys) + ';opacity:' + (p.used ? 1 : .45) + '"></span>' + p.snr : '<span class="sig">no signal</span>') + '</td>' +
        '<td class="sig">' + p.signals.map(s => esc(s.band) + (s.snr ? ' ' + s.snr : ' –')).join(' · ') + '</td></tr>';
    }
    document.getElementById('rows').innerHTML = rows;
  } catch (e) { document.getElementById('sum').innerHTML = '<span class="stale">Signal K not reachable</span>'; }
}
tick(); setInterval(tick, 2000);
</script></body></html>`

  return plugin
}
