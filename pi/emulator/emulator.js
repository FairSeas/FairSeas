/*
  FairSeas boat emulator, running on the boat Pi (service fairseas-emulator).
  The Pi version of displays\tools\nmea-emulator.ps1: the same simulated sail / anchorage and simulated autopilot,
  without the laptop. Controlled from the displays (Settings > Emulator) through a small HTTP interface.

  Out:
    NMEA 0183 to Signal K on this Pi (UDP 127.0.0.1:10113, provider "emulator"): $IIMWV (R and T), $IIVHW, $GPRMC, $IIDPT, $IIMTW, $IIHDG
    Signal K deltas (UDP 127.0.0.1:10111): steering.autopilot.* (the simulated pilot, as a Raymarine pilot appears
      through the signalk-autopilot plugin) and fairseas.emulator.mode (the displays show a SIM badge while it isn't off;
      sent every second while running, once a minute while off)
    $PFSAP,<S|A|W>,<lock>,<seq> broadcast to the displays (UDP 1456): acknowledges pilot commands
  In:
    $PFSAC,<cmd>,<seq> from a display (UDP 1457): AUTO, WIND, STBY, +1, -1, +10, -10, TACKP, TACKS
    HTTP on port 3010:
      GET /status                         -> JSON: mode, options, run time, pilot, wind, depth, anchor distance
      GET /set?mode=off|sail|anchor       -> start / stop (a new mode starts a fresh run)
          &windBoost=8                    extra knots of true wind (0..20)
          &windDir=250                    mean true wind direction at the start of a run
          &rode=30                        metres of rode once the chain is out (anchor)
          &chainOut=1                     at anchor with the chain already out (no pay-out minute)
          &drag=20                        anchor drags this many metres a minute, from now (0 = stops)
          &veer=90                        wind veers this many degrees over 2 minutes, from now (negative: backs)
          &current=1.0                    tidal current at its peak, in knots (0..9); sailing: set and drift, at anchor:
                                          the boat lies between head-to-wind and head-to-current, weighted by strength
          &tide=1|0                       1 (default): the current starts at its peak, eases to slack, then runs the
                                          other way, and so on; 0: steady at the peak value
          &tideMin=15                     minutes the tide runs each way (1..400; about 373 in real life)
          &currentDir=340                 the way it flows at first (deg true). Without it, a current switched on
                                          from 0 flows 90 deg to the right of the wind's direction of travel
          &lat=56.20&lon=11.60            start position of the next run
          &engines=off|port|stbd|both     which of the two Volvo D1-30s run (only while the emulator runs)
          &rpm=1800                       engine speed (800..3000), &gear=forward|neutral
          &fault=none|impeller|overheat|alternator|bilge|rope|misfire|bearing|knock   test a fault, from now
          &faultEngine=port|stbd          on which engine (default stbd); fault=none clears it (the bilge pumps dry)
      GET /restart                        -> a fresh run with the same options
  Engines (Signal K deltas, SI units, both engines every second while the emulator runs; vibration every 10 s as the
  engine sensor boxes will send it):
    propulsion.<port|starboard>.revolutions (Hz), .state started|stopped, .transmission.gear forward|neutral,
      .coolantTemperature, .exhaustTemperature, .transmission.oilTemperature (saildrive) (K)
    electrical.alternators.<port|starboard>.temperature (K)
    environment.bilge.<port|starboard>.level (m of water in that engine compartment)
    propulsion.<id>.vibration.rms / .peak / .shaft (rpm/2.19 + blade pass) / .half (0.5x rpm) / .order1 (1x) /
      .firing (1.5x and 3x) / .high (120-400 Hz)   all m/s2 rms
  Settings and mode are kept in state.json, so a Pi restart carries on with the same run type.
*/
'use strict'
const dgram = require('dgram')
const http = require('http')
const fs = require('fs')
const path = require('path')

// NMEA on its own Signal K input (provider "emulator", UDP 10113; 8 Dec 2026), not 10110 where the Raymarine
// gateway arrives: so Signal K sees it as its own source, and priorities.json puts it first while it runs
const SK_HOST = '127.0.0.1', NMEA_PORT = 10113, SKD_PORT = 10111
const DISPLAY_PORT = 1456, PILOT_PORT = 1457, HTTP_PORT = 3010
const STATE_FILE = path.join(__dirname, 'state.json')
const AUTO_TURN = 90   // Raymarine Auto Turn angle

