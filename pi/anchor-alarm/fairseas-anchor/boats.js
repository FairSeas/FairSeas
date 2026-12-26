/*
  Boats close by: follows the boats on AIS while the own boat lies at anchor. Pure rules: no Signal K, no clock, no
  sockets in here, so a whole night can be tested in seconds.

  A boat at anchor reports only every 3 minutes. Everything is therefore judged when a report comes in, and the alarm
  looks ahead instead of waiting for a fixed distance.

  Closing (alarm)   nearer than its limit and still coming closer, or on a straight course it will be within its limit in
                    the time to act, and it has left the area it used. Left means twice: over the ground and as seen from
                    the own boat. When the wind turns, everybody moves over the ground but the boats keep their places to
                    each other.
                    Once inside its limit the alarm stays on, also when the boat moves away again, until it is 5 m outside
                    the limit (20 Dec 2026). Dismiss ends it: it comes back only if the boat gets 10 m closer than when
                    dismissed, or after it has gone away again (5 m further than then, and 5 m outside its limit).
  Close (note)      a boat that lies still inside the general limit. Once per boat and drop.
  Moving (note)     well outside the area it used, two reports in a row.

  Distances are from hull to hull. Units: metres, seconds, radians, m/s.
*/
'use strict'
const R = Math.PI / 180, KN = 0.514444, RAD = 111194.93
const STILL_S = 900, LOST_S = 360, FORGET_S = 1800, QUIET_S = 600, SETTLE_S = 900, NOTE_S = 600
const TURN_S = 180   // while the wind turns, look ahead only this far
const WOBBLE = 20, OUT_ALARM = 10, OUT_NOTE = 25, STEP = 3, MIN_LIMIT = 6.1, SIZE = 15, KEEP = 800
const HOLD = 5, REDO = 10   // inside the limit: the alarm ends 5 m outside it; after Dismiss, a new alarm 10 m closer

const DEF = { ais: 'both', mmsi: '', boatLength: 11.58, limitAuto: true, limitFixed: 46, nearer: true, nearerBy: 9.144, learnMin: 30, actMin: 10, within: 304.8 }
const LIM = { boatLength: [3, 60], limitFixed: [9.1, 305], nearerBy: [3, 30.5], learnMin: [10, 120], actMin: [2, 30], within: [91, 915] }

const P8 = ['north', 'northeast', 'east', 'southeast', 'south', 'southwest', 'west', 'northwest']
const side = (b) => P8[Math.round(((b / R) % 360 + 360) / 45) % 8]

function ptSeg (p, a, b) {
  const dx = b[0] - a[0], dy = b[1] - a[1], l = dx * dx + dy * dy, t = l ? Math.max(0, Math.min(1, ((p[0] - a[0]) * dx + (p[1] - a[1]) * dy) / l)) : 0
  return Math.hypot(p[0] - a[0] - t * dx, p[1] - a[1] - t * dy)
}
function segSeg (a, b, c, d) {
  const o = (p, q, r) => (q[0] - p[0]) * (r[1] - p[1]) - (q[1] - p[1]) * (r[0] - p[0])
  if (o(a, b, c) * o(a, b, d) < 0 && o(c, d, a) * o(c, d, b) < 0) return 0
  return Math.min(ptSeg(a, c, d), ptSeg(b, c, d), ptSeg(c, a, b), ptSeg(d, a, b))
}
function outline (pts) {   // convex hull of the places used
  const p = pts.slice().sort((a, b) => a[0] - b[0] || a[1] - b[1]); if (p.length < 3) return p
  const half = (q) => { const h = []; for (const x of q) { while (h.length > 1 && (h[h.length - 1][0] - h[h.length - 2][0]) * (x[1] - h[h.length - 2][1]) - (h[h.length - 1][1] - h[h.length - 2][1]) * (x[0] - h[h.length - 2][0]) <= 0) h.pop(); h.push(x) } h.pop(); return h }
  return half(p).concat(half(p.reverse()))
}
function outside (p, pts) {   // how far p is outside the area those places cover
  const h = outline(pts); if (!h.length) return 0
  if (h.length > 2) { let inside = true; for (let i = 0; i < h.length; i++) { const a = h[i], b = h[(i + 1) % h.length]; if ((b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0]) < 0) { inside = false; break } } if (inside) return 0 }
  let d = Infinity; for (let i = 0; i < h.length; i++) d = Math.min(d, ptSeg(p, h[i], h[(i + 1) % h.length])); return d
}
// the line from bow to stern. at = the antenna, bow = how far the bow is ahead of it
const hull = (at, head, bow, len) => { const s = Math.sin(head), c = Math.cos(head); return [[at[0] + s * bow, at[1] + c * bow], [at[0] - s * (len - bow), at[1] - c * (len - bow)]] }

