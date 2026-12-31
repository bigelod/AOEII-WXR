# AOEII-WXR - unattended PC test runner (synthetic XrAPI stream + game launch).
#
# What it automates (no headset or relay needed):
#   - freshness-checks the deployed d3d9.dll against build\out\d3d9.dll
#   - launches one or both titles on the PC test copy via WMI
#   - drives the menu -> skirmish click script and waits for mode: TABLE
#   - sends a synthetic XrApi 0.5 pose/button stream (tools\pc_test\xr_synth.cs)
#   - exercises and log-asserts the pointer press state machine, bit-exact
#     InputAPI wire messages, border clamping, one-hand lock, stick click and
#     outbound MODE_VR packets
#   - optionally exercises the menu posted-message channel (Scenario menu)
#   - restores temporary markers/table config and display mode; stops the game
#   - writes a pass/fail report and copies the mod log into -OutDir
#
# It is a stand-in for the runtime packet source, not a replacement for the
# device or the relay: it cannot verify comfort, sync-pixel rendering, or real
# hand/head tracking. It does NOT launch the relay (stop VD2XrAPI05 first; both
# want port 7872), and it refuses to run while the relay is running.
#
# Examples:
#   powershell -ExecutionPolicy Bypass -File tools\pc_test\pc_test.ps1 `
#       -GameDir "D:\path\to\Age of Empires II" -Title x1 -Scenario pointer
#   ... -Title both -Scenario menu
#   ... -Title x1 -Scenario pointer -TableYaw 35 -TableScale 1.15 -TableX 0.1 -TableZ -0.05
#
# -GameDir is the PC test copy root (contains age2_x1\). It is never committed.

param(
  [Parameter(Mandatory = $true)][string]$GameDir,
  [ValidateSet('x1', 'aok', 'both')][string]$Title = 'x1',
  [ValidateSet('pointer', 'menu')][string]$Scenario = 'pointer',
  [int]$WaitSeconds = 90,
  [string]$OutDir = (Join-Path $env:TEMP 'aoe2wxr_pc_test'),
  [switch]$Force,
  [switch]$SkipRelaySelftest,
  [string]$TableYaw = '',
  [string]$TableScale = '',
  [string]$TableX = '',
  [string]$TableZ = ''
)

$ErrorActionPreference = 'Stop'
$repo = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$builtDll = Join-Path $repo 'build\out\d3d9.dll'
$clicksTemplate = Join-Path $repo 'tools\census_clicks.template.txt'
$xrSynthSrc = Join-Path $PSScriptRoot 'xr_synth.cs'

if (-not (Test-Path $GameDir)) { Write-Error "GameDir not found: $GameDir"; exit 2 }
if (-not (Test-Path $builtDll)) { Write-Error "build first: $builtDll missing"; exit 2 }
if (-not (Test-Path $xrSynthSrc)) { Write-Error "missing $xrSynthSrc"; exit 2 }
if (-not ('XrSynth' -as [type])) { Add-Type -Path $xrSynthSrc }
if (-not (Test-Path $OutDir)) { New-Item -ItemType Directory -Path $OutDir -Force | Out-Null }

$builtHash = (Get-FileHash $builtDll -Algorithm SHA256).Hash
$targets = @(
  @{ key = 'x1';  name = 'The Conquerors'; exeRel = 'age2_x1\age2_x1.exe'; logRel = 'age2_x1\aoe2wxr_x1.log'; proc = 'age2_x1' },
  @{ key = 'aok'; name = 'Age of Kings';   exeRel = 'empires2.exe';        logRel = 'aoe2wxr.log';         proc = 'empires2' }
)
if ($Title -ne 'both') { $targets = @($targets | Where-Object { $_.key -eq $Title }) }

$script:results = New-Object System.Collections.ArrayList
$script:currentTitle = ''
$script:logPath = ''
$script:logPos = 0
$script:scenario = $Scenario
$script:imagePath = ''

function Add-Result([string]$test, [bool]$pass, [string]$detail) {
  $r = [pscustomobject]@{ Title = $script:currentTitle; Test = $test; Pass = $pass; Detail = $detail }
  [void]$script:results.Add($r)
  $col = if ($pass) { 'Green' } else { 'Red' }
  Write-Host ("  [{0}] {1} - {2}" -f $(if ($pass) { 'PASS' } else { 'FAIL' }), $test, $detail) -ForegroundColor $col
}

function Read-SharedText([string]$path) {
  if (-not (Test-Path -LiteralPath $path)) { return '' }
  try {
    $fs = [System.IO.File]::Open($path, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]::ReadWrite)
    try {
      $sr = New-Object System.IO.StreamReader($fs, [System.Text.Encoding]::ASCII)
      $t = $sr.ReadToEnd()
      $sr.Close()
      return $t
    } finally { $fs.Close() }
  } catch { return '' }
}

function Wait-LogMatch([string]$pattern, [int]$from, [int]$timeoutMs) {
  $deadline = [DateTime]::UtcNow.AddMilliseconds($timeoutMs)
  while ([DateTime]::UtcNow -lt $deadline) {
    $t = Read-SharedText $script:logPath
    if ($t.Length -gt $from) {
      $sub = $t.Substring($from)
      $m = [regex]::Match($sub, $pattern)
      if ($m.Success) {
        return [pscustomobject]@{ Match = $m; Start = $from + $m.Index; End = $from + $m.Index + $m.Length }
      }
    }
    Start-Sleep -Milliseconds 80
  }
  return $null
}

function Expect-Log([string]$pattern, [string]$what, [int]$timeoutMs = 3500) {
  $r = Wait-LogMatch $pattern $script:logPos $timeoutMs
  if ($r) {
    $script:logPos = $r.End
    Add-Result $what $true $r.Match.Value.Trim()
    return $r.Match
  }
  Add-Result $what $false "timeout ${timeoutMs}ms waiting for /$pattern/"
  $t = Read-SharedText $script:logPath
  $script:logPos = $t.Length
  return $null
}

function Test-LogContains([string]$pattern, [string]$what) {
  $t = Read-SharedText $script:logPath
  $m = [regex]::Match($t, $pattern)
  if ($m.Success) { Add-Result $what $true $m.Value.Trim() }
  else { Add-Result $what $false "missing /$pattern/" }
}

function Wait-HitPixel([int]$px, [int]$py, [int]$tol = 2, [int]$timeoutMs = 3000, [int]$hand = 1) {
  $deadline = [DateTime]::UtcNow.AddMilliseconds($timeoutMs)
  while ([DateTime]::UtcNow -lt $deadline) {
    $t = Read-SharedText $script:logPath
    if ($t.Length -gt $script:logPos) {
      $sub = $t.Substring($script:logPos)
      $ms = [regex]::Matches($sub, 'pointer: hit hand=(\d+) pixel=\((\d+),(\d+)\)')
      foreach ($m in $ms) {
        $gh = [int]$m.Groups[1].Value
        $gx = [int]$m.Groups[2].Value
        $gy = [int]$m.Groups[3].Value
        if ($gh -eq $hand -and [Math]::Abs($gx - $px) -le $tol -and [Math]::Abs($gy - $py) -le $tol) {
          $script:logPos += $m.Index + $m.Length
          return $m
        }
      }
      # If a wrong hit appeared, advance past it so a later right hit is seen.
      if ($ms.Count -gt 0) {
        $last = $ms[$ms.Count - 1]
        $script:logPos += $last.Index + $last.Length
      }
    }
    Start-Sleep -Milliseconds 80
  }
  return $null
}

