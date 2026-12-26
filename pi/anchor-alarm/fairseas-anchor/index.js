/*
  FairSeas anchor plugin for Signal K. It works out the alarm distance from the rode and takes commands from the setup
  page and from chart apps. The watch itself runs in the service fairseas-anchord, outside Signal K: when Signal K
  stops, the watch goes on.

  It answers as "anchoralarm", the name Freeboard looks for, with the same commands as the Signal K Anchor Alarm plugin.
  That also means the two can't run side by side.

  It also follows the boats close by on AIS (boats.js) and reports them to the service, which makes the alarm. It only
  listens: nothing is ever sent to the boat's network or to the AIS unit.

  The boat page (fairseas-bridge, port 3080) reaches the same commands on a port of its own that only programs on the Pi
  itself can reach (127.0.0.1, "pagePort"). The bridge checks the page's PIN first. The setup stays in Signal K.

  Units inside: metres and radians.
*/
'use strict'
const http = require('http'), fs = require('fs'), path = require('path'), crypto = require('crypto'), geo = require('./geometry'), near = require('./boats')

const DEF = { bowHeight: 1.524, gpsToBow: 1.829, margin: 4.572, fromRode: true, fixedDistance: 40, sounderDepth: 0, units: 'ft', port: 3012, pagePort: 3013, ...near.DEF }
const ALIVE_MS = 6000, NOTE = 'notifications.system.anchorService'
const SPEED = Number(process.env.FAIRSEAS_TEST_SPEED) || 1   // tests only: the boats' clock runs faster
const KEEP_DAYS = 30
class Fail extends Error { constructor (code, m) { super(m); this.code = code } }

