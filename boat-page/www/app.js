// FairSeas bridge page (items 82-87): SAILING / MOTORING / STATIONARY views (changed only by a tap), POSITION + WIND +
// SPEED + DEPTH rows with 15-minute logs, engines / engine room / autopilot strip, alarms like the displays.
// Reads the Signal K stream; never writes to Signal K, the displays or the boat network. The STATIONARY view
// (anchor.js) can change the anchor watch, through the bridge and the FairSeas Anchor plugin (20 Dec 2026).
'use strict'
const $ = (id) => document.getElementById(id)
const KN = 1.943844, FT = 3.28084, D2R = Math.PI / 180
const SK_WS = `ws://${location.host}/signalk/v1/stream`   // passed through by the bridge server (same origin, one way)
const LOG_S = 900, STEP_S = 10                       // 15-minute logs, one point every 10 s (like the displays)
const STALE = 10000                                  // a value older than 10 s shows as "--"
const store = (k, d) => { try { const v = localStorage.getItem(k); return v === null ? d : JSON.parse(v) } catch (e) { return d } }
const save = (k, v) => { try { localStorage.setItem(k, JSON.stringify(v)) } catch (e) {} }

// ---------------------------------------------------------------- state
const V = {}                                         // path -> { v, t }
let mode = store('mode', 'sail'), detail = null, depthUnit = store('du', 'ft'), night = store('night', false)
let wsOpen = false, wsLast = 0, disp = { shallowOn: false, shallowM: null, from: null }
const logs = { wind: [], speed: [], depth: [] }      // arrays of [t, value] oldest first
let trackPts = []                                    // [t, lat, lon]
const alarmSince = {}, silencedUntil = {}
let lastAlarmKey = null, simAnchor = null

function val(p, maxAge = STALE) { const e = V[p]; return e && Date.now() - e.t <= maxAge ? e.v : null }
function num(p, maxAge) { const v = val(p, maxAge); return typeof v === 'number' && isFinite(v) ? v : null }
function age(p) { const e = V[p]; return e ? Date.now() - e.t : Infinity }

// ---------------------------------------------------------------- Signal K stream
function connect() {
  let ws
  try { ws = new WebSocket(SK_WS) } catch (e) { setTimeout(connect, 3000); return }
  ws.onopen = () => { wsOpen = true; wsLast = Date.now() }
  ws.onclose = () => { wsOpen = false; setTimeout(connect, 3000) }
  ws.onerror = () => { try { ws.close() } catch (e) {} }
  ws.onmessage = (m) => {
    wsLast = Date.now()
    let d; try { d = JSON.parse(m.data) } catch (e) { return }
    if (!d.updates) return
    for (const u of d.updates) for (const x of (u.values || [])) {
      if (!x || !x.path) continue
      V[x.path] = { v: x.value, t: Date.now() }
    }
  }
}

// ---------------------------------------------------------------- readings (Signal K is SI: m/s, rad, K, m)
const R = {
  wind() { const t = num('environment.wind.speedTrue'); return t !== null ? t * KN : (num('environment.wind.speedApparent') ?? NaN) * KN },
  aws() { const v = num('environment.wind.speedApparent'); return v === null ? null : v * KN },
  awa() { const v = num('environment.wind.angleApparent'); return v === null ? null : v / D2R },
  tws() { const v = num('environment.wind.speedTrue'); return v === null ? null : v * KN },
  twa() { const v = num('environment.wind.angleTrueWater') ?? num('environment.wind.angleTrueGround'); return v === null ? null : v / D2R },
  twd() { const v = num('environment.wind.directionTrue'); return v === null ? null : v / D2R },
  sog() { const v = num('navigation.speedOverGround'); if (v === null) return null; const k = v * KN; return k < 0.15 ? 0 : k },
  stw() { const v = num('navigation.speedThroughWater'); return v === null ? null : v * KN },
  depth() { return num('environment.depth.belowKeel') ?? num('environment.depth.belowTransducer') },   // m
  hdg() { const v = num('navigation.headingTrue') ?? num('navigation.headingMagnetic'); return v === null ? null : v / D2R },
  cog() { const v = num('navigation.courseOverGroundTrue'); return v === null ? null : v / D2R },
  pos() { const p = val('navigation.position', 5000); return p && typeof p.latitude === 'number' ? p : null },
}
const depthTxt = (m) => m === null || !isFinite(m) ? '--' : depthUnit === 'ft' ? String(Math.round(m * FT)) : (m < 10 ? m.toFixed(1) : String(Math.round(m)))
const distTxt = (m) => m === null || !isFinite(m) ? '--' : depthUnit === 'ft' ? `${Math.round(m * FT)} ft` : `${Math.round(m)} m`
const degTxt = (d) => d === null || !isFinite(d) ? '---' : `${String(Math.round(((d % 360) + 360) % 360)).padStart(3, '0')}°`
const cTxt = (k) => typeof k === 'number' ? `${Math.round(k - 273.15)}°C` : '--'
function dm(v, isLat) {
  const h = isLat ? (v >= 0 ? 'N' : 'S') : (v >= 0 ? 'E' : 'W'), a = Math.abs(v), d = Math.floor(a), m = (a - d) * 60
  return `${String(d).padStart(isLat ? 2 : 3, '0')}° ${m.toFixed(3).padStart(6, '0')}′ ${h}`
}
const P8 = ['N', 'NE', 'E', 'SE', 'S', 'SW', 'W', 'NW']

