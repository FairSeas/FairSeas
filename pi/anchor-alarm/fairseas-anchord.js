/*
  FairSeas anchor alarm service (fairseas-anchord). Step 1 of the smart anchor: the same alarm rules as the displays
  (watch.ino) and the fairseas-gnss plugin, but in its own process, so the watch doesn't depend on Signal K.

  Position   NMEA 0183 straight from the GPS box (UDP 10112), else from the boat's gateway (UDP 1456).
             Every datagram of the GPS box can be passed on to Signal K (gps.forward), because Signal K opens its UDP
             port for itself alone and the two can't share 10112.
             The box's question "are you there" ($PFSGP) is answered with $PFSGA, so that it can send straight to the Pi.
  Displays   UDP 1458: hears $PFSSY / $PFSAN (the anchor), $PFSAS (Silence) and $PFSAD (Dismiss a boat alarm), asks with $PFSRQ, sends the $PFSAW heartbeat
             and $PFSAX (setup, Silence, boats close by: alarm and notes) every 2 s, and $PFSAB (one per boat) every 6 s.
             Displays with older firmware ignore $PFSAX, $PFSAB and $PFSAS.
             Everything also goes straight to each display heard (a router may hold broadcasts back), and what one display tells
             the others ($PFSSY, $PFSUN, $PFSAS, $PFSSP, $PFSRQ) is passed on straight to them. Newer displays say every 10 s that
             they are there ($PFSHI, answered with $PFSHA). Repeats and late copies are known by their number and ignored.
  Signal K   deltas to its UDP input: navigation.anchor.* and notifications.navigation.anchor. Nothing waits for it.
  Local API  127.0.0.1 only: GET /state, POST /silence, POST /raise-stale, POST /keep-stale, POST /publish, and POST /anchor with
             {action: drop|set|move|raise, ...} (used by the Signal K plugin). An anchor set here is sent to the displays.
             POST /boats: the plugin follows the boats on AIS and reports here every 2 s. This service makes the alarm.
  State      state.json, written on every change (new file, forced to disk, renamed; the one before is kept as
             state.prev.json). After a restart the watch goes on at once, and an alarm that was on sounds again.

  Timers use the monotonic clock: the Pi has no clock of its own, so after a power cut the date can jump by hours.
  Whether a saved anchor is old is judged by GPS time. No packages needed. Nothing is ever sent to the boat's network.

  node fairseas-anchord.js [config.json]
*/
'use strict'
const dgram = require('dgram'), http = require('http'), fs = require('fs'), os = require('os'), path = require('path')
const { execFile } = require('child_process')

const CFG = {
  stateDir: '/var/lib/fairseas-anchor',
  gps: { port: 10112, forward: { host: '127.0.0.1', port: 10114 } },   // forward: null = don't pass on
  backup: { port: 1456 },                                              // null = no backup
  sync: { port: 1458, sendPort: 1458, to: null },                      // to: null = every network's broadcast address
  signalk: { host: '127.0.0.1', port: 10111 },                         // null = don't publish
  api: { port: 3012 },
  staleHours: 24, staleMeters: 500,
  watchdog: true
}
if (process.argv[2]) {
  const c = JSON.parse(fs.readFileSync(process.argv[2], 'utf8'))
  for (const k in c) CFG[k] = c[k] && typeof c[k] === 'object' && CFG[k] ? Object.assign({}, CFG[k], c[k]) : c[k]
}

// the rules: same numbers as watch.ino
const OUT_MS = 5000, IN_MS = 10000, GPS_MAX = 10000, NOGPS_MS = 5000, SILENCE_MS = 120000
const BOX_FRESH = 4000          // the GPS box is used while its last fix is younger than this, else the backup
const ID = 'SKPI00'

const mono = () => Math.round(performance.now())
const log = (s) => console.log(s)
const cs = (b) => { let c = 0; for (let i = 0; i < b.length; i++) c ^= b.charCodeAt(i); return c.toString(16).toUpperCase().padStart(2, '0') }
const line = (b) => '$' + b + '*' + cs(b) + '\r\n'
function fields (s) {   // a sentence with a right checksum -> its fields, else null
  s = s.trim(); const star = s.lastIndexOf('*')
  if ((s[0] !== '$' && s[0] !== '!') || star < 0 || cs(s.slice(1, star)) !== s.slice(star + 1, star + 3).toUpperCase()) return null
  return s.slice(1, star).split(',')
}
function meters (la1, lo1, la2, lo2) {
  const r = Math.PI / 180, a = Math.sin((la2 - la1) * r / 2) ** 2 + Math.cos(la1 * r) * Math.cos(la2 * r) * Math.sin((lo2 - lo1) * r / 2) ** 2
  return Math.round(2 * 6371000 * Math.asin(Math.sqrt(a)) * 10) / 10
}

// ---------------------------------------------------------------- state
let anc = null          // { on, lat, lon, radius, rode, latS, lonS, radS, rodeS }  (the texts exactly as a display sent them)
                        // by: 'command' when it was set through the API; old: the states those commands replaced
let drag = false, noGps = false
let silenceUntil = 0    // monotonic
let stale = null        // { meters, hours }: an old anchor far away after a restart; the question is on, the alarm isn't
let outSince = 0, inSince = 0, noGpsSince = 0, dist = null, gpsAge = null
let restored = false, firstCheck = false, startedAt = mono(), saveError = null, savedGps = null, lastLog = []
function event (s) { log(s); lastLog.push({ utc: new Date().toISOString(), text: s }); if (lastLog.length > 50) lastLog.shift() }
function watchReset () { drag = noGps = false; boatNo = 0; outSince = inSince = noGpsSince = 0; dist = null; silenceUntil = 0; stale = null }
const silenced = () => silenceUntil > mono()

