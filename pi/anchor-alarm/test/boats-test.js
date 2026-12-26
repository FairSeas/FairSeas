// Tests the rules for the boats close by in an invented anchorage, hours in seconds. No Signal K, no network.
// node boats-test.js [-v]   (expects fairseas-anchor/ beside this file or in ..)
'use strict'
const fs = require('fs'), where = fs.existsSync(__dirname + '/fairseas-anchor') ? './fairseas-anchor/boats' : '../fairseas-anchor/boats'
const { Boats, DEF, outside } = require(where)
const RAD = 111194.93, LA = 56.2, LO = 11.6, K = Math.cos(LA * Math.PI / 180), FT = 0.3048, KN = 0.514444, D = Math.PI / 180, V = process.argv.includes('-v')
let ok = 0, bad = 0
const chk = (n, c, x = '') => { c ? ok++ : bad++; console.log((c ? 'ok    ' : 'FAIL  ') + n + (x !== '' ? '  [' + x + ']' : '')) }
let seed = 1; const rnd = () => { seed = (seed * 16807) % 2147483647; return seed / 2147483647 }, gauss = () => Math.sqrt(-2 * Math.log(rnd() + 1e-12)) * Math.cos(2 * Math.PI * rnd())
const ll = (x, y) => ({ lat: LA + y / RAD, lon: LO + x / RAD / K })