// ---------------------------------------------------------------- history (15-min logs, anchor track)
async function loadHistory() {
  const P = ['environment.wind.speedTrue', 'environment.wind.speedApparent', 'navigation.speedOverGround',
    'environment.depth.belowKeel', 'environment.depth.belowTransducer']
  try {
    const h = await (await fetch(`api/history?m=${P.join(',')}`)).json()
    const pick = (a, b) => (h[a] && h[a].length ? h[a] : h[b] || [])
    logs.wind = pick(P[0], P[1]).map(([t, v]) => [t, v * KN])
    logs.speed = (h[P[2]] || []).map(([t, v]) => [t, v * KN < 0.15 ? 0 : v * KN])
    logs.depth = pick(P[3], P[4]).map(([t, v]) => [t, v])
  } catch (e) {}
}
async function loadTrack() { try { trackPts = await (await fetch('api/track?min=120')).json() } catch (e) {} }
async function loadDisplays() {
  try {
    const l = await (await fetch('api/displays')).json(), d = l.find(x => !x.error && x.shallow_m)
    disp = d ? { shallowOn: !!d.shallow_alarm, shallowM: d.shallow_m, from: d.name } : { shallowOn: false, shallowM: null, from: null }
  } catch (e) {}
}
function sample() {
  const now = Date.now(), cut = now - LOG_S * 1000
  const push = (a, v) => { a.push([now, v]); while (a.length && a[0][0] < cut) a.shift() }
  push(logs.wind, R.wind()); push(logs.speed, R.sog() ?? NaN); push(logs.depth, R.depth() ?? NaN)
  const p = R.pos(); if (p) { trackPts.push([now, p.latitude, p.longitude]); const c2 = now - 120 * 60000; while (trackPts.length && trackPts[0][0] < c2) trackPts.shift() }
}

// ---------------------------------------------------------------- 15-min log (newest on the left, like the displays)
function drawLog(svg, pts, color, conv, dec, limit, deeperDown) {
  const w = svg.clientWidth || 300, h = svg.clientHeight || 80; svg.setAttribute('viewBox', `0 0 ${w} ${h}`)
  const now = Date.now(), L = 8, Rt = w - 8, T = 16, B = h - 18
  const P = pts.filter(p => isFinite(p[1]) && now - p[0] <= LOG_S * 1000).map(p => [p[0], conv(p[1])])
  let s = `<text x="${L}" y="${h - 3}" class="lt">Now</text><text x="${Rt}" y="${h - 3}" class="lt" text-anchor="end">15:00</text>`
  if (P.length < 2) { svg.innerHTML = s + `<text x="${w / 2}" y="${h / 2}" class="lt" text-anchor="middle">log starting</text>`; return }
  let lo = Math.min(...P.map(p => p[1])), hi = Math.max(...P.map(p => p[1])); const mn = lo, mx = hi
  const lim = limit === null || limit === undefined ? null : conv(limit)
  if (lim !== null) { lo = Math.min(lo, lim); hi = Math.max(hi, lim) }
  if (hi - lo < 1e-6) { hi += 1; lo -= 1 }
  const X = (t) => L + (now - t) / (LOG_S * 1000) * (Rt - L)
  const Y = deeperDown ? (v) => T + (v - lo) / (hi - lo) * (B - T) : (v) => B - (v - lo) / (hi - lo) * (B - T)   // depth: deeper = lower, like the displays
  if (lim !== null) s += `<line x1="${L}" x2="${Rt}" y1="${Y(lim)}" y2="${Y(lim)}" stroke="#e5484d" stroke-width="1.5" stroke-dasharray="5 4"/><text x="${Rt}" y="${Y(lim) - 4}" class="lt" fill="#e5484d" text-anchor="end">${lim.toFixed(dec)}</text>`
  let seg = '', red = '', prev = null
  for (const p of pts.filter(p => now - p[0] <= LOG_S * 1000)) {
    if (!isFinite(p[1])) { prev = null; continue }
    const x = X(p[0]), y = Y(conv(p[1]))
    if (prev && prev[0] - x < 60) {
      const low = lim !== null && (conv(p[1]) < lim || prev[2] < lim)
      if (low) red += `M${prev[0].toFixed(1)} ${prev[1].toFixed(1)}L${x.toFixed(1)} ${y.toFixed(1)}`
      else seg += `M${prev[0].toFixed(1)} ${prev[1].toFixed(1)}L${x.toFixed(1)} ${y.toFixed(1)}`
    }
    prev = [x, y, conv(p[1])]
  }
  s += `<path d="${seg}" fill="none" stroke="${color}" stroke-width="2.5" stroke-linejoin="round" stroke-linecap="round"/>`
  if (red) s += `<path d="${red}" fill="none" stroke="#e5484d" stroke-width="4" stroke-linecap="round"/>`
  const newest = P[P.length - 1], iMx = P.reduce((b, p) => p[1] > b[1] ? p : b), iMn = P.reduce((b, p) => p[1] < b[1] ? p : b)
  const lab = (p, above) => { const x = Math.min(Rt - 48, Math.max(L + 44, X(p[0]))); return `<text x="${x}" y="${above ? Y(p[1]) - 5 : Y(p[1]) + 13}" class="lv" text-anchor="middle">${p[1].toFixed(dec)}</text>` }
  if (mx - mn >= Math.pow(10, -dec)) s += lab(iMx, !deeperDown) + lab(iMn, !!deeperDown)
  s += `<circle cx="${X(newest[0])}" cy="${Y(newest[1])}" r="4.5" fill="#f4f7f9" stroke="${color}" stroke-width="1.5"/>`
  svg.innerHTML = `<style>.lt{font:12px system-ui,sans-serif;fill:#8fa1b0}.lv{font:12px system-ui,sans-serif;fill:#c9d4dc}</style>` + s
}