// the boats close by, as the plugin sees them. It stops with Signal K: the alarm then stays 3 minutes, and a note says so
const BOATS_MS = 15000, BOATS_HOLD = 180000
let nb = null, nbAt = 0, nbWanted = false, boatNo = 0, boatSounding = false, dismissReq = null, lastDismiss = ''
const following = () => nb !== null && mono() - nbAt < BOATS_MS
const boatAlarm = () => anc && anc.on && !stale && nb && nb.alarm && mono() - nbAt < BOATS_HOLD ? nb.alarm : null
const boatsLost = () => !!(anc && anc.on && nbWanted && !following() && mono() > 60000)
const sounding = () => !!(anc && anc.on && !stale && (drag || noGps) && !silenced())

const FILE = path.join(CFG.stateDir, 'state.json'), PREV = path.join(CFG.stateDir, 'state.prev.json'), TMP = path.join(CFG.stateDir, 'state.tmp')
function fsyncDir () { try { const d = fs.openSync(CFG.stateDir, 'r'); try { fs.fsyncSync(d) } finally { fs.closeSync(d) } } catch (e) {} }
function save () {
  const fix = stale || firstCheck ? null : position()   // until the saved anchor is judged, its own fix and time are kept
  const body = JSON.stringify({ v: 1, anc, drag, noGps, stale: !!stale, boats: nbWanted, silenceLeft: Math.max(0, silenceUntil - mono()), silenceEnd: silenced() ? Date.now() + silenceUntil - mono() : 0, fix: fix && fix.gpsT ? { lat: fix.lat, lon: fix.lon, gpsT: fix.gpsT } : savedGps })
  try {
    const fd = fs.openSync(TMP, 'w', 0o600)
    try { fs.writeSync(fd, JSON.stringify({ sum: cs(body), body }) + '\n'); fs.fsyncSync(fd) } finally { fs.closeSync(fd) }
    if (readState(FILE)) { try { fs.unlinkSync(PREV) } catch (e) {} try { fs.linkSync(FILE, PREV) } catch (e) {} }   // only a good one is kept
    fs.renameSync(TMP, FILE); fsyncDir()
    if (saveError) event('State can be saved again'); saveError = null
  } catch (e) { if (!saveError) event('STATE NOT SAVED: ' + e.message); saveError = e.message }
}
function readState (f) {
  try {
    const o = JSON.parse(fs.readFileSync(f, 'utf8')); if (cs(o.body) !== o.sum) return null
    const s = JSON.parse(o.body); if (s.v !== 1) return null
    if (s.anc && s.anc.on && !(isFinite(s.anc.lat) && isFinite(s.anc.lon) && s.anc.radius > 0)) return null
    return s
  } catch (e) { return null }
}
function restore () {
  fs.mkdirSync(CFG.stateDir, { recursive: true })
  let s = readState(FILE)
  if (!s) { s = readState(PREV); if (s) event('state.json can\'t be read, using the one before it') }
  if (!s) { event('No saved watch: asking the displays'); return }
  anc = s.anc; savedGps = s.fix || null; nbWanted = !!s.boats
  if (anc && anc.on) {
    restored = true; firstCheck = true; drag = !!s.drag; noGps = !!s.noGps
    // a silence runs on to its clock time, but never longer than what was left of it
    if (s.silenceEnd) { const left = Math.min(s.silenceLeft, s.silenceEnd - Date.now()); if (left > 0) silenceUntil = mono() + left }
    event('Anchor watch goes on after a restart' + (drag ? ', the alarm was on' : ''))
  } else event('Started, anchor up')
}

// ---------------------------------------------------------------- position
const src = { box: { name: 'GPS box', t: 0 }, backup: { name: 'boat GPS', t: 0 } }
function deg (v, h) { const n = parseFloat(v); if (!isFinite(n)) return NaN; const d = Math.floor(n / 100); return (d + (n - d * 100) / 60) * (h === 'S' || h === 'W' ? -1 : 1) }
function nmea (text, s) {
  for (const l of text.split(/\r?\n/)) {
    const f = fields(l); if (!f) continue
    let la, lo; const ty = f[0].slice(-3)
    if (ty === 'RMC' && f[2] === 'A') { la = deg(f[3], f[4]); lo = deg(f[5], f[6]) }
    else if (ty === 'GGA' && +f[6] > 0) { la = deg(f[2], f[3]); lo = deg(f[4], f[5]) }
    else if (ty === 'GLL' && (!f[6] || f[6] === 'A')) { la = deg(f[1], f[2]); lo = deg(f[3], f[4]) }
    else continue
    if (!isFinite(la) || !isFinite(lo) || Math.abs(la) > 90 || Math.abs(lo) > 180 || (la === 0 && lo === 0)) continue
    s.lat = la; s.lon = lo; s.t = mono(); s.n = (s.n || 0) + 1
    if (ty === 'RMC') {
      const d = /^(\d\d)(\d\d)(\d\d)$/.exec(f[9] || ''), h = /^(\d\d)(\d\d)(\d\d)/.exec(f[1] || '')
      if (d && h) s.gpsT = Date.UTC(2000 + +d[3], +d[2] - 1, +d[1], +h[1], +h[2], +h[3])
    }
  }
}
function position () {   // the newest usable fix: the box while it is fresh, else the backup, else whichever is younger
  const now = mono(), b = src.box, k = src.backup
  if (b.t && now - b.t < BOX_FRESH) return b
  if (k.t && now - k.t < GPS_MAX && k.t > b.t) return k
  return b.t >= k.t ? (b.t ? b : null) : k
}

