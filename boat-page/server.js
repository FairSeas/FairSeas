// FairSeas bridge: the combined NAVIGATE + MONITOR web page for a tablet or laptop (items 82-87, 11 Dec 2026).
// Serves the page (www/) and small helpers. Live data comes straight from Signal K in the browser.
//   GET /api/history?m=path,path   last 15 min of those Signal K paths from InfluxDB, 10 s means
//   GET /api/track?min=120         boat positions for the anchor plot (20 s means)
//   GET /api/displays              shallow-alarm setting from the FairSeas displays (their /info)
//   GET /api/anchor                the anchor watch, from the FairSeas Anchor plugin (20 Dec 2026)
//   POST /api/anchor/<command>     drop, rode, radius, move, raise, silence, ignoreBoat, dismissBoat, raiseStale, keepStale
//   POST /api/unlock, /api/lock    the optional PIN
// The anchor commands are the only thing this page can change. They go to the plugin's port on the Pi itself, which
// passes them to the alarm service; never straight to Signal K, the displays or the boat network. Everything else
// stays view only. Influx is read with the influx CLI as user pi (its own saved login); no token is kept here.
//
// PIN (optional, like the displays' password): only if the PIN file exists, changing the anchor needs it, and the
// page stays unlocked for 5 minutes after the last change. Silence never needs it. Set or remove it on the Pi:
//   node server.js set-pin        node server.js clear-pin
// The file holds a salted scrypt hash, never the PIN itself.
'use strict'
const http = require('http'), net = require('net'), fs = require('fs'), path = require('path'), crypto = require('crypto'), os = require('os'), { execFile } = require('child_process')
const PORT = +process.env.PORT || 3080, WWW = path.join(__dirname, 'www'), BUCKET = 'FairSeas'
const SK_PORT = +process.env.SK_PORT || 3000, ANCHOR_PORT = +process.env.ANCHOR_PORT || 3013, INFLUX = process.env.INFLUX !== 'off'   // tests: other ports, no Influx
const PIN_FILE = process.env.PIN_FILE || path.join(os.homedir(), '.config', 'fairseas', 'boat-page-pin')
const DISPLAYS = (process.env.DISPLAYS ?? '192.168.1.126,192.168.1.102').split(',').filter(Boolean)
const TYPES = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8',
  '.mjs': 'text/javascript; charset=utf-8', '.svg': 'image/svg+xml', '.png': 'image/png', '.json': 'application/json', '.webmanifest': 'application/manifest+json' }
const okPath = (p) => /^[A-Za-z0-9.]{3,120}$/.test(p)

function flux(q) {
  if (!INFLUX) return Promise.resolve('')
  return new Promise((res, rej) => execFile('influx', ['query', '--raw', q], { timeout: 15000, maxBuffer: 8e6 },
    (e, out) => e ? rej(e) : res(out)))
}
// annotated CSV -> rows of objects (header line starts with ",result")
function csv(text) {
  const rows = []; let head = null
  for (const line of text.split(/\r?\n/)) {
    if (!line || line[0] === '#') { if (!line) head = null; continue }
    const f = line.split(',')
    if (!head) { head = f; continue }
    const o = {}; head.forEach((h, i) => { o[h] = f[i] }); rows.push(o)
  }
  return rows
}
async function history(paths, minutes) {
  const filt = paths.map(p => `r._measurement == "${p}"`).join(' or ')
  const q = `from(bucket: "${BUCKET}") |> range(start: -${minutes}m) |> filter(fn: (r) => (${filt}) and r._field == "value")
    |> aggregateWindow(every: 10s, fn: mean, createEmpty: false) |> keep(columns: ["_time", "_value", "_measurement"])`
  const out = {}; paths.forEach(p => { out[p] = [] })
  for (const r of csv(await flux(q))) if (out[r._measurement] && r._value !== '') out[r._measurement].push([Date.parse(r._time), +r._value])
  for (const p of paths) out[p].sort((a, b) => a[0] - b[0])
  return out
}
async function track(minutes) {
  const q = `from(bucket: "${BUCKET}") |> range(start: -${minutes}m) |> filter(fn: (r) => r._measurement == "navigation.position")
    |> aggregateWindow(every: 20s, fn: mean, createEmpty: false)
    |> pivot(rowKey: ["_time"], columnKey: ["_field"], valueColumn: "_value") |> keep(columns: ["_time", "lat", "lon"])`
  const pts = []
  for (const r of csv(await flux(q))) if (r.lat && r.lon) pts.push([Date.parse(r._time), +r.lat, +r.lon])
  return pts.sort((a, b) => a[0] - b[0])
}
let dispCache = { at: 0, v: null }
async function displays() {
  if (Date.now() - dispCache.at < 20000 && dispCache.v) return dispCache.v
  const list = await Promise.all(DISPLAYS.map(async ip => {
    try {
      const r = await fetch(`http://${ip}/info`, { signal: AbortSignal.timeout(4000) }); const j = await r.json()
      return { ip, name: j.name || ip, shallow_alarm: +j.shallow_alarm || 0, shallow_m: +j.shallow_m || null, anchor_watch: j.anchor_watch || null }
    } catch (e) { return { ip, error: 'no answer' } }
  }))
  dispCache = { at: Date.now(), v: list }; return list
}