function Get-TableConfig([string]$exeDir) {
  $cfg = @{
    eye_height = 1.50; table_y = 0.75; table_w = 1.60; table_d = 1.20
    table_near = 0.55; fov_y = 90.0; table_x = 0.0; table_z = 0.0
    table_yaw = 0.0; table_scale = 1.0
  }
  $p = Join-Path $exeDir 'aoe2wxr_table.txt'
  if (Test-Path -LiteralPath $p) {
    foreach ($line in (Get-Content -LiteralPath $p)) {
      $l = $line -replace '#.*$', ''
      if ($l -match '^\s*([A-Za-z0-9_]+)\s*=\s*(-?[0-9.]+)\s*$') {
        $k = $Matches[1].Trim()
        $v = 0.0
        if ([double]::TryParse($Matches[2], [System.Globalization.NumberStyles]::Float, [System.Globalization.CultureInfo]::InvariantCulture, [ref]$v)) {
          $cfg[$k] = $v
        }
      }
    }
  }
  return $cfg
}

function Write-TableConfig([string]$exeDir, [hashtable]$cfg) {
  $p = Join-Path $exeDir 'aoe2wxr_table.txt'
  $lines = @(
    '# AOEII-WXR table geometry - temporary for pc_test.ps1 (restored after run)',
    ("eye_height={0}" -f $cfg.eye_height),
    ("table_y={0}" -f $cfg.table_y),
    ("table_w={0}" -f $cfg.table_w),
    ("table_d={0}" -f $cfg.table_d),
    ("table_near={0}" -f $cfg.table_near),
    ("fov_y={0}" -f $cfg.fov_y),
    ("table_x={0}" -f $cfg.table_x),
    ("table_z={0}" -f $cfg.table_z),
    ("table_yaw={0}" -f $cfg.table_yaw),
    ("table_scale={0}" -f $cfg.table_scale)
  )
  Set-Content -LiteralPath $p -Value $lines -Encoding ASCII
}

function Backup-File([string]$path, [string]$backupDir, [string]$tag, [System.Collections.ArrayList]$state) {
  $entry = [pscustomobject]@{ Path = $path; Backup = (Join-Path $backupDir $tag); Existed = $false }
  if (Test-Path -LiteralPath $path) {
    Copy-Item -LiteralPath $path -Destination $entry.Backup -Force
    $entry.Existed = $true
  }
  [void]$state.Add($entry)
}

function Restore-Files([System.Collections.ArrayList]$state) {
  foreach ($e in $state) {
    if ($e.Existed) { Copy-Item -LiteralPath $e.Backup -Destination $e.Path -Force -ErrorAction SilentlyContinue }
    else { Remove-Item -LiteralPath $e.Path -Force -ErrorAction SilentlyContinue }
  }
}