// ---------------------------------------------------------------- alarms
function notes() {   // active Signal K notifications (not normal)
  const out = []
  for (const p in V) if (p.startsWith('notifications.')) {
    const n = V[p].v; if (!n || typeof n !== 'object' || !n.state) continue
    if (['normal', 'nominal'].includes(n.state)) continue
    out.push({ path: p, state: n.state, msg: n.message || p.slice(14), n })
  }
  const rank = (s) => ({ emergency: 0, alarm: 1, warn: 2, alert: 3 }[s] ?? 4)
  return out.sort((a, b) => rank(a.state) - rank(b.state))
}
let shallowBelowAt = 0, shallowAboveAt = 0, shallowOn = false
// test only: ?sim=anchor or ?sim=shallow shows that alarm on this page (nothing is changed anywhere else)
const SIM = new URLSearchParams(location.search).get('sim')
function shallowCheck() {
  if (SIM === 'shallow' && R.depth() !== null && !disp.simSet) { disp = { shallowOn: true, shallowM: R.depth() + 1, from: 'test', simSet: true } }
  const d = R.depth(), lim = disp.shallowOn ? disp.shallowM : null, now = Date.now()
  if (lim === null || d === null) { shallowOn = false; return }
  if (d < lim) { shallowAboveAt = 0; if (!shallowBelowAt) shallowBelowAt = now; if (now - shallowBelowAt >= 3000) shallowOn = true }
  else { shallowBelowAt = 0; if (!shallowAboveAt) shallowAboveAt = now; if (now - shallowAboveAt >= 5000) shallowOn = false }
}
function activeAlarms() {   // highest first: anchor, shallow, then other alarm-state notifications
  if (SIM === 'anchor' && !V['sim.anchor'] && R.pos()) {   // test anchor 45 m behind the boat (against the heading), circle 20 m
    const p = R.pos(), h = (R.hdg() ?? 0) * D2R, back = 45
    V['sim.anchor'] = { v: 1, t: Date.now() }
    simAnchor = { latitude: p.latitude - Math.cos(h) * back / 110540, longitude: p.longitude - Math.sin(h) * back / (111320 * Math.cos(p.latitude * D2R)) }
  }
  if (simAnchor) {
    const p = R.pos(), cosl = Math.cos(simAnchor.latitude * D2R), dist = p ? Math.hypot((p.longitude - simAnchor.longitude) * 111320 * cosl, (p.latitude - simAnchor.latitude) * 110540) : null
    const t = Date.now() + 1e9
    V['navigation.anchor.position'] = { v: simAnchor, t }; V['navigation.anchor.maxRadius'] = { v: 20, t }; V['navigation.anchor.rodeLength'] = { v: 40, t }
    V['navigation.anchor.currentRadius'] = { v: dist, t }
    V['notifications.navigation.anchor'] = { v: { state: 'alarm', message: `TEST Anchor dragging? ${Math.round(dist)} m from the anchor (circle 20 m)` }, t }
  }
  const out = [], an = val('notifications.navigation.anchor', 120000)
  if (an && ['alarm', 'emergency'].includes(an.state)) out.push({ key: 'anchor', kind: 'anchor', msg: an.message || 'Anchor alarm', noGps: /gps/i.test(an.message || '') })
  if (shallowOn) out.push({ key: 'shallow', kind: 'shallow' })
  for (const n of notes()) if (['alarm', 'emergency'].includes(n.state) && n.path !== 'notifications.navigation.anchor') out.push({ key: n.path, kind: 'note', msg: n.msg, n })
  const now = Date.now()
  for (const a of out) if (!alarmSince[a.key]) alarmSince[a.key] = now
  for (const k in alarmSince) if (!out.find(a => a.key === k)) { delete alarmSince[k]; delete silencedUntil[k] }
  // Silence pressed elsewhere (a display, Signal K, another page) counts here too: the alarm service says how long is left
  const q = window.FSA ? FSA.quietUntil() : 0
  for (const a of out) if (q > now && (a.kind === 'anchor' || a.key === 'notifications.navigation.anchor.neighbor')) silencedUntil[a.key] = Math.max(silencedUntil[a.key] || 0, q)
  for (const a of out) a.silenced = (silencedUntil[a.key] || 0) > now
  return out
}
const mmss = (ms) => { const s = Math.max(0, Math.floor(ms / 1000)); return `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}` }
function drift() {   // boat movement over the last ~2 minutes
  const p = R.pos(); if (!p || trackPts.length < 3) return null
  const now = Date.now(); let o = null
  for (let i = trackPts.length - 1; i >= 0; i--) if (now - trackPts[i][0] >= 110000) { o = trackPts[i]; break }
  if (!o) return null
  const n = (p.latitude - o[1]) * 110540, e = (p.longitude - o[2]) * 111320 * Math.cos(o[1] * D2R), s = (now - o[0]) / 1000
  return { kn: Math.hypot(e, n) / s * KN, brg: (Math.atan2(e, n) / D2R + 360) % 360 }
}
const driftTxt = () => { const d = drift(); if (!d) return 'Track starting'; if (d.kn < 0.1) return 'Not moving now'; return `Drifting ${P8[Math.round(d.brg / 45) % 8]}, ${d.kn.toFixed(1)} kn` }
function depthRate() { const a = logs.depth, d = R.depth(); if (d === null) return null; const o = a.find(p => Date.now() - p[0] <= 70000 && Date.now() - p[0] >= 50000 && isFinite(p[1])); return o ? d - o[1] : null }
function depthRateTxt() {
  const r = depthRate(); if (r === null) return 'Depth trend: not known yet'
  const u = depthUnit === 'ft' ? Math.abs(r) * FT : Math.abs(r), s = `${u < 10 ? u.toFixed(1) : Math.round(u)} ${depthUnit}/min`
  return r <= -0.05 ? `Getting shallower, ${s}` : r >= 0.05 ? `Getting deeper, ${s}` : 'Depth steady'
}

// ---------------------------------------------------------------- sound (a tablet or laptop has a speaker; needs one tap)
let actx = null, soundOn = store('sound', false), beepAt = 0
function soundToggle() {
  soundOn = !soundOn; save('sound', soundOn)
  if (soundOn) { try { actx = actx || new (window.AudioContext || window.webkitAudioContext)(); actx.resume(); beep(0.15) } catch (e) {} }
}
function beep(len = 0.25) {
  if (!actx) return
  const o = actx.createOscillator(), g = actx.createGain(), t = actx.currentTime
  o.frequency.value = 2400; o.type = 'square'; g.gain.setValueAtTime(0.0001, t); g.gain.exponentialRampToValueAtTime(0.25, t + 0.01)
  g.gain.setValueAtTime(0.25, t + len); g.gain.exponentialRampToValueAtTime(0.0001, t + len + 0.03); o.connect(g).connect(actx.destination); o.start(t); o.stop(t + len + 0.05)
}
document.addEventListener('pointerdown', () => {   // browsers start audio and wake lock only after a tap
  if (soundOn && !actx) { try { actx = new (window.AudioContext || window.webkitAudioContext)(); actx.resume() } catch (e) {} }
  if ('wakeLock' in navigator && !window._wl) navigator.wakeLock.request('screen').then(l => { window._wl = l; l.onrelease = () => { window._wl = null } }).catch(() => {})
}, { capture: true })