function send(res, code, body, type = 'application/json', extra = {}) {
  res.writeHead(code, Object.assign({ 'Content-Type': type, 'Cache-Control': 'no-store' }, extra)); res.end(typeof body === 'string' ? body : JSON.stringify(body))
}

// ---------------------------------------------------------------- anchor: the plugin's port on the Pi itself
const ANCHOR_CMDS = new Set(['drop', 'rode', 'radius', 'move', 'raise', 'silence', 'ignoreBoat', 'dismissBoat', 'raiseStale', 'keepStale'])
function plugin(method, name, body) {
  return new Promise((resolve) => {
    const data = body === undefined ? null : JSON.stringify(body)
    const q = http.request({ host: '127.0.0.1', port: ANCHOR_PORT, path: '/' + name, method, timeout: 6000,
      headers: data === null ? {} : { 'Content-Type': 'application/json', 'Content-Length': Buffer.byteLength(data) } }, (r) => {
      let b = ''; r.on('data', (d) => { b += d }); r.on('end', () => { let o = {}; try { o = JSON.parse(b) } catch (e) {} resolve({ code: r.statusCode, body: o }) })
    })
    q.on('timeout', () => q.destroy(new Error('timeout')))
    q.on('error', () => resolve({ code: 503, body: { message: 'The anchor plugin in Signal K isn\'t answering. Check the anchor on a display.' } }))
    q.end(data)
  })
}
function readBody(req, max = 4096) {
  return new Promise((resolve, reject) => {
    let b = ''; req.on('data', (d) => { b += d; if (b.length > max) { reject(new Error('too long')); req.destroy() } })
    req.on('end', () => { try { resolve(b ? JSON.parse(b) : {}) } catch (e) { reject(new Error('not JSON')) } })
  })
}

