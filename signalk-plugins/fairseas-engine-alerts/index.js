/*
  FairSeas engine alerts: watches the two engines (Volvo D1-30 + 130S saildrive) and raises Signal K notifications
  that the FairSeas displays (and any Signal K app) show. Read-only: it never talks to the engines.

  In (Signal K, SI units; from the engine sensor boxes, or the emulator on this Pi):
    propulsion.<port|starboard>.revolutions (Hz), .state, .transmission.gear,
      .coolantTemperature, .exhaustTemperature, .transmission.oilTemperature (saildrive) (K)
    electrical.alternators.<id>.temperature (K), environment.bilge.<id>.level (m)
    propulsion.<id>.vibration.rms / peak / shaft / half / order1 / firing / high (m/s2, every 10 s)
  Out:
    notifications.propulsion.<id>.<key>   state normal | alert (forecast) | warn (watch) | alarm, message = the short
      line for the alert lane, plus a "fairseas" object for the displays' split-screen alarm:
      { level, side, kind, title, cause, big, detail, act1, act2, emu }
    propulsion.<id>.vibration.score.<figure>   dB against the learned normal at this rpm (detail page)
    propulsion.<id>.vibration.learned          0..1 of the learning period done, .learnedHours

  Rules (see pending-changes.md #7): temperature limits + rate of rise + forecast, twin comparison, bilge level and
  rise; vibration learned per engine per 100 rpm step and gear, frozen after the learning period; sudden jump vs the
  last minute, vs own normal (+6 dB 3 min = watch, +12 dB 30 s = alarm), port vs starboard at the same rpm, crest
  factor. Without rpm (engine box only) the box's running state is used for coolant, exhaust and knocking; the other
  vibration rules and the twin comparison need rpm (item 279). If the box goes silent while the engine runs, its alerts stay
  and say "no contact", or a watch alert "no contact" comes (item 280). An alert drops a level only after 60 s below it. Emulator data learns into its own baseline (short period).
  Re-learn: GET /plugins/fairseas-engine-alerts/relearn?engine=port|starboard&emu=0|1 (or delete the baseline files).
*/
const fs = require('fs')
const path = require('path')