module.exports = function (app) {
  let page = null, said = [], dismissSeen = null
  let opt = Object.assign({}, DEF), st = null, stAt = 0, timer = null, armed = false, runs = null, startedAt = 0, busy = false
  let track = [], trackAt = 0, wasDown = false
  let boats = new near.Boats(), seenAt = new Map(), sentAt = 0, sentNo = 0, noteNo = 0, noteKey = '', last = null, armedBoat = false, dir = null, savedAt = 0, ownAt = 0
  const clock = () => performance.now() / 1000 * SPEED
  const agent = new http.Agent({ keepAlive: true, maxSockets: 2 })

  // ---------------------------------------------------------------- the service
  function call (path, body) {
    return new Promise((resolve, reject) => {
      const data = body === undefined ? null : JSON.stringify(body)
      const q = http.request({ host: '127.0.0.1', port: opt.port, path, method: data === null ? 'GET' : 'POST', agent, timeout: 3000, headers: data === null ? {} : { 'Content-Type': 'application/json', 'Content-Length': Buffer.byteLength(data) } }, (r) => {
        let b = ''; r.on('data', (d) => { b += d }); r.on('end', () => {
          let o; try { o = JSON.parse(b) } catch (e) { return reject(new Fail(502, 'The alarm service gave no valid answer')) }
          if (r.statusCode === 200) { st = o; stAt = Date.now(); resolve(o) } else reject(new Fail(r.statusCode, o.error || 'Refused'))
        })
      })
      q.on('timeout', () => q.destroy(new Error('timeout')))
      q.on('error', () => reject(new Fail(503, 'The alarm service isn\'t answering. Check the anchor on a display.')))
      q.end(data)
    })
  }
  const alive = () => st !== null && Date.now() - stAt < ALIVE_MS

  async function poll () {
    if (busy) return
    busy = true; try { await call('/state') } catch (e) {} busy = false
    if (!timer) return
    try { follow() } catch (e) { app.error('boats: ' + (e.stack || e)) }
    const a = alive(); if (!a && Date.now() - startedAt < ALIVE_MS) return
    if (a !== runs) tell(a)
    if (!a) return
    const n = st.anchor && st.anchor.on
    app.setPluginStatus(!st.anchor ? 'Waiting for the displays' : !n ? 'Anchor up' : st.alarm ? `ALARM: ${st.alarm === 'drag' ? 'outside the circle' : 'no GPS'}` : `Watching, ${st.distance} m out, alarm at ${st.anchor.radius} m`)
    keepTrack(); hearSilence(); hearDismiss()
  }
  // Dismiss pressed on a display reaches the service; the boat rules live here. Only for the alarm that was sounding then
  function hearDismiss () {
    if (!st || !st.boats) return
    const d = st.boats.dismiss
    if (dismissSeen === null) { dismissSeen = d ? d.seq : 0; return }   // the first state we see: one from before a restart is never acted on again
    if (!d || d.seq === dismissSeen) return
    dismissSeen = d.seq
    const al = last && last.alarm; if (!al || al.no !== d.no) return
    if (boats.dismiss(al.id)) { said.push(`Boat alarm dismissed (from ${d.by})`); sentAt = 0; follow() }
  }
  // Silence in Signal K (Freeboard and others) silences the watch itself, for its 2 minutes. Only after the notification has been
  // seen unsilenced there: one Silence can never be passed on twice and keep the alarm quiet
  function hearSilence () {
    const b = app.getSelfPath('notifications.navigation.anchor.neighbor.value')   // the same for the alarm for another boat
    if (!b || b.state !== 'alarm') armedBoat = true
    else if (!(b.status && (b.status.silenced || b.status.acknowledged))) armedBoat = true
    else if (armedBoat && st.boats && st.boats.sounding) { armedBoat = false; call('/silence', {}).catch((e) => app.debug(e.message)) }
    const n = app.getSelfPath('notifications.navigation.anchor.value'); if (!n || n.state !== 'alarm') { armed = true; return }
    if (!(n.status && (n.status.silenced || n.status.acknowledged))) { armed = true; return }
    if (armed && st.sounding) { armed = false; call('/silence', {}).catch((e) => app.debug(e.message)) }
  }
  function tell (a) {   // the service has stopped answering, or is back
    runs = a
    if (a) call('/publish', {}).catch(() => {})   // Signal K may have started later than the watch
    const anchored = !!(st && st.anchor && st.anchor.on)
    if (!a) app.setPluginError('The alarm service isn\'t answering')
    const value = a ? { state: 'normal', method: [], message: 'The anchor alarm service runs' }
      : { state: anchored ? 'alarm' : 'warn', method: anchored ? ['visual', 'sound'] : ['visual'], message: 'The anchor alarm service isn\'t answering' + (anchored ? '. The displays watch by themselves' : '') }
    app.handleMessage('anchoralarm', { updates: [{ values: [{ path: NOTE, value }] }] })
  }
  function keepTrack () {   // the swing since the drop, one point every 10 s, at most a day. Only for the page
    const down = !!(st.anchor && st.anchor.on); if (down !== wasDown) { track = []; trackAt = 0 }
    wasDown = down
    if (down && st.boat && Date.now() - trackAt >= 10000) { trackAt = Date.now(); track.push([st.boat.latitude, st.boat.longitude]); if (track.length > 8640) track.shift() }
  }

  // ---------------------------------------------------------------- boats close by
  const val = (v, k) => { const x = v && v[k]; return x && x.value !== undefined ? x.value : null }
  const at = (v, p) => p.split('.').reduce((o, k) => o ? o[k] : undefined, v)
  const nr = (x) => typeof x === 'number' && isFinite(x) ? x : null
  function reports () {   // every AIS report that came since the last look
    const all = app.getPath('vessels') || {}, out = [], mine = new Set([app.selfId, String(app.getSelfPath('mmsi') || '-'), opt.mmsi || '-'])
    for (const id in all) {
      const v = all[id]; if (mine.has(id) || mine.has(String(v.mmsi)) || id.endsWith(':' + (opt.mmsi || '-'))) continue
      const nav = v.navigation, p = nav && nav.position; if (!p || !p.value || nr(p.value.latitude) === null || nr(p.value.longitude) === null) continue
      const old = seenAt.get(id); if (old === p.timestamp) continue
      seenAt.set(id, p.timestamp); if (old === undefined && Math.abs(Date.now() - Date.parse(p.timestamp)) > 60000) continue   // from before
      const len = val(v.design, 'length'), d = val(v.design, 'beam'), c = val(nav, 'courseOverGroundTrue')
      out.push({ id: String(v.mmsi || id), name: typeof v.name === 'string' ? v.name.trim() : '', lat: p.value.latitude, lon: p.value.longitude, sog: nr(val(nav, 'speedOverGround')), cog: nr(c), hdg: nr(val(nav, 'headingTrue')),
        length: nr(len && typeof len === 'object' ? len.overall : len), beam: nr(d), fromBow: nr((at(v, 'sensors.ais.fromBow') || {}).value) })
    }
    if (seenAt.size > 2000) seenAt = new Map([...seenAt].slice(-1000))
    return out
  }
  function wind () {
    const t = fresh('environment.wind.directionTrue', 30); if (t !== null) return t
    const a = fresh('environment.wind.angleApparent', 30), h = heading(); return a !== null && h !== null ? a + h : null   // at anchor the same
  }
  const far = (m) => opt.units === 'm' ? Math.round(m) + ' m' : Math.round(m / 0.3048 / 10) * 10 + ' ft'
  function follow () {
    const now = clock(), rep = opt.ais === 'none' ? [] : reports(), a = st && st.anchor, ok = alive() && st.boat
    boats.step(now, ok ? { lat: st.boat.latitude, lon: st.boat.longitude, heading: heading(), gpsToBow: opt.gpsToBow, anchor: a && a.on ? { lat: a.latitude, lon: a.longitude } : null, drag: st.alarm === 'drag', wind: wind() } : null, rep, opt)
    if (ok && a && a.on) record(rep)
    last = boats.view(now, opt)
    if (!alive()) return
    const al = last.alarm, no = al ? al.no : 0; if (no === sentNo && Date.now() - sentAt < 2000 && !said.length) return
    const say = (n) => ({ gap: n.gap, brg: n.brg, dir: n.dir }), n = last.notes[last.notes.length - 1]
    const note = last.quiet && a && a.on ? { kind: 'no ais', gap: 0, brg: 0, dir: '', text: 'No boats on AIS any more. That is not "all clear"' } : n ? Object.assign(say(n), { kind: n.kind, text: n.kind === 'close' ? `Boat close: ${far(n.gap)} to the ${n.dir}` : n.kind === 'moving' ? `Neighbor moving: ${far(n.gap)} to the ${n.dir}` : `A boat that came closer stopped reporting: last ${far(n.gap)} to the ${n.dir}` }) : null
    if (note) { const k = note.kind + (n ? n.id + n.t : ''); if (k !== noteKey) { noteKey = k; noteNo++ } note.no = noteNo } else noteKey = ''
    sentAt = Date.now(); sentNo = no
    call('/boats', { mode: opt.ais, depth: depth(), setup: { bowHeight: opt.bowHeight, gpsToBow: opt.gpsToBow, margin: opt.margin, fromRode: opt.fromRode }, note,
      // never the other boat's name: with AIS websites it would give this boat's position to whoever reads the message
      alarm: al ? Object.assign(say(al), { no, min: al.min, inside: !!al.inside, count: al.count, text: (al.inside ? `Boat inside the limit: ${far(al.gap)} to the ${al.dir}` : `Boat closing from the ${al.dir}, ${far(al.gap)}, about ${al.min} min`) + (al.count > 1 ? `. ${al.count} boats` : '') }) : null,
      event: said.shift(),
      toward: last.toward ? Object.assign(say(last.toward), { text: `Toward a boat ${far(last.toward.gap)} to the ${last.toward.dir}` }) : null,
      boats: last.boats.slice().sort((x, y) => (y.status === 'closing') - (x.status === 'closing') || x.gap - y.gap).slice(0, 8).map((b) => ({ latitude: b.latitude, longitude: b.longitude, heading: b.heading, length: b.length, status: b.status, gap: b.gap, name: b.name }))
    }).catch(() => {})
    if (Date.now() - savedAt > 60000) { savedAt = Date.now(); keep() }
  }
  // what is known about the boats, for a short restart of Signal K
  function keep () { if (!dir) return; try { fs.writeFileSync(dir + '/boats.tmp', JSON.stringify({ at: Date.now(), up: opt.ais, d: boats.dump(clock()) })); fs.renameSync(dir + '/boats.tmp', dir + '/boats.json') } catch (e) { app.debug('boats.json: ' + e.message) } }
  function recall () { try { const o = JSON.parse(fs.readFileSync(dir + '/boats.json', 'utf8')), gone = (Date.now() - o.at) / 1000; if (gone >= 0 && gone < 600) boats.load(o.d, clock(), gone * SPEED) } catch (e) {} }
  // a recording for tests: where the boats close by lay, only while at anchor, without names, deleted after 30 days
  function record (rep) {
    if (!dir) return
    const t = new Date().toISOString(), out = rep.map((r) => JSON.stringify({ t, id: crypto.createHash('sha256').update(r.id).digest('hex').slice(0, 10), la: r.lat, lo: r.lon, s: r.sog, c: r.cog, h: r.hdg, l: r.length, b: r.beam, f: r.fromBow }))
    if (Date.now() - ownAt >= 10000) { ownAt = Date.now(); out.push(JSON.stringify({ t, id: 'own', la: st.boat.latitude, lo: st.boat.longitude, h: heading(), w: wind() })) }
    if (out.length) fs.appendFile(path.join(dir, 'boats-' + t.slice(0, 10) + '.jsonl'), out.join('\n') + '\n', () => {})
  }
  function tidy () { try { for (const f of fs.readdirSync(dir)) if (/^boats-.*\.jsonl$/.test(f) && Date.now() - fs.statSync(path.join(dir, f)).mtimeMs > KEEP_DAYS * 86400000) fs.unlinkSync(path.join(dir, f)) } catch (e) {} }

  // ---------------------------------------------------------------- what the boat knows
  function fresh (path, seconds) {
    const v = app.getSelfPath(path); if (!v || typeof v.value !== 'number' || !isFinite(v.value)) return null
    return Date.now() - Date.parse(v.timestamp) < seconds * 1000 ? v.value : null
  }
  function depth () {   // from the waterline
    const s = fresh('environment.depth.belowSurface', 60); if (s !== null) return s
    const t = fresh('environment.depth.belowTransducer', 60); return t !== null ? t + opt.sounderDepth : null
  }
  function heading () {
    const t = fresh('navigation.headingTrue', 10); if (t !== null) return t
    const m = fresh('navigation.headingMagnetic', 10), v = fresh('navigation.magneticVariation', 3600); return m !== null && v !== null ? m + v : null
  }
  // without any depth the water counts as 0 m deep: the longest reach, so no false alarm from it
  function fromRode (rode, d) {
    if (d !== undefined && !(d >= 0 && d <= 100)) throw new Fail(400, 'The depth must be between 0 and 100 m')
    const measured = d === undefined ? depth() : d, reach = geo.reach(rode, measured === null ? 0 : measured, opt)
    if (reach === null) throw new Fail(400, 'The rode is shorter than the depth plus the bow height')
    return { reach, radius: geo.alarmAt(rode, reach) }
  }

  // ---------------------------------------------------------------- commands
  function num (v, n) {
    if (v === undefined || v === null) return undefined
    const x = Number(v); if (v === '' || typeof v === 'boolean' || !isFinite(x)) throw new Fail(400, n + ' isn\'t a number')
    return x
  }
  function withRode (c, rode, d) {
    if (rode === undefined) return c
    c.rode = rode
    if (rode > 0) { const r = fromRode(rode, d); if (opt.fromRode && c.radius === undefined) c.radius = r.radius }
    return c
  }
  const cmd = {
    drop (b, by) {
      const c = withRode({ action: 'drop', by, radius: num(b.radius, 'The alarm distance') }, num(b.rodeLength, 'The rode'), num(b.depth, 'The depth'))
      if (c.radius === undefined) c.radius = opt.fixedDistance
      const h = heading(); if (h !== null && opt.gpsToBow > 0) { c.ahead = opt.gpsToBow; c.heading = h }
      return call('/anchor', c)
    },
    rode (b, by) {
      const r = num(b.length !== undefined ? b.length : b.rodeLength, 'The rode'); if (r === undefined) throw new Fail(400, 'No rode given')
      return call('/anchor', withRode({ action: 'set', by }, r, num(b.depth, 'The depth')))
    },
    async radius (b, by) {
      let r = num(b.radius, 'The alarm distance')
      if (r === undefined) {   // none given: where the boat is now, plus the margin
        const s = await call('/state'); if (s.distance === null) throw new Fail(400, 'No distance to the anchor now')
        r = Math.max(10, Math.ceil(s.distance + opt.margin))
      }
      return call('/anchor', { action: 'set', radius: r, by })
    },
    manual (b, by) {   // already lying to the anchor: the mark goes ahead along the heading, by the reach of this rode
      const rode = num(b.rodeLength, 'The rode'), h = heading(); if (!(rode > 0)) throw new Fail(400, 'No rode given')
      if (h === null) throw new Fail(409, 'No heading now, so the anchor can\'t be placed ahead of the boat')
      const r = fromRode(rode, num(b.anchorDepth, 'The depth'))
      return call('/anchor', { action: 'drop', rode, radius: opt.fromRode ? r.radius : opt.fixedDistance, ahead: r.reach, heading: h, by })
    },
    move (b, by) {
      const p = b.position; if (!p || typeof p.latitude !== 'number' || typeof p.longitude !== 'number') throw new Fail(400, 'No position given')
      return call('/anchor', { action: 'move', lat: p.latitude, lon: p.longitude, by })
    },
    place (b, by) {   // a drop at a given position
      const p = b.position; if (!p || typeof p.latitude !== 'number' || typeof p.longitude !== 'number') throw new Fail(400, 'No position given')
      return call('/anchor', { action: 'drop', lat: p.latitude, lon: p.longitude, radius: opt.fixedDistance, by })
    },
    raise: (b, by) => call('/anchor', { action: 'raise', by }),
    silence: () => call('/silence', {}),
    raiseStale: () => call('/raise-stale', {}),
    keepStale: () => call('/keep-stale', {}),
    dismissBoat (b, by) {   // the boat alarm ends; a new one only if that boat comes 10 m closer, or again after it left its limit
      const al = last && last.alarm; if (!al) throw new Fail(409, 'No boat alarm now')
      if (!boats.dismiss(b.id !== undefined ? String(b.id) : al.id)) throw new Fail(409, 'No boat alarm now')
      said.push(`Boat alarm dismissed (from ${by})`); sentAt = 0; follow(); return Promise.resolve(st)
    },
    ignoreBoat (b) { if (!boats.ignore(String(b.id), b.ignore !== false)) throw new Fail(404, 'That boat isn\'t in the list any more'); sentAt = 0; follow(); return Promise.resolve(st) }
  }
  async function run (name, b, by) { const s = await cmd[name](b, by); keepTrack(); return s }

  // the boat page's port: only the commands of the anchor itself, never the setup, and only from the Pi itself
  const PAGE = { drop: 'drop', rode: 'rode', radius: 'radius', move: 'move', raise: 'raise', silence: 'silence', ignoreBoat: 'ignoreBoat', dismissBoat: 'dismissBoat', raiseStale: 'raiseStale', keepStale: 'keepStale' }
  function pageServer () {
    const s = http.createServer((q, r) => {
      const send = (c, o) => { r.writeHead(c, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' }); r.end(JSON.stringify(o)) }
      const name = q.url.split('?')[0].slice(1)
      if (q.method === 'GET' && name === 'view') return send(200, view())
      if (q.method !== 'POST' || !Object.prototype.hasOwnProperty.call(PAGE, name)) return send(404, { message: 'Not found' })
      let b = ''; q.on('data', (d) => { b += d; if (b.length > 4096) q.destroy() })
      q.on('end', () => {
        let o; try { o = b ? JSON.parse(b) : {} } catch (e) { return send(400, { message: 'Not JSON' }) }
        if (!o || typeof o !== 'object') o = {}
        Promise.resolve().then(() => run(PAGE[name], o, 'boat page')).then(
          (x) => send(200, { saved: !x.saveError, anchor: x.anchor, alarm: x.alarm }),
          (e) => { if (!e.code) app.error(e); send(e.code || 500, { message: e.message }) })
      })
    })
    s.on('error', (e) => app.error('boat page port ' + opt.pagePort + ': ' + e.message))
    s.listen(opt.pagePort, '127.0.0.1'); return s
  }

  function view () {
    const d = depth(), a = st && st.anchor
    return { serviceRuns: alive(), service: st, options: opt, depth: d, heading: heading(), scope: a && a.on && a.rode > 0 && d !== null ? Math.round(geo.scope(a.rode, d, opt) * 10) / 10 : null, track, near: last, limits: near.LIM }
  }
  function settings (b) {
    const n = Object.assign({}, opt), lim = { bowHeight: [0, 10], gpsToBow: [0, 40], margin: [0, 50], fixedDistance: [10, 150], sounderDepth: [0, 5], ...near.LIM }
    for (const k in lim) {
      if (b[k] === undefined) continue
      const v = num(b[k], k); if (v === undefined || v < lim[k][0] || v > lim[k][1]) throw new Fail(400, `${k} must be between ${lim[k][0]} and ${lim[k][1]}${/Min$/.test(k) ? ' minutes' : ' m'}`)
      n[k] = v
    }
    if (b.fromRode !== undefined) n.fromRode = b.fromRode === true
    for (const k of ['limitAuto', 'nearer']) if (b[k] !== undefined) n[k] = b[k] === true
    if (b.ais !== undefined) { if (!['both', 'receive', 'none'].includes(b.ais)) throw new Fail(400, 'Unknown choice for AIS on this boat'); n.ais = b.ais }
    if (b.mmsi !== undefined) { const m = String(b.mmsi).trim(); if (m && !/^\d{9}$/.test(m)) throw new Fail(400, 'The AIS number (MMSI) has 9 digits'); n.mmsi = m }
    if (b.units !== undefined) n.units = b.units === 'm' ? 'm' : 'ft'
    return n
  }

  return {
    id: 'anchoralarm',
    name: 'FairSeas Anchor',
    description: 'Setup and control of the FairSeas anchor alarm. The watch itself runs in its own service.',
    schema: {
      type: 'object',
      description: 'Easier on the FairSeas Anchor page under Webapps. All lengths here are in metres.',
      properties: {
        bowHeight: { type: 'number', title: 'Bow height above water (m)', default: DEF.bowHeight },
        gpsToBow: { type: 'number', title: 'GPS box behind the bow (m)', default: DEF.gpsToBow },
        margin: { type: 'number', title: 'Margin when the alarm distance is set from where the boat is now (m)', default: DEF.margin },
        fromRode: { type: 'boolean', title: 'Alarm distance from the rode', default: true },
        fixedDistance: { type: 'number', title: 'Alarm distance when no rode is given (m)', default: DEF.fixedDistance },
        sounderDepth: { type: 'number', title: 'Depth sounder below the waterline (m)', default: 0 },
        units: { type: 'string', title: 'Units on the page', enum: ['ft', 'm'], default: 'ft' },
        ais: { type: 'string', title: 'AIS on this boat', enum: ['both', 'receive', 'none'], enumNames: ['Sends and receives', 'Receives only', 'None'], default: 'both' },
        mmsi: { type: 'string', title: 'Your AIS number (MMSI)', default: '' },
        boatLength: { type: 'number', title: 'Boat length (m)', default: near.DEF.boatLength },
        limitAuto: { type: 'boolean', title: 'Limit for other boats: 4 times the boat length', default: true },
        limitFixed: { type: 'number', title: 'Limit for other boats when fixed (m)', default: near.DEF.limitFixed },
        nearer: { type: 'boolean', title: 'Boats that already lie closer get a limit of their own', default: true },
        nearerBy: { type: 'number', title: 'That limit: this much nearer than they came by themselves (m)', default: near.DEF.nearerBy },
        learnMin: { type: 'number', title: 'Time to learn that distance (minutes)', default: 30 },
        actMin: { type: 'number', title: 'Time to act (minutes)', default: 10 },
        within: { type: 'number', title: 'Follow boats within (m)', default: near.DEF.within },
        port: { type: 'number', title: 'Port of the alarm service', default: DEF.port },
        pagePort: { type: 'number', title: 'Port for the boat page, on the Pi only (0 = off)', default: DEF.pagePort }
      }
    },
    start (o) {
      opt = Object.assign({}, DEF, o); st = null; stAt = 0; runs = null; armed = armedBoat = false; startedAt = Date.now(); boats = new near.Boats(); seenAt = new Map(); last = null; noteKey = ''
      try { dir = app.getDataDirPath(); fs.mkdirSync(dir, { recursive: true }); recall(); tidy() } catch (e) { dir = null; app.error('no folder for the boats: ' + e.message) }
      app.setPluginStatus('Looking for the alarm service')
      timer = setInterval(poll, 1000)
      if (opt.pagePort > 0) page = pageServer()
      const put = (path, f) => app.registerPutHandler('vessels.self', path, (ctx, p, value, cb) => {
        Promise.resolve().then(() => f(value)).then(() => cb({ state: 'COMPLETED', statusCode: 200 }), (e) => cb({ state: 'COMPLETED', statusCode: e.code || 500, message: e.message }))
        return { state: 'PENDING' }
      })
      put('navigation.anchor.position', (v) => v === null ? run('raise', {}, 'chart app') : run(st && st.anchor && st.anchor.on ? 'move' : 'place', { position: v }, 'chart app'))
      put('navigation.anchor.maxRadius', (v) => run('radius', { radius: v }, 'chart app'))
      put('navigation.anchor.rodeLength', (v) => run('rode', { length: v }, 'chart app'))
    },
    stop () { clearInterval(timer); timer = null; if (last) keep(); if (page) { page.close(); page = null } },
    registerWithRouter (router) {
      const read = router.access ? router.access('readonly') : router, write = router.access ? router.access('readwrite') : router
      const route = (path, name) => write.post(path, (q, r) => {
        const b = q.body && typeof q.body === 'object' ? q.body : {}
        Promise.resolve().then(() => run(name, b, b.by === 'page' ? 'anchor page' : 'chart app')).then(
          (s) => r.json({ state: 'COMPLETED', statusCode: 200, saved: !s.saveError, anchor: s.anchor, alarm: s.alarm }),
          (e) => { if (!e.code) app.error(e); r.status(e.code || 500).json({ state: 'FAILED', statusCode: e.code || 500, message: e.message }) })
      })
      // the commands of the Signal K Anchor Alarm plugin
      route('/dropAnchor', 'drop'); route('/setRadius', 'radius'); route('/setRodeLength', 'rode')
      route('/setManualAnchor', 'manual'); route('/setAnchorPosition', 'move'); route('/raiseAnchor', 'raise')
      // ours
      route('/silence', 'silence'); route('/raiseStale', 'raiseStale'); route('/keepStale', 'keepStale')
      route('/ignoreBoat', 'ignoreBoat'); route('/dismissBoat', 'dismissBoat')
      read.get('/view', (q, r) => r.json(view()))
      router.post('/settings', (q, r) => {   // without access(): Signal K asks for an administrator
        let n; try { n = settings(q.body || {}) } catch (e) { return r.status(e.code || 500).json({ message: e.message }) }
        app.savePluginOptions(n, (err) => { if (err) return r.status(500).json({ message: 'Not saved: ' + err.message }); opt = n; r.json(view()) })
      })
    }
  }
}