// ---------------------------------------------------------------- PIN
const UNLOCK_MS = 5 * 60000, keys = new Map()   // key -> unlocked until
let wrong = 0, waitUntil = 0
function pinHash() { try { const [k, salt, h] = fs.readFileSync(PIN_FILE, 'utf8').trim().split(':'); return k === 'scrypt' && salt && h ? { salt, h } : null } catch (e) { return null } }
function cookieKey(req) { const m = /(?:^|;\s*)fsu=([0-9a-f]{48})/.exec(req.headers.cookie || ''); return m ? m[1] : null }
function lockState(req) {
  if (!pinHash()) return { pin: false, open: true, left: 0 }
  const k = cookieKey(req), until = k ? keys.get(k) || 0 : 0
  return { pin: true, open: until > Date.now(), left: Math.max(0, Math.round((until - Date.now()) / 1000)) }
}
function checkPin(pin) {
  const p = pinHash(); if (!p) return true
  const a = crypto.scryptSync(String(pin), p.salt, 32), b = Buffer.from(p.h, 'hex')
  return a.length === b.length && crypto.timingSafeEqual(a, b)
}
// a page on another site must never be able to send a command: JSON with our own header only (a browser asks first,
// and this server never says yes), and the Origin, when given, must be this server
function sameSite(req) {
  if (req.headers['x-fairseas'] !== '1' || !/^application\/json/.test(req.headers['content-type'] || '')) return false
  const o = req.headers.origin; if (!o) return true
  try { return new URL(o).host === req.headers.host } catch (e) { return false }
}
async function post(req, res, u) {
  if (!sameSite(req)) return send(res, 403, { message: 'Refused' })
  let b; try { b = await readBody(req) } catch (e) { return send(res, 400, { message: 'Not understood' }) }
  if (u.pathname === '/api/unlock') {
    if (!pinHash()) return send(res, 200, lockState(req))
    if (Date.now() < waitUntil) return send(res, 429, { message: 'Too many wrong PINs. Wait a minute.' })
    if (typeof b.pin !== 'string' || !/^\d{4,8}$/.test(b.pin) || !checkPin(b.pin)) {
      if (++wrong >= 5) { wrong = 0; waitUntil = Date.now() + 60000 }
      return send(res, 401, { message: 'Wrong PIN' })
    }
    wrong = 0; const k = crypto.randomBytes(24).toString('hex'); keys.set(k, Date.now() + UNLOCK_MS)
    for (const [x, t] of keys) if (t < Date.now()) keys.delete(x)
    return send(res, 200, { pin: true, open: true, left: UNLOCK_MS / 1000 }, 'application/json', { 'Set-Cookie': `fsu=${k}; Path=/api; HttpOnly; SameSite=Strict; Max-Age=86400` })
  }
  if (u.pathname === '/api/lock') { const k = cookieKey(req); if (k) keys.delete(k); return send(res, 200, lockState(req)) }
  const name = u.pathname.slice('/api/anchor/'.length)
  if (!ANCHOR_CMDS.has(name)) return send(res, 404, { message: 'Not found' })
  const lock = lockState(req)
  if (name !== 'silence' && !lock.open) return send(res, 401, { message: 'Locked: type the PIN first', lock })
  const k = cookieKey(req); if (lock.pin && keys.has(k)) keys.set(k, Date.now() + UNLOCK_MS)   // each change keeps it open 5 more minutes
  const r = await plugin('POST', name, b)
  return send(res, r.code, r.body)
}
// The live Signal K stream, passed through so the page is same-origin (browsers refuse the other port). One way
// only: after the handshake nothing from the browser is passed on, so the page cannot write anything to Signal K.
function streamProxy(req, sock, head) {
  const u = new URL(req.url, 'http://x')
  if (u.pathname !== '/signalk/v1/stream') return sock.destroy()
  const up = net.connect(SK_PORT, '127.0.0.1', () => {
    const h = Object.entries(req.headers).filter(([k]) => !['origin', 'host', 'cookie'].includes(k)).map(([k, v]) => `${k}: ${v}`)
    up.write(`GET /signalk/v1/stream?subscribe=self HTTP/1.1\r\nhost: 127.0.0.1:${SK_PORT}\r\n${h.join('\r\n')}\r\n\r\n`)
    up.pipe(sock)                                          // Signal K -> browser
    let buf = Buffer.alloc(0)                              // browser -> Signal K: only control frames (close, ping, pong)
    sock.on('data', (d) => {
      buf = Buffer.concat([buf, d])
      for (;;) {
        if (buf.length < 2) return
        const op = buf[0] & 0x0f, masked = buf[1] & 0x80; let len = buf[1] & 0x7f, off = 2
        if (len === 126) { if (buf.length < 4) return; len = buf.readUInt16BE(2); off = 4 }
        else if (len === 127) { if (buf.length < 10) return; len = Number(buf.readBigUInt64BE(2)); off = 10 }
        const total = off + (masked ? 4 : 0) + len
        if (len > 1e6) return end()
        if (buf.length < total) return
        if (op >= 0x8) up.write(buf.subarray(0, total))   // data frames (subscribe, put ...) are dropped
        buf = buf.subarray(total)
      }
    })
  })
  const end = () => { up.destroy(); sock.destroy() }
  up.on('error', end); sock.on('error', end); up.on('close', end); sock.on('close', end)
}
const server = http.createServer(async (req, res) => {
  const u = new URL(req.url, 'http://x')
  try {
    if (req.method === 'POST' && (u.pathname.startsWith('/api/anchor/') || u.pathname === '/api/unlock' || u.pathname === '/api/lock')) return await post(req, res, u)
    if (req.method !== 'GET' && req.method !== 'HEAD') return send(res, 405, { error: 'view only' })
    if (u.pathname === '/api/anchor') {
      const r = await plugin('GET', 'view')
      return send(res, r.code, r.code === 200 ? Object.assign(r.body, { lock: lockState(req) }) : r.body)
    }
    if (u.pathname === '/api/history') {
      const paths = (u.searchParams.get('m') || '').split(',').filter(okPath).slice(0, 12)
      const min = Math.min(180, Math.max(1, +u.searchParams.get('min') || 15))
      return send(res, 200, paths.length ? await history(paths, min) : {})
    }
    if (u.pathname === '/api/track') return send(res, 200, await track(Math.min(720, Math.max(5, +u.searchParams.get('min') || 120))))
    if (u.pathname === '/api/displays') return send(res, 200, await displays())
    let f = path.normalize(path.join(WWW, u.pathname === '/' ? 'index.html' : u.pathname))
    if (!f.startsWith(WWW)) return send(res, 403, 'no', 'text/plain')
    fs.readFile(f, (e, d) => {
      if (e) return send(res, 404, 'not found', 'text/plain')
      res.writeHead(200, { 'Content-Type': TYPES[path.extname(f)] || 'application/octet-stream', 'Cache-Control': 'no-cache' }); res.end(d)
    })
  } catch (e) { send(res, 500, { error: String(e.message || e).slice(0, 200) }) }
})
// set or remove the PIN from a terminal on the Pi; the PIN is typed there and never shown or kept
async function pinTool(what) {
  if (what === 'clear-pin') { fs.rmSync(PIN_FILE, { force: true }); console.log('No PIN: anyone on the Wi-Fi can change the anchor on the boat page.'); return }
  const rl = require('readline').createInterface({ input: process.stdin, output: process.stdout, terminal: true })
  let quiet = false; rl._writeToOutput = (s) => { if (!quiet || s.includes('\n')) rl.output.write(quiet ? '\n' : s) }
  const ask = (q) => new Promise((ok) => { quiet = false; rl.output.write(q); quiet = true; rl.question('', (a) => ok(a.trim())) })
  const a = await ask('New PIN, 4 to 8 digits: '), b = await ask('Same PIN again: '); rl.close()
  if (!/^\d{4,8}$/.test(a)) return console.log('Not changed: 4 to 8 digits only.')
  if (a !== b) return console.log('Not changed: the two were not the same.')
  const salt = crypto.randomBytes(16).toString('hex')
  fs.mkdirSync(path.dirname(PIN_FILE), { recursive: true, mode: 0o700 })
  fs.writeFileSync(PIN_FILE, `scrypt:${salt}:${crypto.scryptSync(a, salt, 32).toString('hex')}\n`, { mode: 0o600 })
  console.log('PIN set. Restart is not needed.')
}
if (process.argv[2] === 'set-pin' || process.argv[2] === 'clear-pin') pinTool(process.argv[2])
else {
  server.on('upgrade', streamProxy)
  server.listen(PORT, () => console.log(`FairSeas bridge on port ${PORT}`))
}