class Boats {
  constructor () { this.list = new Map(); this.ref = null; this.down = false; this.dropT = 0; this.lastHeard = null; this.notes = []; this.alarmNo = 0; this.own = null }

  xy (la, lo) { return [(lo - this.ref[1]) * RAD * Math.cos(this.ref[0] * R), (la - this.ref[0]) * RAD] }
  limit (o) { return o.limitAuto ? Math.max(9.1, Math.min(305, 4 * o.boatLength)) : o.limitFixed }

  // the limit of one boat: the general one, or nearer than it came by itself while it was learned
  limitOf (b, now, o) {
    const L = this.limit(o); if (!o.nearer || b.followT === null) return L
    const from = Math.max(b.learnT, this.dropT), end = Math.max(b.followT, this.dropT) + o.learnMin * 60, learned = b.hist.filter((h) => h.t >= from && h.t <= end && (now > end || h.t <= now - 300))
    const near = learned.length ? Math.min(...learned.map((h) => h.gap)) : b.firstGap
    if (near === null || near === undefined) return L
    return Math.min(L, Math.max(MIN_LIMIT, near - o.nearerBy))
  }

  gapAt (b, at, head, ownAt, ownHead, o, gpsToBow) {
    const len = b.length || SIZE, a = hull(at, head, b.fromBow !== null ? b.fromBow : len / 2, len), c = hull(ownAt, ownHead, gpsToBow, o.boatLength)
    return Math.max(0, segSeg(a[0], a[1], c[0], c[1]) - (b.beam || len * 0.3) / 2 - o.boatLength * 0.25)
  }
  headOf (b, own) { return b.hdg !== null ? b.hdg : b.sog !== null && b.sog > 2 * KN && b.cog !== null ? b.cog : own.head }

  // once a second. own: { lat, lon, heading|null, gpsToBow, anchor: {lat, lon}|null, drag, wind|null }, or null without GPS
  // reports: the new ones since last time [{ id, name, lat, lon, sog, cog, hdg, length, beam, fromBow }]
  step (now, own, reports, o) {
    if (reports.length) this.lastHeard = now
    const down = !!(own ? own.anchor : this.down)
    if (down !== this.down) {
      this.down = down; this.dropT = now; this.notes = []
      for (const b of this.list.values()) { b.ignored = b.toldClose = false; b.closing = null; b.dismissed = null; b.toldMove = -1e9; b.outN = 0; b.firstGap = null; b.ref = null }
    }
    if (o.ais === 'none') { this.list.clear(); this.notes = []; return }
    if (own) {
      if (!this.ref || Math.abs(own.lat - this.ref[0]) > 0.1 || Math.abs(own.lon - this.ref[1]) > 0.1) { this.ref = [own.lat, own.lon]; this.list.clear() }
      const at = this.xy(own.lat, own.lon); let head = own.heading
      if (head === null && own.anchor) { const a = this.xy(own.anchor.lat, own.anchor.lon); if (Math.hypot(a[0] - at[0], a[1] - at[1]) > 5) head = Math.atan2(a[0] - at[0], a[1] - at[1]) }
      if (head === null) head = own.wind !== null && own.wind !== undefined ? own.wind : this.own ? this.own.head : 0
      const tr = this.own ? this.own.trail : []; if (!tr.length || now - tr[tr.length - 1][0] >= 10) { tr.push([now, at[0], at[1]]); if (tr.length > 60) tr.shift() }
      this.own = { at, head, gpsToBow: own.gpsToBow, drag: own.drag, wind: own.wind, trail: tr }
      this.turning = this.turn(now, own, at, head)
      for (const r of reports) this.report(now, r, o)
      for (const b of this.list.values()) b.gap = this.gapAt(b, b.at, this.headOf(b, this.own), at, head, o, own.gpsToBow)
    }
    for (const [id, b] of this.list) if (now - b.t > FORGET_S || (this.own && b.gap > o.within * 1.5 && !b.closing)) this.list.delete(id)
    for (const b of this.list.values()) if (b.closing && now - b.t > QUIET_S) { b.closing = null; this.note(now, 'lost', b) }   // it stopped reporting while it came closer
    this.notes = this.notes.filter((n) => now - n.t < NOTE_S && this.down)
  }