// ---------------------------------------------------------------- hero views (SVG, viewBox 400 x 400)
const svgHead = `<svg viewBox="0 0 400 400" preserveAspectRatio="xMidYMid meet"><style>text{font-family:system-ui,sans-serif}</style>`
function pol(cx, cy, a, r) { return [cx + Math.sin(a * D2R) * r, cy - Math.cos(a * D2R) * r] }
function arc(cx, cy, r, a0, a1) { const [x0, y0] = pol(cx, cy, a0, r), [x1, y1] = pol(cx, cy, a1, r); return `M${x0} ${y0}A${r} ${r} 0 ${Math.abs(a1 - a0) > 180 ? 1 : 0} 1 ${x1} ${y1}` }
function pill(x, y, txt, bg, fg, w) { w = w || txt.length * 9 + 24; return `<rect x="${x - w / 2}" y="${y - 15}" width="${w}" height="30" rx="15" fill="${bg}"/><text x="${x}" y="${y + 6}" text-anchor="middle" font-size="17" font-weight="600" fill="${fg}">${txt}</text>` }

function apText() {
  const st = val('steering.autopilot.state', 60000); if (!st) return null
  if (st === 'auto') { const t = num('steering.autopilot.target.headingMagnetic', 60000); return `auto ${t === null ? '' : degTxt(t / D2R)}` }
  if (st === 'wind') { const t = num('steering.autopilot.target.windAngleApparent', 60000); return `wind ${t === null ? '' : Math.round(Math.abs(t / D2R)) + '°' + (t < 0 ? ' port' : ' stbd')}` }
  return st
}
function heroSail() {
  const cx = 200, cy = 212, Rr = 165; let s = svgHead
  s += `<text x="16" y="28" font-size="15" fill="#8fa1b0" letter-spacing="1">WIND</text>`
  for (let a = 0; a < 360; a += 10) { const big = a % 30 === 0, [x0, y0] = pol(cx, cy, a, Rr), [x1, y1] = pol(cx, cy, a, Rr - (big ? 14 : 7)); s += `<line x1="${x0}" y1="${y0}" x2="${x1}" y2="${y1}" stroke="${big ? '#8fa1b0' : '#3d4f5c'}" stroke-width="${big ? 2.5 : 1.2}"/>` }
  for (let a = 30; a <= 180; a += 30) for (const sg of [1, -1]) { if (a === 180 && sg < 0) continue; const [x, y] = pol(cx, cy, a * sg, Rr - 32); s += `<text x="${x}" y="${y + 5}" text-anchor="middle" font-size="14" fill="#8fa1b0">${a}</text>` }
  s += `<path d="${arc(cx, cy, Rr + 6, -60, -20)}" stroke="#e5484d" stroke-width="9" fill="none"/><path d="${arc(cx, cy, Rr + 6, 20, 60)}" stroke="#30a46c" stroke-width="9" fill="none"/>`
  const awa = R.awa(), aws = R.aws()
  if (awa !== null) { const [tx, ty] = pol(cx, cy, awa, Rr - 2), [lx, ly] = pol(cx, cy, awa - 7, Rr + 20), [rx, ry] = pol(cx, cy, awa + 7, Rr + 20); s += `<polygon points="${tx},${ty} ${lx},${ly} ${rx},${ry}" fill="#4fb3ff"/>` }
  const twa = R.twa(); if (twa !== null) { const [tx, ty] = pol(cx, cy, twa, Rr - 2), [lx, ly] = pol(cx, cy, twa - 5, Rr + 14), [rx, ry] = pol(cx, cy, twa + 5, Rr + 14); s += `<polygon points="${tx},${ty} ${lx},${ly} ${rx},${ry}" fill="#f5c451"/>` }
  s += pill(cx, 30, degTxt(R.hdg()), '#e8eef3', '#0a1016', 74)
  s += `<text x="${cx}" y="${cy - 52}" text-anchor="middle" font-size="18" fill="#4fb3ff" font-weight="600">AWS</text>`
  s += `<text x="${cx}" y="${cy + 30}" text-anchor="middle" font-size="96" font-weight="600" fill="${aws === null ? '#5d7180' : '#f4f7f9'}">${aws === null ? '--' : Math.round(aws)}</text>`
  s += `<text x="${cx}" y="${cy + 62}" text-anchor="middle" font-size="15" fill="#8fa1b0">AWA ${awa === null ? '--' : Math.round(Math.abs(awa)) + '°' + (awa < 0 ? ' port' : ' stbd')}</text>`
  const tws = R.tws(), twd = R.twd()
  s += `<text x="${cx}" y="${cy + 84}" text-anchor="middle" font-size="15" fill="#8fa1b0">TWS ${tws === null ? '--' : Math.round(tws)} · TWA ${twa === null ? '--' : Math.round(Math.abs(twa)) + '°'} · TWD ${twd === null ? '--' : degTxt(twd)}</text>`
  const ap = apText(); if (ap) s += pill(cx, 388, `Autopilot ${ap}`, ap === 'standby' ? '#1e2d38' : '#163a2c', ap === 'standby' ? '#8fa1b0' : '#5ee0a6', 220)
  return s + '</svg>'
}
function engineDial(cx, cy, id, label) {
  const rpm = num(`propulsion.${id}.revolutions`), on = rpm !== null && rpm > 0.5, r = on ? rpm * 60 : 0, k = val(`propulsion.${id}.coolantTemperature`, 60000)
  const gear = val(`propulsion.${id}.transmission.gear`, 60000), worst = notes().find(n => n.path.startsWith(`notifications.propulsion.${id}`))
  const col = worst ? (['alarm', 'emergency'].includes(worst.state) ? '#e5484d' : '#f5c451') : '#2bb5a6', R0 = 72, f = Math.min(1, r / 3600)
  let s = `<text x="${cx}" y="${cy - 98}" text-anchor="middle" font-size="18" fill="#8fa1b0" font-weight="600">${label}</text>`
  s += `<path d="${arc(cx, cy, R0, -135, 135)}" stroke="#1e2d38" stroke-width="12" fill="none" stroke-linecap="round"/>`
  if (f > 0.002) s += `<path d="${arc(cx, cy, R0, -135, -135 + 270 * f)}" stroke="${col}" stroke-width="12" fill="none" stroke-linecap="round"/>`
  s += `<text x="${cx}" y="${cy + 12}" text-anchor="middle" font-size="${on ? 40 : 30}" font-weight="600" fill="${on ? '#f4f7f9' : '#5d7180'}">${on ? Math.round(r / 10) * 10 : 'off'}</text>`
  s += `<text x="${cx}" y="${cy + 38}" text-anchor="middle" font-size="15" fill="#8fa1b0">${on ? 'rpm · ' : ''}${cTxt(k)}</text>`
  s += `<text x="${cx}" y="${cy + 100}" text-anchor="middle" font-size="15" fill="#8fa1b0">${gear ? (gear === 'neutral' ? 'neutral' : 'in gear') : ''}</text>`
  return s
}
function heroMotor() {
  let s = svgHead + `<text x="16" y="28" font-size="15" fill="#8fa1b0" letter-spacing="1">ENGINES</text>` + pill(200, 30, degTxt(R.hdg()), '#e8eef3', '#0a1016', 74)
  s += engineDial(108, 190, 'port', 'PORT') + engineDial(292, 190, 'starboard', 'STBD')
  const n = notes().filter(n => n.path.startsWith('notifications.propulsion.') || n.path.startsWith('notifications.environment.bilge'))
  const msg = n.length ? n[0].msg : 'All normal', col = n.length ? (['alarm', 'emergency'].includes(n[0].state) ? '#ff6b6b' : '#f5c451') : '#5ee0a6'
  s += `<text x="200" y="346" text-anchor="middle" font-size="17" fill="${col}">${esc(msg)}</text>`
  const ap = apText(); if (ap) s += pill(200, 386, `Autopilot ${ap}`, ap === 'standby' ? '#1e2d38' : '#163a2c', ap === 'standby' ? '#8fa1b0' : '#5ee0a6', 220)
  return s + '</svg>'
}
function heroAnchor(al) {
  const a = val('navigation.anchor.position', 120000), radius = num('navigation.anchor.maxRadius', 600000), rode = num('navigation.anchor.rodeLength', 600000)
  let s = svgHead + `<text x="16" y="28" font-size="15" fill="#8fa1b0" letter-spacing="1">ANCHOR</text>`
  if (!a || typeof a.latitude !== 'number') {
    s += `<text x="200" y="190" text-anchor="middle" font-size="22" fill="#8fa1b0">Anchor up</text><text x="200" y="220" text-anchor="middle" font-size="15" fill="#5d7180">Drop the anchor on a display to start the watch</text>`
    const p = R.pos(); if (p) s += `<text x="200" y="262" text-anchor="middle" font-size="15" fill="#5d7180">SOG ${R.sog() === null ? '--' : R.sog().toFixed(1)} kts · COG ${degTxt(R.cog())}</text>`
    return s + '</svg>'
  }
  const cosl = Math.cos(a.latitude * D2R), XY = (la, lo) => [(lo - a.longitude) * 111320 * cosl, (la - a.latitude) * 110540]
  const p = R.pos(), b = p ? XY(p.latitude, p.longitude) : null, cut = Date.now() - 60 * 60000
  const tr = trackPts.filter(t => t[0] >= cut).map(t => XY(t[1], t[2]))
  let m = (radius || 20) * 1.15; if (b) m = Math.max(m, Math.hypot(...b) * 1.15); if (al) for (const q of tr) m = Math.max(m, Math.hypot(...q) * 1.15)
  const cx = 200, cy = 200, k = 150 / m, S = (q) => [cx + q[0] * k, cy - q[1] * k], rr = (radius || 0) * k
  s += `<text x="384" y="28" text-anchor="end" font-size="15" fill="#8fa1b0">N ↑</text>`
  if (rr > 0) { s += `<circle cx="${cx}" cy="${cy}" r="${rr}" fill="none" stroke="${al ? '#e5484d' : '#d9824a'}" stroke-width="2.5" stroke-dasharray="7 6"/>`; s += `<text x="${cx + rr * 0.72 + 6}" y="${cy + rr * 0.72 + 18}" font-size="15" fill="${al ? '#ff8a8a' : '#d9824a'}">${distTxt(radius)}</text>` }
  let prev = null
  for (const q of tr) { const [x, y] = S(q); if (prev) { const out = al && Math.hypot(...q) > radius && prev.out; s += `<line x1="${prev.x}" y1="${prev.y}" x2="${x}" y2="${y}" stroke="${out ? '#e5484d' : '#4fb3ff'}" stroke-width="${out ? 5 : 2.5}" stroke-linecap="round" opacity="${out ? 1 : 0.8}"/>` } prev = { x, y, out: Math.hypot(...q) > radius } }
  s += `<text x="${cx}" y="${cy + 9}" text-anchor="middle" font-size="26" fill="#e8eef3">⚓</text>`
  if (b) {
    const [x, y] = S(b), h = R.hdg() ?? 0, dist = Math.hypot(...b)
    s += `<line x1="${cx}" y1="${cy}" x2="${x}" y2="${y}" stroke="#5d7180" stroke-width="1.5"/>`
    const [mx, my] = [(cx + x) / 2, (cy + y) / 2]; s += `<rect x="${mx - 30}" y="${my - 12}" width="60" height="22" rx="5" fill="#0f1820"/><text x="${mx}" y="${my + 5}" text-anchor="middle" font-size="15" fill="#f4f7f9" font-weight="600">${distTxt(dist).replace(/ (ft|m)$/, '')}</text>`
    const P = (aa, r) => pol(x, y, h + aa, r); const [t1, t2] = P(0, 14), [l1, l2] = P(140, 11), [r1, r2] = P(-140, 11)
    s += `<polygon points="${t1},${t2} ${l1},${l2} ${r1},${r2}" fill="${al ? '#e5484d' : '#4fb3ff'}" stroke="#0a1016" stroke-width="1.5"/>`
    const d = al ? drift() : null
    if (d && d.kn >= 0.1) { const [a1, a2] = pol(x, y, d.brg, 22), [b1, b2] = pol(x, y, d.brg, 50), [h1, h2] = pol(x, y, d.brg, 62), [p1, p2] = pol(b1, b2, d.brg + 90, 9), [q1, q2] = pol(b1, b2, d.brg - 90, 9); s += `<line x1="${a1}" y1="${a2}" x2="${b1}" y2="${b2}" stroke="#ff9b9b" stroke-width="4"/><polygon points="${h1},${h2} ${p1},${p2} ${q1},${q2}" fill="#ff9b9b"/>` }
  } else s += `<text x="200" y="250" text-anchor="middle" font-size="16" fill="#ff8a8a">No GPS position</text>`
  const twd = R.twd(), tws = R.tws()
  if (twd !== null) { const [x0, y0] = pol(352, 76, twd, 20), [x1, y1] = pol(352, 76, twd + 180, 16), [p1, p2] = pol(x1, y1, twd + 90, 8), [q1, q2] = pol(x1, y1, twd - 90, 8), [h1, h2] = pol(x1, y1, twd + 180, 12); s += `<line x1="${x0}" y1="${y0}" x2="${x1}" y2="${y1}" stroke="#f5c451" stroke-width="4"/><polygon points="${h1},${h2} ${p1},${p2} ${q1},${q2}" fill="#f5c451"/><text x="352" y="122" text-anchor="middle" font-size="15" fill="#f5c451">${tws === null ? '' : Math.round(tws) + ' kts'}</text>` }
  if (!al) {
    const d = R.depth(), scope = rode && d ? rode / d : null
    s += `<text x="24" y="356" font-size="13" fill="#8fa1b0">DISTANCE</text><text x="24" y="386" font-size="26" fill="#f4f7f9" font-weight="600">${b ? distTxt(Math.hypot(...b)) : '--'}</text>`
    s += `<text x="160" y="356" font-size="13" fill="#8fa1b0">RODE</text><text x="160" y="386" font-size="26" fill="#f4f7f9" font-weight="600">${rode ? distTxt(rode) : '--'}</text>`
    s += `<text x="290" y="356" font-size="13" fill="#8fa1b0">SCOPE</text><text x="290" y="386" font-size="26" fill="#f4f7f9" font-weight="600">${scope ? Math.round(scope) + ':1' : '--'}</text>`
  }
  return s + '</svg>'
}
function esc(s) { return String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c])) }