const DEFAULTS = { mode: 'off', windBoost: 0, windDir: 250, rode: 30, chainOut: false, lat: 56.20, lon: 11.60, variation: 4.5,
                   current: 0, currentDir: 160, tide: true, tideMin: 15, engines: 'off', rpm: 1800, gear: 'forward', fault: 'none', faultEngine: 'stbd' }
const FAULTS = ['none', 'impeller', 'overheat', 'alternator', 'bilge', 'rope', 'misfire', 'bearing', 'knock']
const CUR_VS_WIND = 14   // 1 kn of current turns the boat about as hard as 14 kn of wind (hull vs windage)
let cfg = Object.assign({}, DEFAULTS)
try { cfg = Object.assign(cfg, JSON.parse(fs.readFileSync(STATE_FILE, 'utf8'))) } catch (e) { /* first start */ }
const save = () => { try { fs.writeFileSync(STATE_FILE, JSON.stringify(cfg, null, 2)) } catch (e) { console.error('save:', e.message) } }

const rad = Math.PI / 180
const wrap360 = (a) => ((a % 360) + 360) % 360
const wrap180 = (a) => { a = wrap360(a); return a > 180 ? a - 360 : a }
const f = (v, d) => Number(v).toFixed(d)

// ---------------------------------------------------------------- simulation state
let s = {}
function newRun () {
  s = {
    t0: Date.now(), lat: cfg.lat, lon: cfg.lon, aLat: cfg.lat, aLon: cfg.lon,
    stw: cfg.mode === 'anchor' ? 0 : 5.5, hdgT: null, awa: 0, aws: 0, tws: 0, twd: cfg.windDir, depth: NaN,
    windBase: cfg.windDir, veer: 0, veerAt: 0, veerSecs: 120,   // wind veer: folded into windBase when a new one starts
    drag: 0, dragged: 0, dragN: 0, dragE: 0, tideAt: Date.now(),   // tideAt: when the current was at its peak in currentDir
    apMode: 'S', apLock: 0, apLockW: 0, apSeq: 0
  }
  console.log(`run: ${cfg.mode}` + (cfg.mode === 'off' ? '' : ` (wind ${cfg.windDir} deg +${cfg.windBoost} kn${cfg.mode === 'anchor' ? `, rode ${cfg.rode} m` : ''})`))
}
const runT = () => (Date.now() - s.t0) / 1000
function veerNow (t) { return s.veer ? s.veer * Math.min(1, (t - s.veerAt) / Math.max(1, s.veerSecs)) : 0 }

// the current now: { kn, dir }. With the tide on it follows a cosine: peak, slack, peak the other way
function currentNow () {
  const x = cfg.tide ? cfg.current * Math.cos(Math.PI * (Date.now() - s.tideAt) / (cfg.tideMin * 60000)) : cfg.current
  return { kn: Math.abs(x), dir: wrap360(cfg.currentDir + (x < 0 ? 180 : 0)) }
}

// ---------------------------------------------------------------- network
const out = dgram.createSocket('udp4')
out.bind(() => out.setBroadcast(true))
function nmea (body, host = SK_HOST, port = NMEA_PORT) {
  let cs = 0
  for (const ch of body) cs ^= ch.charCodeAt(0)
  const line = `$${body}*${cs.toString(16).toUpperCase().padStart(2, '0')}\r\n`
  out.send(line, port, host)
}
function skDelta (values) {
  const d = { updates: [{ source: { label: 'fairseas-emulator' }, values }] }
  out.send(JSON.stringify(d), SKD_PORT, SK_HOST)
}
function sendPilot () {
  const lock = s.apMode === 'W' ? f(s.apLockW, 0) : f(s.apLock, 0)
  nmea(`PFSAP,${s.apMode},${lock},${s.apSeq}`, '255.255.255.255', DISPLAY_PORT)
  const v = []
  if (s.apMode === 'A') v.push({ path: 'steering.autopilot.target.headingMagnetic', value: +f(wrap360(s.apLock - cfg.variation) * rad, 5) })
  if (s.apMode === 'W') v.push({ path: 'steering.autopilot.target.windAngleApparent', value: +f(s.apLockW * rad, 5) })
  v.push({ path: 'steering.autopilot.state', value: { S: 'standby', A: 'auto', W: 'wind' }[s.apMode] })
  skDelta(v)
}

