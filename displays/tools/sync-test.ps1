<#
  FairSeas display sync test - pretends to be another display on UDP 1458.

    .\sync-test.ps1 -Listen 60                          # print the displays' sync messages for 60 s
    .\sync-test.ps1 -Ask                                 # ask all displays for their state ($PFSRQ), print answers
    .\sync-test.ps1 -Sail 2 -Reef 1 -Mute 0 -Alarm 1 -Shallow 3.2   # send a state as if changed on another display
    .\sync-test.ps1 -Units "0,0,0,0,0,0,0,0" -Listen 3   # units: locked, temp C/F, wind kts/km/h/mph/m/s, rain mm/in,
                                                         # visibility km/nm/mi, depth m/ft, speed kts/mph/km/h/m/s, position format
#>
param([int]$Listen = 0, [switch]$Ask, [int]$Sail = -1, [int]$Reef = 1, [int]$Mute = 0, [int]$Alarm = 1, [double]$Shallow = 3.0, [string]$Units = "",
      [string]$Broadcast = "192.168.1.255", [int]$Port = 1458)
$udp = New-Object System.Net.Sockets.UdpClient
$udp.Client.SetSocketOption([System.Net.Sockets.SocketOptionLevel]::Socket, [System.Net.Sockets.SocketOptionName]::ReuseAddress, $true)
$udp.Client.Bind((New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, $Port)))
$udp.EnableBroadcast = $true
function Send([string]$body) {
  $cs = 0; foreach ($ch in $body.ToCharArray()) { $cs = $cs -bxor [int]$ch }
  $b = [Text.Encoding]::ASCII.GetBytes('$' + $body + '*' + $cs.ToString('X2') + "`r`n")
  [void]$udp.Send($b, $b.Length, $Broadcast, $Port); Write-Host "sent: `$$body"
}
if ($Ask) { Send "PFSRQ,PCTEST"; if (-not $Listen) { $Listen = 5 } }
if ($Sail -ge 0) { Send ("PFSSY,PCTEST,{0},{1},{2},{3},{4},{5}" -f (Get-Random -Maximum 99999), $Sail, $Reef, $Mute, $Alarm, [int][Math]::Round($Shallow * 100)) }
if ($Units) { Send ("PFSUN,PCTEST,{0},{1}" -f (Get-Random -Maximum 99999), $Units) }
$t0 = Get-Date
while (((Get-Date) - $t0).TotalSeconds -lt $Listen) {
  while ($udp.Available -gt 0) {
    $ep = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, 0)
    $line = [Text.Encoding]::ASCII.GetString($udp.Receive([ref]$ep)).Trim()
    if ($line -notmatch 'PCTEST') { Write-Host ("{0:HH:mm:ss} {1}: {2}" -f (Get-Date), $ep.Address, $line) }
  }
  Start-Sleep -Milliseconds 100
}
$udp.Close()
