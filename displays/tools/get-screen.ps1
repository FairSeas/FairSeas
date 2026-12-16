<#
  FairSeas screen capture - fetches the display's picture in the compressed format (/screen?z=1) and saves a PNG.
  Basic-auth login is the OTA login; the password is read from the OTA password file and never printed.

  Usage:
    .\get-screen.ps1                                  # current screen -> .\fairseas-screen.png
    .\get-screen.ps1 -Page 2 -Out C:\temp\shot.png    # show screen 2 first (1..11), then capture
    .\get-screen.ps1 -Extra "hdg=1"                   # extra query options (hdg=1, reefpop=1)
#>
param(
  [string]$Display = "192.168.1.102",
  [int]$Page = 0,
  [string]$Extra = "",
  [string]$Out = ".\fairseas-screen.png",
  [string]$PasswordFile = "$HOME\Documents\fairseas-ota-password.txt"
)
. "$PSScriptRoot\fairseas-rle.ps1"
$pw = (Get-Content $PasswordFile -Raw).Trim()
$auth = "Basic " + [Convert]::ToBase64String([Text.Encoding]::ASCII.GetBytes("fairseas:$pw")); $pw = $null
$q = "z=1"; if ($Page -gt 0) { $q += "&page=$Page" }; if ($Extra) { $q += "&$Extra" }
$sw = [Diagnostics.Stopwatch]::StartNew()
$wc = New-Object System.Net.WebClient; $wc.Headers.Add("Authorization", $auth)
$data = $wc.DownloadData("http://$Display/screen?$q"); $wc.Dispose()
$tNet = $sw.ElapsedMilliseconds
$bmp = [FairSeasRle]::Decode($data)
$full = [IO.Path]::GetFullPath($Out)
$bmp.Save($full, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
"{0}: {1:N0} bytes ({2}% of the 460,800-byte BMP), download {3} ms, total {4} ms" -f $full, $data.Length, [Math]::Round($data.Length * 100 / 460800), $tNet, $sw.ElapsedMilliseconds