// A boat on its chain: it lies downwind of its anchor and yaws. lag: how slowly it follows the wind (s)
class Moored {
  constructor (id, ax, ay, rode, p = {}) { Object.assign(this, { id, ax, ay, rode, lag: 240, yaw: 25, per: 300 + rnd() * 200, ph: rnd() * 6, dir: null, length: 14, beam: 4.3, fromBow: 5, sog: 0, every: 180, next: rnd() * 180, drag: null, hdgSent: false, on: true }, p) }
  move (t, wind) {
    if (this.dir === null) this.dir = wind
    let d = ((wind - this.dir) % 360 + 540) % 360 - 180; this.dir += d / this.lag
    if (this.drag && t >= this.drag.t && (!this.drag.until || t < this.drag.until)) { const b = (this.drag.to !== undefined ? this.drag.to : wind + 180) * D; this.ax += Math.sin(b) * this.drag.kn * KN; this.ay += Math.cos(b) * this.drag.kn * KN }
    const a = (this.dir + this.yaw * Math.sin(t / this.per * 2 * Math.PI + this.ph)) * D, x = this.ax - Math.sin(a) * this.rode, y = this.ay - Math.cos(a) * this.rode
    if (this.x !== undefined) { const vx = x - this.x, vy = y - this.y; this.sog = 0.95 * this.sog + 0.05 * Math.hypot(vx, vy) / 1; this.cog = Math.atan2(vx, vy) }
    this.x = x; this.y = y; this.hdg = a
  }
}
class Course {   // a boat under way: points [t, x, y]
  constructor (id, pts, p = {}) { Object.assign(this, { id, pts, length: 40, beam: 10, fromBow: 15, every: 10, next: 0, on: true, hdgSent: true, sog: 0 }, p) }
  move (t) { const p = this.pts; let i = 0; while (i < p.length - 2 && p[i + 1][0] <= t) i++; const a = p[i], b = p[i + 1], k = Math.max(0, Math.min(1, (t - a[0]) / (b[0] - a[0]))); this.x = a[1] + (b[1] - a[1]) * k; this.y = a[2] + (b[2] - a[2]) * k; const v = Math.hypot(b[1] - a[1], b[2] - a[2]) / (b[0] - a[0]); this.sog = t >= a[0] && t <= b[0] ? v : 0; if (this.sog > 0) this.cog = this.hdg = Math.atan2(b[1] - a[1], b[2] - a[2]); else { this.cog = this.cog || 0; this.hdg = this.hdg || 0 } }
}
// runs an anchorage. The own anchor is at 0, 0 and goes down at t = 0 of the watch (warm: seconds before it)
function run (others, p) {
  p = Object.assign({ hours: 4, wind: () => 0, opt: {}, own: {}, drop: 0, heading: true, noise: 2, heard: () => true }, p)
  const w = new Boats(), o = Object.assign({}, DEF, p.opt), me = new Moored('me', 0, 0, 25, Object.assign({ length: 11.6 }, p.own)), log = []; let seen = new Set(), was = new Set(), worst = 1e9, wall = 0
  const r = { log, w, o, me }
  for (let t = 0; t < p.hours * 3600; t++) {
    const wind = p.wind(t); me.move(t, wind); const reps = []
    for (const b of others) {
      b.move(t, wind); if (!b.on || (b.off && t > b.off) || !p.heard(t) || t < b.next) continue
      b.next = t + (b.sog > 2 * KN ? Math.min(b.every, 30) : b.every) + (rnd() - 0.5) * 4
      reps.push(Object.assign({ id: b.id, name: b.id, sog: Math.max(0, b.sog + gauss() * 0.05), cog: b.cog === undefined ? 0 : b.cog, hdg: b.hdgSent ? b.hdg : null, length: b.length, beam: b.beam, fromBow: b.fromBow }, ll(b.x + gauss() * p.noise, b.y + gauss() * p.noise)))
    }
    const drag = !!(p.dragFrom && t > p.dragFrom), at = ll(me.x + gauss() * p.noise / 2, me.y + gauss() * p.noise / 2), t0 = performance.now()
    if (p.each) p.each(t, w, o)
    w.step(t, Object.assign({ heading: p.heading ? me.hdg : null, gpsToBow: 1.83, anchor: t >= p.drop ? ll(0, 0) : null, drag, wind: wind * D }, at), reps, o); const v = reps.length || p.view ? w.view(t, o) : null
    wall = Math.max(wall, performance.now() - t0)
    if (v) {
      r.last = v
      const is = new Set(); for (const b of v.boats) if (b.status === 'closing') { is.add(b.id); if (!was.has(b.id)) log.push({ t, kind: 'ALARM', id: b.id, gap: b.gap, min: b.min, dir: b.dir }) } was = is
      for (const n of v.notes) { const k = n.kind + n.id + n.t; if (!seen.has(k)) { seen.add(k); log.push({ t: n.t, kind: n.kind, id: n.id, gap: n.gap }) } }
      if (v.toward && !r.toward) r.toward = v.toward
    }
  }
  r.wall = wall; r.alarms = log.filter((e) => e.kind === 'ALARM'); r.notes = log.filter((e) => e.kind !== 'ALARM')
  if (V) console.log(log.map((e) => `   ${(e.t / 60).toFixed(0)} min ${e.kind} ${e.id} ${e.gap.toFixed(0)} m${e.min ? ' ' + e.min + ' min' : ''}`).join('\n'))
  return r
}
const say = (r) => r.alarms.length + ' alarms' + (r.alarms.length ? ': ' + r.alarms.slice(0, 3).map((a) => `${a.id} at ${Math.round(a.gap / FT)} ft after ${Math.round(a.t / 60)} min`).join(', ') : '') + (r.notes.length ? '; ' + r.notes.slice(0, 4).map((n) => n.kind + ' ' + n.id).join(', ') : '')
// hull gap m between the own boat and a boat to the north whose anchor is ay ahead: about ay less rode difference and hulls
const bay = () => [new Moored('A', 10, 105, 30), new Moored('B', 120, 20, 25), new Moored('C', -110, -60, 35), new Moored('D', 40, -140, 28), new Moored('E', -90, 110, 20, { length: 10, beam: 3.4, fromBow: 3 }), new Moored('F', 170, 150, 45, { length: 22, beam: 6, fromBow: 8, hdgSent: true })]