// simulated autopilot: commands from the displays
const pilotIn = dgram.createSocket({ type: 'udp4', reuseAddr: true })
pilotIn.on('message', (buf, rinfo) => {
  if (cfg.mode === 'off') return
  const line = buf.toString('ascii').trim()
  const m = /^\$PFSAC,([^,*]+),(\d+)\*([0-9A-F]{2})$/.exec(line)
  if (!m) return
  let cs = 0
  for (const ch of line.slice(1, line.indexOf('*'))) cs ^= ch.charCodeAt(0)
  if (cs.toString(16).toUpperCase().padStart(2, '0') !== m[3]) return
  const cmd = m[1]; s.apSeq = +m[2]
  const on = s.apMode !== 'S'
  if (cmd === 'AUTO') { s.apMode = 'A'; s.apLock = Math.round(wrap360(s.hdgT || 0)) }
  else if (cmd === 'WIND') { s.apMode = 'W'; s.apLockW = Math.round(s.awa) }
  else if (cmd === 'STBY') s.apMode = 'S'
  else if (cmd === 'TACKP') { if (s.apMode === 'A') s.apLock = wrap360(s.apLock - AUTO_TURN); else if (s.apMode === 'W') s.apLockW = -s.apLockW }
  else if (cmd === 'TACKS') { if (s.apMode === 'A') s.apLock = wrap360(s.apLock + AUTO_TURN); else if (s.apMode === 'W') s.apLockW = -s.apLockW }
  else if (on && /^[+-]\d+$/.test(cmd)) { if (s.apMode === 'A') s.apLock = wrap360(s.apLock + +cmd); else s.apLockW = wrap180(s.apLockW - +cmd) }
  console.log(`pilot: ${cmd} from ${rinfo.address} -> ${s.apMode}`)
  sendPilot()
})
pilotIn.bind(PILOT_PORT)