// ---------------------------------------------------------------- detail views (tap a tile; Back returns)
const BANDS = [['shaft', 'Propeller'], ['half', 'Half order'], ['order1', 'Rpm 1×'], ['firing', 'Firing'], ['high', 'High band']]
function detailHtml() {
  const back = `<button data-back>Back</button>`
  if (detail === 'port' || detail === 'starboard') {
    const id = detail, P = `propulsion.${id}`, rpm = num(`${P}.revolutions`), on = rpm !== null && rpm > 0.5
    const bl = num(`environment.bilge.${id}.level`, 120000)
    let h = `<div class="ov"><h2>${id === 'port' ? 'PORT' : 'STARBOARD'} ENGINE ${back}</h2>`
    h += `<div style="font-size:44px;font-weight:600">${on ? Math.round(rpm * 6) * 10 : 'off'} <span class="note">${on ? 'rpm' : ''} ${esc(val(`${P}.transmission.gear`, 60000) || '')}</span></div><div class="kv" style="margin-top:10px">`
    h += `<span>Coolant</span><b>${cTxt(val(`${P}.coolantTemperature`, 60000))}</b><span>Exhaust</span><b>${cTxt(val(`${P}.exhaustTemperature`, 60000))}</b>`
    h += `<span>Saildrive</span><b>${cTxt(val(`${P}.transmission.oilTemperature`, 60000))}</b><span>Alternator</span><b>${cTxt(val(`electrical.alternators.${id}.temperature`, 60000))}</b>`
    h += `<span>Bilge water</span><b>${bl === null ? '--' : bl * 100 < 0.3 ? 'dry' : (bl * 100).toFixed(1) + ' cm'}</b></div>`
    const learned = num(`${P}.vibration.learned`, 600000)
    h += `<h2 style="margin-top:16px">VIBRATION vs NORMAL${on ? '' : ' (engine off)'}</h2><div class="bars">`
    for (const [k, l] of BANDS) { const sc = num(`${P}.vibration.score.${k}`, 600000); const x = sc === null ? null : Math.max(0, Math.min(100, 50 + sc * 6)); h += `<span>${l}</span><div class="bar"><div class="band"></div>${x === null ? '' : `<i style="left:calc(${x}% - 8px)"></i>`}</div><span>${sc === null ? '--' : (sc > 0 ? '+' : '') + Math.round(sc) + ' dB'}</span>` }
    h += `</div>${learned === 0 ? '<p class="note">Still learning what normal sounds like.</p>' : ''}`
    const n = notes().filter(n => n.path.startsWith(`notifications.propulsion.${id}`))
    for (const x of n) h += `<div class="al ${['alarm', 'emergency'].includes(x.state) ? 'alarm' : 'warn'}"><b>${esc(x.msg)}</b></div>`
    return h + '</div>'
  }
  if (detail === 'room') {
    const k = roomKey(), B = `environment.inside.${k}`
    let h = `<div class="ov"><h2>ENGINE ROOM ${back}</h2>`
    if (!k) return h + '<p class="note">No data from the engine room sensor box.</p></div>'
    h += `<div class="kv"><span>Temperature</span><b>${cTxt(val(`${B}.temperature`, 120000))}</b><span>Humidity</span><b>${num(`${B}.relativeHumidity`, 120000) === null ? '--' : Math.round(num(`${B}.relativeHumidity`, 120000) * 100) + '%'}</b>`
    h += `<span>Motion</span><b>${val(`${B}.motion`, 120000) ? 'motion' : 'quiet'}</b><span>Events, 30 min</span><b>${num(`${B}.motionEvents`, 600000) ?? '--'}</b>`
    h += `<span>Engine running</span><b>${val(`${B}.vibration.running`, 120000) ? 'yes' : 'no'}</b><span>Vibration rms</span><b>${num(`${B}.vibration.rms`, 120000) === null ? '--' : num(`${B}.vibration.rms`, 120000).toFixed(3)}</b>`
    for (const id of ['port', 'starboard']) { const bl = num(`environment.bilge.${id}.level`, 120000); h += `<span>Bilge ${id === 'port' ? 'port' : 'stbd'}</span><b>${bl === null ? '--' : bl * 100 < 0.3 ? 'dry' : (bl * 100).toFixed(1) + ' cm'}</b>` }
    h += '</div>'
    const probes = Object.keys(V).filter(p => p.startsWith(`${B}.probes.`) && p.endsWith('.temperature'))
    if (probes.length) { h += `<h2 style="margin-top:16px">PROBES</h2><div class="kv">`; for (const p of probes) h += `<span>${esc(p.split('.')[4].slice(-4))}</span><b>${cTxt(val(p, 120000))}</b>`; h += '</div>' }
    return h + '</div>'
  }
  if (detail === 'ap') {
    let h = `<div class="ov"><h2>AUTOPILOT ${back}</h2>`
    h += `<div class="kv"><span>State</span><b>${esc(val('steering.autopilot.state', 60000) || '--')}</b><span>Heading</span><b>${degTxt(R.hdg())}</b>`
    const th = num('steering.autopilot.target.headingMagnetic', 60000), tw = num('steering.autopilot.target.windAngleApparent', 60000)
    h += `<span>Target heading</span><b>${th === null ? '--' : degTxt(th / D2R) + ' M'}</b><span>Target wind</span><b>${tw === null ? '--' : Math.round(Math.abs(tw / D2R)) + '°' + (tw < 0 ? ' port' : ' stbd')}</b></div>`
    return h + `<p class="note" style="margin-top:16px">View only. Steer from the autopilot head or a display.</p></div>`
  }
  if (detail === 'alerts') {
    let h = `<div class="ov"><h2>ALERTS ${back}</h2>`
    const n = notes(); if (!n.length) h += '<p class="note">No alerts.</p>'
    for (const x of n) h += `<div class="al ${['alarm', 'emergency'].includes(x.state) ? 'alarm' : 'warn'}"><b>${esc(x.msg)}</b><div class="note">${esc(x.state)} · ${esc(x.path.slice(14))}</div></div>`
    if (shallowOn) h += `<div class="al alarm"><b>Shallow: ${depthTxt(R.depth())} ${depthUnit}, below the ${depthTxt(disp.shallowM)} ${depthUnit} limit</b></div>`
    return h + '</div>'
  }
  return ''
}
function roomKey() {
  const ks = new Set(); for (const p in V) { const m = /^environment\.inside\.([A-Za-z0-9]+)\.temperature$/.exec(p); if (m && m[1] !== 'ecowittGateway') ks.add(m[1]) }
  const l = [...ks]; return l.find(k => /engine/i.test(k)) || l[0] || null
}

