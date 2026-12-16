<#
  FairSeas: give a display connected by USB the shared update password (from the OTA password file), so
  update-all.ps1 can update it over Wi-Fi. The password is read from the file and sent over the cable only;
  it is never printed. The display must already run firmware with the "otapw:" USB command (2 Dec 2026 or later).

  Usage:
    .\set-ota-password.ps1                 # first USB serial port found
    .\set-ota-password.ps1 -Port COM10
#>
param(
  [string]$Port = "",
  [string]$PasswordFile = "$HOME\Documents\fairseas-ota-password.txt"
)
if (-not $Port) {
  $dev = Get-CimInstance Win32_PnPEntity | Where-Object { $_.Name -match '\(COM\d+\)' -and $_.DeviceID -like 'USB*' } | Select-Object -First 1
  if (-not $dev) { Write-Host "No USB serial port found"; exit 1 }
  $Port = $dev.Name -replace '.*\((COM\d+)\).*', '$1'
}
$pw = (Get-Content $PasswordFile -Raw).Trim()
if ($pw.Length -lt 8 -or $pw.Length -gt 64) { Write-Host "Password in the file must be 8-64 characters"; exit 1 }
$sp = New-Object System.IO.Ports.SerialPort $Port, 115200
$sp.DtrEnable = $false; $sp.RtsEnable = $false   # don't reset the display when the port opens
$sp.NewLine = "`n"; $sp.ReadTimeout = 500
$sp.Open()
Start-Sleep -Milliseconds 300; $null = $sp.ReadExisting()
$sp.WriteLine("otapw:$pw"); $pw = $null
$reply = ""; $end = (Get-Date).AddSeconds(5)
while ((Get-Date) -lt $end -and $reply -notmatch 'OTA password (set|not set)[^\r\n]*') { $reply += $sp.ReadExisting(); Start-Sleep -Milliseconds 100 }
$sp.Close()
if ($reply -match 'OTA password set') { Write-Host "$Port : OTA password set; the display restarts" }
elseif ($reply -match '(OTA password not set[^\r\n]*)') { Write-Host "$Port : $($Matches[1])"; exit 1 }
else { Write-Host "$Port : no answer (firmware too old, or the display is still starting)"; exit 1 }