  // has the wind turned in the last hour? From the wind itself, or from the side of the anchor the boat lies on
  turn (now, own, at, head) {
    const w = this.winds || (this.winds = []), a = own.anchor ? this.xy(own.anchor.lat, own.anchor.lon) : null
    const lie = a && Math.hypot(a[0] - at[0], a[1] - at[1]) > 8 ? Math.atan2(a[0] - at[0], a[1] - at[1]) : head
    const l = w[w.length - 1]; if (!l || now - l[0] >= 10) { w.push([now, own.wind === undefined ? null : own.wind, lie]); while (w.length > 1 && now - w[0][0] > 3600) w.shift() } else return !!this.turning
    const mean = (k, from, to) => { let s = 0, c = 0, n = 0; for (const x of w) if (x[k] !== null && x[0] >= from && x[0] <= to) { s += Math.sin(x[k]); c += Math.cos(x[k]); n++ } return n > 5 ? Math.atan2(s, c) : null }
    for (const k of [1, 2]) {
      const late = mean(k, now - (k === 1 ? 180 : 420), now); if (late === null) continue
      for (let g = 600; g <= 3600; g += 600) { const was = mean(k, now - g - 300, now - g + 300); if (was !== null && Math.abs(Math.atan2(Math.sin(late - was), Math.cos(late - was))) > (k === 1 ? 25 : 35) * R) return true }
    }
    return false
  }

  note (now, kind, b) { this.notes.push({ t: now, kind, id: b.id, gap: b.gap, dir: side(this.bearing(b)), brg: this.bearing(b) }); if (this.notes.length > 20) this.notes.shift() }
  bearing (b) { const d = [b.at[0] - this.own.at[0], b.at[1] - this.own.at[1]]; return (Math.atan2(d[0], d[1]) + 2 * Math.PI) % (2 * Math.PI) }

