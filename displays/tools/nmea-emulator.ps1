<#
  FairSeas NMEA 0183 emulator - pretends to be the Yacht Devices YDWG-02 gateway.

  Simulates a sail (upwind, tacking every few minutes) and sends NMEA 0183 sentences over UDP,
  the same way the YDWG does once a server is set to "UDP, NMEA 0183":
    $IIMWV  apparent wind (R) and true wind (T)      $IIVHW  heading + speed through water
    $GPRMC  position, SOG, COG                        $IIDPT  depth below transducer + keel offset
    $IIMTW  water temperature                         $IIHDG  magnetic heading + variation

  Simulated autopilot (for the display's AUTO screen):
    listens on UDP 1457 for $PFSAC,<cmd>,<seq> from the display; cmd = AUTO (heading), WIND (wind vane), STBY,
    +1, -1, +10, -10 (+ = turn to starboard), TACKP, TACKS
    sends $PFSAP,<A|W|S>,<locked heading, or locked apparent wind angle in W>,<last seq> every second and after each command.
    AUTO: steers to the locked heading (max 4 deg/s); a tack is an Auto Turn of 90 deg (Raymarine default).
    WIND: steers to keep the apparent wind angle; a tack mirrors the angle to the other side.
    In standby the boat sails its own script (close-hauled, tacking every 4 minutes).

  Usage (from PowerShell):
    .\nmea-emulator.ps1                         # send to the display at 192.168.1.102, UDP port 1456
    .\nmea-emulator.ps1 -Target 192.168.1.50    # another display
    .\nmea-emulator.ps1 -Broadcast              # broadcast to every display on the network (like the YDWG)
    .\nmea-emulator.ps1 -Seconds 600            # stop after 10 minutes (default: run until Ctrl+C)
    .\nmea-emulator.ps1 -SignalK                # through Signal K: instruments to the Pi (boatpi, UDP 10110), the
                                                #   display reads them from Signal K; the pilot state goes to Signal K too
                                                #   (UDP 10111, steering.autopilot.*), its replies still to the display
    .\nmea-emulator.ps1 -SignalK -PilotTo 192.168.1.50   # ... pilot replies to another display
    .\nmea-emulator.ps1 -WindBoost 8            # stronger wind, to test the reefing alarm
    .\nmea-emulator.ps1 -Anchor                 # at anchor: chain paid out over the first minute (drop the anchor
                                                #   on the display then), then swinging on 30 m of rode
    .\nmea-emulator.ps1 -Anchor -Drag 20        # ... and from 2 minutes on the anchor drags 20 m a minute
                                                #   (-Rode 25 / -DragAfter 300 to change the defaults)
    .\nmea-emulator.ps1 -Anchor -Shift 90       # ... and from 2 minutes on the wind veers 90 deg over 2 minutes
                                                #   (-ShiftAt 300 / -ShiftSecs 60 to change; -Shift -90 backs it)
    .\nmea-emulator.ps1 -Anchor -ChainOut -WindDir 340 -Shift 90 -ShiftAt 30
                                                # continue a run: chain already out, wind from 340, veering 90 more
#>
param(
  [string]$Target = "192.168.1.102",
  [int]$Port = 1456,
  [switch]$Broadcast,
  [switch]$SignalK,        # send the instrument sentences to Signal K on the Pi instead of to the display
  [string]$SignalKHost = "192.168.1.161",
  [int]$SignalKPort = 10110,
  [string]$PilotTo = "",   # where the simulated pilot's $PFSAP replies go (default: the display; with -SignalK: -Target)
  [int]$Seconds = 0,
  [double]$WindBoost = 0,  # extra knots of true wind, e.g. 8 to make the reefing alarm go off (AWS ~25-30 upwind)
  [switch]$Anchor,         # at anchor instead of sailing (ANCHOR screen)
  [double]$Rode = 30,      # metres from the anchor to the GPS once the chain is out
  [double]$Drag = 0,       # anchor drags downwind this many metres per minute ...
  [int]$DragAfter = 120,   # ... from this many seconds on
  [double]$Shift = 0,      # wind shift in degrees (+ = veers clockwise), e.g. 90 for a front coming through ...
  [int]$ShiftAt = 120,     # ... starting this many seconds in ...
  [int]$ShiftSecs = 120,   # ... and taking this long
  [double]$WindDir = 250,  # mean true wind direction at the start
  [switch]$ChainOut,       # at anchor with the chain already out (no pay-out minute), e.g. to continue a run
  [double]$DragN = 0,      # continue a run: the anchor already dragged this far north ...
  [double]$DragE = 0       # ... and east (metres; the status line prints both)
)

$udp = New-Object System.Net.Sockets.UdpClient
$udp.EnableBroadcast = $true
$dest = if ($Broadcast) { "255.255.255.255" } else { $Target }
$pilotDest = if ($PilotTo) { $PilotTo } else { $dest }   # the pilot talks to the display directly, also with -SignalK
$pilotDestPort = $Port
if ($SignalK) { $dest = $SignalKHost; $Port = $SignalKPort }
$inv = [Globalization.CultureInfo]::InvariantCulture

function Send-Nmea([string]$body, [string]$to = $dest, [int]$port = $Port) {
  $cs = 0; foreach ($ch in $body.ToCharArray()) { $cs = $cs -bxor [int]$ch }
  $line = '$' + $body + '*' + $cs.ToString('X2') + "`r`n"
  $bytes = [Text.Encoding]::ASCII.GetBytes($line)
  [void]$udp.Send($bytes, $bytes.Length, $to, $port)
}
function F([double]$v, [int]$d) { $v.ToString("F$d", $inv) }
function Wrap360([double]$a) { $a = $a % 360; if ($a -lt 0) { $a += 360 }; $a }
function Wrap180([double]$a) { $a = Wrap360 $a; if ($a -gt 180) { $a -= 360 }; $a }
$rad = [Math]::PI / 180

# position: open water, example only; magnetic variation 4.5 E
$lat = 56.20; $lon = 11.60; $var = 4.5
$stw = 5.5; $rnd = New-Object Random
$aLat = $lat; $aLon = $lon   # anchor mode: where the anchor was dropped
$dragged = [Math]::Sqrt($DragN * $DragN + $DragE * $DragE)   # metres dragged so far ($DragN / $DragE: the anchor's offset, kept as it drags)
if ($Anchor) { $stw = 0 }
$t0 = Get-Date; $n = 0

# simulated autopilot
$pilotPort = 1457
$autoTurn = 90   # Raymarine Auto Turn angle (default 90, set on the pilot)
$cmdUdp = New-Object System.Net.Sockets.UdpClient($pilotPort)
$apMode = 'S'; $apLock = 0.0; $apLockW = 0.0; $apSeq = 0; $hdgT = $null; $awa = 0.0   # mode S standby / A heading / W wind vane
function Send-Pilot {
  Send-Nmea ("PFSAP,{0},{1},{2}" -f $script:apMode, $(if ($script:apMode -eq 'W') { F $script:apLockW 0 } else { F $script:apLock 0 }), $script:apSeq) $pilotDest $pilotDestPort
  if ($SignalK) { Send-PilotSignalK }
}
# With -SignalK the pilot state also goes into Signal K, on the paths a real Raymarine pilot gets there (signalk-autopilot
# plugin): steering.autopilot.state standby/auto/wind, target.headingMagnetic / target.windAngleApparent in radians.
# Sent as a Signal K delta by UDP to the Pi's "Signal K over UDP" input (port 10111). $PFSAP still goes to the display:
# it acknowledges commands and tells the display where to send them.
$skPilotPort = 10111
function Send-PilotSignalK {
  $vals = @()
  if ($script:apMode -eq 'A') { $vals += '{"path":"steering.autopilot.target.headingMagnetic","value":' + (F ((Wrap360 ($script:apLock - $var)) * $rad) 5) + '}' }
  if ($script:apMode -eq 'W') { $vals += '{"path":"steering.autopilot.target.windAngleApparent","value":' + (F ($script:apLockW * $rad) 5) + '}' }
  $vals += '{"path":"steering.autopilot.state","value":"' + @{S = 'standby'; A = 'auto'; W = 'wind'}[$script:apMode] + '"}'
  $json = '{"updates":[{"source":{"label":"emulator-pilot"},"values":[' + ($vals -join ',') + ']}]}'
  $bytes = [Text.Encoding]::ASCII.GetBytes($json)
  [void]$udp.Send($bytes, $bytes.Length, $SignalKHost, $skPilotPort)
}
function Read-PilotCommands {
  $any = $false
  while ($cmdUdp.Available -gt 0) {
    $ep = New-Object System.Net.IPEndPoint([System.Net.IPAddress]::Any, 0)
    $line = [Text.Encoding]::ASCII.GetString($cmdUdp.Receive([ref]$ep)).Trim()
    if ($line -notmatch '^\$PFSAC,([^,*]+),(\d+)\*([0-9A-F]{2})$') { Write-Host "pilot: ignored '$line'"; continue }
    $body = $line.Substring(1, $line.IndexOf('*') - 1); $cs = 0; foreach ($ch in $body.ToCharArray()) { $cs = $cs -bxor [int]$ch }
    if ($cs.ToString('X2') -ne $Matches[3]) { Write-Host "pilot: bad checksum '$line'"; continue }
    $cmd = $Matches[1]; $script:apSeq = [int]$Matches[2]
    $on = $script:apMode -ne 'S'
    switch ($cmd) {
      'AUTO'  { $script:apMode = 'A'; $script:apLock = [Math]::Round((Wrap360 $script:hdgT)) }   # heading hold: lock the current heading
      'WIND'  { $script:apMode = 'W'; $script:apLockW = [Math]::Round($script:awa) }             # wind vane: lock the current apparent wind angle
      'STBY'  { $script:apMode = 'S' }
      # HDG: Raymarine "Auto Turn" (default 90 deg) in the chosen direction. WIND: mirror the locked wind angle (turns through the wind).
      'TACKP' { if ($script:apMode -eq 'A') { $script:apLock = Wrap360 ($script:apLock - $autoTurn) } elseif ($script:apMode -eq 'W') { $script:apLockW = -$script:apLockW } }
      'TACKS' { if ($script:apMode -eq 'A') { $script:apLock = Wrap360 ($script:apLock + $autoTurn) } elseif ($script:apMode -eq 'W') { $script:apLockW = -$script:apLockW } }
      default { if ($on -and $cmd -match '^[+-]\d+$') {   # + = turn to starboard
          if ($script:apMode -eq 'A') { $script:apLock = Wrap360 ($script:apLock + [int]$cmd) } else { $script:apLockW = Wrap180 ($script:apLockW - [int]$cmd) } } }
    }
    Write-Host ("pilot: {0} from {1} -> {2}, locked {3:F0}" -f $cmd, $ep.Address, @{S = 'STANDBY'; A = 'AUTO HDG'; W = 'AUTO WIND'}[$script:apMode], $(if ($script:apMode -eq 'W') { $script:apLockW } else { $script:apLock }))
    $any = $true
  }
  if ($any) { Send-Pilot }
}

Write-Host "Sending NMEA 0183 to ${dest}:$Port$(if ($SignalK) { ' (Signal K)' }), simulated autopilot on UDP $pilotPort, replies to ${pilotDest}:$pilotDestPort  (Ctrl+C to stop)"
while ($true) {
  $t = ((Get-Date) - $t0).TotalSeconds
  if ($Seconds -gt 0 -and $t -ge $Seconds) { break }

  # true wind: veers slowly, with gusts
  $twd = $WindDir + 15 * [Math]::Sin($t / 300)
  if ($Shift -ne 0 -and $t -ge $ShiftAt) { $twd += $Shift * [Math]::Min(1, ($t - $ShiftAt) / [Math]::Max(1, $ShiftSecs)) }   # wind shift
  $tws = [Math]::Max(2, 12 + $WindBoost + 3 * [Math]::Sin($t / 47) + ($rnd.NextDouble() - 0.5) * 2.5)

  if ($Anchor) {
    # at anchor: bow to the wind, swinging +-25 deg about every 90 s; the chain goes out over the first minute
    $swing = 25 * [Math]::Sin($t / 14) + ($rnd.NextDouble() - 0.5) * 2
    $hdgT = Wrap360 ($twd + $swing)                        # the bow points (roughly) at the anchor
    $rodeNow = if ($ChainOut) { $Rode } else { $Rode * [Math]::Min(1, $t / 60) }
    $down = Wrap360 ($twd + 180)                           # downwind: where the boat and a dragging anchor go
    if ($Drag -gt 0 -and $t -ge $DragAfter) {              # the anchor ploughs a fixed track: each second a step downwind
      $dragged += $Drag / 60; $dragN += $Drag / 60 * [Math]::Cos($down * $rad); $dragE += $Drag / 60 * [Math]::Sin($down * $rad) }   # one loop is ~1 s
    $mN = $dragN + $rodeNow * [Math]::Cos(($hdgT + 180) * $rad)
    $mE = $dragE + $rodeNow * [Math]::Sin(($hdgT + 180) * $rad)
    $nLat = $aLat + $mN / 110540; $nLon = $aLon + $mE / (111320 * [Math]::Cos($aLat * $rad))
    $dN = ($nLat - $lat) * 110540; $dE = ($nLon - $lon) * 111320 * [Math]::Cos($lat * $rad)
    $sog = [Math]::Sqrt($dN * $dN + $dE * $dE) * 1.943844; $cog = Wrap360 ([Math]::Atan2($dE, $dN) / $rad)   # m/s -> kts
    $lat = $nLat; $lon = $nLon
    $twa = Wrap180 ($twd - $hdgT); $stw = 0
    $aws = $tws; $awa = $twa
    $depth = 6.2 + 0.4 * [Math]::Sin($t / 600) + ($rnd.NextDouble() - 0.5) * 0.1
    $keel = 1.8
  } else {
  # boat: close-hauled at ~42 deg true, tacking every 4 minutes, wandering a little
  $tack = if ([Math]::Floor($t / 240) % 2 -eq 0) { 1 } else { -1 }   # 1 = wind on starboard
  $scriptHdg = Wrap360 ($twd - $tack * (42 + 3 * [Math]::Sin($t / 13)))
  if ($apMode -ne 'S') {   # pilot steers, at most 4 deg per second, with a little yaw
    $err = if ($apMode -eq 'A') { Wrap180 ($apLock - $hdgT) } else { Wrap180 ($awa - $apLockW) }   # wind vane: turn until AWA = locked
    $hdgT = Wrap360 ($hdgT + [Math]::Max(-4, [Math]::Min(4, $err)) + ($rnd.NextDouble() - 0.5) * 0.8)
  } else { $hdgT = $scriptHdg }
  $twa = Wrap180 ($twd - $hdgT)

  # speed follows the wind (a very small "polar"), smoothed; slower right after a tack
  $target = [Math]::Min(7.4, 2.0 + 0.36 * $tws)
  if ([Math]::Abs($twa) -lt 30) { $target *= 0.3 }                  # head to wind: sails flap, boat slows
  elseif ($apMode -eq 'S' -and ($t % 240) -lt 20) { $target *= 0.6 }
  $stw += ($target - $stw) * 0.15

  # ground: 0.4 kn current from the north-east
  $cur = 0.4; $curDir = 225
  $vx = $stw * [Math]::Sin($hdgT * $rad) + $cur * [Math]::Sin($curDir * $rad)
  $vy = $stw * [Math]::Cos($hdgT * $rad) + $cur * [Math]::Cos($curDir * $rad)
  $sog = [Math]::Sqrt($vx * $vx + $vy * $vy); $cog = Wrap360 ([Math]::Atan2($vx, $vy) / $rad)
  # move the boat (one loop is ~1 s; knots = nm/h, 1 nm = 1 minute of latitude)
  $lat += $vy / 3600 / 60; $lon += $vx / 3600 / 60 / [Math]::Cos($lat * $rad)

  # apparent wind from true wind + boat speed
  $ax = $tws * [Math]::Cos($twa * $rad) + $stw; $ay = $tws * [Math]::Sin($twa * $rad)
  $aws = [Math]::Sqrt($ax * $ax + $ay * $ay); $awa = [Math]::Atan2($ay, $ax) / $rad

  # depth: rolling seabed 3.5..12.5 m, with a shallow patch (2.6 m) for half a minute every 10 minutes
  $depth = 8 + 4.5 * [Math]::Sin($t / 180) + ($rnd.NextDouble() - 0.5) * 0.2
  if (($t % 600) -ge 290 -and ($t % 600) -lt 320) { $depth = 2.6 + ($rnd.NextDouble() - 0.5) * 0.1 }
  $keel = 1.8   # transducer-to-keel offset (DPT sends it negative)
  }

  $utc = (Get-Date).ToUniversalTime()
  $latS = "{0:00}{1}" -f [Math]::Floor($lat), (($lat - [Math]::Floor($lat)) * 60).ToString("00.0000", $inv)   # ddmm.mmmm
  $lonS = "{0:000}{1}" -f [Math]::Floor($lon), (($lon - [Math]::Floor($lon)) * 60).ToString("00.0000", $inv)  # dddmm.mmmm

  Send-Pilot   # first: the display's UDP receive queue holds only ~7 packets per burst, the tail of a burst can be dropped
  Send-Nmea ("IIMWV,{0},R,{1},N,A" -f (F (Wrap360 $awa) 1), (F $aws 1))
  Send-Nmea ("IIMWV,{0},T,{1},N,A" -f (F (Wrap360 $twa) 1), (F $tws 1))
  Send-Nmea ("IIVHW,{0},T,{1},M,{2},N,{3},K" -f (F $hdgT 1), (F (Wrap360 ($hdgT - $var)) 1), (F $stw 2), (F ($stw * 1.852) 2))
  Send-Nmea ("GPRMC,{0},A,{1},N,{2},E,{3},{4},{5},{6},E,A" -f $utc.ToString("HHmmss.00", $inv), $latS, $lonS, (F $sog 2), (F $cog 1), $utc.ToString("ddMMyy", $inv), (F $var 1))
  Send-Nmea ("IIDPT,{0},{1}," -f (F ($depth + $keel) 2), (F (-$keel) 2))
  Send-Nmea "IIMTW,8.4,C"
  Send-Nmea ("IIHDG,{0},,,{1},E" -f (F (Wrap360 ($hdgT - $var)) 1), (F $var 1))

  $n++
  if ($n % 10 -eq 1 -and $Anchor) {
    $fN = ($lat - $aLat) * 110540; $fE = ($lon - $aLon) * 111320 * [Math]::Cos($aLat * $rad)
    Write-Host ("{0,5:F0}s  at anchor: {1,5:F1} m from where it was dropped, dragged {2,5:F1} m (N {6:F1} E {7:F1})  HDG {3,5:F0}  TWS {4,5:F1}  depth {5,4:F1} m" -f $t, [Math]::Sqrt($fN * $fN + $fE * $fE), $dragged, $hdgT, $tws, $depth, $DragN, $DragE)
  } elseif ($n % 10 -eq 1) {
    Write-Host ("{0,5:F0}s  AWA {1,6:F1}  AWS {2,5:F1}  TWA {3,6:F1}  TWS {4,5:F1}  STW {5,4:F1}  SOG {6,4:F1}  depth {7,5:F1} m  HDG {8,5:F0}  pilot {9}" -f $t, $awa, $aws, $twa, $tws, $stw, $sog, $depth, $hdgT, $(if ($apMode -eq 'A') { "HDG $([Math]::Round($apLock))" } elseif ($apMode -eq 'W') { "WIND $([Math]::Round($apLockW))" } else { 'STBY' }))
  }
  for ($i = 0; $i -lt 10; $i++) { Read-PilotCommands; Start-Sleep -Milliseconds 100 }   # commands answered within ~0.1 s
}
$udp.Close(); $cmdUdp.Close()
