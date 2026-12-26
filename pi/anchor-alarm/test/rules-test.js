// Tests for fairseas-anchord on private ports and 127.0.0.1 only: no display, Signal K or boat data is touched.
// node rules-test.js rules
'use strict'
const { spawn } = require('child_process'), dgram = require('dgram'), fs = require('fs'), http = require('http')
const D = '/tmp/anchord-test', P = { gps: 21012, fwd: 21014, bak: 21456, sync: 21458, dsp: 21459, sk: 21011, api: 23012, rsync: 21468, rdsp: 21469 }
const cfg = { stateDir: D + '/state', gps: { port: P.gps, forward: { host: '127.0.0.1', port: P.fwd } }, backup: { port: P.bak }, sync: { port: P.sync, sendPort: P.dsp, to: ['127.0.0.1'] }, signalk: { host: '127.0.0.1', port: P.sk }, api: { port: P.api } }
fs.rmSync(D, { recursive: true, force: true }); fs.mkdirSync(D + '/state', { recursive: true }); fs.writeFileSync(D + '/config.json', JSON.stringify(cfg))
const sleep = (ms) => new Promise((r) => setTimeout(r, ms)), cs = (b) => { let c = 0; for (const x of b) c ^= x.charCodeAt(0); return c.toString(16).toUpperCase().padStart(2, '0') }, ln = (b) => `$${b}*${cs(b)}\r\n`
const tx = dgram.createSocket('udp4'), send = (p, s) => tx.send(s, p, '127.0.0.1')
const rx = (p, f) => { const s = dgram.createSocket('udp4'); s.on('message', (b) => f(b.toString())); s.bind(p, '127.0.0.1'); return s }
const sk = {}; const hbs = []; let hb = null, hbAt = 0, asks = 0, answer = false, rhb = null, fwd = 0, skNote = null, skN = 0
rx(P.dsp, (s) => { const f = s.slice(1, s.indexOf('*')).split(','); if (f[0] === 'PFSAW') { hb = f; hbAt = Date.now(); hbs.push(f[7]) } if (f[0] === 'PFSRQ') { asks++; if (answer) drop(answer.m, answer.r, answer.on) } })
rx(P.rdsp, (s) => { const f = s.split('*')[0].split(','); if (f[0] === '$PFSAW') rhb = f })
rx(P.fwd, () => fwd++)
rx(P.sk, (s) => { skN++; for (const u of JSON.parse(s).updates) for (const v of u.values) if (v.path === 'notifications.navigation.anchor') skNote = v.value; for (const u of JSON.parse(s).updates) for (const v of u.values) sk[v.path.split('.').pop()] = v.value })
const LA = 56.2, LO = 11.6; let seq = 0
const e7 = (m) => Math.round((LA + m / 111194.93) * 1e7)
function drop (m = 0, r = 40, on = 1, anLa = e7(m), anLo = Math.round(LO * 1e7)) { const b = `PFSSY,T3ST01,${++seq},0,0,0,0,200,${on},${on ? anLa : 0},${on ? anLo : 0},${r},30,-1`; send(P.sync, ln(b)); send(P.rsync, ln(b)) }
const dm = (v, w) => { const d = Math.floor(v); return String(d).padStart(w, '0') + ((v - d) * 60).toFixed(5).padStart(8, '0') }
let pos = 0, box = true, bak = false, gpsShift = 0, sent = 0
function rmc (m) { const t = new Date(Date.now() + gpsShift), z = (n) => String(n).padStart(2, '0'); return ln(`GNRMC,${z(t.getUTCHours())}${z(t.getUTCMinutes())}${z(t.getUTCSeconds())}.00,A,${dm(LA + m / 111194.93, 2)},N,${dm(LO, 3)},E,0.1,0.0,${z(t.getUTCDate())}${z(t.getUTCMonth() + 1)}${z(t.getUTCFullYear() % 100)},,,A`) }
let app = { p: null }
const gen = () => setInterval(() => { if (box) { send(P.gps, rmc(pos)); sent++; app.p = { value: { latitude: LA + pos / 111194.93, longitude: LO }, timestamp: new Date().toISOString() } } if (bak) send(P.bak, rmc(pos)) }, 1000)
let child = null, out = ''
function start () { child = spawn('node', [__dirname + '/../fairseas-anchord.js', D + '/config.json']); child.stdout.on('data', (d) => { out += d }); child.stderr.on('data', (d) => { out += 'ERR ' + d }); return child }
const kill = (sig = 'SIGKILL') => new Promise((r) => { child.on('exit', r); child.kill(sig) })
const api = (p = '/state', method = 'GET') => new Promise((r) => { const q = http.request({ host: '127.0.0.1', port: P.api, path: p, method }, (x) => { let b = ''; x.on('data', (d) => { b += d }); x.on('end', () => r(JSON.parse(b))) }); q.on('error', () => r(null)); q.end() })
async function until (f, ms) { const t = Date.now(); while (Date.now() - t < ms) { const s = await api(); if (s && f(s)) return (Date.now() - t) / 1000; await sleep(150) } return null }
let ok = 0, bad = 0
const chk = (n, c, x = '') => { c ? ok++ : bad++; console.log((c ? 'ok    ' : 'FAIL  ') + n + (x !== '' ? '  [' + x + ']' : '')) }
async function rules () {
  gen(); start(); await sleep(2500)
  chk('no saved state: asks the displays', asks > 0); chk('no heartbeat before the anchor is known', hb === null)
  drop(0, 40); await sleep(4500); let s = await api()
  chk('anchor down from a display', s.anchor && s.anchor.on && s.anchor.radius === 40); chk('inside: no alarm', s.alarm === null && s.distance < 1); chk('heartbeat repeats the display\'s exact anchor', hb && hb[4] === String(e7(0)) && hb[6] === '40' && hb[7] === '0')
  pos = 50; await sleep(3500); pos = 10; await sleep(4000); s = await api(); chk('3 s outside: no alarm', s.alarm === null)
  pos = 50; let t = await until((x) => x.alarm === 'drag', 12000); chk('alarm about 5 s after leaving', t > 4 && t < 8.5, t + ' s'); await sleep(2200)
  chk('displays told', hb[7] === '1'); chk('Signal K: standard anchor paths', sk.state === 'on' && sk.maxRadius === 40 && sk.watchZone.radius === 40 && Math.abs(sk.currentRadius - 50) < 0.3 && Math.abs(sk.bearingTrue - Math.PI) < 0.02 && Math.abs(sk.position.latitude - LA) < 1e-6, JSON.stringify([sk.state, sk.currentRadius, sk.bearingTrue])); chk('Signal K told, with sound', skNote.state === 'alarm' && skNote.method.includes('sound'))
  await api('/silence', 'POST'); await sleep(300); s = await api(); chk('Silence: quiet, alarm still on', !s.sounding && s.alarm === 'drag' && s.silenceLeft > 115, s.silenceLeft)
  // restart with a silenced alarm
  await kill(); start(); t = await until(() => true, 5000); s = await api(); chk('killed while silenced: alarm kept, still quiet', s.alarm === 'drag' && !s.sounding && s.silenceLeft > 100, s.silenceLeft)
  t = await until((x) => x.sounding, 125000); chk('sounds again when the 2 minutes are over', t !== null, t + ' s')
  box = false; await sleep(200); await kill(); start(); await until(() => true, 5000); s = await api(); chk('killed while sounding: sounds again before any position', s.sounding && s.alarm === 'drag' && s.gps === null); box = true
  pos = 5; t = await until((x) => x.alarm === null, 20000); chk('clears about 10 s after coming back', t > 8.5 && t < 14, t + ' s')
  box = false; t = await until((x) => x.alarm === 'no gps', 25000); chk('GPS lost: alarm after about 15 s', t > 13 && t < 18, t + ' s'); await sleep(2100); chk('displays told: no GPS', hb[7] === '2')
  box = true; t = await until((x) => x.alarm === null, 6000); chk('GPS back: clears', t !== null)
  bak = true; box = false; await sleep(17000); s = await api(); chk('GPS box gone: goes on with the boat\'s GPS', s.alarm === null && s.gps.source === 'boat GPS', s.gps.source); box = true; await sleep(2500); s = await api(); chk('and back to the box', s.gps.source === 'GPS box'); bak = false
  send(P.sync, '$PFSAN,T3ST01,0,0,0,40,30*00\r\n'); send(P.sync, 'rubbish'); send(P.sync, ln('PFSAN,T3ST01,1,0,0,40,30')); send(P.sync, ln('PFSAN,T3ST01,1,abc,5,40,30')); send(P.sync, ln('PFSAN,SKPI00,0,0,0,40,30')); send(P.gps, '$GNRMC,garbage*11'); send(P.gps, Buffer.alloc(1400, 255)); await sleep(1500)
  s = await api(); chk('damaged or wrong messages change nothing', s.anchor.on && s.anchor.radius === 40 && s.alarm === null)
  await kill(); pos = 60; box = false; await sleep(300); hbs.length = 0; start(); await sleep(5000); const early = hbs.slice(); box = true; t = await until((x) => x.alarm === 'drag', 6000); await sleep(2500); chk('dragged while it was down: alarm at the first position', t !== null && t < 4, t + ' s'); chk('never an "all well" to the displays before that', early.length === 0 && hbs.length > 0 && !hbs.includes('0'), hbs.join(' '))
  pos = 5; await until((x) => x.alarm === null, 20000)
  // damaged files
  await kill(); fs.writeFileSync(D + '/state/state.json', '{"sum":"00","bo'); start(); await until(() => true, 5000); s = await api(); chk('state.json damaged: uses the one before', s.anchor && s.anchor.on)
  await sleep(1500); await kill(); fs.writeFileSync(D + '/state/state.json', ''); fs.writeFileSync(D + '/state/state.prev.json', 'x'); answer = { m: 0, r: 40, on: 1 }; start(); t = await until((x) => x.anchor && x.anchor.on, 14000); chk('both damaged: gets the anchor from the displays', t !== null, t + ' s'); answer = false
  // cannot write
  fs.chmodSync(D + '/state', 0o500); pos = 60; t = await until((x) => x.alarm === 'drag', 12000); s = await api(); chk('disk not writable: still alarms, and says so', t !== null && !!s.saveError, s.saveError && s.saveError.slice(0, 24)); fs.chmodSync(D + '/state', 0o700); pos = 5; await until((x) => x.alarm === null, 20000)
  // port taken by another program at start
  await kill(); const hog = dgram.createSocket('udp4'); await new Promise((r) => hog.bind(P.gps, r)); start(); await until(() => true, 5000); await sleep(1000); s = await api(); chk('GPS port taken: keeps running and says so', s && /EADDRINUSE/.test(s.ports['gps box'])); hog.close(); t = await until((x) => x.gps && x.gps.source === 'GPS box', 9000); chk('and recovers when it is free', t !== null, t + ' s')
  // old anchor far away
  await sleep(1500); await kill(); gpsShift = 48 * 3600e3; pos = 3000; hb = null; start(); t = await until((x) => x.stale, 8000); await sleep(4500); s = await api(); chk('48 h later, 3 km away: asks, no alarm', t !== null && !s.sounding && s.alarm === null); chk('no heartbeat meanwhile (displays keep their own watch)', hb === null)
  await kill('SIGTERM'); start(); t = await until((x) => x.stale, 8000); chk('asks again after another restart', t !== null)
  s = await api('/raise-stale', 'POST'); await sleep(2500); chk('answered "raise": anchor up', !s.anchor.on && hb && hb[3] === '0'); gpsShift = 0; pos = 5
  drop(0, 40); await sleep(2500); drop(0, 40, 0); await sleep(1500); s = await api(); chk('raised on a display', !s.anchor.on && s.alarm === null); pos = 500; await sleep(8000); s = await api(); chk('anchor up: no alarm under way', s.alarm === null)
  const a = fwd, b = sent; await sleep(10000); chk('every GPS message passed on for Signal K', Math.abs((fwd - a) - (sent - b)) <= 1, (fwd - a) + ' of ' + (sent - b))
  // power-cut style: killed at random moments while it writes
  pos = 5; let lost = 0; for (let i = 0; i < 40; i++) { for (let k = 0; k < 25; k++) { drop(0, 20 + (i * 25 + k) % 100); await sleep(4 + Math.random() * 6) } await kill(); let good = 0; for (const f of ['state.json', 'state.prev.json']) try { const o = JSON.parse(fs.readFileSync(D + '/state/' + f)); if (cs(o.body) === o.sum && JSON.parse(o.body).anc.on) good++ } catch (e) {} if (!good) lost++; start(); await until(() => true, 5000) } chk('killed 40 times while saving: a good state every time', lost === 0, lost + ' lost')
  chk('no crash in the whole run', !/crash:|ERR/.test(out)); await kill()
}
async function soak (min) {
  // the private emulator feeds both the new service and today's plugin code; their verdicts must agree
  let lastPos = null
  const ref = require('./ref/index.js')({ debug () {}, error (e) { console.log('ref error', e) }, handleMessage () {}, on () {}, removeListener () {}, setPluginStatus () {}, setPluginError () {}, getSelfPath: (p) => p === 'navigation.position' ? lastPos : p === 'navigation.position.value' ? lastPos && lastPos.value : null })
  const un = (v, h) => { const d = Math.floor(v / 100); return (d + (v - d * 100) / 60) * (h === 'S' || h === 'W' ? -1 : 1) }
  rx(21013, (s) => { send(P.gps, s); const f = s.split(','); if (f[0] === '$GPRMC') lastPos = { value: { latitude: un(+f[3], f[4]), longitude: un(+f[5], f[6]) }, timestamp: new Date().toISOString() } })
  const emu = spawn('node', [__dirname + '/emu.js']); await sleep(1500); ref.start({}); start(); await sleep(1500)
  const E = (q) => new Promise((r) => http.get('http://127.0.0.1:23010' + q, (x) => { let b = ''; x.on('data', (d) => { b += d }); x.on('end', () => r(JSON.parse(b))) }))
  await E('/set?mode=anchor&rode=30&chainOut=1&windBoost=6&drag=0&current=0'); await sleep(2500); drop(0, 40); await sleep(4000)
  let cmp = 0, diff = 0, rises = 0, was = false, maxD = 0, prevDiff = false
  const look = async () => { const s = await api(); if (!s || !hb || !rhb) return; cmp++; maxD = Math.max(maxD, s.distance || 0); const d = hb[7] !== rhb[7]; if (d && prevDiff) diff++; prevDiff = d; const a = !!s.alarm; if (a && !was) rises++; was = a }
  const run = async (sec) => { const t = Date.now(); while (Date.now() - t < sec * 1000) { await look(); await sleep(2000) } }
  await run(min * 20); await E('/set?veer=120'); await run(min * 20); await E('/set?current=1.5'); await run(min * 20)
  chk(`emulator, ${min} min with a 120 degree wind shift and a 1.5 kn current: no false alarm`, rises === 0, `farthest ${maxD} m of 40, ${cmp} looks`)
  const before = (await E('/status')).dragged || 0; await E('/set?drag=10'); const t = await until((x) => x.alarm === 'drag', 240000), s = await E('/status'); chk('emulator drags 10 m a minute: alarm', t !== null, `${t} s, dragged ${(s.dragged - before).toFixed(1)} m, boat ${s.anchorDist} m out`)
  await run(20); chk('same verdict as today\'s watch on the Pi', diff === 0 && cmp > 50, `${diff} lasting differences in ${cmp} looks`)
  ref.stop && ref.stop(); emu.kill(); await kill()
}
(async () => { if (process.argv[2] === 'soak') await soak(+process.argv[3] || 10); else await rules(); console.log(`${ok} ok, ${bad} failed`); if (bad) console.log(out.split('\n').slice(-40).join('\n')); process.exit(bad ? 1 : 0) })()