// ---------------------------------------------------------------- the rules, every second
function step () {
  const now = mono(), p = position(); gpsAge = p ? now - p.t : null
  if (!anc || !anc.on) return
  const was = key()
  if (gpsAge === null || gpsAge > GPS_MAX) {   // no position: the drag alarm stays as it is; GPS-lost after 5 s more
    dist = null; outSince = inSince = 0
    if (!noGpsSince) noGpsSince = gpsAge === null ? Math.max(1, Math.min(now, startedAt + GPS_MAX)) : now
    if (!noGps && now - noGpsSince >= NOGPS_MS) { noGps = true; silenceUntil = 0; event('ANCHOR ALARM: GPS lost') }
  } else {
    if (noGps) event('GPS back')
    noGps = false; noGpsSince = 0
    dist = meters(p.lat, p.lon, anc.lat, anc.lon)
    const out = dist > anc.radius
    if (firstCheck) {   // the first position after a restart
      firstCheck = false
      const hours = savedGps && p.gpsT ? (p.gpsT - savedGps.gpsT) / 3600000 : 0
      if (out && hours > CFG.staleHours && dist > CFG.staleMeters) { stale = { meters: Math.round(dist), hours: Math.round(hours) }; event(`Saved anchor is ${stale.hours} h old and ${stale.meters} m away: raise it?`) }
      else if (out && !drag) { drag = true; silenceUntil = 0; event(`ANCHOR ALARM after a restart: ${dist} m from the anchor (limit ${anc.radius} m)`) }
      else if (!out) event('Watching again after a restart, inside the circle')
    }
    if (stale) { if (!out) { stale = null; event('Back inside the saved circle: watching') } }
    else if (out) {
      inSince = 0; if (!outSince) outSince = now
      if (!drag && now - outSince >= OUT_MS) { drag = true; silenceUntil = 0; event(`ANCHOR ALARM: ${dist} m from the anchor (limit ${anc.radius} m)`) }
    } else {
      outSince = 0; if (!inSince) inSince = now
      if (drag && now - inSince >= IN_MS) { drag = false; event('Anchor alarm cleared: back inside') }
    }
  }
  if (key() !== was) { save(); publish() } else if ((sounding() && !skSounding) || (boatSounds() && !boatSounding)) publish()   // a silence has run out
}
const key = () => [drag, noGps, !!stale].join()