// ---------------------------------------------------------------- one step a second (the PowerShell emulator's loop)
let offSentAt = 0
function tick () {
  // the mode every second while running (the displays' SIM badge); when off only once a minute (the first tick after
  // switching off sends it at once), so an idle emulator does not fill the database
  if (cfg.mode === 'off') {
    if (Date.now() - offSentAt >= 60000) { skDelta([{ path: 'fairseas.emulator.mode', value: 'off' }]); offSentAt = Date.now() }
    return
  }
  offSentAt = 0
  skDelta([{ path: 'fairseas.emulator.mode', value: cfg.mode }])
  engineTick()
  const t = runT(), anchor = cfg.mode === 'anchor', R = Math.random
  const twd = s.windBase + 15 * Math.sin(t / 300) + veerNow(t)
  const tws = Math.max(2, 12 + cfg.windBoost + 3 * Math.sin(t / 47) + (R() - 0.5) * 2.5)
  let sog, cog, twa, keel = 1.8
  const { kn: cur, dir: curDir } = currentNow()   // knots, the way it flows (deg true)
  if (anchor) {
    // the bow points between the wind (twd) and up-current (curDir + 180), weighted by wind and current strength,
    // swinging up to +-25 deg about every 90 s (less when the current holds the boat); the chain goes out over the first minute
    // (weighted with the mean wind, not each gust, and the bow follows slowly: a boat at anchor does not jump about)
    const twsMean = Math.max(2, 12 + cfg.windBoost + 3 * Math.sin(t / 47))
    const ww = twsMean * twsMean, wc = (cur * CUR_VS_WIND) ** 2, upCur = curDir + 180
    const lieTo = Math.atan2(ww * Math.sin(twd * rad) + wc * Math.sin(upCur * rad), ww * Math.cos(twd * rad) + wc * Math.cos(upCur * rad)) / rad
    const want = wrap360(lieTo + 25 * (ww / (ww + wc)) * Math.sin(t / 14))
    const rodeNow = cfg.chainOut ? cfg.rode : cfg.rode * Math.min(1, t / 60)
    // it swings round the anchor at 1 m/s at most: a turning tide takes a minute or two to bring it to the other side
    const swing = 1.0 / Math.max(10, rodeNow) / rad
    s.hdgT = s.hdgT === null ? want : wrap360(s.hdgT + Math.max(-swing, Math.min(swing, wrap180(want - s.hdgT) * 0.2)) + (R() - 0.5) * 0.4)
    const down = wrap360(s.hdgT + 180)   // a dragging anchor goes the way the boat is pushed
    if (s.drag > 0) { const st = s.drag / 60; s.dragged += st; s.dragN += st * Math.cos(down * rad); s.dragE += st * Math.sin(down * rad) }
    const mN = s.dragN + rodeNow * Math.cos((s.hdgT + 180) * rad), mE = s.dragE + rodeNow * Math.sin((s.hdgT + 180) * rad)
    const nLat = s.aLat + mN / 110540, nLon = s.aLon + mE / (111320 * Math.cos(s.aLat * rad))
    const dN = (nLat - s.lat) * 110540, dE = (nLon - s.lon) * 111320 * Math.cos(s.lat * rad)
    sog = Math.hypot(dN, dE) * 1.943844; cog = wrap360(Math.atan2(dE, dN) / rad)
    s.lat = nLat; s.lon = nLon
    // speed through the water: the water flowing past the hull along the heading (a paddle wheel reads no negative)
    const wN = dN - cur * 0.5144 * Math.cos(curDir * rad), wE = dE - cur * 0.5144 * Math.sin(curDir * rad)   // m/s through the water
    s.stw = Math.max(0, (wN * Math.cos(s.hdgT * rad) + wE * Math.sin(s.hdgT * rad)) * 1.943844)
    twa = wrap180(twd - s.hdgT); s.aws = tws; s.awa = twa
    s.depth = 6.2 + 0.4 * Math.sin(t / 600) + (R() - 0.5) * 0.1
  } else {
    // close-hauled at ~42 deg true, tacking every 4 minutes; the pilot steers when engaged (max 4 deg/s)
    const tack = Math.floor(t / 240) % 2 === 0 ? 1 : -1
    const scriptHdg = wrap360(twd - tack * (42 + 3 * Math.sin(t / 13)))
    if (s.hdgT === null) s.hdgT = scriptHdg
    if (s.apMode !== 'S') {
      const err = s.apMode === 'A' ? wrap180(s.apLock - s.hdgT) : wrap180(s.awa - s.apLockW)
      s.hdgT = wrap360(s.hdgT + Math.max(-4, Math.min(4, err)) + (R() - 0.5) * 0.8)
    } else s.hdgT = scriptHdg
    twa = wrap180(twd - s.hdgT)
    let target = Math.min(7.4, 2.0 + 0.36 * tws)
    if (Math.abs(twa) < 30) target *= 0.3
    else if (s.apMode === 'S' && (t % 240) < 20) target *= 0.6
    s.stw += (target - s.stw) * 0.15
    const vx = s.stw * Math.sin(s.hdgT * rad) + cur * Math.sin(curDir * rad)
    const vy = s.stw * Math.cos(s.hdgT * rad) + cur * Math.cos(curDir * rad)
    sog = Math.hypot(vx, vy); cog = wrap360(Math.atan2(vx, vy) / rad)
    s.lat += vy / 3600 / 60; s.lon += vx / 3600 / 60 / Math.cos(s.lat * rad)
    const ax = tws * Math.cos(twa * rad) + s.stw, ay = tws * Math.sin(twa * rad)
    s.aws = Math.hypot(ax, ay); s.awa = Math.atan2(ay, ax) / rad
    s.depth = 8 + 4.5 * Math.sin(t / 180) + (R() - 0.5) * 0.2
    if ((t % 600) >= 290 && (t % 600) < 320) s.depth = 2.6 + (R() - 0.5) * 0.1   // shallow patch every 10 minutes
  }
  s.tws = tws; s.twd = wrap360(twd)

  const now = new Date(), p2 = (n) => String(n).padStart(2, '0')
  const hms = `${p2(now.getUTCHours())}${p2(now.getUTCMinutes())}${p2(now.getUTCSeconds())}.00`
  const dmy = `${p2(now.getUTCDate())}${p2(now.getUTCMonth() + 1)}${p2(now.getUTCFullYear() % 100)}`
  const dm = (v, w) => { const a = Math.abs(v), d = Math.floor(a); return String(d).padStart(w, '0') + ((a - d) * 60).toFixed(4).padStart(7, '0') }
  const varE = cfg.variation
  sendPilot()   // first, as in the PowerShell emulator
  nmea(`IIMWV,${f(wrap360(s.awa), 1)},R,${f(s.aws, 1)},N,A`)
  nmea(`IIMWV,${f(wrap360(twa), 1)},T,${f(tws, 1)},N,A`)
  nmea(`IIVHW,${f(s.hdgT, 1)},T,${f(wrap360(s.hdgT - varE), 1)},M,${f(s.stw, 2)},N,${f(s.stw * 1.852, 2)},K`)
  nmea(`GPRMC,${hms},A,${dm(s.lat, 2)},${s.lat >= 0 ? 'N' : 'S'},${dm(s.lon, 3)},${s.lon >= 0 ? 'E' : 'W'},${f(sog, 2)},${f(cog, 1)},${dmy},${f(Math.abs(varE), 1)},${varE >= 0 ? 'E' : 'W'},A`)
  nmea(`IIDPT,${f(s.depth + keel, 2)},${f(-keel, 2)},`)
  nmea('IIMTW,8.4,C')
  nmea(`IIHDG,${f(wrap360(s.hdgT - varE), 1)},,,${f(Math.abs(varE), 1)},${varE >= 0 ? 'E' : 'W'}`)
}