// ---------------------------------------------------------------- render (once a second)
function cls(el, c, on) { el.classList.toggle(c, !!on) }
function health(el, a, okMs, warnMs) { cls(el, 'ok', a <= okMs); cls(el, 'warn', a > okMs && a <= warnMs); cls(el, 'bad', a > warnMs && a !== Infinity) }
function render() {
  const now = new Date(); $('clock').textContent = now.toTimeString().slice(0, 5)
  health($('h-gps'), age('navigation.position'), 5000, 30000)
  health($('h-sk'), wsOpen ? Date.now() - wsLast : Infinity, 5000, 30000); if (!wsOpen) cls($('h-sk'), 'bad', true)
  health($('h-wind'), Math.min(age('environment.wind.speedApparent'), age('environment.wind.speedTrue')), 5000, 30000)
  shallowCheck(); const alarms = activeAlarms(), anchorAl = alarms.find(a => a.kind === 'anchor')
  // mode buttons: your choice; an anchor alarm shows the anchor view (STATIONARY in red) until it ends
  const view = anchorAl ? 'stat' : mode
  document.querySelectorAll('.mb').forEach(b => { cls(b, 'on', b.dataset.m === view); cls(b, 'alarm', anchorAl && b.dataset.m === 'stat') })
  // rows
  const p = R.pos()
  $('r-pos').innerHTML = p ? `<span class="lb">LAT</span><span>${dm(p.latitude, true)}</span><span class="lb">LON</span><span>${dm(p.longitude, false)}</span><span class="gq">${num('navigation.gnss.satellites', 60000) ?? '--'} sats · HDOP ${num('navigation.gnss.horizontalDilution', 60000)?.toFixed(1) ?? '--'}</span>`
    : `<span class="lb">LAT</span><span style="color:#5d7180">--</span><span class="lb">LON</span><span style="color:#5d7180">--</span><span class="gq">no GPS position</span>`
  const w = R.wind(), sp = R.sog(), d = R.depth()
  $('v-wind').textContent = isFinite(w) ? Math.round(w) : '--'; cls($('v-wind'), 'stale', !isFinite(w))
  $('v-speed').textContent = sp === null ? '--' : sp.toFixed(1); cls($('v-speed'), 'stale', sp === null)
  $('v-depth').textContent = depthTxt(d); cls($('v-depth'), 'stale', d === null); cls($('v-depth'), 'red', shallowOn)
  $('lb-depth').textContent = `DEPTH (${depthUnit})`; $('b-units').textContent = depthUnit; cls($('r-depth'), 'alarm', shallowOn)
  drawLog($('l-wind'), logs.wind, '#f5c451', v => v, 0, null)
  drawLog($('l-speed'), logs.speed, '#4fb3ff', v => v, 1, null)
  const dconv = depthUnit === 'ft' ? v => v * FT : v => v
  drawLog($('l-depth'), logs.depth, '#4fb3ff', dconv, depthUnit === 'ft' ? 0 : 1, disp.shallowOn ? disp.shallowM : null, true)
  // systems strip
  const N = notes()
  for (const [id, el] of [['port', $('s-port')], ['starboard', $('s-stbd')]]) {
    const rpm = num(`propulsion.${id}.revolutions`), on = rpm !== null && rpm > 0.5, bl = num(`environment.bilge.${id}.level`, 120000)
    const worst = N.find(n => n.path.startsWith(`notifications.propulsion.${id}`))
    el.innerHTML = `${id === 'port' ? 'PORT' : 'STBD'} ENGINE<b>${rpm === null ? '--' : on ? Math.round(rpm * 6) * 10 + ' rpm' : 'off'}</b>${worst ? esc(worst.msg) : `${cTxt(val(`propulsion.${id}.coolantTemperature`, 60000))} coolant · bilge ${bl === null ? '--' : bl * 100 < 0.3 ? 'dry' : (bl * 100).toFixed(1) + ' cm'}`}`
    cls(el, 'alarm', worst && ['alarm', 'emergency'].includes(worst.state)); cls(el, 'warn', worst && !['alarm', 'emergency'].includes(worst.state)); cls(el, 'sel', detail === id)
  }
  const k = roomKey(), B = k ? `environment.inside.${k}` : null, rh = B ? num(`${B}.relativeHumidity`, 120000) : null
  $('s-room').innerHTML = `ENGINE ROOM<b>${B ? cTxt(val(`${B}.temperature`, 120000)) : '--'}${rh === null ? '' : ' · ' + Math.round(rh * 100) + '%'}</b>${B ? (val(`${B}.motion`, 120000) ? 'motion' : 'quiet') : 'no sensor data'}`
  cls($('s-room'), 'sel', detail === 'room')
  const ap = apText(); $('s-ap').innerHTML = `AUTOPILOT<b>${ap ? esc(ap) : '--'}</b>view only`; cls($('s-ap'), 'sel', detail === 'ap')
  $('n-alerts').textContent = N.length + (shallowOn ? 1 : 0); cls($('n-alerts'), 'hot', alarms.length > 0)
  $('b-sound').textContent = soundOn ? (actx ? 'Sound on' : 'Sound: tap') : 'Sound off'; cls($('b-sound'), 'on', soundOn)
  cls($('b-night'), 'on', night); document.body.classList.toggle('night', night)
  // hero
  let html
  if (anchorAl) html = heroAnchor(true)
  else if (detail) html = detailHtml()
  else html = view === 'sail' ? heroSail() : view === 'motor' ? heroMotor() : heroAnchor(false)
  if (anchorAl) {   // the red pill over the title, like the displays
    const dist = num('navigation.anchor.currentRadius', 10000)
    const t = anchorAl.noGps ? 'NO GPS' : `DRAGGING ${distTxt(dist ?? NaN)}`
    html = html.replace('</svg>', pill(16 + (t.length * 10 + 28) / 2, 28, t, '#e5484d', '#fff', t.length * 10 + 28) + '</svg>')
  }
  // STATIONARY: the anchor on a chart, its own module (anchor.js), which keeps the chart between seconds
  const statView = view === 'stat' && !detail && window.FSA
  $('mid').hidden = !!statView; $('anv').hidden = !statView; document.body.classList.toggle('stat', !!statView)
  if (window.FSA) FSA.tick(!!statView)
  if (!statView) $('hero').innerHTML = html
  // alarm strip + frame + sound
  const top = alarms[0], strip = $('strip'), frame = $('frame')
  if (!top) { strip.hidden = true; frame.hidden = true; lastAlarmKey = null; return }
  const loud = alarms.some(a => !a.silenced)
  frame.hidden = false; cls(frame, 'quiet', !loud)
  const since = mmss(Date.now() - alarmSince[top.key]), radius = num('navigation.anchor.maxRadius', 600000)
  let t1, t2
  if (top.kind === 'anchor') { t1 = top.noGps ? `No GPS position · ${since}` : `Outside ${distTxt(radius)} circle · ${since}`; t2 = top.noGps ? 'Drag alarm blind' : driftTxt() }
  else if (top.kind === 'shallow') { t1 = `SHALLOW ${depthTxt(d)} ${depthUnit} · below ${depthTxt(disp.shallowM)} ${depthUnit} limit · ${since}`; t2 = depthRateTxt() }
  else { t1 = `${top.msg} · ${since}`; t2 = top.n && top.n.n && top.n.n.detail ? top.n.n.detail : '' }
  if (alarms.length > 1) t2 += `  ·  +${alarms.length - 1} more alarm${alarms.length > 2 ? 's' : ''}`
  strip.hidden = false; cls(strip, 'quiet', top.silenced)
  if (!strip.firstChild) strip.innerHTML = `<div class="tx"><div class="t1"></div><div class="t2"></div></div><button data-sil>Silence</button>`   // built once: a tap is never lost
  strip.querySelector('.t1').textContent = top.silenced ? `${t1} · silenced ${mmss(silencedUntil[top.key] - Date.now())}` : t1
  strip.querySelector('.t2').textContent = top.silenced ? '' : t2
  strip.querySelector('button').hidden = top.silenced
  if (loud && soundOn && actx && Date.now() - beepAt > 900) { beepAt = Date.now(); beep(0.25); setTimeout(() => beep(0.25), 400) }
  if (top.key !== lastAlarmKey) { lastAlarmKey = top.key; detail = null }
}

