// FairSeas boat page, STATIONARY view (20 Dec 2026): the anchor watch on a sea chart, with rode, alarm distance, the boats
// close by and the changes. Data and commands go through the bridge (api/anchor) to the FairSeas Anchor plugin on the Pi,
// which passes them to the alarm service. The chart (Open Waters Seamap, drawn with MapLibre) is only a background: the
// watch never uses it, and without internet the plain plot shows the same.
// app.js calls FSA.tick() once a second; this file keeps the chart alive between ticks.
import * as maplibregl from './lib/maplibre-gl.mjs'

const $ = (id) => document.getElementById(id)
const M = 111195, D2R = Math.PI / 180, STYLE = 'https://tiles.openwaters.io/seamap/style.json'
const COL = { closing: '#ff6a4d', moving: '#f5c451', ok: '#5ee0a6', new: '#5ee0a6', passing: '#93a7b8', lost: '#93a7b8', ignored: '#93a7b8' }
const keep = (k, d) => { try { const v = localStorage.getItem(k); return v === null ? d : JSON.parse(v) } catch (e) { return d } }
const put = (k, v) => { try { localStorage.setItem(k, JSON.stringify(v)) } catch (e) {} }

let V = null, gotAt = 0, map = null, chartFailed = false, chart = keep('a-chart', true), zoom = keep('a-zoom', 'swing'), moved = false
let rodeTyped = null, radTyped = null, busy = false, pending = null, drag = null, shown = false

// ---------------------------------------------------------------- units: the page's ft / m button (app.js)
const ft = () => depthUnit === 'ft', K = () => ft() ? 0.3048 : 1, u = () => ft() ? 'ft' : 'm'
const out = (m) => m == null || !isFinite(m) ? '--' : Math.round(m / K()) + ' ' + u()
const step = () => 5 * K()   // -5 / +5 in the unit shown