// ---------------------------------------------------------------- engines: twin Volvo D1-30 + 130S saildrive (2.19:1)
// Temperatures follow first-order lags towards targets; a fault changes a target or a rate from the moment it is set.
// Vibration levels scale with rpm as a healthy 3-cylinder does, with 8 % noise; faults multiply one figure.
const ENG_IDS = ['port', 'starboard'], AMBIENT = 20, K0 = 273.15, GEAR_RATIO = 2.19
const engNew = () => ({ on: false, rpm: 0, startedAt: 0, stoppedAt: 0, coolant: AMBIENT, exhaust: AMBIENT, drive: AMBIENT, alt: AMBIENT, bilge: 0 })
const eng = { port: engNew(), starboard: engNew() }
let faultAt = Date.now(), vibAt = 0
const engRuns = (id) => cfg.engines === 'both' || (cfg.engines === 'port' && id === 'port') || (cfg.engines === 'stbd' && id === 'starboard')
const faultOn = (id, name) => cfg.fault === name && (cfg.faultEngine === 'port' ? 'port' : 'starboard') === id
const faultMin = () => (Date.now() - faultAt) / 60000   // minutes since the fault was set
// move v towards target with time constant tau (s), at most maxRate degrees per second (dt = 1 s)
const lag = (v, target, tau, maxRate = Infinity) => v + Math.max(-maxRate, Math.min(maxRate, (target - v) / tau))
function engineTick () {
  const R = Math.random, now = Date.now(), v = []
  for (const id of ENG_IDS) {
    const e = eng[id], run = engRuns(id), inGear = cfg.gear !== 'neutral'
    if (run && !e.on) { e.on = true; e.startedAt = now }
    if (!run && e.on) { e.on = false; e.stoppedAt = now }
    const want = run ? cfg.rpm + (id === 'starboard' ? 20 : 0) : 0
    e.rpm = run ? lag(e.rpm || 800, want, 4) + (R() - 0.5) * 16 : Math.max(0, e.rpm - 400)
    const load = e.rpm / 1800
    // targets (deg C) while running: thermostat ~80, wet exhaust hose ~40-60, saildrive oil ~45, alternator ~55
    let tCool = run ? 80 + 2 * load : AMBIENT, tExh = run ? 32 + 12 * load + (inGear ? 3 : 0) : AMBIENT
    let tDrive = run && inGear ? 32 + 10 * load : AMBIENT, tAlt = run ? 48 + 6 * load : AMBIENT
    let cExh = run ? 60 : 600, rExh = Infinity, cCool = run ? 150 : 1800, rCool = Infinity, cAlt = run ? 300 : 1200, rAlt = Infinity
    if (run && faultOn(id, 'impeller')) { tExh = 115; rExh = 0.2; if (faultMin() > 2) { tCool = 102; rCool = 1 / 60 } }   // no raw water: exhaust +12 deg/min
    if (run && faultOn(id, 'overheat')) { tCool = 99; rCool = 0.6 / 60; cCool = 30 }   // fouled heat exchanger: +0.6 deg/min
    if (run && faultOn(id, 'alternator')) { tAlt = 108; rAlt = 1 / 60; cAlt = 30 }
    e.coolant = lag(e.coolant, tCool, cCool, rCool) + (R() - 0.5) * 0.1
    e.exhaust = lag(e.exhaust, tExh, cExh, rExh) + (R() - 0.5) * 0.2
    e.drive = lag(e.drive, tDrive, run ? 600 : 1800) + (R() - 0.5) * 0.05
    e.alt = lag(e.alt, tAlt, cAlt, rAlt) + (R() - 0.5) * 0.1
    // bilge: a leaking saildrive seal fills 1 cm a minute; the pump empties it at 2 cm a minute once the fault is cleared
    e.bilge = faultOn(id, 'bilge') ? e.bilge + 0.01 / 60 : Math.max(0, e.bilge - 0.02 / 60)
    const P = `propulsion.${id}`
    v.push({ path: `${P}.revolutions`, value: +f(e.rpm / 60, 3) }, { path: `${P}.state`, value: e.rpm > 300 ? 'started' : 'stopped' },
      { path: `${P}.transmission.gear`, value: run && inGear ? 'forward' : 'neutral' },
      { path: `${P}.coolantTemperature`, value: +f(e.coolant + K0, 2) }, { path: `${P}.exhaustTemperature`, value: +f(e.exhaust + K0, 2) },
      { path: `${P}.transmission.oilTemperature`, value: +f(e.drive + K0, 2) },
      { path: `electrical.alternators.${id}.temperature`, value: +f(e.alt + K0, 2) },
      { path: `environment.bilge.${id}.level`, value: +f(e.bilge, 4) })
  }
  if (now - vibAt >= 10000) { vibAt = now; for (const id of ENG_IDS) v.push(...vibration(id)) }
  skDelta(v)
}
function vibration (id) {
  const e = eng[id], P = `propulsion.${id}.vibration`, R = Math.random, n = () => 1 + (R() - 0.5) * 0.16
  if (e.rpm < 300) return ['rms', 'peak', 'shaft', 'half', 'order1', 'firing', 'high'].map((k) => ({ path: `${P}.${k}`, value: 0.02 * n() }))
  const r = e.rpm / 1800, inGear = cfg.gear !== 'neutral', m = Math.min(1, faultMin() / 2)   // m: the fault grows over 2 minutes
  const fig = {
    shaft: (inGear ? 0.12 * r * r : 0.02) * (faultOn(id, 'rope') ? 4.5 : 1),            // rope: sudden
    half: 0.05 * r * (faultOn(id, 'misfire') ? 1 + 3 * m : 1),                            // one weak cylinder
    order1: 0.25 * r * r,
    firing: 0.6 * Math.pow(r, 1.5),
    high: 0.3 * r * (faultOn(id, 'bearing') ? 1 + 2.5 * Math.min(1, faultMin() / 5) : 1)  // wear: over 5 minutes
  }
  for (const k in fig) fig[k] *= n()
  const rms = Math.sqrt(Object.values(fig).reduce((a, x) => a + x * x, 0))
  const crest = faultOn(id, 'knock') ? 10 + 2 * R() : 3.5 + 0.6 * R()
  return [{ path: `${P}.rms`, value: +f(rms, 4) }, { path: `${P}.peak`, value: +f(rms * crest, 3) }]
    .concat(Object.keys(fig).map((k) => ({ path: `${P}.${k}`, value: +f(fig[k], 4) })))
}