// ---------------------------------------------------------------- a quiet night, and the wind turning
{ chk('area: inside and outside', outside([5, 5], [[0, 0], [10, 0], [10, 10], [0, 10]]) === 0 && Math.abs(outside([15, 5], [[0, 0], [10, 0], [10, 10], [0, 10]]) - 5) < 1e-9) }
{ let n = 0, m = 0, txt = ''; for (let s = 1; s <= 10; s++) { seed = s * 77; const r = run(bay(), { hours: 10 }); n += r.alarms.length; m += r.notes.filter((x) => x.kind === 'moving').length; if (r.alarms.length) txt = say(r) } chk('10 quiet nights, 6 boats: no alarm', n === 0, `${n} alarms, ${m} "moving" ${txt}`) }
{ let n = 0, m = 0, txt = ''; for (let s = 1; s <= 20; s++) { seed = s * 131; const lag = [120, 240, 400, 600][s % 4]; const b = bay(); for (const x of b) x.lag = lag * (0.8 + rnd() * 0.4); const r = run(b, { hours: 6, own: { lag }, wind: (t) => t < 10800 ? 0 : Math.min(180, (t - 10800) / [600, 1800, 3600][s % 3] * 180) }); n += r.alarms.length; m += r.notes.filter((x) => x.kind === 'moving').length; if (r.alarms.length) txt = say(r) } chk('wind turns 180 degrees, 20 times 6 boats: hardly any alarm', n <= 5, `${n} of 120, ${m} "moving" ${txt}`) }
{ let n = 0, txt = ''; for (let s = 1; s <= 10; s++) { seed = s * 991; const r = run(bay(), { hours: 6, heading: false, wind: (t) => 40 * Math.sin(t / 2400) }); n += r.alarms.length; if (r.alarms.length) txt = say(r) } chk('wind shifting 40 degrees each way, no heading, 10 nights: hardly any alarm', n <= 3, `${n} alarms ${txt}`) }

// ---------------------------------------------------------------- a boat drags toward you
for (const kn of [0.3, 0.5, 1]) {
  let hit = 0, late = 0, gaps = [], lead = [], noteFalse = 0
  for (let s = 1; s <= 10; s++) {
    seed = s * 313 + kn * 10; const T = 7200, b = [new Moored('A', 0, 260, 30, { drag: { t: T, kn } }), ...bay().slice(1)], r = run(b, { hours: 2 + 225 / (kn * KN) / 3600 })
    const a = r.alarms.find((x) => x.id === 'A'); if (!a || a.t < T) { noteFalse += a ? 1 : 0; continue }
    hit++; gaps.push(a.gap); const left = a.gap / (kn * KN) / 60; lead.push(left)
    
    if (a.gap < 46 - kn * KN * 185) late++   // later than the first report inside the limit
  }
  chk(`boat upwind drags at ${kn} kn: alarm every time`, hit === 10 && !late, `${hit} of 10, at ${Math.round(Math.min(...gaps) / FT)} to ${Math.round(Math.max(...gaps) / FT)} ft, ${Math.min(...lead).toFixed(0)} to ${Math.max(...lead).toFixed(0)} min before it would touch, ${late} late, ${noteFalse} too early`)
}
// ---------------------------------------------------------------- a neighbour who lies close
{ let n = 0, hit = 0, gaps = [], own = [], lim = []
  for (let s = 1; s <= 10; s++) { seed = s * 57; const T = 10800, b = [new Moored('N', 0, 60, 25, { yaw: 12, drag: { t: T, kn: 0.2 } })], r = run(b, { hours: 4, own: { yaw: 12 } }); n += r.alarms.filter((a) => a.t < T).length; const a = r.alarms.find((x) => x.t >= T); if (a) { hit++; gaps.push(a.gap / FT) } ; own.push(Math.min(...r.w.list.get('N').hist.filter((h) => h.t < T).map((h) => h.gap)) / FT); lim.push(r.w.list.get('N').limit / FT) }
  chk('neighbour about 120 ft away swings: no alarm', n === 0, `closest ${Math.round(Math.min(...own))} to ${Math.round(Math.max(...own))} ft by itself, limit ${Math.round(Math.min(...lim))} to ${Math.round(Math.max(...lim))} ft`)
  chk('the same neighbour drags: alarm', hit === 10, `${hit} of 10, at ${Math.round(Math.min(...gaps))} to ${Math.round(Math.max(...gaps))} ft`) }
{ seed = 5; const r = run([new Moored('N', 0, 60, 25, { yaw: 12 })], { hours: 3, own: { yaw: 12 }, opt: { nearer: false } }); chk('"already lie closer" off: the general limit counts', Math.round(r.w.list.get('N').limit) === 46) }
{ seed = 6; const r = run([new Moored('N', 0, 60, 25, { yaw: 12 })], { hours: 2, own: { yaw: 12 } }); chk('it is told once that a boat lies close', r.notes.filter((n) => n.kind === 'close').length === 1, say(r)) }