function Start-GameWmi([string]$exe, [string]$exeDir) {
  $r = Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{
    CommandLine = "`"$exe`""; CurrentDirectory = $exeDir
  }
  if ($r.ReturnValue -ne 0) { throw "WMI Create failed: $($r.ReturnValue)" }
  return [int]$r.ProcessId
}

function Stop-Game([string]$procName, [int]$gamePid) {
  try { if ($gamePid -gt 0) { Get-Process -Id $gamePid -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue } } catch {}
  try { Get-Process -Name $procName -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue } catch {}
}

function Wait-GameGone([string]$procName, [int]$gamePid, [int]$timeoutMs = 5000) {
  $deadline = [DateTime]::UtcNow.AddMilliseconds($timeoutMs)
  while ([DateTime]::UtcNow -lt $deadline) {
    $alive = $false
    if ($gamePid -gt 0) { $alive = [bool](Get-Process -Id $gamePid -ErrorAction SilentlyContinue) }
    if (-not $alive) { $alive = [bool](Get-Process -Name $procName -ErrorAction SilentlyContinue) }
    if (-not $alive) { return $true }
    Start-Sleep -Milliseconds 150
  }
  return $false
}

function Get-LogLines([string]$path) {
  return (Read-SharedText $path) -split "`r?`n"
}

function Set-Aim([int]$px, [int]$py, [int]$fw, [int]$fh) {
  $script:synth.AimRightAtPixel([single]$px, [single]$py, $fw, $fh)
  Start-Sleep -Milliseconds 120
}

function Ensure-AimHit([int]$px, [int]$py, [int]$fw, [int]$fh, [string]$what, [int]$hand = 1) {
  if ($hand -eq 1) {
    $script:synth.AimRightAtPixel([single]$px, [single]$py, $fw, $fh)
  } else {
    $script:synth.AimLeftAtPixel([single]$px, [single]$py, $fw, $fh)
  }
  Start-Sleep -Milliseconds 120
  $h = Wait-HitPixel $px $py 2 3000 $hand
  if ($h) { Add-Result "$what aim" $true "hit pixel=($($h.Groups[2].Value),$($h.Groups[3].Value)) expected=($px,$py) hand=$hand" }
  else { Add-Result "$what aim" $false "no hit pixel near ($px,$py) hand=$hand"; $script:logPos = (Read-SharedText $script:logPath).Length }
  return $h
}

function Read-LogSlice([int]$from, [int]$to) {
  $t = Read-SharedText $script:logPath
  if ($from -lt 0) { $from = 0 }
  if ($to -gt $t.Length) { $to = $t.Length }
  if ($to -le $from) { return '' }
  return $t.Substring($from, $to - $from)
}

function Invoke-MenuScenario([hashtable]$target, [string]$exeDir, [string]$exe, [string]$procName, [hashtable]$cfg, [int]$gamePid, [string]$logPath) {
  # No click script: stay at the title menu. The idle pump must present it, and
  # AeGameIdle() must be true, so a trigger press should use the POSTED channel.
  $script:logPos = 0
  $ready = Wait-LogMatch 'idle: first present while the game was idle' 0 ([Math]::Max(25, $WaitSeconds) * 1000)
  if (-not $ready) {
    Add-Result 'menu idle pump' $false 'no idle present within timeout'
    return
  }
  $script:logPos = $ready.End
  Add-Result 'menu idle pump' $true $ready.Match.Value.Trim()
  # Give the pump a moment to produce hits (verbose logs every 250 ms).
  $fw = 800; $fh = 600
  $px = [int]($fw * 0.5); $py = [int]($fh * 0.5)
  Ensure-AimHit $px $py $fw $fh 'menu pointer' | Out-Null
  Start-Sleep -Milliseconds 250
  $script:synth.ClearCaptures()
  $script:synth.SetButton(18, $true)
  $postedDown = Expect-Log 'pointer: LEFT down POSTED at \((\d+),(\d+)\)' 'menu posted button down' 3000
  $down = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\((\d+),(\d+)\) via POSTED' 'menu trigger down via POSTED' 3000
  Start-Sleep -Milliseconds 120
  $script:synth.SetButton(18, $false)
  Expect-Log 'pointer: LEFT up POSTED at \((\d+),(\d+)\)' 'menu posted button up' 3000 | Out-Null
  Expect-Log 'pointer: LEFT click released at press pixel \((\d+),(\d+)\) surface=GROUND' 'menu click released' 3000 | Out-Null
  $modes = $script:synth.GetModeMessages()
  $hasVr1 = [bool]($modes | Where-Object { $_ -match '^0 0 1 0 [0-9.]+ 90\.00$' })
  $hasVr0 = [bool]($modes | Where-Object { $_ -match '^0 0 0 0 [0-9.]+ 90\.00$' })
  Add-Result 'outbound MODE_VR=0 in menu' $hasVr0 ("messages=" + $modes.Count)
  Add-Result 'outbound MODE_VR stays 0 in menu' (-not $hasVr1) ("vr1=" + $hasVr1)
  $inputs = $script:synth.GetInputMessages()
  Add-Result 'menu did not use InputAPI' ($inputs.Count -eq 0) ("inputapi messages=" + $inputs.Count)
}

function Invoke-PointerScenario([hashtable]$target, [string]$exeDir, [string]$exe, [string]$procName, [hashtable]$cfg, [int]$gamePid, [string]$logPath) {
  $script:logPos = 0
  $mode = Wait-LogMatch 'mode: TABLE \((\d+)x(\d+)[^)]*\)' 0 ($WaitSeconds * 1000)
  if (-not $mode) {
    Add-Result 'enter TABLE mode' $false "timeout ${WaitSeconds}s waiting for mode: TABLE"
    return
  }
  $fw = [int]$mode.Match.Groups[1].Value
  $fh = [int]$mode.Match.Groups[2].Value
  $script:logPos = $mode.End
  Add-Result 'enter TABLE mode' $true ("mode: TABLE ${fw}x${fh}")

  Test-LogContains 'AOEII-WXR d3d9 built' 'build stamp line 1'
  Test-LogContains 'xr: listening on 127\.0\.0\.1:7872' 'XrApi client listening'
  Test-LogContains 'xr: first frame sent' 'first frame sent'
  Test-LogContains 'xr: first packet from' 'synthetic packet received'
  Test-LogContains 'table: (config loaded|no config)' 'table geometry loaded'
  Test-LogContains 'Direct3DCreate9' 'Direct3DCreate9'
  Test-LogContains 'Present: first frame' 'first Present'
  Test-LogContains 'composite: table up' 'table drawn'
  Test-LogContains 'camera: roll sign \+1 \(aoe2wxr_roll\.txt absent; default \+1 = head pose\)' 'table roll default +1 (head pose, not mirrored)'

  $wantYaw = [double]$cfg.table_yaw
  $wantScale = [double]$cfg.table_scale
  $tableLine = [regex]::Match((Read-SharedText $script:logPath), 'table: (config loaded|no config)[^\r\n]*')
  if ($tableLine.Success) {
    if ($tableLine.Value -match 'no config') {
      $okCfg = ([Math]::Abs($wantYaw - 0.0) -le 0.01 -and [Math]::Abs($wantScale - 1.0) -le 0.001)
      Add-Result 'table geometry defaults reported' $okCfg $tableLine.Value.Trim()
    } else {
      $okCfg = $true
      if ([Math]::Abs($wantYaw - 0.0) -gt 0.01) { $okCfg = $okCfg -and ($tableLine.Value -match ("yaw={0:F1}" -f $wantYaw)) }
      if ([Math]::Abs($wantScale - 1.0) -gt 0.001) { $okCfg = $okCfg -and ($tableLine.Value -match ("scale={0:F2}" -f $wantScale)) }
      Add-Result 'table transform reported' $okCfg $tableLine.Value.Trim()
    }
  } else {
    Add-Result 'table transform reported' $false 'no table load line in log'
  }

  $tableUp = [regex]::Match((Read-SharedText $script:logPath), 'composite: table up[^\r\n]*')
  if ($tableUp.Success -and ([Math]::Abs($wantYaw - 0.0) -gt 0.01 -or [Math]::Abs($wantScale - 1.0) -gt 0.001)) {
    $okUp = $true
    if ([Math]::Abs($wantYaw - 0.0) -gt 0.01) { $okUp = $okUp -and ($tableUp.Value -match ("yaw={0:F1}" -f $wantYaw)) }
    if ([Math]::Abs($wantScale - 1.0) -gt 0.001) { $okUp = $okUp -and ($tableUp.Value -match ("scale={0:F2}" -f $wantScale)) }
    Add-Result 'composite table geometry reported' $okUp $tableUp.Value.Trim()
  }

  # Wait until the pointer has a stable pose/hit before starting actions.
  Start-Sleep -Milliseconds 300

  # Outbound mode packets (7278) captured by the synthetic runtime side.
  $modes = $script:synth.GetModeMessages()
  $m1 = $modes | ForEach-Object { [regex]::Match($_, '^0 0 1 0 ([0-9.]+) 90\.00$') } |
        Where-Object { $_.Success } | Select-Object -First 1
  $hasVr1 = [bool]$m1
  $hasVr0 = [bool]($modes | Where-Object { $_ -match '^0 0 0 0 [0-9.]+ 90\.00$' })
  Add-Result 'outbound MODE_VR=1 in TABLE' $hasVr1 ("mode messages=" + $modes.Count)
  Add-Result 'outbound MODE_VR=0 in flat/menu' $hasVr0 ("mode messages=" + $modes.Count)
  if ($m1) {
    $expFx = 2.0 * [Math]::Atan([Math]::Tan([Math]::PI / 4.0) * ($fw / $fh)) * 180.0 / [Math]::PI
    $gotFx = [double]::Parse($m1.Groups[1].Value, [System.Globalization.CultureInfo]::InvariantCulture)
    Add-Result 'outbound FOV matches render aspect' ([Math]::Abs($gotFx - $expFx) -le 0.15) ("sent=($($m1.Groups[1].Value),90.00) expected=($([Math]::Round($expFx,2)),90.00) for ${fw}x${fh}")
  }
  $script:synth.ClearCaptures()

  # Gameplay key filter: a posted X to the game window during a match must be
  # swallowed (logged once as key-filter) rather than reaching the game.
  $winClass = if ($target.key -eq 'x1') { 'Age of Empires II Expansion' } else { 'Age of Empires II' }
  if ([PcKeys]::PostKey($winClass, 0x58)) {
    Expect-Log 'key-filter: gameplay ignores vk=0x58' 'gameplay key filter ignores posted X' 2500 | Out-Null
  } else {
    Add-Result 'gameplay key filter ignores posted X' $false "game window class not found: $winClass"
  }
  Start-Sleep -Milliseconds 100

  $p1x = [int]($fw * 0.35); $p1y = [int]($fh * 0.60)
  $p2x = [int]($fw * 0.65); $p2y = [int]($fh * 0.45)
  $p3x = [int]($fw * 0.50); $p3y = [int]($fh * 0.50)
  $p4x = [int]($fw * 0.35); $p4y = [int]($fh * 0.35)
  $p5x = [int]($fw * 0.55); $p5y = [int]($fh * 0.65)
  $p6x = [int]($fw * 0.45); $p6y = [int]($fh * 0.55)

  # 1. Left click via InputAPI on the right trigger.
  Ensure-AimHit $p1x $p1y $fw $fh 'left click' | Out-Null
  $script:synth.ClearCaptures()
  $script:synth.SetButton(18, $true)
  $down = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI' 'left trigger down via INPUTAPI' 3000
  $downPx = $p1x; $downPy = $p1y
  if ($down) {
    $downPx = [int]$down.Groups[1].Value; $downPy = [int]$down.Groups[2].Value
    $okPix = ([Math]::Abs($downPx - $p1x) -le 2 -and [Math]::Abs($downPy - $p1y) -le 2)
    Add-Result 'left click down pixel matches aim' $okPix ("down=($downPx,$downPy) expected=($p1x,$p1y)")
  }
  Start-Sleep -Milliseconds 80
  $inMsgs = $script:synth.GetInputMessages()
  $pressSent = [bool]($inMsgs | Where-Object { $_ -eq 'M,true,false,false,false,false' })
  Add-Result 'InputAPI press wire message' $pressSent ("input messages=" + $inMsgs.Count)
  $script:synth.SetButton(18, $false)
  $rel = Expect-Log 'pointer: LEFT click released at press pixel \((\d+),(\d+)\) surface=GROUND' 'left click release at press pixel' 3000
  if ($rel) {
    $rx = [int]$rel.Groups[1].Value; $ry = [int]$rel.Groups[2].Value
    Add-Result 'click commits at press pixel' ($rx -eq $downPx -and $ry -eq $downPy) ("release=($rx,$ry) press=($downPx,$downPy)")
  }
  Start-Sleep -Milliseconds 80
  $inMsgs = $script:synth.GetInputMessages()
  $relSent = [bool]($inMsgs | Where-Object { $_ -eq 'M,false,false,false,false,false' })
  Add-Result 'InputAPI release wire message (all-false)' $relSent ("input messages=" + $inMsgs.Count)
  Start-Sleep -Milliseconds 800

  # 2. Trigger is SELECT (left) with nothing selected, GO (right) once a unit
  #    is selected; grip is always DESELECT (ESC, no mouse button).
  Ensure-AimHit $p2x $p2y $fw $fh 'trigger GO' | Out-Null
  Set-Content -LiteralPath $markerSelection -Value '1' -Encoding ASCII
  $script:synth.ClearCaptures()
  $script:synth.SetButton(18, $true)
  $gdown = Expect-Log 'pointer: RIGHT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI.*trigger GO' 'trigger GO right down via InputAPI' 3000
  Add-Result 'trigger GO sends right button when a unit is selected' ([bool]$gdown) ("down=" + $(if ($gdown) { $gdown.Value } else { 'none' }))
  Start-Sleep -Milliseconds 80
  $inMsgs = $script:synth.GetInputMessages()
  Add-Result 'InputAPI trigger GO right-button press wire' ([bool]($inMsgs | Where-Object { $_ -eq 'M,false,true,false,false,false' })) ("messages=" + ($inMsgs -join '|'))
  $script:synth.SetButton(18, $false)
  Expect-Log 'pointer: RIGHT click released at press pixel' 'trigger GO click release' 3000 | Out-Null
  Start-Sleep -Milliseconds 300

  # 2b. Over a HUD panel (bottom command/minimap bar) the trigger is always a
  #     LEFT click even while units are selected (UI buttons, not GO).
  $p7x = [int]($fw * 0.50); $p7y = [int]($fh * 0.90)
  Ensure-AimHit $p7x $p7y $fw $fh 'trigger UI panel' | Out-Null
  $script:synth.ClearCaptures()
  $script:synth.SetButton(18, $true)
  $uidown = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI.*trigger UI left' 'trigger on bottom HUD sends left click' 3000
  Add-Result 'trigger over bottom HUD panel is a left UI click' ([bool]$uidown) ("down=" + $(if ($uidown) { $uidown.Value } else { 'none' }))
  Start-Sleep -Milliseconds 80
  $inMsgs = $script:synth.GetInputMessages()
  Add-Result 'trigger UI left wire message' ([bool]($inMsgs | Where-Object { $_ -eq 'M,true,false,false,false,false' })) ("messages=" + ($inMsgs -join '|'))
  $script:synth.SetButton(18, $false)
  Expect-Log 'pointer: LEFT click released at press pixel' 'trigger UI left click release' 3000 | Out-Null
  Start-Sleep -Milliseconds 300

  # 2c. Over that same bottom HUD panel, GRIP is a right-click fallback (not
  #     ESC): if the HUD assumption is ever wrong the game still gets GO.
  $script:synth.ClearCaptures()
  $script:synth.SetButton(12, $true)
  $grhud = Expect-Log 'pointer: RIGHT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI.*grip HUD right' 'grip over bottom HUD sends right click' 3000
  Add-Result 'grip over bottom HUD panel is a right click fallback' ([bool]$grhud) ("down=" + $(if ($grhud) { $grhud.Value } else { 'none' }))
  Start-Sleep -Milliseconds 80
  $inMsgs = $script:synth.GetInputMessages()
  Add-Result 'grip HUD right wire message' ([bool]($inMsgs | Where-Object { $_ -eq 'M,false,true,false,false,false' })) ("messages=" + ($inMsgs -join '|'))
  $script:synth.SetButton(12, $false)
  Expect-Log 'pointer: RIGHT click released at press pixel' 'grip HUD right click release' 3000 | Out-Null
  Start-Sleep -Milliseconds 300

  # 2d. While placing a building ghost the villager is still selected, but
  #     trigger must be a LEFT click (place the building), not GO/right-click.
  Ensure-AimHit $p2x $p2y $fw $fh 'trigger placement' | Out-Null
  Set-Content -LiteralPath $markerPlacement -Value '1' -Encoding ASCII
  $script:synth.ClearCaptures()
  $script:synth.SetButton(18, $true)
  $pldown = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI.*trigger PLACE left' 'trigger while placing sends left click' 3000
  Add-Result 'trigger while placing a building is a left click' ([bool]$pldown) ("down=" + $(if ($pldown) { $pldown.Value } else { 'none' }))
  Start-Sleep -Milliseconds 80
  $inMsgs = $script:synth.GetInputMessages()
  Add-Result 'trigger placement left wire message' ([bool]($inMsgs | Where-Object { $_ -eq 'M,true,false,false,false,false' })) ("messages=" + ($inMsgs -join '|'))
  $script:synth.SetButton(18, $false)
  Expect-Log 'pointer: LEFT click released at press pixel' 'trigger placement left click release' 3000 | Out-Null
  Start-Sleep -Milliseconds 300

  # 2e. While placing, GRIP on the map cancels with a RIGHT click (and keeps
  #     the villager selected) instead of sending ESC to deselect.
  Ensure-AimHit $p2x $p2y $fw $fh 'grip placement cancel' | Out-Null
  $script:synth.ClearCaptures()
  $script:synth.SetButton(12, $true)
  $gpc = Expect-Log 'pointer: RIGHT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI.*grip placement right' 'grip while placing sends right click' 3000
  Add-Result 'grip while placing a building sends right-click cancel' ([bool]$gpc) ("down=" + $(if ($gpc) { $gpc.Value } else { 'none' }))
  Start-Sleep -Milliseconds 80
  $inMsgs = $script:synth.GetInputMessages()
  Add-Result 'grip placement right wire message' ([bool]($inMsgs | Where-Object { $_ -eq 'M,false,true,false,false,false' })) ("messages=" + ($inMsgs -join '|'))
  $script:synth.SetButton(12, $false)
  Expect-Log 'pointer: RIGHT click released at press pixel' 'grip placement right click release' 3000 | Out-Null
  Set-Content -LiteralPath $markerPlacement -Value '0' -Encoding ASCII
  Start-Sleep -Milliseconds 300

  # Grip with a unit selected: deselect via ESC, no mouse-button message.
  # Move the ray off the HUD first: over the HUD grip is the right-click fallback.
  Ensure-AimHit $p6x $p6y $fw $fh 'grip deselect ground' | Out-Null
  $script:synth.ClearCaptures()
  $script:synth.SetButton(12, $true)
  Expect-Log 'pointer: GRIP deselect armed \(selection=1' 'grip deselect armed' 3000 | Out-Null
  $inMsgs = $script:synth.GetInputMessages()
  Add-Result 'grip deselect sends no InputAPI mouse press' (-not [bool]($inMsgs | Where-Object { $_ -match '^M,(true|false),true' })) ("messages=" + ($inMsgs -join '|'))
  $script:synth.SetButton(12, $false)
  Expect-Log 'pointer: GRIP deselect -> ESC \(selection=1\)' 'grip deselect sends ESC' 3000 | Out-Null
  Expect-Log 'keytap: posted key vk=0x1B' 'grip deselect posts Escape' 3000 | Out-Null
  Set-Content -LiteralPath $markerSelection -Value '0' -Encoding ASCII
  Start-Sleep -Milliseconds 800

  # 3. Jitter inside 1.5 cm stays a click at the press pixel (no drag).
  Ensure-AimHit $p3x $p3y $fw $fh 'jitter click' | Out-Null
  $script:synth.SetButton(18, $true)
  $jd = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI' 'jitter click down' 3000
  $jDownPx = $p3x; $jDownPy = $p3y
  if ($jd) { $jDownPx = [int]$jd.Groups[1].Value; $jDownPy = [int]$jd.Groups[2].Value }
  $posAfterJDown = $script:logPos
  Start-Sleep -Milliseconds 100
  $script:synth.MoveHand($true, 0.005, 0.0, 0.0)  # 5 mm < 1.5 cm dead-zone
  Start-Sleep -Milliseconds 160
  $script:synth.SetButton(18, $false)
  $jr = Expect-Log 'pointer: LEFT click released at press pixel \((\d+),(\d+)\) surface=GROUND' 'jitter click release at press pixel' 3000
  if ($jr) {
    $jx = [int]$jr.Groups[1].Value; $jy = [int]$jr.Groups[2].Value
    Add-Result 'jitter click keeps press pixel' ($jx -eq $jDownPx -and $jy -eq $jDownPy) ("release=($jx,$jy) press=($jDownPx,$jDownPy)")
  }
  $jSlice = Read-LogSlice $posAfterJDown $script:logPos
  Add-Result 'jitter below 1.5cm does not drag' ($jSlice -notmatch 'drag started') ("slice length=$($jSlice.Length)")
  Start-Sleep -Milliseconds 800

  # 4. Drag: hand travels 8 cm on the ground, release follows the ground point.
  Ensure-AimHit $p4x $p4y $fw $fh 'ground drag' | Out-Null
  $script:synth.SetButton(18, $true)
  $gd = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI' 'drag press down' 3000
  $gDownPx = $p4x; $gDownPy = $p4y
  if ($gd) { $gDownPx = [int]$gd.Groups[1].Value; $gDownPy = [int]$gd.Groups[2].Value }
  Start-Sleep -Milliseconds 130
  $script:synth.MoveHand($true, 0.08, 0.0, 0.0)  # 8 cm lateral travel, orientation fixed
  $ds = Expect-Log 'pointer: LEFT drag started \(hand travelled ([0-9.]+) cm on GROUND\)' 'drag starts after >1.5cm travel' 3000
  if ($ds) {
    $trav = [double]::Parse($ds.Groups[1].Value, [System.Globalization.CultureInfo]::InvariantCulture)
    Add-Result 'drag travel distance >= 1.5cm' ($trav -ge 1.5) ("travel=$trav cm")
  }
  Start-Sleep -Milliseconds 130
  $script:synth.SetButton(18, $false)
  $dr = Expect-Log 'pointer: LEFT drag released at \((\d+),(\d+)\)' 'drag release at ground point' 3000
  if ($dr) {
    $drx = [int]$dr.Groups[1].Value; $dry = [int]$dr.Groups[2].Value
    $moved = [Math]::Abs($drx - $gDownPx) -gt 20
    Add-Result 'drag release moved with hand' $moved ("press=($gDownPx,$gDownPy) release=($drx,$dry)")
  }
  Start-Sleep -Milliseconds 800

  # 5. Border clamp: the mouse never reaches the edge-scroll zone.
  $script:synth.AimRightAtPixel([single]0, [single]0, $fw, $fh)
  $cl0 = Wait-HitPixel 8 8 1 3000
  Add-Result 'top-left border clamped to (8,8)' ([bool]$cl0) $(if ($cl0) { "hit=$($cl0.Value)" } else { 'no clamped hit' })
  $script:synth.SetButton(18, $true)
  $cld = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI' 'border click down' 3000
  if ($cld) {
    $cx = [int]$cld.Groups[1].Value; $cy = [int]$cld.Groups[2].Value
    Add-Result 'border click lands at (8,8)' ($cx -eq 8 -and $cy -eq 8) ("pixel=($cx,$cy)")
  }
  $script:synth.SetButton(18, $false)
  Expect-Log 'pointer: LEFT click released at press pixel' 'border click release' 3000 | Out-Null
  Start-Sleep -Milliseconds 800
  $maxPx = $fw - 9; $maxPy = $fh - 9
  $script:synth.AimRightAtPixel([single]($fw - 1), [single]($fh - 1), $fw, $fh)
  $cl1 = Wait-HitPixel $maxPx $maxPy 1 3000
  Add-Result 'bottom-right border clamped to (w-9,h-9)' ([bool]$cl1) $(if ($cl1) { "hit=$($cl1.Value) expected=($maxPx,$maxPy)" } else { "no clamped hit expected=($maxPx,$maxPy)" })
  Start-Sleep -Milliseconds 300

  # 6. Double-click synthesis: second press from same hand within 700 ms
  #    reuses the first press pixel (even if the aim moved <= 32 px).
  Ensure-AimHit $p5x $p5y $fw $fh 'double-click first' | Out-Null
  $script:synth.SetButton(18, $true)
  $d1 = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI' 'double-click first down' 3000
  $d1px = $p5x; $d1py = $p5y
  if ($d1) { $d1px = [int]$d1.Groups[1].Value; $d1py = [int]$d1.Groups[2].Value }
  $script:synth.SetButton(18, $false)
  $d1r = Expect-Log 'pointer: LEFT click released at press pixel' 'double-click first release' 3000
  # Second press within 700 ms of the release, aimed 10 px away (inside 32 px slop).
  $script:synth.AimRightAtPixel([single]($p5x + 10), [single]($p5y + 5), $fw, $fh)
  Start-Sleep -Milliseconds 60
  $script:synth.SetButton(18, $true)
  $d2 = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI \(double-click window\)' 'double-click second down flagged' 1200
  if ($d2) {
    $d2px = [int]$d2.Groups[1].Value; $d2py = [int]$d2.Groups[2].Value
    Add-Result 'double-click reuses first click pixel' ($d2px -eq $d1px -and $d2py -eq $d1py) ("first=($d1px,$d1py) second=($d2px,$d2py)")
  }
  $script:synth.SetButton(18, $false)
  Expect-Log 'pointer: LEFT click released at press pixel' 'double-click second release' 3000 | Out-Null
  Start-Sleep -Milliseconds 800

  # 7. One hand/button at a time: a second press while one is held is refused
  #    and latched off until that button is physically released.
  Ensure-AimHit $p6x $p6y $fw $fh 'one-hand lock' | Out-Null
  $script:synth.SetButton(18, $true)
  Expect-Log 'pointer: LEFT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI' 'one-hand lock: trigger down' 3000 | Out-Null
  Start-Sleep -Milliseconds 80
  $script:synth.SetButton(12, $true)
  $ref = Expect-Log 'pointer: GRIP press ignored - .*one click at a time' 'one-hand lock: second press refused' 3000
  $posAfterRefuse = $script:logPos
  Start-Sleep -Milliseconds 80
  $script:synth.SetButton(18, $false)
  Expect-Log 'pointer: LEFT click released at press pixel' 'one-hand lock: trigger release still works' 3000 | Out-Null
  Start-Sleep -Milliseconds 120
  $seenRight = [bool](Read-LogSlice $posAfterRefuse $script:logPos) -match 'GRIP deselect armed|RIGHT down'
  Add-Result 'refused grip stays off while trigger released' (-not $seenRight) ("gripActionSeen=$seenRight")
  $script:synth.SetButton(12, $false)
  Start-Sleep -Milliseconds 160
  Set-Content -LiteralPath $markerSelection -Value '1' -Encoding ASCII
  $script:synth.SetButton(12, $true)
  Expect-Log 'pointer: GRIP deselect armed \(selection=1' 'one-hand lock: re-press after release works' 3000 | Out-Null
  $script:synth.SetButton(12, $false)
  Expect-Log 'pointer: GRIP deselect -> ESC \(selection=1\)' 'one-hand lock: re-press release' 3000 | Out-Null
  Set-Content -LiteralPath $markerSelection -Value '0' -Encoding ASCII
  Start-Sleep -Milliseconds 800

  # 8. Right stick click: tap '.' vs hold H (>= 400 ms).
  $script:synth.SetButton(13, $true)
  Start-Sleep -Milliseconds 100
  $script:synth.SetButton(13, $false)
  Expect-Log 'input: right stick tap -> idle villager' 'right stick tap -> idle villager' 3000 | Out-Null
  Start-Sleep -Milliseconds 150
  $script:synth.SetButton(13, $true)
  $hold = Expect-Log 'input: right stick hold -> H \(Town Center\)' 'right stick hold -> H' 2000
  $script:synth.SetButton(13, $false)
  Start-Sleep -Milliseconds 120

  # Left trigger switches the active hand to left and drives the left hand ray.
  # Fixed 2026-12-17: the ray/hit updates before UpdatePress, so even the FIRST
  # press that switches from right to left lands on the fresh left-hand pixel.
  $p2lx = [int]($fw * 0.30); $p2ly = [int]($fh * 0.50)
  $script:synth.AimLeftAtPixel([single]$p2lx, [single]$p2ly, $fw, $fh)
  Start-Sleep -Milliseconds 200
  $script:synth.SetButton(7, $true)
  $ltd = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI' 'left trigger down via INPUTAPI' 3000
  if ($ltd) {
    $ltx = [int]$ltd.Groups[1].Value; $lty = [int]$ltd.Groups[2].Value
    $okLt = ([Math]::Abs($ltx - $p2lx) -le 2 -and [Math]::Abs($lty - $p2ly) -le 2)
    Add-Result 'left trigger uses left-hand aim on first press' $okLt ("down=($ltx,$lty) expected=($p2lx,$p2ly)")
  }
  $script:synth.SetButton(7, $false)
  Expect-Log 'pointer: LEFT click released at press pixel' 'left trigger release' 3000 | Out-Null
  Start-Sleep -Milliseconds 150

  # 9. Modifier double-click is OPT-IN (owner 2026-12-29): without
  #    aoe2wxr_dblclick.txt, A + right trigger is a plain single click (one
  #    InputAPI press/release cycle). With the marker, A + right trigger emits
  #    a second synthetic cycle after the gap; right-hand A still must not
  #    modify a left-trigger click (modifier = pointer owner's hand only).
  $markerDblclick = Join-Path $exeDir 'aoe2wxr_dblclick.txt'
  Remove-Item -LiteralPath $markerDblclick -Force -ErrorAction SilentlyContinue
  $script:synth.ClearCaptures()
  $pdx = [int]($fw * 0.45); $pdy = [int]($fh * 0.55)
  $script:synth.AimRightAtPixel([single]$pdx, [single]$pdy, $fw, $fh)
  Start-Sleep -Milliseconds 150
  $script:synth.SetButton(10, $true)   # A, right hand
  Start-Sleep -Milliseconds 80
  $script:synth.SetButton(18, $true)
  $plainDown = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\(\d+,\d+\) via INPUTAPI' 'default A + right trigger is a plain click' 3000
  $plainMod = if ($plainDown) { $plainDown.Value -match 'double-click modifier' } else { $true }
  Add-Result 'modifier double-click is OFF by default' (-not $plainMod) ("line=" + $(if ($plainDown) { $plainDown.Value.Trim() } else { '' }))
  $script:synth.SetButton(18, $false)
  Expect-Log 'pointer: LEFT click released at press pixel' 'default plain click released' 3000 | Out-Null
  Start-Sleep -Milliseconds 300
  $plainMsgs = $script:synth.GetInputMessages()
  $plainTrue = @($plainMsgs | Where-Object { $_ -match '^M,true,false' }).Count
  $plainFalse = @($plainMsgs | Where-Object { $_ -match '^M,false,false' }).Count
  Add-Result 'default plain click emits one press/release cycle' (($plainTrue -eq 1) -and ($plainFalse -eq 1)) ("true=$plainTrue false=$plainFalse")
  $script:synth.SetButton(10, $false)
  Start-Sleep -Milliseconds 800   # clear the mod's 700 ms double-click window

  New-Item -ItemType File -Path $markerDblclick -Force | Out-Null
  $script:synth.ClearCaptures()
  $script:synth.AimRightAtPixel([single]$pdx, [single]$pdy, $fw, $fh)
  Start-Sleep -Milliseconds 150
  $script:synth.SetButton(10, $true)   # A, right hand
  Start-Sleep -Milliseconds 80
  $script:synth.SetButton(18, $true)
  $modDown = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\((\d+),(\d+)\) via INPUTAPI \(double-click modifier\)' 'A + right trigger is a double-click modifier press' 3000
  if ($modDown) {
    $mdx = [int]$modDown.Groups[1].Value; $mdy = [int]$modDown.Groups[2].Value
    Add-Result 'double-click modifier aim pixel' (([Math]::Abs($mdx - $pdx) -le 2) -and ([Math]::Abs($mdy - $pdy) -le 2)) ("down=($mdx,$mdy) expected=($pdx,$pdy)")
  } else { Add-Result 'double-click modifier aim pixel' $false 'no down line' }
  $script:synth.SetButton(18, $false)
  Expect-Log 'pointer: LEFT click released at press pixel' 'double-click modifier first click released' 3000 | Out-Null
  Expect-Log 'pointer: double-click modifier - synthetic second click queued' 'double-click second click queued' 2000 | Out-Null
  Expect-Log 'pointer: synthetic double-click down at' 'double-click synthetic down' 3000 | Out-Null
  Expect-Log 'pointer: synthetic double-click up at' 'double-click synthetic up' 3000 | Out-Null
  $msgs = $script:synth.GetInputMessages()
  $trueCount = @($msgs | Where-Object { $_ -match '^M,true,false' }).Count
  $falseCount = @($msgs | Where-Object { $_ -match '^M,false,false' }).Count
  Add-Result 'double-click emitted two press/release cycles' (($trueCount -eq 2) -and ($falseCount -eq 2)) ("true=$trueCount false=$falseCount msgs=" + ($msgs -join ' | '))

  $script:synth.ClearCaptures()
  $ldx = [int]($fw * 0.35); $ldy = [int]($fh * 0.55)
  $script:synth.AimLeftAtPixel([single]$ldx, [single]$ldy, $fw, $fh)
  Start-Sleep -Milliseconds 150
  $script:synth.SetButton(7, $true)
  $ldLine = Expect-Log 'pointer: LEFT down surface=GROUND pixel=\(\d+,\d+\) via INPUTAPI' 'A + left trigger is still a normal click' 3000
  $isMod = if ($ldLine) { $ldLine.Value -match 'double-click modifier' } else { $true }
  Add-Result 'right-hand A does not modify a left-trigger click' (-not $isMod) ("line=" + $(if ($ldLine) { $ldLine.Value.Trim() } else { '' }))
  $script:synth.SetButton(7, $false)
  Expect-Log 'pointer: LEFT click released at press pixel' 'left trigger click released' 3000 | Out-Null
  Start-Sleep -Milliseconds 250
  $afterMsgs = $script:synth.GetInputMessages()
  $afterTrue = @($afterMsgs | Where-Object { $_ -match '^M,true' }).Count
  Add-Result 'left trigger click emitted no synthetic second click' ($afterTrue -eq 1) ("trueCount=$afterTrue msgs=" + ($afterMsgs -join ' | '))
  $script:synth.SetButton(10, $false)
  Remove-Item -LiteralPath $markerDblclick -Force -ErrorAction SilentlyContinue
  Start-Sleep -Milliseconds 150

  # 10. Thumbstick map scroll: either stick -> HELD arrow keys via the key-state
  #    hooks (owner Stage 7 spec). Deadzone 0.20, diagonals = two keys, larger
  #    magnitude wins, release on deadzone.
  $script:synth.SetStick(0, 0.9, 0.0)
  Expect-Log 'key-state: hold vk=0x27 down' 'left stick right holds VK_RIGHT' 2000 | Out-Null
  Expect-Log 'stick: scroll RIGHT' 'stick scroll direction RIGHT' 1500 | Out-Null
  # The game must actually receive the held arrow: x1 polls GetKeyboardState
  # every frame (verbose log), the base game reads the message queue
  # (WM_KEYDOWN with auto-repeat, posted by KeyHold/KeyHoldRepeat).
  Expect-Log '(keyboard-state: held[^\r\n]* 27|msg\([^)]*\): key-down vk=0x27 )' 'game sees VK_RIGHT (state or message)' 2500 | Out-Null
  $script:synth.SetStick(0, 0.0, 0.0)
  Expect-Log 'key-state: hold vk=0x27 up' 'stick centre releases VK_RIGHT' 2000 | Out-Null
  Expect-Log 'msg\([^)]*\): key-up vk=0x27 ' 'stick centre posts VK_RIGHT key-up message' 2000 | Out-Null
  Start-Sleep -Milliseconds 120

  $dzFrom = Read-SharedText $script:logPath
  $script:logPos = $dzFrom.Length
  $script:synth.SetStick(0, 0.15, 0.0)
  Start-Sleep -Milliseconds 300
  $dzText = Read-SharedText $script:logPath
  $dzSlice = if ($dzText.Length -gt $dzFrom.Length) { $dzText.Substring($dzFrom.Length) } else { '' }
  Add-Result 'stick inside deadzone holds no key' (-not ($dzSlice -match 'hold vk=0x27 down')) ('slice=' + $dzSlice.Length)
  $script:logPos = $dzText.Length
  $script:synth.SetStick(0, 0.0, 0.0)
  Start-Sleep -Milliseconds 120

  $script:synth.SetStick(1, -0.7, 0.7)
  Expect-Log 'key-state: hold vk=0x25 down' 'diagonal holds VK_LEFT' 2000 | Out-Null
  Expect-Log 'key-state: hold vk=0x26 down' 'diagonal holds VK_UP' 2000 | Out-Null
  Expect-Log 'stick: scroll UP\+LEFT' 'right stick diagonal UP+LEFT' 1500 | Out-Null
  $script:synth.SetStick(1, 0.0, 0.0)
  Expect-Log 'key-state: hold vk=0x25 up' 'diagonal release VK_LEFT' 2000 | Out-Null
  Expect-Log 'key-state: hold vk=0x26 up' 'diagonal release VK_UP' 2000 | Out-Null
  Start-Sleep -Milliseconds 120

  $script:synth.SetSticks(0.0, 0.3, 0.95, 0.0)
  Expect-Log 'key-state: hold vk=0x27 down' 'larger right stick holds VK_RIGHT' 2000 | Out-Null
  Expect-Log 'stick: scroll RIGHT \(stick=right' 'larger stick wins over deflected left' 1500 | Out-Null
  $script:synth.SetSticks(0.0, 0.0, 0.0, 0.0)
  Expect-Log 'key-state: hold vk=0x27 up' 'both sticks centre releases VK_RIGHT' 2000 | Out-Null
  Start-Sleep -Milliseconds 120

  # No InputAPI failure logged anywhere.
  $t = Read-SharedText $script:logPath
  $failedInput = [regex]::IsMatch($t, 'inputapi: .*FAILED')
  Add-Result 'no InputAPI send failures in log' (-not $failedInput) ("failed=" + $failedInput)

  # End-of-game summary flag: the marker override (same code path as the real
  # age2_x1 game-over/summary flag) must drop TABLE to FLAT and restore TABLE.
  Set-Content -LiteralPath $markerSummary -Value '1' -Encoding ASCII
  $sumFlat = Expect-Log 'mode: FLAT \(1280x1024, end-game summary\) - MODE_VR=0' 'summary flag drops TABLE to FLAT' 3000
  Add-Result 'end-game summary forces FLAT' ([bool]$sumFlat) ("line=" + $(if ($sumFlat) { $sumFlat.Value.Trim() } else { 'none' }))
  Set-Content -LiteralPath $markerSummary -Value '0' -Encoding ASCII
  $sumBack = Expect-Log 'mode: TABLE \(1280x1024' 'summary cleared returns to TABLE' 4000
  Add-Result 'clearing end-game summary returns TABLE' ([bool]$sumBack) ("line=" + $(if ($sumBack) { $sumBack.Value.Trim() } else { 'none' }))
  Start-Sleep -Milliseconds 300

  # Left menu button (index 1) -> F10 (in-game main menu, owner remap). Done
  # last: F10 opens the game's main menu, which stops the match presenting and
  # drops the mod to flat/ posted channel, so no later TABLE-mode test applies.
  $script:synth.SetButton(1, $true)
  Expect-Log 'keytap: posted key vk=0x79' 'left menu posted F10 key' 2000 | Out-Null
  Expect-Log 'input: left menu button -> F10 \(main menu\)' 'left menu button -> F10' 2000 | Out-Null
  $script:synth.SetButton(1, $false)
  Start-Sleep -Milliseconds 100
}

# ------------------------------------------------------------------ preflight
Write-Host "AOEII-WXR PC test runner" -ForegroundColor Cyan
Write-Host "  repo    : $repo"
Write-Host "  game dir: $GameDir"
Write-Host "  title   : $Title  scenario: $Scenario  wait=${WaitSeconds}s"
Write-Host "  built   : $builtHash"

if (-not $SkipRelaySelftest) {
  $relay = Join-Path (Split-Path $repo -Parent) 'VD2XrAPI05\Release\VD2XrAPI05.exe'
  if (Test-Path -LiteralPath $relay) {
    Write-Host "  relay   : $relay (-selftest)"
    try {
      $out = & $relay -selftest 2>&1 | Out-String
      $okRelay = ($out -match 'selftest: PASS') -and ($LASTEXITCODE -eq 0)
      Write-Host ("  relay selftest: " + $(if ($okRelay) { 'PASS' } else { 'FAIL' })) -ForegroundColor $(if ($okRelay) { 'Green' } else { 'Red' })
    } catch {
      Write-Host "  relay selftest: could not run ($($_.Exception.Message))" -ForegroundColor Yellow
    }
  } else {
    Write-Host "  relay   : canonical release not found at $relay (skipped -selftest)" -ForegroundColor Yellow
  }
}

$relayProc = Get-Process -Name 'VD2XrAPI05' -ErrorAction SilentlyContinue
if ($relayProc) {
  Write-Error "VD2XrAPI05 is running. Stop it first: this helper binds 7872/7278/7728 as a synthetic runtime."
  exit 3
}

if (-not [PcDisplay]::Capture()) { Write-Host "  warning: could not capture display mode" -ForegroundColor Yellow }

$runStamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$reportPath = Join-Path $OutDir ("pc_test_{0}_{1}_{2}.txt" -f $Scenario, $Title, $runStamp)
$savedLogs = @()
$exitCode = 0

try {
  foreach ($t in $targets) {
    $script:currentTitle = $t.name
    $exe = Join-Path $GameDir $t.exeRel
    $exeDir = Split-Path $exe -Parent
    $logPath = Join-Path $GameDir $t.logRel
    $procName = $t.proc
    Write-Host ""
    Write-Host "=== $($t.name) ($exe)" -ForegroundColor Cyan
    if (-not (Test-Path -LiteralPath $exe)) { Write-Host "  SKIP: exe not found"; continue }

    $deployed = Join-Path $exeDir 'd3d9.dll'
    $deployedHash = if (Test-Path -LiteralPath $deployed) { (Get-FileHash $deployed -Algorithm SHA256).Hash } else { '(missing)' }
    if ($deployedHash -ne $builtHash -and -not $Force) {
      Write-Host "  deployed d3d9.dll is stale: $deployedHash" -ForegroundColor Red
      Add-Result 'deployed dll matches build' $false "deployed=$deployedHash built=$builtHash (run build\deploy.ps1 or -Force)"
      $exitCode = 2
      continue
    }
    Add-Result 'deployed dll matches build' $true $deployedHash

    if (Get-Process -Name $procName -ErrorAction SilentlyContinue) {
      Write-Host "  SKIP: $procName is already running (not killing someone else's game)" -ForegroundColor Yellow
      Add-Result 'game process free before launch' $false "$procName running"
      $exitCode = 1
      continue
    }

    $cfg = Get-TableConfig $exeDir
    $overrides = @{}
    if ($TableYaw -ne '')   { $overrides['table_yaw'] = [double]::Parse($TableYaw, [System.Globalization.CultureInfo]::InvariantCulture) }
    if ($TableScale -ne '') { $overrides['table_scale'] = [double]::Parse($TableScale, [System.Globalization.CultureInfo]::InvariantCulture) }
    if ($TableX -ne '')     { $overrides['table_x'] = [double]::Parse($TableX, [System.Globalization.CultureInfo]::InvariantCulture) }
    if ($TableZ -ne '')     { $overrides['table_z'] = [double]::Parse($TableZ, [System.Globalization.CultureInfo]::InvariantCulture) }

    $backupDir = Join-Path $OutDir ("bak_" + $runStamp + "_" + $t.key)
    if (-not (Test-Path $backupDir)) { New-Item -ItemType Directory -Path $backupDir -Force | Out-Null }
    $files = New-Object System.Collections.ArrayList
    $script:synth = $null
    $gamePid = 0
    try {
      $markerFreerun = Join-Path $exeDir 'aoe2wxr_freerun.txt'
      $markerVerbose = Join-Path $exeDir 'aoe2wxr_verbose.txt'
      $markerClicks = Join-Path $exeDir 'aoe2wxr_clicks.txt'
      $markerDblclick = Join-Path $exeDir 'aoe2wxr_dblclick.txt'
      $markerSelection = Join-Path $exeDir 'aoe2wxr_selection.txt'
      $markerPlacement = Join-Path $exeDir 'aoe2wxr_placement.txt'
      $markerSummary = Join-Path $exeDir 'aoe2wxr_summary.txt'
      $markerFlat = Join-Path $exeDir 'aoe2wxr_flat.txt'
      $markerAnalysis = Join-Path $exeDir 'aoe2wxr_analysis.txt'
      $tableFile = Join-Path $exeDir 'aoe2wxr_table.txt'
      Backup-File $markerFreerun $backupDir 'freerun.txt' $files
      Backup-File $markerVerbose $backupDir 'verbose.txt' $files
      Backup-File $markerClicks $backupDir 'clicks.txt' $files
      Backup-File $markerDblclick $backupDir 'dblclick.txt' $files
      Backup-File $markerSelection $backupDir 'selection.txt' $files
      Backup-File $markerPlacement $backupDir 'placement.txt' $files
      Backup-File $markerSummary $backupDir 'summary.txt' $files
      Backup-File $markerFlat $backupDir 'flat.txt' $files
      Backup-File $markerAnalysis $backupDir 'analysis.txt' $files
      Backup-File $tableFile $backupDir 'table.txt' $files

      # Start from clean transient state for this title. Selection stays
      # pinned to 0 by the test marker (the real skirmish may select a unit
      # from our injected clicks); tests that need a selection write 1.
      Remove-Item -LiteralPath $markerFreerun, $markerVerbose, $markerClicks, $markerDblclick, $markerSelection, $markerPlacement, $markerSummary, $markerFlat, $markerAnalysis -Force -ErrorAction SilentlyContinue
      Set-Content -LiteralPath $markerSelection -Value '0' -Encoding ASCII
      Set-Content -LiteralPath $markerPlacement -Value '0' -Encoding ASCII
      Set-Content -LiteralPath $markerSummary -Value '0' -Encoding ASCII
      New-Item -ItemType File -Path $markerFreerun -Force | Out-Null
      New-Item -ItemType File -Path $markerVerbose -Force | Out-Null
      if ($Scenario -eq 'pointer') {
        Copy-Item -LiteralPath $clicksTemplate -Destination $markerClicks -Force
      }
      if ($overrides.Count -gt 0) {
        foreach ($k in $overrides.Keys) { $cfg[$k] = $overrides[$k] }
        Write-TableConfig $exeDir $cfg
        Write-Host ("  table overrides: " + (($overrides.Keys | Sort-Object | ForEach-Object { "$_=$($overrides[$_])" }) -join ' ')) -ForegroundColor Yellow
      }

      # No stale log to confuse the parser: rotate old one aside in the backup dir.
      if (Test-Path -LiteralPath $logPath) {
        $savedLogs += (Join-Path $backupDir ("old_" + (Split-Path $logPath -Leaf)))
        Copy-Item -LiteralPath $logPath -Destination $savedLogs[-1] -Force
        Remove-Item -LiteralPath $logPath -Force -ErrorAction SilentlyContinue
      }

      $script:logPath = $logPath
      $script:logPos = 0

      $synth = New-Object XrSynth
      $script:synth = $synth
      $synth.SetTable(
        [single]$cfg.eye_height, [single]$cfg.table_y, [single]$cfg.table_w,
        [single]$cfg.table_d, [single]$cfg.table_near, [single]$cfg.table_x,
        [single]$cfg.table_z, [single]$cfg.table_yaw, [single]$cfg.table_scale)
      $synth.Start()
      if ($synth.ListenerError -ne '') {
        Write-Host ("  synth listener warning: " + $synth.ListenerError) -ForegroundColor Yellow
        Add-Result 'synthetic runtime listeners 7278/7728' $false $synth.ListenerError
      } else {
        Add-Result 'synthetic runtime listeners 7278/7728' $true 'bound'
      }
      Start-Sleep -Milliseconds 150

      $gamePid = Start-GameWmi $exe $exeDir
      Write-Host "  launched pid=$gamePid"
      if ($Scenario -eq 'menu') {
        Invoke-MenuScenario $t $exeDir $exe $procName $cfg $gamePid $logPath
      } else {
        Invoke-PointerScenario $t $exeDir $exe $procName $cfg $gamePid $logPath
      }
    } catch {
      Add-Result 'scenario exception' $false $_.Exception.Message
      $exitCode = 1
    } finally {
      try { if ($script:synth -ne $null) { $script:synth.ReleaseAllButtons(); Start-Sleep -Milliseconds 80; $script:synth.Stop() } } catch {}
      Stop-Game $procName $gamePid
      [void](Wait-GameGone $procName $gamePid 4000)
      Start-Sleep -Milliseconds 200
      try { [PcDisplay]::Restore() } catch {}
      Restore-Files $files
      # Preserve the mod log of this run beside the report.
      if (Test-Path -LiteralPath $logPath) {
        $keep = Join-Path $OutDir ("run_{0}_{1}_{2}.log" -f $runStamp, $t.key, $Scenario)
        Copy-Item -LiteralPath $logPath -Destination $keep -Force -ErrorAction SilentlyContinue
        $savedLogs += $keep
      }
    }
  }
} finally {
  try { [PcDisplay]::Restore() } catch {}
}

# ------------------------------------------------------------------- summary
$total = $script:results.Count
$passed = @($script:results | Where-Object { $_.Pass }).Count
Write-Host ""
Write-Host ("=== SUMMARY: {0}/{1} checks passed" -f $passed, $total) -ForegroundColor $(if ($passed -eq $total -and $total -gt 0) { 'Green' } else { 'Red' })
foreach ($r in $script:results) {
  if (-not $r.Pass) { Write-Host ("  FAIL: [{0}] {1} - {2}" -f $r.Title, $r.Test, $r.Detail) -ForegroundColor Red }
}

$report = New-Object System.Collections.ArrayList
[void]$report.Add("AOEII-WXR pc_test.ps1 report")
[void]$report.Add("date=$((Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))  scenario=$Scenario  title=$Title  gameDir=$GameDir")
[void]$report.Add("built_d3d9=$builtHash")
[void]$report.Add("checks=$passed/$total")
[void]$report.Add("")
foreach ($r in $script:results) {
  [void]$report.Add(("{0}  [{1}] {2} - {3}" -f $(if ($r.Pass) { 'PASS' } else { 'FAIL' }), $r.Title, $r.Test, $r.Detail))
}
[void]$report.Add("")
[void]$report.Add("logs:")
foreach ($l in $savedLogs) { [void]$report.Add("  $l") }
$report | Out-File -FilePath $reportPath -Encoding utf8
Write-Host "  report: $reportPath"
if ($savedLogs.Count -gt 0) { Write-Host ("  logs  : " + ($savedLogs -join '; ')) }

if ($exitCode -eq 0 -and ($total -eq 0 -or $passed -ne $total)) { $exitCode = 1 }
exit $exitCode