// ---------------------------------------------------------------- HTTP control
function status () {
  const t = cfg.mode === 'off' ? 0 : Math.round(runT())
  const r = {
    mode: cfg.mode, run_s: t, windBoost: cfg.windBoost, windDir: cfg.windDir, rode: cfg.rode, chainOut: cfg.chainOut,
    drag: s.drag, veer: s.veer, veering: s.veer !== 0 && t - s.veerAt < s.veerSecs,
    pilot: { S: 'STBY', A: 'AUTO', W: 'WIND' }[s.apMode],
    tws: +f(s.tws || 0, 1), twd: Math.round(s.twd || 0), depth: isNaN(s.depth) ? null : +f(s.depth, 1),
    windNow: Math.round(wrap360(s.windBase + (cfg.mode === 'off' ? 0 : veerNow(runT())))) % 360,   // average direction, a veer included
    current: cfg.current, currentDir: Math.round(cfg.currentDir), tide: cfg.tide, tideMin: cfg.tideMin,
    currentNow: cfg.mode === 'off' ? null : +f(currentNow().kn, 1), currentNowDir: Math.round(currentNow().dir) % 360,
    engines: cfg.engines, rpm: cfg.rpm, gear: cfg.gear, fault: cfg.fault, faultEngine: cfg.faultEngine,
    engine: Object.fromEntries(ENG_IDS.map((id) => [id, { rpm: Math.round(eng[id].rpm), coolant: +f(eng[id].coolant, 1),
      exhaust: +f(eng[id].exhaust, 1), drive: +f(eng[id].drive, 1), alt: +f(eng[id].alt, 1), bilge_cm: +f(eng[id].bilge * 100, 1) }]))
  }
  if (cfg.mode === 'anchor') {
    const fN = (s.lat - s.aLat) * 110540, fE = (s.lon - s.aLon) * 111320 * Math.cos(s.aLat * rad)
    r.anchorDist = +f(Math.hypot(fN, fE), 1); r.dragged = +f(s.dragged, 1)
  }
  return r
}
const num = (v, lo, hi) => { const n = parseFloat(v); return isNaN(n) ? null : Math.min(hi, Math.max(lo, n)) }
http.createServer((req, res) => {
  const u = new URL(req.url, 'http://x'), q = u.searchParams
  if (u.pathname === '/set' || u.pathname === '/restart') {
    let fresh = u.pathname === '/restart'
    const m = q.get('mode')
    if (m && ['off', 'sail', 'anchor'].includes(m) && m !== cfg.mode) { cfg.mode = m; fresh = true }
    const wb = num(q.get('windBoost'), 0, 20); if (wb !== null) cfg.windBoost = wb
    const wd = num(q.get('windDir'), 0, 359); if (wd !== null) { cfg.windDir = wd; if (!fresh) { s.windBase = wd; s.veer = 0 } }   // a new direction ends an earlier veer
    const ro = num(q.get('rode'), 5, 100); if (ro !== null) cfg.rode = ro
    if (q.has('chainOut')) cfg.chainOut = q.get('chainOut') === '1'
    const cu = num(q.get('current'), 0, 9), cd = num(q.get('currentDir'), 0, 359)
    if (cd !== null || (cu !== null && !(cfg.current > 0)) || q.has('tide')) s.tideAt = Date.now()   // starts at its peak
    if (q.has('tide')) cfg.tide = q.get('tide') === '1'
    const tm = num(q.get('tideMin'), 1, 400); if (tm !== null) { cfg.tideMin = tm; s.tideAt = Date.now() }
    if (cd !== null) cfg.currentDir = cd
    else if (cu !== null && cu > 0 && !(cfg.current > 0)) cfg.currentDir = wrap360((s.twd || cfg.windDir) + 180 + 90)   // across the wind
    if (cu !== null) cfg.current = cu
    const la = num(q.get('lat'), -80, 80), lo = num(q.get('lon'), -180, 180); if (la !== null && lo !== null) { cfg.lat = la; cfg.lon = lo }
    if (['off', 'port', 'stbd', 'both'].includes(q.get('engines'))) cfg.engines = q.get('engines')
    const rp = num(q.get('rpm'), 800, 3000); if (rp !== null) cfg.rpm = rp
    if (['forward', 'neutral'].includes(q.get('gear'))) cfg.gear = q.get('gear')
    if (['port', 'stbd'].includes(q.get('faultEngine'))) cfg.faultEngine = q.get('faultEngine')
    if (FAULTS.includes(q.get('fault'))) { cfg.fault = q.get('fault'); faultAt = Date.now(); console.log(`fault: ${cfg.fault} on ${cfg.faultEngine}`) }
    if (fresh) newRun()
    const dr = num(q.get('drag'), 0, 100); if (dr !== null) s.drag = dr
    const ve = num(q.get('veer'), -180, 180)
    if (ve !== null) { const t = runT(); s.windBase += veerNow(t); s.veer = ve; s.veerAt = t }   // the last veer stays in
    save()
  } else if (u.pathname !== '/status') { res.writeHead(404); res.end('not found\n'); return }
  res.writeHead(200, { 'Content-Type': 'application/json', 'Cache-Control': 'no-store' })
  res.end(JSON.stringify(status()) + '\n')
}).listen(HTTP_PORT, () => console.log(`FairSeas emulator: control on http://<pi>:${HTTP_PORT}/status, mode ${cfg.mode}`))

newRun()
setInterval(tick, 1000)