// ---------------------------------------------------------------- others
{ let n = 0, m = 0; for (let s = 1; s <= 10; s++) { seed = s * 411; const r = run([new Moored('P', 72, 250, 25, { yaw: 10, drag: { t: 7200, kn: 0.5, to: 180 } })], { hours: 4, own: { yaw: 10 } }); n += r.alarms.length; m += r.notes.some((x) => x.kind === 'moving') ? 1 : 0 } chk('boat drags past at about 60 m: "moving"', m === 10, `${m} of 10`); console.log(`      (it also gave an alarm on ${n} of those 10 nights: a report every 3 minutes is too rough to tell)`) }
{ seed = 9; const r = run([new Course('Ferry', [[3600, 45, 900], [4000, 45, -900], [99999, 45, -901]]), ...bay()], { hours: 2 }); chk('ferry passes at 20 m: no alarm', r.alarms.length === 0, say(r)) }
{ seed = 10; const r = run([new Course('Yacht', [[0, 0, 110], [7200, 1, 110], [7500, 400, 500], [99999, 401, 500]], { length: 12, beam: 4, fromBow: 4, every: 180 })], { hours: 3 }); chk('neighbour raises the anchor and leaves: no alarm', r.alarms.length === 0, say(r)) }
{ seed = 11; const b = bay(); b[0].off = 7200; const r = run(b, { hours: 2.2 }); chk('AIS of one boat stops: gray after 6 minutes', r.last.boats.find((x) => x.id === 'A').status === 'lost' && !r.alarms.length) }
{ seed = 12; const r = run(bay(), { hours: 2.2, view: true, heard: (t) => t < 7200 }); chk('all AIS stops: "no AIS" after 10 minutes', r.last.quiet === true) }
{ seed = 13; const r = run([new Moored('S', 0, -120, 25)], { hours: 2.5, own: { drag: { t: 7200, kn: 0.6 } }, dragFrom: 7500, view: true }); chk('you drag toward a boat: named, with its direction', r.toward && r.toward.id === 'S' && r.toward.dir === 'south', r.toward && Math.round(r.toward.gap / FT) + ' ft ' + r.toward.dir); chk('and it is not called a boat closing in', r.alarms.length === 0, say(r)) }
{ seed = 14; const b = [new Moored('A', 0, 260, 30, { drag: { t: 7200, kn: 0.5 } })], r = run(b, { hours: 2.2, each: (t, w) => { if (t === 7190) w.ignore('A', true) } }); chk('Ignore: no alarm from that boat', r.alarms.length === 0 && r.last.boats.find((x) => x.id === 'A').status === 'ignored') }
{ seed = 15; const b = [new Moored('A', 0, 260, 30, { length: 0, beam: 0, fromBow: 0, drag: { t: 7200, kn: 0.5 } })], r = run(b, { hours: 2.2 }); chk('size missing: 15 m assumed, shown, alarm comes', r.alarms.length > 0 && r.last.boats[0].length === 15 && !r.last.boats[0].sizeKnown) }
{ seed = 16; const b = [new Moored('A', 0, 260, 30, { drag: { t: 7200, kn: 0.5 } })], r = run(b, { hours: 3, opt: { ais: 'none' } }); chk('AIS on this boat "none": nothing is followed', !r.alarms.length && !r.last.boats.length) }
{ seed = 17; const b = [new Moored('A', 0, 230, 30, { drag: { t: 7200, kn: 0.5, until: 7200 + 480 } })], r = run(b, { hours: 4, view: true }); chk('a dragging boat that holds again: the alarm ends', r.alarms.length >= 1 && !r.last.alarm, say(r)) }
{ seed = 18; const b = []; for (let i = 0; i < 60; i++) { const a = i * 2.4, d = 60 + i * 4; b.push(new Moored('M' + i, Math.sin(a) * d, Math.cos(a) * d, 25, { every: 30 })) } const r = run(b, { hours: 3 }); chk('60 boats: each second\'s work stays short', r.wall < 150, r.wall.toFixed(0) + ' ms at most') }
{ seed = 19; const b = [new Moored('A', 0, 260, 30, { drag: { t: 7200, kn: 0.5 } })]; let hold; const r = run(b, { hours: 3, each: (t, w) => { if (t === 7000) { hold = JSON.parse(JSON.stringify(w.dump(t))); w.list.clear(); w.down = false } if (t === 7060) w.load(hold, t, 60) } }); chk('Signal K restarts for a minute: it goes on with what it knew', r.alarms.length > 0 && r.alarms[0].t > 7200, say(r)) }
// ---------------------------------------------------------------- inside the limit, and Dismiss (20 Dec 2026)
// a boat drags past us to the east, 25 m to the side of our bow: inside its limit, then away again
{ let held = 0, n = 0, endOk = 0
  for (let s = 1; s <= 6; s++) {
    seed = s * 977; const ins = []; let first = null, last = null
    const b = [new Moored('X', 25, 140, 30, { drag: { t: 7200, kn: 0.6, to: 180 } })]
    const r = run(b, { hours: 2.9, view: true, each: (t, w) => { if (t > 7200 && t % 10 === 0 && w.list.get('X') && w.list.get('X').limit) { const x = w.list.get('X'), v = w.view(t, w.o || DEF); ins.push([x.gap, x.limit, !!x.closing]) } } })
    const inside = ins.filter(([g, L]) => g <= L)
    if (!inside.length) continue
    n++; if (inside.every(([,, c]) => c) || inside.slice(inside.findIndex(([,, c]) => c)).every(([,, c]) => c)) held++
    const after = ins.slice(ins.lastIndexOf(inside[inside.length - 1]) + 1); if (after.length && !after[after.length - 1][2]) endOk++
  }
  chk('a boat drags past inside its limit: the alarm stays while it is inside', n >= 4 && held === n, `${held} of ${n} came inside`)
  chk('... and ends once it is outside its limit again', endOk === n, `${endOk} of ${n}`) }