// ---------------------------------------------------------------- displays
let sync = null, awSeq = Math.floor(Date.now() / 1000) % 1e8 * 2, askedAt = -1e9, shared = null, pushAt = 0, pushed = -1e9
let sySeq = Math.floor(Date.now() / 1000) % 1e9   // a display ignores a number it has just seen from the same sender
function ask () { askedAt = mono(); asker = null; toDisplays(['PFSRQ', ID, ++awSeq].join(',')) }
// An anchor set here goes to the displays in their own settings message. That one also carries sail plan, reef and shallow
// alarm: those are repeated exactly as last heard, and nothing is sent before a display has told them.
function pushAnchor () {
  pushAt = 0; if (!anc || stale) return
  if (!shared) { pushAt = mono() + 10000; ask(); return }
  const mute = Math.max(0, Math.round((shared.muteEnd - mono()) / 1000))
  const m = ['PFSSY', ID, ++sySeq, shared.f[0], shared.f[1], mute, shared.f[3], shared.f[4], anc.on ? 1 : 0, anc.latS, anc.lonS, anc.radS, anc.rodeS, -1, Math.round(anc.rode * 100), 0, changedAt === null ? LONG : Math.max(0, Math.min(LONG, mono() - changedAt))].join(',')
  pushed = mono(); toDisplays(m); setTimeout(() => toDisplays(m), 200)   // UDP can drop: twice, as the displays do
}
const sig = (a) => a.on ? [1, a.latS, a.lonS, a.radS, a.rodeS].join() : '0'
const spot = (s) => s.split(',').slice(0, 3).join()
function addrs () {
  if (CFG.sync.to) return CFG.sync.to
  const out = []
  for (const l of Object.values(os.networkInterfaces())) for (const a of l || []) {
    if (a.family !== 'IPv4' || a.internal) continue
    const ip = a.address.split('.').map(Number), m = a.netmask.split('.').map(Number); out.push(ip.map((b, i) => b | (~m[i] & 255)).join('.'))
  }
  return out
}
function toDisplays (b) {
  if (!sync) return
  const all = addrs(); for (const a of all) sync.send(line(b), CFG.sync.sendPort, a, () => {})
  for (const a of straight()) if (!all.includes(a)) sync.send(line(b), CFG.sync.sendPort, a, () => {})
}
// The displays heard: address -> { id, at, hello }. One that says hello is dropped 45 s after its last one, an older one after an hour.
const near = new Map(), seen = new Map(), told = new Map()
let asker = null   // the display that asked last (null: this service did)
function straight (not) {
  for (const [a, d] of near) if (mono() - d.at > (d.hello ? 45000 : 3600000)) near.delete(a)
  return [...near.keys()].filter((a) => a !== not)
}
function met (id, from, hello) {
  if (!from || !/^\w{4,7}$/.test(id)) return
  const was = near.get(from.address); if (!was && near.size >= 12) return
  near.set(from.address, { id, at: mono(), hello: hello || !!(was && was.hello) })
  if (!was && !shared) setTimeout(() => { if (!shared) ask() }, 300)   // the first display after a restart: ask it at once
}
// A copy of a message already handled, or an older one that was held up on the way? The number counts up per sender. A display with
// older firmware starts at 0 again after a restart: it then asks ($PFSRQ without a number), and that clears what was seen of it.
const LATE_MS = 90000
function late (type, from, seq) {
  const k = type + from, e = seen.get(k)
  if (e && mono() - e.at < LATE_MS && seq <= e.seq && e.seq - seq <= 50) return true
  if (!e && seen.size > 100) seen.clear()
  seen.set(k, { seq, at: mono() }); return false
}
// An answer to a question, not a change? Newer displays say so in the last field; an older one repeats what it said before.
const said = (f) => f.filter((x, i) => i !== 2 && i < 15 && !(f[0] === 'PFSSY' && i === 5)).join()
function isAnswer (f) {
  if (f[0] === 'PFSSY' && f.length >= 16) return f[15] === '1'
  const was = told.get(f[0] + f[1]); return mono() - askedAt < 2500 && (was === undefined || was === said(f))
}
// The anchor a display names is the one it already named before another display changed it: it has missed that change. It gets the
// anchor as it is now, and the watch goes on. (Before 27 Dec 2026 such a display could raise the anchor for all.)
function behind (f) {
  if (ageOf(f) !== null || (f[0] !== 'PFSAN' && !(f[0] === 'PFSSY' && f.length >= 14 && isAnswer(f)))) return false   // newer displays: older()
  const s = f[0] === 'PFSAN' ? f.slice(2, 7) : f.slice(8, 13), g = s[0] === '1' ? s.join() : '0'
  if (!anc || stale || !anc.from || anc.from === f[1] || g === sig(anc) || anchorTold.get(f[1]) !== g) return false
  if (mono() - pushed > 3000) { event(`Display ${f[1]} had missed the last anchor change: told it`); pushAnchor() }
  return true
}
const anchorTold = new Map()
// Newer displays say how long ago their settings changed. The newest change wins; a display with an older one is told the last.
const LONG = 2000000000   // ms: longer ago than anything here, or not known
let changedAt = null      // when the anchor last changed (null: not known, after a restart)
const ageOf = (f) => { const a = f[0] === 'PFSSY' ? f[16] : f[7]; return /^\d{1,10}$/.test(a || '') ? Number(a) : null }
function older (f) {
  const a = ageOf(f), s = f[0] === 'PFSAN' ? f.slice(2, 7) : f.slice(8, 13)
  if (a === null || !anc || changedAt === null || mono() - a >= changedAt || (s[0] === '1' ? s.join() : '0') === sig(anc)) return false
  if (mono() - pushed > 3000) { event(`Display ${f[1]} had an older anchor setting: told it the last one`); pushAnchor() }
  return true
}
// Pass a display's message on to the others. An answer to a question goes only to the one that asked: a display that has missed
// something must not give its old settings to all.
function relay (f, text, from) {
  if (!sync || !from) return
  let to = straight(from.address)
  if (f[0] === 'PFSSY' || f[0] === 'PFSUN') {
    if (isAnswer(f)) to = to.filter((a) => a === asker)
    told.set(f[0] + f[1], said(f))
  }
  const all = addrs(), b = text.trim() + '\r\n', go = () => { for (const a of to) if (!all.includes(a) && sync) sync.send(b, CFG.sync.sendPort, a, () => {}) }
  go(); const e = seen.get(f[0] + f[1]), q = e && e.seq
  setTimeout(() => { const n = seen.get(f[0] + f[1]); if (n && n.seq === q) go() }, 250)   // once more, unless there is a newer one
}
function fromDisplay (text, from) {
  const f = fields(text); if (!f || f.length < 2 || f[1] === ID) return
  if (f[0] === 'PFSHI') { met(f[1], from, true); if (sync && from && /^\d{1,10}$/.test(f[2] || '')) sync.send(line(['PFSHA', ID, f[2]].join(',')), CFG.sync.sendPort, from.address, () => {}); return }
  if (!/^PFS(SY|UN|AS|SP|AD|AN|RQ)$/.test(f[0])) return
  met(f[1], from, false)
  if (f[0] === 'PFSRQ') {
    const older = f.length < 3   // older firmware: no number, so copies within 1.5 s count as one
    if (late('PFSRQ', f[1], older ? Math.floor(mono() / 1500) : Number(f[2]))) return
    if (older) for (const t of ['PFSSY', 'PFSUN', 'PFSAS', 'PFSSP', 'PFSAD']) seen.delete(t + f[1])
    asker = from ? from.address : null; relay(f, text, from)
  } else if (f[0] !== 'PFSAN') {
    if (!/^\d{1,10}$/.test(f[2] || '') || late(f[0], f[1], Number(f[2]))) return
    if (behind(f) || (f[0] === 'PFSSY' && older(f))) return
    if (f[0] !== 'PFSAD') relay(f, text, from)
  } else if (behind(f) || older(f)) return
  let st
  if (f[0] === 'PFSAS' && f.length >= 4) {   // Silence on a display counts for all. It comes twice
    if (f[1] + f[2] === lastSilence) return
    lastSilence = f[1] + f[2]; silence(`display ${f[1]}`); return
  }
  if (f[0] === 'PFSAD' && f.length >= 4) {   // Dismiss of a boat alarm on a display: the plugin acts on it (it comes twice)
    if (f[1] + f[2] === lastDismiss) return
    lastDismiss = f[1] + f[2]; const a = boatAlarm()
    if (a && Number(f[3]) === a.no) { dismissReq = { seq: (dismissReq ? dismissReq.seq : 0) + 1, no: a.no, by: `display ${f[1]}` }; publish() }
    return
  }
  if (f[0] === 'PFSRQ') { askedAt = mono(); if (anc && anc.by === 'command') pushAt = mono() + 300; return }   // a display has just started
  if (f[0] === 'PFSSY' && f.length >= 8) { const k = f.slice(3, 8); if (k.every((x) => /^\d+$/.test(x))) shared = { f: k, muteEnd: mono() + Number(k[2]) * 1000 } }
  if (f[0] === 'PFSSY' && f.length >= 14) st = [f[8], f[9], f[10], f[11], f[12]]
  else if (f[0] === 'PFSAN' && f.length >= 7) st = f.slice(2, 7)
  else return
  if (f[1] === ID) return
  const on = st[0] === '1', lat = Number(st[1]) / 1e7, lon = Number(st[2]) / 1e7, radius = Number(st[3]), rode = Number(st[4])
  if (st[0] !== '0' && st[0] !== '1') return
  if (on && (!isFinite(lat) || !isFinite(lon) || Math.abs(lat) > 90 || Math.abs(lon) > 180 || (lat === 0 && lon === 0) || !(radius > 0))) return
  const cm = f[0] === 'PFSSY' && /^\d+$/.test(f[14] || '') ? Number(f[14]) / 100 : null   // newer displays also send the rode in cm
  anchorTold.set(f[1], on ? st.join() : '0')
  const n = { from: f[1], on, lat, lon, radius, rode: cm !== null ? cm : isFinite(rode) ? rode : 0, latS: on ? st[1] : '0', lonS: on ? st[2] : '0', radS: st[3], rodeS: st[4] }
  const old = anc, same = old && ['on', 'latS', 'lonS', 'radS', 'rodeS'].every((k) => old[k] === n[k]) && (cm === null || Math.abs(old.rode - cm) < 0.01)
  if (same) return
  if (old && old.by === 'command') {   // an anchor set here isn't undone by a display that missed it
    const before = old.old || [], s = sig(n), reply = f[0] === 'PFSAN' || mono() - askedAt < 2500   // a reply, not a tap
    const late = reply ? before.includes(s) : on && spot(s) !== spot(sig(old)) && before.some((b) => spot(b) === spot(s))
    if (late) { if (mono() - pushed > 3000) { event(`Display ${f[1]} still had the anchor from before: told the new one`); pushAnchor() } return }
  }
  anc = n; changedAt = mono() - (ageOf(f) || 0)
  if (!old || old.on !== on || old.latS !== n.latS || old.lonS !== n.lonS) {   // dropped, moved or raised: start afresh
    watchReset(); firstCheck = false
    event(on ? (old && old.on ? 'Anchor moved' : 'Anchor down') + `, alarm at ${radius} m (from display ${f[1]})` : `Anchor up (from display ${f[1]})`)
  } else event(`Alarm distance ${radius} m, rode ${n.rode} m (from display ${f[1]})`)
  save(); publish()
}
// ---------------------------------------------------------------- Silence: one for all alarms, wherever it is pressed
let lastSilence = ''
function silence (by) {
  if (!anc || !anc.on || !(drag || noGps || boatAlarm())) return false
  silenceUntil = mono() + SILENCE_MS; event('Silenced for 2 minutes' + (by ? ` (from ${by})` : '')); save(); publish(); extra(); return true
}