// ---------------------------------------------------------------- data
async function load() {
  try { const r = await fetch('api/anchor', { signal: AbortSignal.timeout(5000) }); const o = await r.json(); if (!r.ok) throw new Error(o.message); V = o; gotAt = Date.now() }
  catch (e) { if (Date.now() - gotAt > 8000) V = null }
}
function say(t, good) { const m = $('a-msg'); m.textContent = t || ''; m.className = good ? 'good' : '' ; clearTimeout(say.t); if (t) say.t = setTimeout(() => { m.textContent = '' }, 8000) }
async function send(name, body, done) {
  if (busy) return false; busy = true
  let r, o = {}
  try {
    r = await fetch('api/anchor/' + name, { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-FairSeas': '1' }, body: JSON.stringify(body || {}) })
    try { o = await r.json() } catch (e) {}
  } catch (e) { busy = false; say('No contact with the Pi. Look at a display to see if anything changed.'); return false }
  busy = false
  if (r.status === 401 && o.lock) { pending = { name, body, done }; askPin(); return false }
  if (!r.ok) { say(o.message || 'Not done (' + r.status + ')'); return false }
  say(o.saved === false ? done + ' But it could not be saved for a restart.' : done, o.saved !== false)
  await load(); draw(); return true
}

// ---------------------------------------------------------------- PIN
function askPin(retry) {
  $('a-pin').hidden = false; $('a-pinmsg').textContent = retry || 'Changing the anchor needs the PIN.'; $('a-pinin').value = ''; setTimeout(() => $('a-pinin').focus(), 50)
}
async function unlock() {
  const pin = $('a-pinin').value.trim(); if ($('a-pinin').disabled) return
  let r, o = {}
  $('a-pinin').disabled = true; $('a-pinmsg').textContent = 'Checking…'   // nothing typed meanwhile gets lost
  try { r = await fetch('api/unlock', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-FairSeas': '1' }, body: JSON.stringify({ pin }) }); try { o = await r.json() } catch (e) {} }
  catch (e) { $('a-pinin').disabled = false; return askPin('No contact with the Pi.') }
  $('a-pinin').disabled = false
  if (!r.ok) return askPin(o.message || 'Wrong PIN')
  $('a-pin').hidden = true; await load(); draw()
  if (pending) { const p = pending; pending = null; await send(p.name, p.body, p.done) }
}

// ---------------------------------------------------------------- geometry
const since = () => { const ev = (V && V.service && V.service.events) || []; for (let i = ev.length - 1; i >= 0; i--) if (/^Anchor down/.test(ev[i].text)) return Date.parse(ev[i].utc); return null }
const hm = (t) => new Date(t).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' })
function reach(rode) {   // the same sums as the plugin (geometry.js): the chain straight from the anchor up to the bow
  const o = V.options, d = V.depth == null ? 0 : V.depth, h = d + o.bowHeight
  return rode > h ? Math.sqrt(rode * rode - h * h) + o.gpsToBow : null
}
function alarmFor(rode) { const r = reach(rode); return r === null ? null : Math.min(150, Math.max(10, Math.round(Math.max(rode * 1.2, r + 5)))) }   // the rode + 20%, at least 5 m beyond the reach
function centre() {
  const s = V && V.service, a = s && s.anchor
  if (a && a.on && a.latitude != null) return { la: a.latitude, lo: a.longitude, a: true }
  const p = (s && s.boat) || (typeof R !== 'undefined' && R.pos())
  return p ? { la: p.latitude, lo: p.longitude, a: false } : null
}
function range(c) {   // metres from the centre that must fit
  const s = V.service, a = s.anchor, on = a && a.on
  let m = on ? a.radius * 1.35 : 60
  if (s.distance != null) m = Math.max(m, s.distance * 1.2)
  if (on) for (const p of V.track) m = Math.max(m, dist(c, p[0], p[1]) * 1.1)
  const B = (V.near && V.near.boats) || []
  if (zoom === 'boats' || B.some((b) => b.status === 'closing')) for (const b of B) if (b.status !== 'passing') m = Math.max(m, Math.min(dist(c, b.latitude, b.longitude) * 1.15, 950))
  if (zoom === 'bay') m = Math.max(m * 4, 600)
  return m
}
const dist = (c, la, lo) => Math.hypot((lo - c.lo) * M * Math.cos(c.la * D2R), (la - c.la) * M)

// ---------------------------------------------------------------- chart
function wantChart() { return chart && !chartFailed && navigator.onLine !== false }
function makeMap(c) {
  try {
    map = new maplibregl.Map({ container: 'amap', style: STYLE, center: [c.lo, c.la], zoom: 15, attributionControl: { compact: true }, dragRotate: false, pitchWithRotate: false, touchPitch: false, fadeDuration: 0 })
  } catch (e) { chartFailed = true; map = null; return }   // no WebGL: plain plot
  map.touchZoomRotate.disableRotation()
  map.on('move', overlay)
  map.on('dragstart', (e) => { if (e.originalEvent) { moved = true; tools() } })
  map.on('zoomstart', (e) => { if (e.originalEvent) { moved = true; tools() } })
  let errors = 0
  map.on('error', (e) => { if (!map.isStyleLoaded() && ++errors >= 1 && !map.loaded()) { chartFailed = true; dropMap(); draw() } })
  setTimeout(() => { if (map && !map.isStyleLoaded()) { chartFailed = true; dropMap(); draw() } }, 15000)   // no internet: plain plot
}
function dropMap() { if (map) { try { map.remove() } catch (e) {} map = null } $('amap').replaceChildren() }
function fit(c) {
  if (!map || moved) return
  const el = $('amapw'), px = Math.min(el.clientWidth, el.clientHeight) / 2 * 0.88, m = range(c)
  const z = Math.log2(78271.517 * Math.cos(c.la * D2R) * px / m)
  map.jumpTo({ center: [c.lo, c.la], zoom: Math.max(1, Math.min(20, z)) })
}
// lat/lon -> pixels in the map box: from the chart when it is on, else our own plain plot around the centre
function projector(c) {
  const el = $('amapw'), w = el.clientWidth, h = el.clientHeight
  if (map) return { w, h, xy: (la, lo) => { const p = map.project([lo, la]); return [p.x, p.y] }, k: 1 / (78271.517 * Math.cos(c.la * D2R) / 2 ** map.getZoom()) }
  const k = Math.min(w, h) / 2 * 0.88 / range(c), cx = w / 2, cy = h / 2
  return { w, h, k, xy: (la, lo) => [cx + (lo - c.lo) * M * Math.cos(c.la * D2R) * k, cy - (la - c.la) * M * k] }
}

// ---------------------------------------------------------------- the picture over the chart
const hull = (x, y, deg, len, fill, line, dash) => `<path transform="translate(${x.toFixed(1)} ${y.toFixed(1)}) rotate(${(deg || 0).toFixed(0)}) scale(${(len / 20).toFixed(2)})" d="M0-10C4-5 4 2 3 10H-3C-4 2-4-5 0-10Z" fill="${fill}" stroke="${line}" stroke-width="${(1.5 * 20 / len).toFixed(2)}" ${dash ? 'stroke-dasharray="2 2"' : ''}/>`
const pill = (x, y, t, fg, bg = '#0a1016e6') => { const w = t.length * 8 + 22; return `<rect x="${(x - w / 2).toFixed(0)}" y="${(y - 14).toFixed(0)}" width="${w}" height="28" rx="14" fill="${bg}"/><text x="${x.toFixed(0)}" y="${(y + 5).toFixed(0)}" text-anchor="middle" fill="${fg}" font-size="14" font-weight="600">${esc(t)}</text>` }
function overlay() {
  const svg = $('aov'); if (!V || !V.serviceRuns) { svg.innerHTML = ''; return }
  const c = centre(); if (!c) { svg.innerHTML = `<text x="50%" y="50%" text-anchor="middle" fill="#8fa1b0" font-size="16">No GPS position</text>`; return }
  const s = V.service, a = s.anchor, on = !!(a && a.on), P = projector(c), plain = !map, al = s.alarm === 'drag'
  svg.setAttribute('viewBox', `0 0 ${P.w} ${P.h}`)
  let h = ''
  if (plain) h += `<rect width="${P.w}" height="${P.h}" fill="#0b141c"/>`
  if (on) {
    const [ax, ay] = drag ? drag.at : P.xy(a.latitude, a.longitude), r = a.radius * P.k
    h += `<circle cx="${ax}" cy="${ay}" r="${r.toFixed(1)}" fill="${al ? '#e5484d22' : 'none'}" stroke="${al ? '#ff3b30' : '#ff5a3a'}" stroke-width="3" stroke-dasharray="9 7"/>`
    h += r > 90 ? pill(Math.max(70, ax - r - 8), ay, 'Alarm ' + out(a.radius), '#ff8a70') : pill(ax, ay + r + 22, 'Alarm ' + out(a.radius), '#ff8a70')   // small circle: below it
    if (V.track.length > 1) h += `<polyline fill="none" stroke="#e8eef3" stroke-opacity=".75" stroke-width="2.5" stroke-linejoin="round" points="${V.track.map((p) => P.xy(p[0], p[1]).map((v) => v.toFixed(1)).join()).join(' ')}"/>`
  }
  for (const b of (V.near && V.near.boats) || []) {   // other boats: hull to scale (never tiny), their track, distance
    const [x, y] = P.xy(b.latitude, b.longitude); if (x < -40 || y < -40 || x > P.w + 40 || y > P.h + 40) continue
    const C = COL[b.status] || '#93a7b8', off = ['lost', 'ignored', 'passing'].includes(b.status)
    if (b.track && b.track.length > 1) h += `<polyline fill="none" stroke="${C}" stroke-opacity=".6" stroke-width="1.5" points="${b.track.map((p) => P.xy(p[0], p[1]).map((v) => v.toFixed(1)).join()).join(' ')}"/>`
    h += hull(x, y, b.heading == null ? 0 : b.heading / D2R, Math.max(16, b.length * P.k), off ? 'none' : C, C, off)
    if (!off || b.status === 'lost') h += `<text x="${x + (x > P.w - 90 ? -14 : 14)}" y="${y + 5}" text-anchor="${x > P.w - 90 ? 'end' : 'start'}" fill="${C}" font-size="13" font-weight="600" paint-order="stroke" stroke="#0a1016" stroke-width="3">${out(b.gap)}</text>`
  }
  if (s.boat) {
    const [bx, by] = P.xy(s.boat.latitude, s.boat.longitude), hd = V.heading == null ? 0 : V.heading / D2R
    if (on) {
      const [ax, ay] = drag ? drag.at : P.xy(a.latitude, a.longitude)
      h += `<line x1="${ax}" y1="${ay}" x2="${bx}" y2="${by}" stroke="#e8eef3" stroke-width="1.5" stroke-dasharray="4 4"/>`
      const L = Math.hypot(bx - ax, by - ay)   // the distance beside the line, on the side away from the boat's bow
      if (s.distance != null && L > 50) { const nx = -(by - ay) / L, ny = (bx - ax) / L, sd = nx * Math.sin(hd * D2R) - ny * Math.cos(hd * D2R) > 0 ? -1 : 1; h += pill(ax + (bx - ax) * 0.45 + nx * 30 * sd, ay + (by - ay) * 0.45 + ny * 30 * sd, out(s.distance) + ' out', '#f4f7f9') }
    }
    h += hull(bx, by, hd, Math.max(24, V.options.boatLength * P.k), al ? '#e5484d' : '#2f7fd8', '#0a1016')
  }
  if (on) {   // the anchor on top: press and drag it to move the mark
    const [ax, ay] = drag ? drag.at : P.xy(a.latitude, a.longitude)
    h += `<g id="a-mark" class="${lockOpen() ? 'can' : ''}"><circle cx="${ax}" cy="${ay}" r="22" fill="#0a1016" fill-opacity="${drag ? 0.7 : 0.35}"/><text x="${ax}" y="${ay + 9}" text-anchor="middle" font-size="26" fill="#f4f7f9">⚓</text></g>`
  }
  const twd = typeof R !== 'undefined' ? R.twd() : null, tws = typeof R !== 'undefined' ? R.tws() : null
  if (twd !== null) {   // wind: where it comes from, top right
    const x = P.w - 54, y = 92, d = twd * D2R, tip = [x - Math.sin(d) * 4, y + Math.cos(d) * 4], tail = [x + Math.sin(d) * 30, y - Math.cos(d) * 30]
    h += `<line x1="${tail[0]}" y1="${tail[1]}" x2="${tip[0]}" y2="${tip[1]}" stroke="#f5c451" stroke-width="4"/><circle cx="${tip[0]}" cy="${tip[1]}" r="5" fill="#f5c451"/>${tws === null ? '' : pill(x, y + 46, Math.round(tws) + ' kts', '#f5c451')}`
  }
  svg.innerHTML = h
}

// ---------------------------------------------------------------- the cards
const esc = (t) => String(t).replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]))
const lockOpen = () => !V || !V.lock || V.lock.open
const ago = (t) => t < 90 ? t + ' s ago' : Math.round(t / 60) + ' min ago'
function about(b) {
  const r = b.rate == null ? 0 : b.rate * 60, up = b.upwind ? 'Upwind. ' : ''
  if (b.status === 'lost') return 'No report for ' + Math.round(b.age / 60) + ' min. Last known place'
  const st = { closing: 'Coming closer' + (r < -0.5 ? ', ' + out(-r) + ' a minute' : ''), moving: 'Has left its place', ok: 'Lies at its place', new: 'Just seen, not followed yet', passing: 'Under way', ignored: 'Ignored until it leaves' }[b.status] || ''
  return up + st + '. ' + ago(b.age) + (b.sizeKnown ? '' : '. Size unknown')
}
function cards() {
  const s = V && V.service, run = V && V.serviceRuns, a = s && s.anchor, on = !!(run && a && a.on), f = document.activeElement
  $('anv').classList.toggle('dead', !run)
  // title and the line under it
  const t0 = on ? since() : null
  $('a-title').textContent = !V ? 'No contact with the Pi' : !run ? 'Alarm service not running' : !a ? 'Waiting for the displays' : on ? 'Anchor down' + (t0 ? ' since ' + hm(t0) : '') : 'Anchor up'
  const now = !run ? 'Check the anchor on a display' : s.stale ? 'An old anchor was found' : s.alarm === 'drag' ? 'OUTSIDE, ' + out(s.distance) + ' out' : s.alarm ? 'NO GPS: the watch is blind' : !on ? (s.boat ? 'GPS ready' : 'No GPS position') : s.distance == null ? 'Waiting for GPS' : 'Watching, ' + out(s.distance) + ' out'
  $('a-now').textContent = now; $('a-now').className = 'v ' + (!run || s.alarm ? 'bad' : on && s.distance != null ? 'ok' : 'warn')
  // rode: -5 / +5 in the unit shown; Set appears when it differs from what is set
  const setR = on && a.rode ? a.rode : null
  if (f !== $('a-rode') && rodeTyped === null) $('a-rode').value = setR ? Math.round(setR / K()) : ''
  $('a-rodeu').textContent = u(); $('a-radu').textContent = u()
  const typedR = $('a-rode').value === '' ? null : Number($('a-rode').value) * K()
  const rodeDiff = on && typedR !== null && (setR === null || Math.abs(typedR - setR) > 0.05)
  $('a-rodeset').hidden = !rodeDiff
  const preview = rodeDiff && V.options.fromRode ? alarmFor(typedR) : null
  if (f !== $('a-rad') && radTyped === null) $('a-rad').value = on ? Math.round((preview || a.radius) / K()) : ''
  $('a-radset').hidden = !(on && radTyped !== null)
  const rc = on && a.rode ? reach(a.rode) : null
  $('a-radsub').textContent = rodeDiff ? (preview ? 'With ' + $('a-rode').value + ' ' + u() + ' of rode: ' + out(preview) : 'That rode is shorter than the depth') : on && rc !== null && V.options.fromRode && Math.abs(alarmFor(a.rode) - a.radius) < 0.6 ? (a.rode * 1.2 >= rc + 5 ? 'Rode + 20%, farthest reach ' + out(rc) : 'Farthest reach ' + out(rc) + ' + ' + out(5)) : on ? 'Set by hand' : 'Follows the rode'
  $('a-scope').textContent = V && V.scope ? Math.round(V.scope) + ':1' : '--'
  $('a-depth').textContent = V && V.depth != null ? (ft() ? Math.round(V.depth / 0.3048) + ' ft' : V.depth.toFixed(1) + ' m') : 'No sounder'
  for (const id of ['a-rm', 'a-rp', 'a-rode']) $(id).disabled = !run
  $('a-rad').disabled = !on
  $('a-drop').hidden = on; $('a-drop').disabled = !run || !s.boat
  $('a-raise').hidden = !on
  // alarm, Silence and the old-anchor question
  const ba = run && s.boats && s.boats.alarm, loud = run && (s.sounding || (s.boats && s.boats.sounding))
  $('a-sil').hidden = !(run && (s.alarm || ba) && !s.stale)
  $('a-sil').textContent = loud ? 'Silence 2 min, everywhere' : s && s.silenceLeft ? 'Silent for ' + s.silenceLeft + ' s' : 'Silence 2 min, everywhere'
  $('a-sil').disabled = !loud
  $('a-stale').hidden = !(run && s.stale)
  if (run && s.stale) $('a-staletxt').textContent = 'The saved anchor is ' + out(s.stale.meters) + ' away. Is it still down?'
  $('a-boatal').hidden = !ba
  if (ba) $('a-boataltxt').textContent = (ba.inside ? 'Boat inside the limit: ' + out(ba.gap) + ' to the ' + ba.dir : 'Boat closing from the ' + ba.dir + ': ' + out(ba.gap) + ', here in about ' + ba.min + ' min') + (ba.count > 1 ? '. ' + ba.count + ' boats' : '')
  // boats close by
  const n = V && V.near, o = V && V.options, L = n ? n.boats : []
  $('c-boats').hidden = !V || o.ais === 'none'
  if (V && !$('a-boats').contains(f)) {
    $('a-boats').replaceChildren(...(L.length ? L.slice(0, 12).map((b) => {
      const d = document.createElement('div'); d.className = 'bt'
      d.innerHTML = `<i style="border-color:${COL[b.status]};${['lost', 'ignored', 'passing'].includes(b.status) ? '' : 'background:' + COL[b.status]}"></i><div><span></span><small></small></div><b></b><button></button>`
      d.querySelector('span').textContent = b.name || 'No name'; d.querySelector('small').textContent = about(b)
      d.querySelector('b').textContent = out(b.gap); if (['closing', 'lost'].includes(b.status)) d.querySelector('b').style.color = COL[b.status]
      const g = d.querySelector('button'); g.textContent = b.status === 'ignored' ? 'Follow' : 'Ignore'; g.setAttribute('aria-label', g.textContent + ' ' + (b.name || 'this boat'))
      g.onclick = () => send('ignoreBoat', { id: b.id, ignore: b.status !== 'ignored' }, b.status === 'ignored' ? 'Followed again.' : 'No alarm from this boat until it leaves or you raise the anchor.')
      return d
    }) : [Object.assign(document.createElement('small'), { textContent: !run ? 'Unknown' : n && n.quiet ? 'No boats on AIS any more. That is not "all clear".' : n ? 'No boats on AIS within ' + out(o.within) + '.' : 'Starting' })]))
  }
  $('a-limit').textContent = n ? 'Limit ' + out(n.limit) + ' hull to hull' : ''
  // changes
  $('a-log').replaceChildren(...((s && s.events) || []).slice(-8).reverse().map((e) => {
    const d = document.createElement('div'); d.textContent = hm(e.utc) + '  ' + e.text.replace(/(\d+(?:\.\d+)?) m\b/g, (x, v) => out(Number(v))); return d
  }))
  // lock
  const lk = V && V.lock
  $('a-lock').innerHTML = !lk ? '' : !lk.pin ? 'No PIN set: anyone on this Wi-Fi can change the anchor.' : lk.open ? `Unlocked with PIN, locks again in ${Math.max(1, Math.ceil(lk.left / 60))} min · <button id="a-lockbtn">Lock now</button>` : 'Locked: changes need the PIN · <button id="a-unlockbtn">Unlock</button>'
  // footer over the chart
  $('a-swing').textContent = on && t0 ? 'Swing since the drop, ' + dur(Date.now() - t0) : on ? 'Swing since the drop' : ''
  $('a-swing').hidden = !on
}
const dur = (ms) => { const m = Math.round(ms / 60000); return m < 60 ? m + ' min' : Math.floor(m / 60) + ' h ' + (m % 60) + ' min' }
function tools() {
  for (const b of document.querySelectorAll('#anv [data-z]')) b.classList.toggle('on', b.dataset.z === zoom && !moved)
  for (const b of document.querySelectorAll('#anv [data-c]')) b.classList.toggle('on', (b.dataset.c === 'chart') === (chart && !chartFailed))
  $('a-nochart').hidden = !(chart && chartFailed)
  const c = V && centre(); const sat = $('a-sat')
  if (c) sat.href = `https://www.google.com/maps/@?api=1&map_action=map&center=${c.la.toFixed(5)},${c.lo.toFixed(5)}&zoom=18&basemap=satellite`
  sat.classList.toggle('off', !c)
}

// ---------------------------------------------------------------- once a second, from app.js
function draw() {
  if (!shown) return
  const c = V && V.serviceRuns ? centre() : null
  if (c && wantChart() && !map) makeMap(c)
  if (map && !wantChart()) dropMap()
  if (map && c) fit(c)
  cards(); tools(); overlay()
}
let loadAt = 0
window.FSA = {
  tick(visible) {
    if (visible && !shown) { shown = true; moved = false; loadAt = 0; if (map) map.resize() }
    if (!visible) { shown = false; if (Date.now() - loadAt >= 10000) { loadAt = Date.now(); load() } return }   // still knows about Silence
    if (Date.now() - loadAt >= 2000) { loadAt = Date.now(); load().then(draw) } else draw()
  },
  quietUntil() { const s = V && V.serviceRuns && V.service; return s && s.silenceLeft > 0 ? gotAt + s.silenceLeft * 1000 : 0 },
  silence() { return send('silence', {}, 'Silent for 2 minutes, here, on the displays and in Signal K.') },
}

// ---------------------------------------------------------------- taps
$('a-rm').onclick = () => { const v = Number($('a-rode').value || (V && V.service.anchor && V.service.anchor.rode ? Math.round(V.service.anchor.rode / K()) : 0)); $('a-rode').value = Math.max(5, v - 5); rodeTyped = true; radTyped = null; draw() }
$('a-rp').onclick = () => { const v = Number($('a-rode').value || 0); $('a-rode').value = Math.min(ft() ? 330 : 100, (v ? v + 5 : (ft() ? 80 : 25))); rodeTyped = true; radTyped = null; draw() }
$('a-rode').oninput = () => { rodeTyped = true; radTyped = null }
$('a-rad').oninput = () => { radTyped = true }
const clean = () => { rodeTyped = radTyped = null }
$('a-rodeset').onclick = async () => { const r = Number($('a-rode').value) * K(); if (!(r > 0)) return say('Type the rode first.'); if (await send('rode', { length: r }, 'Rode set.')) clean() }
$('a-radset').onclick = async () => { const r = Number($('a-rad').value) * K(); if (!(r > 0)) return say('Type the distance first.'); if (await send('radius', { radius: r }, 'Alarm distance set.')) clean() }
$('a-drop').onclick = async () => { const b = {}, r = Number($('a-rode').value) * K(); if (r > 0) b.rodeLength = r; if (await send('drop', b, 'Anchor down.')) clean() }
$('a-sil').onclick = () => FSA.silence()
$('a-dismiss').onclick = () => send('dismissBoat', {}, 'Boat alarm dismissed. It comes back if that boat gets ' + out(10) + ' closer.')
$('a-staleup').onclick = () => send('raiseStale', {}, 'Old anchor raised.')
$('a-stalekeep').onclick = () => send('keepStale', {}, 'Watching.')
$('a-lock').onclick = async (e) => {
  if (e.target.id === 'a-unlockbtn') askPin()
  if (e.target.id === 'a-lockbtn') { await fetch('api/lock', { method: 'POST', headers: { 'Content-Type': 'application/json', 'X-FairSeas': '1' }, body: '{}' }); await load(); draw() }
}
$('a-pinok').onclick = unlock; $('a-pinno').onclick = () => { $('a-pin').hidden = true; pending = null }
$('a-pinin').onkeydown = (e) => { if (e.key === 'Enter') unlock(); if (e.key === 'Escape') $('a-pinno').onclick() }
for (const b of document.querySelectorAll('#anv [data-z]')) b.onclick = () => { zoom = b.dataset.z; put('a-zoom', zoom); moved = false; draw() }
for (const b of document.querySelectorAll('#anv [data-c]')) b.onclick = () => { chart = b.dataset.c === 'chart'; put('a-chart', chart); if (chart) chartFailed = false; moved = false; draw() }
window.addEventListener('online', () => { chartFailed = false; draw() })
window.addEventListener('resize', () => { if (map) map.resize(); draw() })

// hold to raise, 2 seconds, as on the displays
let hold = null; const up = $('a-raise')
const letGo = () => { clearTimeout(hold); hold = null; up.textContent = 'Hold to raise anchor'; up.classList.remove('holding') }
const press = () => { if (hold || up.disabled) return; up.textContent = 'Keep holding…'; up.classList.add('holding'); hold = setTimeout(() => { letGo(); send('raise', {}, 'Anchor up. The watch is off.') }, 2000) }
up.onpointerdown = press; for (const e of ['pointerup', 'pointerleave', 'pointercancel', 'blur']) up.addEventListener(e, letGo)
up.onkeydown = (e) => { if (e.key === ' ' || e.key === 'Enter') { e.preventDefault(); press() } }; up.onkeyup = letGo; up.oncontextmenu = (e) => e.preventDefault()

// move the mark: press the anchor and drag it, then confirm
$('aov').addEventListener('pointerdown', (e) => {
  if (!e.target.closest('#a-mark') || !V || !V.service.anchor || !V.service.anchor.on) return
  if (!lockOpen()) { askPin(); return }
  e.preventDefault(); e.stopPropagation(); $('aov').setPointerCapture(e.pointerId)
  const r = $('aov').getBoundingClientRect(); drag = { start: [e.clientX - r.left, e.clientY - r.top], at: [e.clientX - r.left, e.clientY - r.top] }
  if (map) map.dragPan.disable()
})
$('aov').addEventListener('pointermove', (e) => { if (!drag) return; const r = $('aov').getBoundingClientRect(); drag.at = [e.clientX - r.left, e.clientY - r.top]; overlay() })
$('aov').addEventListener('pointerup', () => {
  if (!drag) return
  const d = drag; if (map) map.dragPan.enable()
  if (Math.hypot(d.at[0] - d.start[0], d.at[1] - d.start[1]) < 6) { drag = null; overlay(); return }
  // pixels -> position, the same way the picture was drawn
  const c = centre(), P = projector(c); let la, lo
  if (map) { const g = map.unproject(d.at); la = g.lat; lo = g.lng } else { la = c.la - (d.at[1] - P.h / 2) / P.k / M; lo = c.lo + (d.at[0] - P.w / 2) / P.k / M / Math.cos(c.la * D2R) }
  const a = V.service.anchor, m = dist({ la: a.latitude, lo: a.longitude }, la, lo), brg = (Math.atan2((lo - a.longitude) * Math.cos(a.latitude * D2R), la - a.latitude) / D2R + 360) % 360
  const dir = ['north', 'north-east', 'east', 'south-east', 'south', 'south-west', 'west', 'north-west'][Math.round(brg / 45) % 8]
  $('a-movetxt').textContent = `Move the anchor mark ${out(m)} to the ${dir}?`; $('a-move').hidden = false
  $('a-moveok').onclick = async () => { $('a-move').hidden = true; await send('move', { position: { latitude: la, longitude: lo } }, 'Anchor mark moved.'); drag = null; draw() }
  $('a-moveno').onclick = () => { $('a-move').hidden = true; drag = null; overlay() }
})
