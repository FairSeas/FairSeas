<#
  FairSeas: push one firmware file to every display on the network, one after the other.

  Displays are listed one per line (IP address or host name, e.g. 192.168.1.102 or fairseas-helm) in displays.txt
  next to this script, or given with -Displays. For each display the script reads /info (name, role, build), uploads
  the firmware over HTTP (/update, OTA login from the OTA password file - never printed), waits for the restart and
  reads /info again to confirm the new build is running.

  Usage:
    .\update-all.ps1 -Bin <path>\fairseas-display.ino.bin
    .\update-all.ps1 -Bin <path>\fairseas-display.ino.bin -Displays 192.168.1.102,fairseas-helm
    .\update-all.ps1 -List                     # just show what each display is running
#>
param(
  [string]$Bin = "",
  [string[]]$Displays = @(),
  [switch]$List,
  [string]$PasswordFile = "$HOME\Documents\fairseas-ota-password.txt"
)
if (-not $Displays.Count) {
  $f = Join-Path $PSScriptRoot "displays.txt"
  if (Test-Path $f) { $Displays = Get-Content $f | ForEach-Object { $_.Trim() } | Where-Object { $_ -and -not $_.StartsWith('#') } }
}
if (-not $Displays.Count) { Write-Host "No displays: add them to displays.txt or use -Displays"; exit 1 }

function Get-Info($d) {
  try { return Invoke-RestMethod -Uri "http://$d/info" -TimeoutSec 6 } catch { return $null }
}
function Show($d, $i) {
  if ($i) { "{0,-16} {1,-20} role {2,-10} version {6}  build {3}  ip {4}  rssi {5}" -f $d, $(if ($i.name) { $i.name } else { '(no name)' }), $i.role, $i.build, $i.ip, $i.rssi, $(if ($i.version) { $i.version } else { '-' }) }
  else { "{0,-16} not reachable" -f $d }
}

if ($List) { foreach ($d in $Displays) { Show $d (Get-Info $d) }; exit 0 }
if (-not $Bin -or -not (Test-Path $Bin)) { Write-Host "Firmware file not found: '$Bin'"; exit 1 }
$pw = (Get-Content $PasswordFile -Raw).Trim()
$ok = 0; $fail = @()
foreach ($d in $Displays) {
  $before = Get-Info $d
  Write-Host (Show $d $before)
  if (-not $before) { $fail += $d; continue }
  Write-Host "  uploading $([IO.Path]::GetFileName($Bin)) ($([Math]::Round((Get-Item $Bin).Length / 1KB)) KB) ..."
  # HTTPUpdateServer needs the Origin header (CSRF check); a wrong password gives 401
  $code = & curl.exe -s -o NUL -w "%{http_code}" -H "Expect:" -H "Origin: http://$d" -u "fairseas:$pw" -F "firmware=@$Bin" "http://$d/update"
  if ($code -ne "200") { Write-Host "  upload failed (HTTP $code)"; $fail += $d; continue }
  Write-Host "  uploaded, waiting for the restart ..."
  $after = $null
  for ($i = 0; $i -lt 24 -and -not $after; $i++) { Start-Sleep 5; $a = Get-Info $d; if ($a -and $a.uptime_s -lt 120) { $after = $a } }
  if ($after) { Write-Host (Show $d $after); $ok++ } else { Write-Host "  no answer after the restart"; $fail += $d }
}
$pw = $null
"{0} of {1} updated{2}" -f $ok, $Displays.Count, $(if ($fail.Count) { "; check: " + ($fail -join ", ") } else { "" })