// ---------------------------------------------------------------- boats close by
const num0 = (v, lo, hi, d) => typeof v === 'number' && isFinite(v) ? Math.min(hi, Math.max(lo, v)) : d
const word = (v, n) => String(v === undefined || v === null ? '' : v).replace(/[^\w .-]/g, '').slice(0, n)
const NOTES = ['', 'close', 'moving', 'no ais', 'lost']
function boats (b) {
  const was = following(), way = nb && nb.toward ? nb.toward.dir : '', g = (x) => ({ gap: num0(x.gap, 0, 5000, 0), brg: num0(x.brg, -7, 7, 0), dir: word(x.dir, 12) })
  nb = { mode: ['both', 'receive', 'none'].includes(b.mode) ? b.mode : 'none',
    alarm: b.alarm ? Object.assign(g(b.alarm), { no: Math.round(num0(b.alarm.no, 1, 1e6, 1)), min: num0(b.alarm.min, 0, 99, 1), inside: b.alarm.inside === true, count: Math.round(num0(b.alarm.count, 1, 99, 1)), text: String(b.alarm.text || 'Boat closing').slice(0, 120) }) : null,
    note: b.note && NOTES.includes(b.note.kind) ? Object.assign(g(b.note), { kind: b.note.kind, no: Math.round(num0(b.note.no, 0, 1e6, 0)), text: String(b.note.text || '').slice(0, 120) }) : null,
    toward: b.toward ? Object.assign(g(b.toward), { text: String(b.toward.text || '').slice(0, 60) }) : null,
    setup: b.setup && typeof b.setup === 'object' ? b.setup : {}, depth: num0(b.depth, 0, 200, null),
    list: (Array.isArray(b.boats) ? b.boats : []).slice(0, 8).filter((x) => isFinite(x.latitude) && isFinite(x.longitude)) }
  nbAt = mono()
  if (typeof b.event === 'string' && b.event) event(b.event.slice(0, 120))   // e.g. a Dismiss on the boat page
  const want = nb.mode !== 'none'; if (want !== nbWanted) { nbWanted = want; save() }
  if (!was && want) event('Following the boats close by')
  const a = boatAlarm(), no = a ? a.no : 0
  if (no && no !== boatNo) { silenceUntil = 0; event('BOAT ALARM: ' + a.text) } else if (!no && boatNo) event('No boat is coming closer any more')
  if (no !== boatNo) { boatNo = no; publish(); extra(); sendBoats() } else if (drag && nb.toward && nb.toward.dir !== way) { publish(); extra() }   // the anchor alarm now says what is in the way
}
const DEG = (r) => Math.round((r * 180 / Math.PI + 360) % 360)
const boatSounds = () => !!boatAlarm() && !silenced()
// $PFSAX,id,seq,version,silence s,bow cm,GPS to bow cm,margin cm,from rode 0/1,depth cm | -1,rode cm,boat alarm no,gap dm,bearing,minutes,
//        note 0..6,gap dm,bearing,AIS 0 none 1 receives 2 both,note no
function extra () {
  if (!anc) return
  const s = nb ? nb.setup : {}, cm = (v, d) => Math.round(num0(v, 0, 100, d) * 100), a = boatAlarm(), w = following() && anc.on ? nb : null
  const t = anc.on && drag && w && w.toward, n = t ? t : w ? w.note : null, kind = t ? 6 : boatsLost() ? 4 : n ? [0, 1, 2, 3, 5][NOTES.indexOf(n.kind)] : 0
  toDisplays(['PFSAX', ID, ++awSeq, 1, anc.on ? Math.max(0, Math.round((silenceUntil - mono()) / 1000)) : 0, cm(s.bowHeight, 1.524), cm(s.gpsToBow, 1.829), cm(s.margin, 4.572), s.fromRode === false ? 0 : 1, w && nb.depth !== null ? Math.round(nb.depth * 100) : following() && nb.depth !== null ? Math.round(nb.depth * 100) : -1, Math.round(anc.rode * 100),
    a ? a.no : 0, a ? Math.round(a.gap * 10) : 0, a ? DEG(a.brg) : 0, a ? a.min : 0, kind, n && kind !== 4 ? Math.round(n.gap * 10) : 0, n && kind !== 4 ? DEG(n.brg) : 0, nb ? ['none', 'receive', 'both'].indexOf(nb.mode) : 0, n && !t ? n.no || 0 : 0].join(','))
}
const STATUS = { ok: 0, new: 0, passing: 0, moving: 1, closing: 2, lost: 3, ignored: 4 }
function sendBoats () {   // a few ms apart: the displays have a small receive buffer
  const l = following() ? nb.list : [], q = ++awSeq
  if (!l.length) return toDisplays(['PFSAB', ID, q, 0, 0].join(','))
  l.forEach((b, i) => setTimeout(() => toDisplays(['PFSAB', ID, q, l.length, i, Math.round(b.latitude * 1e7), Math.round(b.longitude * 1e7), typeof b.heading === 'number' ? DEG(b.heading) : -1, Math.round(num0(b.length, 3, 400, 15) * 10), STATUS[b.status] || 0, Math.round(num0(b.gap, 0, 5000, 0) * 10), word(b.name, 14)].join(',')), i * 40))
}