  report (now, r, o) {
    const at = this.xy(r.lat, r.lon), own = this.own
    let b = this.list.get(r.id)
    if (!b) {
      if (Math.hypot(at[0] - own.at[0], at[1] - own.at[1]) > o.within + 100) return
      b = { id: r.id, hist: [], stillT: null, stillN: 0, followT: null, firstGap: null, closing: null, ref: null, ignored: false, toldClose: false, toldMove: -1e9, outN: 0, fromBow: null, length: null, beam: null }
      this.list.set(r.id, b)
    }
    b.name = r.name || b.name || ''; for (const k of ['length', 'beam', 'fromBow']) if (r[k] > 0) b[k] = r[k]
    b.sog = r.sog; b.cog = r.cog; b.hdg = r.hdg; b.at = at; b.lat = r.lat; b.lon = r.lon; b.t = now
    const last = b.hist[b.hist.length - 1]
    const speed = b.sog !== null ? b.sog : last && now > last.t ? Math.hypot(at[0] - last.x, at[1] - last.y) / (now - last.t) : 0
    if (speed >= 2 * KN) { b.stillT = null; b.stillN = 0 } else { if (b.stillT === null) b.stillT = now; b.stillN++ }
    const gap = b.gap = this.gapAt(b, at, this.headOf(b, own), own.at, own.head, o, own.gpsToBow)
    if (b.followT === null && b.stillT !== null && b.stillN >= 3 && now - b.stillT >= STILL_S) { b.followT = now; b.learnT = b.stillT }
    // places used: from when it lay still, settled for a while, so a slow drag doesn't become "its area" by itself
    const h = { t: now, x: at[0], y: at[1], rx: at[0] - own.at[0], ry: at[1] - own.at[1], gap, still: b.stillT !== null }
    // as seen from the own boat only since the drop: before that the own boat was under way
    const used = b.hist.filter((k) => k.still && k.t <= now - SETTLE_S), rel = used.filter((k) => k.t >= this.dropT + 120)
    b.out = used.length ? Math.min(outside(at, used.map((k) => [k.x, k.y])), rel.length ? outside([h.rx, h.ry], rel.map((k) => [k.rx, k.ry])) : Infinity) : 0
    b.hist.push(h); if (b.hist.length > KEEP) b.hist.shift()
    if (b.followT === null || !this.down) { b.rate = null; return }
    if (b.firstGap === null) b.firstGap = gap

    // how it moves, seen from the own boat. Over 100 s at least: positions jump a few metres
    const base = [...b.hist].reverse().find((k) => now - k.t >= (speed >= 2 * KN ? 25 : 100))
    let vx = 0, vy = 0; if (base) { vx = (h.rx - base.rx) / (now - base.t); vy = (h.ry - base.ry) / (now - base.t) }
    b.rate = base ? (gap - base.gap) / (now - base.t) : null
    const L = this.limitOf(b, now, o); b.limit = L
    let least = gap, leastT = 0, inT = gap <= L ? 0 : null, touchT = null
    if (base) {
      for (let s = 10; s <= 3600; s += 10) {
        const g = this.gapAt(b, [at[0] + vx * s, at[1] + vy * s], this.headOf(b, own), own.at, own.head, o, own.gpsToBow)
        if (g < least) { least = g; leastT = s }
        if (inT === null && g - (this.turning ? 0 : Math.min(WOBBLE, Math.hypot(vx, vy) * s * 0.25)) <= L) inT = s   // yawing bends the course it seems to have
        if (g <= 1) { touchT = s; break }
      }
    }
    const closer = base && gap < base.gap - STEP && (b.ref === null || gap < b.ref - STEP)
    const mine = own.drag && outside(at, used.map((k) => [k.x, k.y])) <= OUT_ALARM   // the own boat drags toward it: the anchor alarm says so
    // A course worked out from two positions is rough: far ahead it needs two reports in a row. While the wind turns or a boat is new, boats
    // swing at their own pace and look as if they come closer, so then only the next few minutes count
    const learning = now - Math.max(b.followT, this.dropT) < o.learnMin * 60, act = o.actMin * 60, left = b.out > (learning ? OUT_NOTE : OUT_ALARM)
    const ahead = !mine && closer && left && inT !== null && inT <= (this.turning || learning ? Math.min(act, TURN_S) : act); b.soonN = ahead ? (b.soonN || 0) + 1 : 0
    if (b.dismissed !== null && b.dismissed !== undefined && gap > Math.max(b.dismissed, L) + HOLD) b.dismissed = null   // gone away again (5 m past where it was, and outside its limit): the rules as before
    const held = b.dismissed !== null && b.dismissed !== undefined && gap > b.dismissed - REDO       // dismissed, and not 10 m closer since
    const now1 = !mine && closer && gap <= L, soon = ahead && (b.soonN > 1 || inT <= act / 2)
    if ((now1 || soon) && !held) {
      if (!b.closing) { b.closing = { t: now, no: ++this.alarmNo }; b.ref = null }
      if (b.dismissed !== null && b.dismissed !== undefined) b.dismissed = null
      Object.assign(b.closing, { least, inside: gap <= L, min: gap <= L ? 0 : Math.max(1, Math.round((touchT !== null ? touchT : leastT) / 60)), touch: touchT !== null })
    } else if (b.closing && gap <= L + HOLD && (b.closing.inside || gap <= L)) {
      Object.assign(b.closing, { inside: true, min: 0 })   // inside its limit: stays on while it is there, also when it moves away again
    } else if (b.closing && (!base || gap >= base.gap - STEP || inT === null || gap > L + HOLD)) { b.closing = null; b.ref = gap }   // no longer closer: over, and only a new step closer starts it again
    if (gap <= this.limit(o) && !b.toldClose) { b.toldClose = true; if (!b.closing && !b.ignored) this.note(now, 'close', b) }
    b.outN = b.out > OUT_NOTE ? b.outN + 1 : 0
    if (b.outN >= 2 && now - b.followT > o.learnMin * 60 && now - b.toldMove > 1800) { b.toldMove = now; if (!b.closing && !b.ignored && !mine) this.note(now, 'moving', b) }
  }

  // Dismiss from the crew: this alarm ends. Returns false when that boat isn't sounding
  dismiss (id) {
    const b = id === undefined || id === null ? [...this.list.values()].filter((x) => x.closing).sort((x, y) => x.gap - y.gap)[0] : this.list.get(String(id))
    if (!b || !b.closing) return false
    b.dismissed = b.gap; b.closing = null; b.ref = b.gap; b.soonN = 0; return true
  }
  ignore (id, on) { const b = this.list.get(id); if (!b) return false; b.ignored = !!on; if (on) this.notes = this.notes.filter((n) => n.id !== id); return true }

