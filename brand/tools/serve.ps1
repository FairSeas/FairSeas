# Local helper for make-logo.html: serves the brand folder on http://localhost:8765/ and saves what the page sends to
# POST /save?name=<file> into brand\out. Run it, open http://localhost:8765/, press Make all files, then stop it.
$root = Split-Path $PSScriptRoot; $out = Join-Path $root 'out'; New-Item -ItemType Directory -Force $out | Out-Null
$l = New-Object Net.HttpListener; $l.Prefixes.Add('http://localhost:8765/'); $l.Start()
"Serving $root on http://localhost:8765/"
$types = @{ '.html' = 'text/html; charset=utf-8'; '.ttf' = 'font/ttf'; '.js' = 'text/javascript'; '.png' = 'image/png'; '.svg' = 'image/svg+xml'; '.txt' = 'text/plain' }
while ($l.IsListening) {
  $c = $l.GetContext(); $q = $c.Request; $r = $c.Response
  try {
    $path = [Uri]::UnescapeDataString($q.Url.AbsolutePath.TrimStart('/'))
    if ($q.HttpMethod -eq 'POST' -and $path -eq 'save') {
      $name = $q.QueryString['name']
      if ($name -notmatch '^[A-Za-z0-9._-]+$') { $r.StatusCode = 400 }
      else { $ms = New-Object IO.MemoryStream; $q.InputStream.CopyTo($ms); [IO.File]::WriteAllBytes((Join-Path $out $name), $ms.ToArray()); "saved $name ($($ms.Length) bytes)" }
    } else {
      if (-not $path) { $path = 'tools/make-logo.html' }
      $f = Join-Path $root $path
      if ($path -match '\.\.' -or -not (Test-Path -LiteralPath $f -PathType Leaf)) { $r.StatusCode = 404 }
      else { $b = [IO.File]::ReadAllBytes($f); $ext = [IO.Path]::GetExtension($f); if ($types[$ext]) { $r.ContentType = $types[$ext] }; $r.OutputStream.Write($b, 0, $b.Length) }
    }
  } catch { $r.StatusCode = 500 }
  $r.Close()
}