// ---------------------------------------------------------------- commands from the Signal K plugin
class Refused extends Error {}
function command (c) {
  const num = (v, n, lo, hi) => { if (typeof v !== 'number' || !isFinite(v) || v < lo || v > hi) throw new Refused(`${n} must be between ${lo} and ${hi}`); return v }
  const by = String(c.by || 'Signal K').replace(/[^\w .-]/g, '').slice(0, 30)
  const old = anc, down = old && old.on
  let lat = down ? old.lat : 0, lon = down ? old.lon : 0, on = true
  let radius = old ? old.radius : 40, rode = old ? old.rode : 0
  if (c.radius !== undefined) radius = Math.round(num(c.radius, 'Alarm distance (m)', 10, 150))   // the displays use whole metres, 10 to 150
  if (c.rode !== undefined) rode = num(c.rode, 'Rode (m)', 0, 100)
  if (c.action === 'drop' || c.action === 'move') {
    if (c.action === 'move' && !down) throw new Refused('The anchor is not down')
    if (c.action === 'drop' && c.rode === undefined) rode = 0
    if (c.lat !== undefined || c.lon !== undefined) { lat = num(c.lat, 'Latitude', -90, 90); lon = num(c.lon, 'Longitude', -180, 180); if (lat === 0 && lon === 0) throw new Refused('No valid position') } else {
      const p = position(); if (!p || mono() - p.t > GPS_MAX) throw new Refused('No GPS position now')
      lat = p.lat; lon = p.lon
      if (c.ahead) { const h = num(c.heading, 'Heading (rad)', -7, 7), a = num(c.ahead, 'Distance ahead (m)', 0, 150); lat += a * Math.cos(h) / 111194.93; lon += a * Math.sin(h) / 111194.93 / Math.cos(p.lat * Math.PI / 180) }
    }
  } else if (c.action === 'raise') { if (!old) throw new Refused('The anchor is not known yet'); on = false } else if (c.action === 'set') { if (!down) throw new Refused('The anchor is not down') } else throw new Refused('Unknown action')
  const latS = on ? String(Math.round(lat * 1e7)) : '0', lonS = on ? String(Math.round(lon * 1e7)) : '0'
  anc = { on, lat, lon, radius, rode, latS, lonS, radS: String(radius), rodeS: String(Math.round(rode)), by: 'command', old: old ? [...(old.by === 'command' ? old.old || [] : []), sig(old)].slice(-20) : ['0'] }
  changedAt = mono()
  if (c.action !== 'set') { watchReset(); firstCheck = false }
  event({ drop: 'Anchor down', move: 'Anchor mark moved', raise: 'Anchor up', set: 'Changed' }[c.action] + (on ? `, alarm at ${radius} m, rode ${Math.round(rode * 10) / 10} m` : '') + ` (from ${by})`)
  save(); publish(); pushAnchor(); step()
}