  toward () {   // the own boat drags: the boat in its way, or null
    const own = this.own; if (!own || !own.trail.length) return null
    const a = own.trail[Math.max(0, own.trail.length - 13)], z = own.trail[own.trail.length - 1], dt = z[0] - a[0]; if (dt < 20) return null
    const mx = z[1] - a[1], my = z[2] - a[2], m = Math.hypot(mx, my); if (m / dt < 0.1) return null
    let best = null
    for (const b of this.list.values()) { const d = [b.at[0] - own.at[0], b.at[1] - own.at[1]], l = Math.hypot(d[0], d[1]), ahead = (d[0] * mx + d[1] * my) / m; if (ahead > 0 && Math.sqrt(Math.max(0, l * l - ahead * ahead)) < 40 + ahead * 0.3 && (!best || b.gap < best.gap)) best = b }
    return best && { id: best.id, name: best.name, gap: best.gap, brg: this.bearing(best), dir: side(this.bearing(best)) }
  }

  status (b, now) { return b.ignored ? 'ignored' : b.closing ? 'closing' : now - b.t > LOST_S ? 'lost' : b.followT === null ? (b.stillT === null ? 'passing' : 'new') : b.outN >= 2 ? 'moving' : 'ok' }

  view (now, o) {
    const out = { mode: o.ais, limit: this.limit(o), alarm: null, notes: [], toward: null, boats: [], quiet: false, heard: this.lastHeard !== null ? Math.round(now - this.lastHeard) : null }
    if (o.ais === 'none' || !this.own) return out
    const wind = this.own.wind !== null && this.own.wind !== undefined ? this.own.wind : this.own.head
    for (const b of this.list.values()) {
      if (b.gap > o.within && !b.closing) continue
      const brg = this.bearing(b), up = Math.cos(brg - wind) > 0.5, st = this.status(b, now)
      out.boats.push({ id: b.id, name: b.name, status: st, latitude: b.lat, longitude: b.lon, heading: this.headOf(b, this.own), length: b.length || SIZE, sizeKnown: !!b.length, gap: b.gap, limit: b.followT !== null && this.down ? this.limitOf(b, now, o) : null,
        bearing: brg, dir: side(brg), upwind: up, rate: b.rate, age: Math.round(now - b.t), track: b.hist.slice(-40).map((h) => [+(this.ref[0] + h.y / RAD).toFixed(7), +(this.ref[1] + h.x / RAD / Math.cos(this.ref[0] * R)).toFixed(7)]),
        min: b.closing ? b.closing.min : null, inside: !!(b.closing && b.closing.inside), no: b.closing ? b.closing.no : null, dismissed: b.dismissed !== null && b.dismissed !== undefined })
    }
    const rank = (b) => b.status === 'closing' ? 0 : b.status === 'lost' ? 3 : b.upwind ? 1 : 2
    out.boats.sort((a, b) => rank(a) - rank(b) || a.gap - b.gap)
    const c = out.boats.filter((b) => b.status === 'closing').sort((a, b) => a.gap - b.gap)
    if (c.length && this.down) out.alarm = { id: c[0].id, name: c[0].name, gap: c[0].gap, brg: c[0].bearing, dir: c[0].dir, min: c[0].min, inside: c[0].inside, no: Math.max(...c.map((b) => b.no)), count: c.length }
    out.notes = this.notes.map((n) => Object.assign({ name: (this.list.get(n.id) || {}).name || '' }, n, { age: Math.round(now - n.t) }))
    if (this.own.drag) out.toward = this.toward()
    out.quiet = this.lastHeard !== null && now - this.lastHeard > QUIET_S
    return out
  }

  // what is known goes on after a restart of Signal K, if that was short. now = the clock of each run
  dump (now) { return { v: 1, now, ref: this.ref, down: this.down, dropT: this.dropT, lastHeard: this.lastHeard, alarmNo: this.alarmNo, list: [...this.list.values()].map((b) => Object.assign({}, b, { hist: b.hist.slice(-400) })) } }
  load (d, now, gone) {
    if (!d || d.v !== 1 || !d.ref || !Array.isArray(d.list)) return false
    const k = now - gone - d.now, f = (t) => t === null || t === undefined ? t : t + k
    this.ref = d.ref; this.down = d.down; this.dropT = f(d.dropT); this.lastHeard = f(d.lastHeard); this.alarmNo = d.alarmNo
    for (const b of d.list) { for (const t of ['t', 'stillT', 'followT', 'learnT', 'toldMove']) b[t] = f(b[t]); for (const h of b.hist) h.t = f(h.t); if (b.closing) b.closing.t = f(b.closing.t); this.list.set(b.id, b) }
    return true
  }
}
module.exports = { Boats, DEF, LIM, side, segSeg, outside }
