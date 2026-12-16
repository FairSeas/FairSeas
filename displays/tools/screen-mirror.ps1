<#
  FairSeas screen mirror - a live view of the display on this PC.

  Runs a small web server on http://localhost:8765/ . The page keeps asking for the next frame; each frame is
  fetched from the display's /screen (basic auth, password read from the OTA password file - never sent to the
  browser), converted from BMP to PNG and returned. About 1-3 s per frame over Wi-Fi.
  Touch: click = tap, drag = swipe, click and hold = press and hold, sent to the display's /touch (needs firmware
  with /touch; it only answers while screen capture is on).

  Usage:
    .\screen-mirror.ps1                       # display at 192.168.1.102
    .\screen-mirror.ps1 -Display 192.168.1.50 -Port 8765
  Then open http://localhost:8765/ . Stop with Ctrl+C (or stop the task).
#>
param(
  [string]$Display = "192.168.1.102",
  [int]$Port = 8765,
  [string]$PasswordFile = "$HOME\Documents\fairseas-ota-password.txt"
)
Add-Type -AssemblyName System.Drawing
. "$PSScriptRoot\fairseas-rle.ps1"   # decoder for the compressed frames
$pw =(Get-Content $PasswordFile -Raw).Trim()
$auth = "Basic " + [Convert]::ToBase64String([Text.Encoding]::ASCII.GetBytes("fairseas:$pw"))
$pw = $null