module.exports = function (app) {
  const plugin = { id: 'fairseas-engine-alerts', name: 'FairSeas engine alerts',
    description: 'Engine temperatures, bilge water and vibration -> notifications for the FairSeas displays' }
  plugin.schema = {
    type: 'object',
    properties: {
      learnHours: { type: 'number', title: 'Running hours to learn normal vibration (real engines)', default: 20 },
      emuLearnHours: { type: 'number', title: 'Running hours to learn normal vibration (emulator data)', default: 0.25 }
    }
  }
  const IDS = ['port', 'starboard'], SIDE = { port: 'PORT', starboard: 'STBD' }, OTHER = { port: 'starboard', starboard: 'port' }
  const FIG = ['shaft', 'half', 'order1', 'firing', 'high']
  const FIGTXT = {
    shaft: { label: 'propeller', cause: 'Rope or weed on propeller?', act1: 'Neutral, then idle', act2: 'Check prop before more rpm' },
    half: { label: 'half order', cause: 'Cylinder misfiring?', act1: 'Reduce rpm', act2: 'Check injectors and fuel' },
    order1: { label: '1x rpm', cause: 'Imbalance or mount?', act1: 'Reduce rpm', act2: 'Check mounts, alignment' },
    firing: { label: 'firing', cause: 'Rough running?', act1: 'Reduce rpm', act2: 'Check fuel and air filter' },
    high: { label: 'high band', cause: 'Bearing, belt or pump?', act1: 'Reduce rpm', act2: 'Check belt, pump, alternator' }
  }
  const TEMP = {
    coolant: { name: 'coolant', warn: 90, alarm: 95, rate: 0.3, from: 82, run: true, cause: 'Engine overheating', act2: 'Check coolant, raw water' },
    exhaust: { name: 'exhaust', warn: 70, alarm: 85, rate: 2, from: 55, run: true, cause: 'No cooling water?', act2: 'Check strainer, impeller' },
    drive: { name: 'saildrive', warn: 65, alarm: 80, rate: 0.5, from: 50, run: false, cause: 'Saildrive overheating', act1: 'Reduce rpm', act2: 'Check saildrive oil' },
    alt: { name: 'alternator', warn: 90, alarm: 105, rate: 0.5, from: 75, run: false, cause: 'Alternator overheating', act1: 'Reduce charging', act2: 'Check belt, alternator' }
  }
  const STATE = { forecast: 'alert', watch: 'warn', alarm: 'alarm' }, RANK = { none: 0, forecast: 1, watch: 2, alarm: 3 }
  const HOLD_MS = 60000
  const LOST_MS = 45000, LOST_END = 3600000   // engine box silent: alert after 45 s, given up after 1 h (item 280)
  const BOX_SRC = 'fairseas-sensors', BOX_KEY = /^(coolant|exhaust|drive|alt|twincoolant|knock|vibtwin|vib\.)/   // rules fed by the box
  const RUN_KEY = /^(coolant|exhaust|twincoolant|knock|vibtwin|vib\.)/   // rules that only judge a running engine

  let opts = {}, unsubs = [], timer = null, dataDir = '', dirty = false, lastSave = 0
  const E = {}, base = { real: {}, emu: {} }, sent = {}, twinHist = []
  const newEng = () => ({ rpm: [], state: '', stateAt: 0, on: false, boxAt: 0, boxN: 0, gear: 'neutral', startedAt: 0, emu: false,
    temp: { coolant: [], exhaust: [], drive: [], alt: [] }, bilge: [], vib: [], pend: null, pendT: 0, scores: {} })

  // ---------------------------------------------------------------- helpers
  const now = () => Date.now()
  const lastV = (a) => (a.length ? a[a.length - 1][1] : NaN)
  const fresh = (a, ms = 30000) => a.length > 0 && now() - a[a.length - 1][0] < ms
  const prune = (a, ms) => { const t = now() - ms; while (a.length && a[0][0] < t) a.shift() }
  function slope (a, secs) {   // per minute, least squares over the last secs
    const t0 = now(), pts = a.filter((p) => t0 - p[0] <= secs * 1000)
    if (pts.length < 5) return 0
    let n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0
    for (const [t, v] of pts) { const x = (t - t0) / 60000; n++; sx += x; sy += v; sxx += x * x; sxy += x * v }
    const d = n * sxx - sx * sx
    return d ? (n * sxy - sx * sy) / d : 0
  }
  function riseIn (a, secs) { const t0 = now(), p = a.find((q) => t0 - q[0] <= secs * 1000); return p ? lastV(a) - p[1] : 0 }
  const median = (xs) => { const s = [...xs].sort((a, b) => a - b); return s.length ? s[Math.floor(s.length / 2)] : NaN }
  const dB = (v, ref) => 20 * Math.log10(Math.max(v, 1e-6) / Math.max(ref, 1e-6))
  const rpmNow = (e) => (fresh(e.rpm, 10000) ? lastV(e.rpm) : 0)
  const hasRpm = (e) => rpmNow(e) > 300
  // running: from rpm, or without an rpm source from the engine box's state (item 279). A fresh 0 rpm means stopped.
  const running = (e) => fresh(e.rpm, 10000) ? hasRpm(e) : e.state === 'started' && now() - Math.max(e.stateAt, e.boxAt) < LOST_MS + 5000
  // the box said the engine runs and then went silent. Only its own readings count: the
  // fairseas-sensors plugin repeats the state for 150 s. Any stop, by the box or a fresh 0 rpm, ends it.
  const boxLost = (e) => e.state === 'started' && e.boxN >= 3 && !(fresh(e.rpm, 10000) && !hasRpm(e)) &&
    now() - e.boxAt > LOST_MS && now() - e.boxAt < LOST_END
  const trackRun = (e) => { const r = running(e); if (r && !e.on) e.startedAt = now(); e.on = r }
  const runSecs = (e) => (running(e) && e.startedAt ? (now() - e.startedAt) / 1000 : 0)
  const rnd = (v) => Math.round(v)
  const times = (r) => (r >= 10 ? rnd(r) : Math.round(r * 10) / 10) + '×'

  // ---------------------------------------------------------------- input
  function handle (p, v, emu, box) {
    let m = /^propulsion\.(port|starboard)\.(.+)$/.exec(p)
    if (m) {
      const e = E[m[1]], k = m[2]; e.emu = emu
      if (box && /Temperature$|^vibration\.rms$/.test(k)) { e.boxAt = now(); if (e.state === 'started') e.boxN++ }
      if (k === 'revolutions' && typeof v === 'number') {
        const r = v * 60
        e.rpm.push([now(), r]); prune(e.rpm, 120000); trackRun(e)
      } else if (k === 'state') { e.state = v; e.stateAt = now(); if (v !== 'started') e.boxN = 0; trackRun(e) }
      else if (k === 'transmission.gear') e.gear = String(v).toLowerCase()
      else if (k === 'coolantTemperature') tpush(e, 'coolant', v)
      else if (k === 'exhaustTemperature') tpush(e, 'exhaust', v)
      else if (k === 'transmission.oilTemperature') tpush(e, 'drive', v)
      else if (k.startsWith('vibration.') && !k.startsWith('vibration.score') && !k.startsWith('vibration.learned') && typeof v === 'number') {
        if (!e.pend) { e.pend = {}; e.pendT = now() }
        e.pend[k.slice(10)] = v
      }
      return
    }
    m = /^electrical\.alternators\.(port|starboard)\.temperature$/.exec(p)
    if (m) { if (box) E[m[1]].boxAt = now(); tpush(E[m[1]], 'alt', v); return }
    m = /^environment\.bilge\.(port|starboard)\.level$/.exec(p)
    if (m && typeof v === 'number') { E[m[1]].bilge.push([now(), v * 100]); prune(E[m[1]].bilge, 1200000) }
  }
  function tpush (e, k, v) { if (typeof v !== 'number') return; e.temp[k].push([now(), v - 273.15]); prune(e.temp[k], 900000) }

  // ---------------------------------------------------------------- alert levels with a 60 s hold on the way down
  const cur = {}   // key -> { level, fields, downAt }
  function want (out, id, key, level, fields) { out[`${id}.${key}`] = { id, key, level, fields } }
  function settle (out) {
    const keys = new Set([...Object.keys(cur), ...Object.keys(out)])
    for (const k of keys) {
      const w = out[k] || { level: 'none', id: k.split('.')[0], key: k.split('.').slice(1).join('.') }
      const c = cur[k] || { level: 'none' }
      // alerts about a running engine end at once when it stops (no "Stop PORT engine" for a stopped engine)
      const lost = !!(E[w.id] && E[w.id].lost)
      // no contact with the engine box: an alert that shows stays, and says so. It must not look as if all were well.
      if (lost && BOX_KEY.test(w.key || '') && c.level !== 'none' && RANK[w.level] <= RANK[c.level]) {
        if (!c.held) { c.held = true; c.fields = Object.assign({}, c.fields, { title: c.fields.title.slice(0, 40) + ' · no contact', detail: 'no contact with engine box' }) }
        c.downAt = 0; send(k, c); continue
      }
      const stopped = (RUN_KEY.test(w.key || '') && E[w.id] && !running(E[w.id])) || w.key === 'contact'
      if (RANK[w.level] >= RANK[c.level] || stopped) cur[k] = { level: w.level, fields: w.fields || c.fields, downAt: 0, id: w.id, key: w.key }
      else {
        // 60 s hold on the way down: keep the alarm's own words, only the number follows (2 Dec 2026 test finding)
        if (!c.downAt) c.downAt = now()
        if (w.fields && w.fields.big) c.fields = Object.assign({}, c.fields, { big: w.fields.big })
        if (now() - c.downAt >= HOLD_MS) cur[k] = { level: w.level, fields: w.fields, downAt: 0, id: w.id, key: w.key }
      }
      send(k, cur[k])
    }
  }
  function send (k, s) {
    const sig = s.level + '|' + (s.fields ? s.fields.title + s.fields.big + s.fields.detail : '')
    if (sent[k] !== sig) { sent[k] = sig; notify(s) }
    if (s.level === 'none') delete cur[k]
  }
  // the engine box went silent while the engine ran: an alert of its own, unless a held one already says it
  function contactRule (out, id) {
    const e = E[id]
    e.lost = boxLost(e)
    if (!e.lost || Object.values(cur).some((c) => c.id === id && BOX_KEY.test(c.key) && RANK[c.level] >= RANK.watch)) return
    want(out, id, 'contact', 'watch', { kind: 'contact', title: `${SIDE[id]} engine box: no contact`, cause: 'No contact with engine box',
      big: '--', detail: 'engine alerts are blind', act1: 'Watch the engine gauges', act2: 'Check box power and Wi-Fi' })
  }
  function notify (s) {
    const p = `notifications.propulsion.${s.id}.${s.key}`
    const value = s.level === 'none'
      ? { state: 'normal', method: [], message: '' }
      : { state: STATE[s.level], method: s.level === 'alarm' ? ['visual', 'sound'] : ['visual'], message: s.fields.title,
          fairseas: Object.assign({ level: s.level, side: s.id, emu: E[s.id].emu }, s.fields) }
    app.handleMessage(plugin.id, { updates: [{ values: [{ path: p, value }] }] })
    if (s.level !== 'none') app.debug(`${p}: ${s.level} ${s.fields.title}`)
  }

  // ---------------------------------------------------------------- temperatures and bilge
  function tempRules (out, id) {
    const e = E[id], S = SIDE[id]
    for (const k in TEMP) {
      const R = TEMP[k], a = e.temp[k]
      if (!fresh(a) || (R.run && !running(e))) continue
      const T = lastV(a), r = slope(a, 180), rise1 = riseIn(a, 60)
      const f = { kind: 'temp', cause: R.cause, act1: R.act1 || `Stop ${S} engine`, act2: R.act2 }
      if (T >= R.alarm || (k === 'exhaust' && rise1 >= 10 && T >= 50)) {
        want(out, id, k, 'alarm', Object.assign(f, { title: `${S} ${R.name} ${rnd(T)}°`, big: `${rnd(T)}°`,
          detail: rise1 >= 3 ? `${R.name}, +${rnd(rise1)}° in 1 min` : `${R.name}, limit ${R.alarm}°` }))
      } else if (T >= R.warn) {
        want(out, id, k, 'watch', Object.assign(f, { title: `${S} ${R.name} ${rnd(T)}°${r > 0.2 ? ' and rising' : ' high'}`, big: `${rnd(T)}°`,
          detail: r > 0.2 ? `+${r.toFixed(1)}°/min · ${R.alarm}° in ~${Math.max(1, rnd((R.alarm - T) / r))} min` : `limit ${R.alarm}°` }))
      } else if (r >= R.rate && T >= R.from && (R.alarm - T) / r <= 15) {
        const eta = Math.max(1, rnd((R.alarm - T) / r))
        want(out, id, k, 'forecast', Object.assign(f, { title: `${S} ${R.name} ${rnd(T)}° · ${R.alarm}° in ~${eta} min`,
          big: `${rnd(T)}°`, detail: `+${r.toFixed(1)}°/min` }))
      }
    }
    // bilge water in this engine compartment (works with the engine off)
    const b = e.bilge
    if (fresh(b, 60000)) {
      const cm = lastV(b), rise = riseIn(b, 600)
      const f = { kind: 'bilge', cause: 'Water in the bilge', act1: 'Saildrive seal?', act2: 'Check seal, hoses, pump',
        title: `${S} bilge water ${cm.toFixed(1)} cm`, big: rise >= 0.5 ? `+${rise.toFixed(1)} cm` : `${cm.toFixed(1)} cm`,
        detail: rise >= 0.5 ? 'in 10 min, rising' : 'in the engine bilge' }
      if (cm >= 5 || (cm >= 2 && rise >= 1)) want(out, id, 'bilge', 'alarm', f)
      else if (cm >= 2) want(out, id, 'bilge', 'watch', f)
      else if (cm >= 0.5 && rise >= 0.5) want(out, id, 'bilge', 'forecast', Object.assign(f, { title: `${S} bilge water rising · ${cm.toFixed(1)} cm` }))
    }
  }
  function twinTemp (out) {
    const a = E.port, b = E.starboard
    if (!hasRpm(a) || !hasRpm(b) || runSecs(a) < 600 || runSecs(b) < 600) return
    if (Math.abs(rpmNow(a) - rpmNow(b)) > 200 || !fresh(a.temp.coolant) || !fresh(b.temp.coolant)) return
    const ta = lastV(a.temp.coolant), tb = lastV(b.temp.coolant)
    if (ta < 70 || tb < 70 || Math.abs(ta - tb) < 8) return
    const hot = ta > tb ? 'port' : 'starboard', d = Math.abs(ta - tb)
    want(out, hot, 'twincoolant', 'watch', { kind: 'temp', title: `${SIDE[hot]} coolant ${rnd(d)}° above ${SIDE[OTHER[hot]]}`,
      cause: 'Coolant warmer than twin', big: `${rnd(Math.max(ta, tb))}°`, detail: `${SIDE[OTHER[hot]]} at same load: ${rnd(Math.min(ta, tb))}°`,
      act1: 'Watch the temperature', act2: 'Check raw-water flow' })
  }

  // ---------------------------------------------------------------- vibration
  const B = (e, id) => { const t = base[e.emu ? 'emu' : 'real']; return t[id] || (t[id] = { learnedSec: 0, bins: {} }) }
  const learnTarget = (e) => 3600 * (e.emu ? (opts.emuLearnHours || 0.25) : (opts.learnHours || 20))
  function vibReading (id) {
    const e = E[id], f = e.pend; e.pend = null
    if (!f || !(f.rms > 0)) return
    const r = { t: now(), rpm: rpmNow(e), run: running(e), gear: e.gear, f }
    e.vib.push(r); if (e.vib.length > 60) e.vib.shift()
    const bl = B(e, id), n3 = e.vib.slice(-3)
    const steady = hasRpm(e) && runSecs(e) >= 120 && n3.length === 3 && n3.every((x) => Math.abs(x.rpm - r.rpm) <= 50)
    r.steady = steady
    const binKey = `${Math.round(r.rpm / 100) * 100}${r.gear === 'forward' ? 'F' : 'N'}`
    const bin = bl.bins[binKey] || (bl.bins[binKey] = { n: 0, m: {} })
    if (steady && bl.learnedSec < learnTarget(e)) {
      bin.n++; const w = 1 / Math.min(bin.n, 60)
      for (const k of [...FIG, 'rms']) { const lv = Math.log(Math.max(f[k] || 1e-6, 1e-6)); bin.m[k] = bin.m[k] === undefined ? lv : bin.m[k] + w * (lv - bin.m[k]) }
      bl.learnedSec += 10; dirty = true
    }
    r.bin = bin
    const vals = []
    if (bin.n >= 30) for (const k of FIG) { const s = dB(f[k], Math.exp(bin.m[k])); e.scores[k] = s; vals.push({ path: `propulsion.${id}.vibration.score.${k}`, value: Math.round(s * 10) / 10 }) }
    else e.scores = {}
    const lr = Math.min(1, bl.learnedSec / learnTarget(e))
    vals.push({ path: `propulsion.${id}.vibration.learned`, value: Math.round(lr * 1000) / 1000 },
      { path: `propulsion.${id}.vibration.learnedHours`, value: Math.round(bl.learnedSec / 36) / 100 })
    app.handleMessage(plugin.id, { updates: [{ values: vals }] })
  }
  function vibRules (out, id) {
    const e = E[id], S = SIDE[id], v = e.vib
    if (!running(e) || !v.length || now() - v[v.length - 1].t > 30000) return
    const r = v[v.length - 1], learned = B(e, id).learnedSec >= learnTarget(e)
    for (const k of FIG) {
      const T = FIGTXT[k], f = { kind: 'vib', cause: T.cause, act1: T.act1, act2: T.act2 }
      // sudden jump against the readings of the minute before (similar rpm), in 3 of the last 4 readings
      const prev = v.slice(0, -4).filter((x) => r.t - x.t <= 120000 && Math.abs(x.rpm - r.rpm) <= 100)
      let jumpLvl = 'none', ratio = 1   // ratio: the highest of the jumped readings (the newest can be a low one)
      if (hasRpm(e) && prev.length >= 4 && runSecs(e) >= 120) {   // without rpm, more throttle would look like a jump
        const ref = median(prev.map((x) => x.f[k])), last4 = v.slice(-4)
        const hi = last4.filter((x) => dB(x.f[k], ref) >= 12)
        if (hi.length >= 3) { jumpLvl = 'alarm'; ratio = Math.max(...hi.map((x) => x.f[k])) / ref }
      }
      // against the learned normal at this rpm (only once learning is done)
      let normLvl = 'none', nratio = 1
      if (learned && r.steady && r.bin && r.bin.n >= 30) {
        const sc = (x) => (x.bin && x.bin.n >= 30 ? dB(x.f[k], Math.exp(x.bin.m[k])) : -99)
        const l3 = v.slice(-3), l18 = v.slice(-18)
        nratio = r.f[k] / Math.exp(r.bin.m[k])
        if (l3.length === 3 && l3.every((x) => sc(x) >= 12)) normLvl = 'alarm'
        else if (l18.length === 18 && l18.every((x) => sc(x) >= 6)) normLvl = 'watch'
      }
      if (jumpLvl === 'alarm') {
        want(out, id, `vib.${k}`, 'alarm', Object.assign(f, { title: `${S} ${T.label} vibration ${times(ratio)}`, big: times(ratio), detail: 'sudden jump, 30 s' }))
      } else if (normLvl !== 'none') {
        want(out, id, `vib.${k}`, normLvl, Object.assign(f, { title: `${S} ${T.label} vibration ${times(nratio)}`, big: times(nratio),
          detail: `vs normal at ${Math.round(r.rpm / 100) * 100} rpm` }))
      }
    }
    // knocks: crest factor (peak / rms) of 8 or more in 3 of the last 4 readings
    // (all 4 with the engine running; without rpm only after a minute, so work in the engine room is not a knock)
    const k4 = v.slice(-4)
    if (k4.length === 4 && k4.every((x) => x.run) && (hasRpm(e) || runSecs(e) >= 60) && k4.filter((x) => x.f.peak / x.f.rms >= 8).length >= 3) {
      want(out, id, 'knock', 'alarm', { kind: 'vib', title: `${S} knocking`, cause: 'Knocking or loose part?', big: times(r.f.peak / r.f.rms),
        detail: 'peak vs average', act1: `Stop ${S} engine`, act2: 'Look for loose parts' })
    }
  }
  function twinVib (out) {
    const a = E.port.vib, b = E.starboard.vib
    if (!a.length || !b.length) return
    const ra = a[a.length - 1], rb = b[b.length - 1]
    if (Math.abs(ra.t - rb.t) > 20000 || now() - Math.max(ra.t, rb.t) > 30000) return
    if (!ra.steady || !rb.steady || Math.abs(ra.rpm - rb.rpm) > 100 || ra.gear !== rb.gear) { twinHist.length = 0; return }
    if (!twinHist.length || twinHist[twinHist.length - 1].t !== Math.max(ra.t, rb.t)) twinHist.push({ t: Math.max(ra.t, rb.t), r: ra.f.rms / rb.f.rms })
    if (twinHist.length > 18) twinHist.shift()
    if (twinHist.length < 18) return
    const loud = twinHist.every((x) => x.r >= 2) ? 'port' : twinHist.every((x) => x.r <= 0.5) ? 'starboard' : null
    if (!loud) return
    const q = loud === 'port' ? ra.f.rms / rb.f.rms : rb.f.rms / ra.f.rms
    want(out, loud, 'vibtwin', 'watch', { kind: 'vib', title: `${SIDE[loud]} vibrates more than ${SIDE[OTHER[loud]]}`, cause: 'Vibrates more than twin',
      big: times(q), detail: `at ${Math.round(ra.rpm / 100) * 100} rpm, 3 min`, act1: 'Watch the trend', act2: 'Check mounts and prop' })
  }

  // ---------------------------------------------------------------- loop, baselines
  function evaluate () {
    try {
      for (const id of IDS) if (E[id].pend && now() - E[id].pendT > 700) vibReading(id)
      const out = {}
      for (const id of IDS) trackRun(E[id])
      for (const id of IDS) { tempRules(out, id); vibRules(out, id); contactRule(out, id) }
      twinTemp(out); twinVib(out)
      settle(out)
      if (dirty && now() - lastSave > 300000) saveBase()
    } catch (err) { app.error(err.stack || err.message) }
  }
  const file = (k) => path.join(dataDir, `baseline-${k}.json`)
  function loadBase () { for (const k of ['real', 'emu']) { try { base[k] = JSON.parse(fs.readFileSync(file(k), 'utf8')) } catch (e) { base[k] = {} } } }
  function saveBase () {
    lastSave = now(); dirty = false
    for (const k of ['real', 'emu']) { try { fs.writeFileSync(file(k), JSON.stringify(base[k])) } catch (e) { app.error('save: ' + e.message) } }
  }

  plugin.start = function (o) {
    opts = o || {}
    dataDir = app.getDataDirPath()
    loadBase()
    for (const id of IDS) E[id] = newEng()
    app.subscriptionmanager.subscribe({
      context: 'vessels.self',
      subscribe: [{ path: 'propulsion.*', policy: 'instant' }, { path: 'electrical.alternators.*', policy: 'instant' },
        { path: 'environment.bilge.*', policy: 'instant' }]
    }, unsubs, (err) => app.setPluginError(String(err)), (delta) => {
      for (const u of delta.updates || []) {
        const src = String(u.$source || (u.source && u.source.label) || '')
        if (src.startsWith(plugin.id)) continue   // our own scores
        const emu = src.includes('fairseas-emulator')
        for (const v of u.values || []) handle(v.path, v.value, emu, src.startsWith(BOX_SRC))
      }
    })
    timer = setInterval(evaluate, 2000)
    app.setPluginStatus(`Watching both engines (learning ${opts.learnHours || 20} h real, ${opts.emuLearnHours || 0.25} h emulator)`)
  }
  plugin.stop = function () {
    if (timer) clearInterval(timer); timer = null
    unsubs.forEach((f) => f()); unsubs = []
    if (dirty) saveBase()
  }
  plugin.registerWithRouter = function (router) {
    router.get('/relearn', (req, res) => {
      const id = req.query.engine, k = req.query.emu === '1' ? 'emu' : 'real'
      if (!IDS.includes(id)) { res.status(400).send('engine=port|starboard\n'); return }
      base[k][id] = { learnedSec: 0, bins: {} }; dirty = true; saveBase()
      res.send(`${id} (${k}): learning normal vibration again\n`)
    })
    router.get('/status', (req, res) => {
      const learned = {}
      for (const k of ['real', 'emu']) for (const id of IDS) if (base[k][id]) learned[`${k}.${id}`] = Math.round(base[k][id].learnedSec / 36) / 100 + ' h'
      res.json({ active: Object.values(cur).map((c) => ({ id: c.id, key: c.key, level: c.level, title: c.fields && c.fields.title })), learned })
    })
  }
  return plugin
}