// ---------------------------------------------------------------- taps
$('tb').addEventListener('click', (e) => {
  const b = e.target.closest('.mb'); if (b) { mode = b.dataset.m; save('mode', mode); detail = null; if (mode === 'stat') loadTrack(); render() }
})
$('b-sound').onclick = () => { soundToggle(); render() }
$('b-night').onclick = () => { night = !night; save('night', night); render() }
$('b-units').onclick = () => { depthUnit = depthUnit === 'ft' ? 'm' : 'ft'; save('du', depthUnit); render() }
$('b-alerts').onclick = () => { detail = detail === 'alerts' ? null : 'alerts'; render() }
$('sys').addEventListener('click', (e) => { const t = e.target.closest('.s'); if (!t) return; detail = detail === t.dataset.d ? null : t.dataset.d; render() })
$('hero').addEventListener('pointerdown', (e) => { if (e.target.closest('[data-back]')) { detail = null; render() } })   // the view is redrawn every second
$('strip').addEventListener('click', (e) => {
  const b = e.target.closest('[data-sil]'); if (!b) return
  for (const k in alarmSince) silencedUntil[k] = Date.now() + 120000   // Silence: 2 minutes, like the displays
  // an anchor or boat alarm: Silence for everyone (displays, Signal K, this page), as on the displays
  if (window.FSA && activeAlarms().some(a => a.kind === 'anchor' || a.key === 'notifications.navigation.anchor.neighbor')) FSA.silence()
  render()
})
window.addEventListener('resize', render)

// ---------------------------------------------------------------- start
if (SIM) { const c = document.createElement('span'); c.className = 'sim'; c.textContent = `TEST ${SIM}`; $('tb').insertBefore(c, $('clock')) }
connect(); loadHistory(); loadTrack(); loadDisplays()
setInterval(render, 1000); setInterval(sample, STEP_S * 1000); setInterval(loadDisplays, 30000)
setInterval(() => { if (document.visibilityState === 'visible') loadHistory() }, 10 * 60000)   // refill after a sleep
document.addEventListener('visibilitychange', () => { if (document.visibilityState === 'visible') { loadHistory(); loadTrack() } })
render()