// nothing while the stale question is open, nor after a restart until the first position is checked: the displays then keep
// their own watch, and an "all well" from here can never quiet an alarm a display already has
function heartbeat () {
  if (!anc || stale || (firstCheck && !drag && !noGps)) return
  const on = anc.on, flags = (on && drag ? 1 : 0) | (on && noGps ? 2 : 0)
  toDisplays(['PFSAW', ID, ++awSeq, on ? 1 : 0, anc.latS, anc.lonS, anc.radS, flags, on && dist !== null ? Math.round(dist * 10) : -1, gpsAge !== null ? Math.round(gpsAge / 1000) : -1].join(','))
}

// ---------------------------------------------------------------- Signal K (one way, nothing depends on it)
const out = dgram.createSocket('udp4'); out.on('error', () => {})
function delta (values) { if (CFG.signalk) out.send(JSON.stringify({ updates: [{ source: { label: 'fairseas-anchord' }, values }] }), CFG.signalk.port, CFG.signalk.host, () => {}) }
function note () {
  if (stale) return { state: 'warn', method: ['visual'], message: `Anchor still down? The saved anchor is ${stale.meters} m away` }
  if (anc && anc.on && drag) return { state: 'alarm', method: silenced() ? ['visual'] : ['visual', 'sound'], message: 'Anchor dragging? ' + (dist !== null ? Math.round(dist) + ' m from the anchor' : 'no GPS now') + ` (circle ${Math.round(anc.radius)} m)` + (following() && nb.toward ? '. ' + nb.toward.text : '') }
  if (anc && anc.on && noGps) return { state: 'alarm', method: silenced() ? ['visual'] : ['visual', 'sound'], message: 'Anchor watch: no GPS, drag alarm blind' }
  return { state: 'normal', method: [], message: anc && anc.on ? 'Anchor watch: inside the circle' : 'Anchor up' }
}
function bearing () {   // from the boat to the anchor, radians true
  const p = position(); if (dist === null || !p) return null
  const a = Math.atan2((anc.lon - p.lon) * Math.cos(anc.lat * Math.PI / 180), anc.lat - p.lat); return Math.round((a < 0 ? a + 2 * Math.PI : a) * 1000) / 1000
}
const NB = 'notifications.navigation.anchor.neighbor'
function boatNote () {
  const a = boatAlarm(); if (a) return { state: 'alarm', method: silenced() ? ['visual'] : ['visual', 'sound'], message: a.text }
  if (boatsLost()) return { state: 'warn', method: ['visual'], message: 'Not following other boats' }
  if (anc && anc.on && following() && nb.note) return { state: 'warn', method: ['visual'], message: nb.note.text }
  return { state: 'normal', method: [], message: 'No boat coming closer' }
}
let skSounding = false, skBoat = ''
function publish () {
  if (!anc) return
  // Signal K keeps an alarm silenced until it gets worse. So when it has to sound (again), a warning goes first
  const s = sounding(); if (s && !skSounding) delta([{ path: 'notifications.navigation.anchor', value: { state: 'warn', method: ['visual'], message: note().message } }])
  skSounding = s
  const bs = boatSounds(), bn = boatNote(); if (bs && !boatSounding) delta([{ path: NB, value: { state: 'warn', method: ['visual'], message: bn.message } }])
  boatSounding = bs; skBoat = JSON.stringify(bn)
  delta([{ path: 'navigation.anchor.position', value: anc.on ? { latitude: anc.lat, longitude: anc.lon } : null },
    { path: 'navigation.anchor.maxRadius', value: anc.radius }, { path: 'navigation.anchor.rodeLength', value: anc.on && anc.rode > 0 ? anc.rode : null },
    { path: 'navigation.anchor.currentRadius', value: anc.on ? dist : null },
    // also used by the Signal K anchor plugins (anchoralarm, hoekens-anchor-alarm) and the apps made for them
    { path: 'navigation.anchor.state', value: anc.on ? 'on' : 'off' }, { path: 'navigation.anchor.bearingTrue', value: anc.on ? bearing() : null },
    { path: 'navigation.anchor.watchZone', value: anc.on ? { type: 'circle', radius: anc.radius } : null }, { path: 'notifications.navigation.anchor', value: note() }, { path: NB, value: bn }])
}

// ---------------------------------------------------------------- sockets: one that can't open is tried again, the rest goes on
const ports = {}
function listen (name, port, onMsg, onUp) {
  const s = dgram.createSocket({ type: 'udp4', reuseAddr: true })
  s.on('message', (b, from) => { try { onMsg(b, from) } catch (e) { event(name + ': ' + e.message) } })
  s.on('error', (e) => { if (ports[name] !== e.message) event(`${name}: UDP ${port} ${e.message}, trying again`); ports[name] = e.message; try { s.close() } catch (x) {} if (name === 'displays') sync = null; setTimeout(() => listen(name, port, onMsg, onUp), 5000) })
  s.bind(port, () => { ports[name] = 'ok'; if (onUp) onUp(s) })
}