for (const [sd, kn] of [[31, 0.5], [32, 0.15]]) {   // fast: 46 m between reports; slow: 14 m
  seed = sd; let dis = null, back = null, ok1 = false, lastT = null, first = null
  const b = [new Moored('A', 0, 260, 30, { drag: { t: 7200, kn } })]
  run(b, { hours: 2 + 260 / (kn * KN) / 3600, each: (t, w) => {
    const a = w.list.get('A'); if (!a) return
    if (dis === null && a.closing) { ok1 = w.dismiss('A') && !a.closing; dis = { t, g: a.gap }; lastT = a.t; return }
    if (dis && a.t !== lastT) { lastT = a.t; if (first === null && a.gap <= dis.g - 10) first = a.gap }   // the first report 10 m closer
    if (dis && back === null && a.closing) back = { t, g: a.gap }
  } })
  chk(`Dismiss ends the boat alarm (${kn} kn)`, ok1)
  chk(`... it comes back at the first report 10 m closer (${kn} kn)`, back && back.g <= dis.g - 10 && Math.abs(back.g - first) < 0.01, back ? `dismissed at ${dis.g.toFixed(1)} m, back at ${back.g.toFixed(1)} m` : 'did not come back') }
{ const w = new Boats(); chk('Dismiss with no alarm: refused', w.dismiss('Z') === false && w.dismiss() === false) }
console.log(`${ok} ok, ${bad} failed`); process.exit(bad ? 1 : 0)
