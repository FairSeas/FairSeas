// FairSeas bridge: the combined NAVIGATE + MONITOR web page for a tablet or laptop (items 82-87, 11 Dec 2026).
// Serves the page (www/) and three small read-only helpers. Live data comes straight from Signal K in the browser.
//   GET /api/history?m=path,path   last 15 min of those Signal K paths from InfluxDB, 10 s means
//   GET /api/track?min=120         boat positions for the anchor plot (20 s means)
//   GET /api/displays              shallow-alarm setting from the FairSeas displays (their /info)
// View only: nothing is ever sent to Signal K, the displays or the boat network. Influx is read with the
// influx CLI as user pi (its own saved login); no token is kept here.
'use strict'
const http = require('http'), net = require('net'), fs = require('fs'), path = require('path'), { execFile } = require('child_process')
const PORT = +process.env.PORT || 3080, WWW = path.join(__dirname, 'www'), BUCKET = 'FairSeas'
const DISPLAYS = (process.env.DISPLAYS || '192.168.1.126,192.168.1.102').split(',')
const TYPES = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8', '.css': 'text/css; charset=utf-8',
  '.svg': 'image/svg+xml', '.png': 'image/png', '.json': 'application/json', '.webmanifest': 'application/manifest+json' }
const okPath = (p) => /^[A-Za-z0-9.]{3,120}$/.test(p)

function flux(q) {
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

function send(res, code, body, type = 'application/json') {
  res.writeHead(code, { 'Content-Type': type, 'Cache-Control': 'no-store' }); res.end(typeof body === 'string' ? body : JSON.stringify(body))
}
// The live Signal K stream, passed through so the page is same-origin (browsers refuse the other port). One way
// only: after the handshake nothing from the browser is passed on, so the page cannot write anything to Signal K.
function streamProxy(req, sock, head) {
  const u = new URL(req.url, 'http://x')
  if (u.pathname !== '/signalk/v1/stream') return sock.destroy()
  const up = net.connect(3000, '127.0.0.1', () => {
    const h = Object.entries(req.headers).filter(([k]) => !['origin', 'host', 'cookie'].includes(k)).map(([k, v]) => `${k}: ${v}`)
    up.write(`GET /signalk/v1/stream?subscribe=self HTTP/1.1\r\nhost: 127.0.0.1:3000\r\n${h.join('\r\n')}\r\n\r\n`)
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
    if (req.method !== 'GET' && req.method !== 'HEAD') return send(res, 405, { error: 'view only' })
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
server.on('upgrade', streamProxy)
server.listen(PORT, () => console.log(`FairSeas bridge on port ${PORT}`))