// ---------------------------------------------------------------- local API
function state () {
  const p = position()
  return { anchor: anc ? { on: anc.on, latitude: anc.on ? anc.lat : null, longitude: anc.on ? anc.lon : null, radius: anc.radius, rode: anc.rode, by: anc.by || 'display' } : null,
    boat: p && mono() - p.t <= GPS_MAX ? { latitude: p.lat, longitude: p.lon } : null, displaysHeard: !!shared, displaysStraight: straight().length, distance: dist, alarm: drag ? 'drag' : noGps ? 'no gps' : null, sounding: sounding(), boats: { following: following(), lost: boatsLost(), alarm: boatAlarm(), sounding: boatSounds(), dismiss: dismissReq }, silenceLeft: Math.max(0, Math.round((silenceUntil - mono()) / 1000)), stale,
    gps: p ? { source: p.name, age: Math.round((mono() - p.t) / 100) / 10 } : null, restored, uptime: Math.round(mono() / 1000), ports, saveError, events: lastLog }
}
function api () {
  const srv = http.createServer((q, r) => {
    const send = (c, o) => { r.writeHead(c, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' }); r.end(JSON.stringify(o)) }
    const u = q.url.split('?')[0]
    if (q.method === 'POST' && (u === '/anchor' || u === '/boats')) {
      let b = ''; q.on('data', (d) => { b += d; if (b.length > 16384) q.destroy() })
      q.on('end', () => { try { (u === '/boats' ? boats : command)(JSON.parse(b)); send(200, state()) } catch (e) { if (!(e instanceof Refused || e instanceof SyntaxError)) event('Command failed: ' + e.message); send(400, { error: e.message }) } })
      return
    }
    if (q.method === 'GET' && u === '/state') return send(200, state())
    if (q.method === 'POST' && u === '/publish') { skSounding = boatSounding = false; publish(); return send(200, state()) }   // Signal K has just started
    if (q.method === 'POST' && u === '/silence') {
      return silence('') ? send(200, state()) : send(409, { error: 'no alarm' })
    }
    if (q.method === 'POST' && u === '/keep-stale' && stale) { stale = null; drag = true; event('Saved anchor kept: the watch is on'); save(); publish(); return send(200, state()) }
    if (q.method === 'POST' && u === '/raise-stale' && stale) {
      watchReset(); anc = Object.assign({}, anc, { on: false, latS: '0', lonS: '0' }); event('Saved anchor raised'); save(); publish(); return send(200, state())
    }
    send(404, { error: 'not found' })
  })
  srv.on('error', (e) => { event('API: ' + e.message); setTimeout(api, 5000) })
  srv.listen(CFG.api.port, '127.0.0.1')
}

// ---------------------------------------------------------------- systemd watchdog: told only while the rules really run
let lastStep = 0
function alive () { if (CFG.watchdog && process.env.NOTIFY_SOCKET && mono() - lastStep < 3000) execFile('systemd-notify', ['WATCHDOG=1'], () => {}) }
process.on('uncaughtException', (e) => { console.error('crash: ' + (e.stack || e)); process.exit(1) })
for (const s of ['SIGTERM', 'SIGINT']) process.on(s, () => { save(); process.exit(0) })

// The GPS box asks once a second whether its data gets here ($PFSGP,<n>); the answer ($PFSGA,<n>) lets it send straight to the
// Pi instead of to every device. Answered only from here, so "the Pi answers" means this service really receives.
function boxAsks (b, from) {
  if (b.length > 40 || b.toString('latin1', 0, 7) !== '$PFSGP,') return false
  const f = fields(b.toString('latin1'))
  if (f && /^\d{1,10}$/.test(f[1])) out.send(line('PFSGA,' + f[1]), from.port, from.address, () => {})
  return true
}

restore()
listen('gps box', CFG.gps.port, (b, from) => { if (boxAsks(b, from)) return; if (CFG.gps.forward) out.send(b, CFG.gps.forward.port, CFG.gps.forward.host, () => {}); nmea(b.toString('latin1'), src.box) })
if (CFG.backup) listen('boat gps', CFG.backup.port, (b) => nmea(b.toString('latin1'), src.backup))
listen('displays', CFG.sync.port, (b, from) => fromDisplay(b.toString('latin1'), from), (s) => { s.setBroadcast(true); sync = s; heartbeat(); extra(); ask() })
api()
let tick = 0
setInterval(() => {
  step(); lastStep = mono(); tick++
  if (JSON.stringify(boatNote()) !== skBoat && skBoat) publish()   // a new note, or the plugin has stopped
  if (tick % 6 === 0 && anc && (nbWanted || tick % 60 === 0)) sendBoats()
  if (tick % 2 === 0) { heartbeat(); extra(); if (anc && anc.on) delta([{ path: 'navigation.anchor.currentRadius', value: dist }, { path: 'navigation.anchor.bearingTrue', value: bearing() }]) }
  if (tick % 60 === 0) { publish(); if (anc && anc.on && !stale) save() }   // a fresh fix and time on disk once a minute
  if ((!anc && tick % 10 === 0) || tick % 300 === 0) ask()
  if (pushAt && mono() >= pushAt) pushAnchor()
}, 1000)
setInterval(alive, 4000); setTimeout(alive, 1500)