$page = @'
<!doctype html>
<html><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>FairSeas mirror</title>
<style>
  :root { color-scheme: dark; }
  body { margin: 0; background: #0b0f16; color: #8a96a8; font: 14px system-ui, sans-serif;
         display: flex; flex-direction: column; align-items: center; justify-content: center; min-height: 100vh; }
  .wrap { position: relative; width: min(96vw, 86vh, 720px); aspect-ratio: 1; }
  img { width: 100%; height: 100%; image-rendering: pixelated; border-radius: 18px; cursor: pointer; touch-action: none;
        user-select: none; -webkit-user-drag: none; box-shadow: 0 0 0 10px #1a212c, 0 12px 40px #000a; background: #000; }
  .dot { position: absolute; width: 34px; height: 34px; margin: -17px 0 0 -17px; border-radius: 50%; pointer-events: none;
         background: #5ab0ff55; border: 2px solid #5ab0ff; animation: fade .7s ease-out forwards; }
  @keyframes fade { to { opacity: 0; transform: scale(1.8); } }
  p { margin: 18px 0 0; text-align: center; }
  .err { color: #e2795a; }
  .hint { margin-top: 6px; font-size: 12px; color: #56637a; }
</style></head>
<body>
  <div class="wrap" id="w"><img id="s" alt="FairSeas display" draggable="false"></div>
  <p id="st">Connecting...</p>
  <p class="hint">Click = tap, drag = swipe, click and hold about 1 s = press and hold</p>
<script>
  const img = document.getElementById('s'), st = document.getElementById('st'), w = document.getElementById('w');
  let t0 = 0, down = null, note = ''; const DOT = ' ' + String.fromCharCode(183) + ' ';   // middle dot, kept ASCII-safe for PowerShell 5.1
  function next() { t0 = performance.now(); img.src = '/frame.png?t=' + Date.now(); }
  img.onload = () => { st.className = ''; st.textContent = 'Live' + DOT + new Date().toLocaleTimeString() + DOT + Math.round(performance.now() - t0) + ' ms/frame' + note; setTimeout(next, 300); };
  img.onerror = () => { st.className = 'err'; st.textContent = 'No picture from the display (off, asleep, or screen capture off) - retrying'; setTimeout(next, 3000); };
  setInterval(() => { if (performance.now() - t0 > 15000) next(); }, 5000);   // a frame that never came back (display restarted)
  // remote finger: positions in display pixels (480 x 480)
  const pos = e => { const r = img.getBoundingClientRect(), k = 480 / r.width;
    return { x: Math.max(0, Math.min(479, Math.round((e.clientX - r.left) * k))), y: Math.max(0, Math.min(479, Math.round((e.clientY - r.top) * k))), cx: e.clientX - r.left, cy: e.clientY - r.top }; };
  img.addEventListener('pointerdown', e => { e.preventDefault(); img.setPointerCapture(e.pointerId); down = Object.assign(pos(e), { t: performance.now() }); });
  img.addEventListener('pointercancel', () => { down = null; });
  img.addEventListener('pointerup', e => {
    if (!down) return; const a = down, b = pos(e); down = null;
    const ms = Math.max(60, Math.min(3000, Math.round(performance.now() - a.t)));
    const d = document.createElement('div'); d.className = 'dot'; d.style.left = a.cx + 'px'; d.style.top = a.cy + 'px'; w.appendChild(d); setTimeout(() => d.remove(), 800);
    const moved = Math.abs(b.x - a.x) > 20 || Math.abs(b.y - a.y) > 20;
    const what = moved ? 'swipe' : ms >= 900 ? 'press and hold' : 'tap';
    fetch('/touch?x=' + a.x + '&y=' + a.y + '&x2=' + b.x + '&y2=' + b.y + '&ms=' + (moved ? Math.min(ms, 500) : ms))
      .then(r => { note = DOT + (r.ok ? what + ' sent' : what + ' refused (' + r.status + ')'); setTimeout(() => note = '', 3000); });
  });
  next();
</script>
</body></html>
'@

# GET with a short timeout, so a display that restarts or goes off does not hang the mirror (WebClient waits 100 s)
function Get-DisplayBytes([string]$url) {
  $r = [System.Net.HttpWebRequest]::Create($url); $r.Timeout = 6000; $r.ReadWriteTimeout = 6000; $r.Headers.Add("Authorization", $auth)
  $resp = $r.GetResponse()
  try { $ms = New-Object IO.MemoryStream; $resp.GetResponseStream().CopyTo($ms); return ,$ms.ToArray() } finally { $resp.Close() }
}

$http = New-Object System.Net.HttpListener
$http.Prefixes.Add("http://localhost:$Port/")
$http.Start()
Write-Host "Mirroring $Display on http://localhost:$Port/  (Ctrl+C to stop)"
$frames = 0
try {
  while ($http.IsListening) {
    $ctx = $http.GetContext(); $req = $ctx.Request; $res = $ctx.Response
    try {
      if ($req.Url.AbsolutePath -eq "/frame.png") {
        $raw = Get-DisplayBytes "http://$Display/screen?z=1"   # compressed frame (fairseas-rle.ps1)
        $img = [FairSeasRle]::Decode($raw)
        $out = New-Object IO.MemoryStream; $img.Save($out, [System.Drawing.Imaging.ImageFormat]::Png); $img.Dispose()
        $bytes = $out.ToArray(); $out.Dispose()
        $res.ContentType = "image/png"; $res.Headers.Add("Cache-Control", "no-store")
        $frames++; if ($frames % 100 -eq 0) { Write-Host "$frames frames" }
      } elseif ($req.Url.AbsolutePath -eq "/touch") {   # remote finger: pass on to the display (numbers only)
        $q = $req.QueryString; $parts = @()
        foreach ($k in "x", "y", "x2", "y2", "ms") { $v = 0; if ([int]::TryParse("$($q[$k])", [ref]$v)) { $parts += "$k=$v" } }
        try { $bytes = Get-DisplayBytes ("http://$Display/touch?" + ($parts -join "&")) }
        catch { $code = 502; $we = $_.Exception.InnerException; if ($we -and $we.Response) { $code = [int]$we.Response.StatusCode }; $res.StatusCode = $code; $bytes = [Text.Encoding]::ASCII.GetBytes("refused") }
        $res.ContentType = "text/plain"
      } else {
        $bytes = [Text.Encoding]::UTF8.GetBytes($page); $res.ContentType = "text/html; charset=utf-8"
      }
      $res.OutputStream.Write($bytes, 0, $bytes.Length)
    } catch {
      $res.StatusCode = 502; Write-Host "frame failed: $($_.Exception.Message)"
    } finally { try { $res.Close() } catch {} }
  }
} finally { $http.Stop() }
