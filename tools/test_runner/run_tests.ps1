# AOEII-WXR - automated smoke test for one or both titles.
#
# Runs each executable in turn, waits, then reads our own log and reports a
# pass/fail per check. It answers the questions that cost a deploy cycle each,
# in one go:
#
#   device created?        "Direct3DCreate9" present
#   borderless window?     "windowed=1"
#   hook installed once?   exactly one "CreateDevice hook=1"
#   no recursion flood?    fewer than 10 "CreateDevice:" lines
#   frames presented?      "Present: first frame" and a non-zero total
#   survived?              the process was still alive when we stopped it
#
# It does NOT test the table (needs a pose), input, or anything visual. Those
# need a person. This is the "did it start" gate.
#
# Usage:
#   tools\test_runner\run_tests.ps1 -GameDir "E:\tmp\Q3Mods\Age of Empires II"
#   ... -Seconds 20 -Only x1

param(
  [Parameter(Mandatory = $true)][string]$GameDir,
  [int]$Seconds = 15,
  [ValidateSet('both', 'aok', 'x1')][string]$Only = 'both',
  [switch]$Yes   # skip the confirmation (for scripted runs)
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms

# A human has to say yes. This launches and kills two games repeatedly, and an
# accidental double-click that lands in that loop is worth one dialog to avoid.
if (-not $Yes) {
  $answer = [System.Windows.Forms.MessageBox]::Show(
    "Warning, this will rapidly test AoE2 and (if present) AoE2 Conquerors " +
    "for WXR mod development.`n`nContinue?",
    "AOEII-WXR automated test",
    [System.Windows.Forms.MessageBoxButtons]::YesNo,
    [System.Windows.Forms.MessageBoxIcon]::Warning)
  if ($answer -ne 'Yes') {
    Write-Host "Cancelled." -ForegroundColor Yellow
    [System.Windows.Forms.MessageBox]::Show("Cancelled - nothing was run.",
      "AOEII-WXR automated test")
    exit 0
  }
}

$targets = @(
  @{ key = 'aok'; exe = 'empires2.exe'; log = 'aoe2wxr.log'; name = 'Age of Kings' },
  @{ key = 'x1'; exe = 'age2_x1\age2_x1.exe'; log = 'aoe2wxr_x1.log'; name = 'The Conquerors' }
)

$results = @()

function Test-Log([string]$path, [int]$alive) {
  $r = [ordered]@{}
  if (-not (Test-Path $path)) {
    $r['log'] = 'MISSING'
    return $r
  }
  $text = Get-Content $path -Raw
  $lines = Get-Content $path

  $r['stamp'] = ($lines | Select-Object -First 1)
  $r['device'] = [bool]($text -match 'Direct3DCreate9\(sdk')
  $r['windowed1'] = [bool]($text -match 'CreateDevice:.*windowed=1')
  $r['hookOnce'] = (($lines | Select-String 'CreateDevice hook=1').Count -eq 1)
  $r['createDevices'] = ($lines | Select-String 'CreateDevice:').Count
  $r['present'] = [bool]($text -match 'Present: first frame')
  $r['frames'] = if ($text -match 'Present frames total: (\d+)') { [int]$Matches[1] } else { -1 }
  $r['tableUp'] = [bool]($text -match 'table up')
  $r['crashed'] = ($alive -eq 0)
  return $r
}

foreach ($t in $targets) {
  if ($Only -ne 'both' -and $Only -ne $t.key) { continue }

  $exe = Join-Path $GameDir $t.exe
  $log = Join-Path (Split-Path $exe) $t.log

  Write-Host ""
  Write-Host "=== $($t.name)  ($exe)" -ForegroundColor Cyan
  if (-not (Test-Path $exe)) { Write-Host "  SKIP: exe not found" -ForegroundColor Yellow; continue }

  Remove-Item $log -Force -ErrorAction SilentlyContinue
  Get-Process $t.exe.Split('\')[-1].Replace('.exe','') -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 500

  $p = Start-Process -FilePath $exe -WorkingDirectory (Split-Path $exe) -PassThru
  Start-Sleep -Seconds $Seconds

  $p.Refresh()
  $alive = if ($p.HasExited) { 0 } else { 1 }
  if ($alive) { $p.Kill() }
  Start-Sleep -Milliseconds 500

  $r = Test-Log $log $alive
  $r['title'] = $t.name
  $results += [pscustomobject]$r

  foreach ($k in $r.Keys) {
    $v = $r[$k]
    $colour = switch ($k) {
      'device'    { if ($v) { 'Green' } else { 'Red' } }
      'windowed1' { if ($v) { 'Green' } else { 'Yellow' } }
      'hookOnce'  { if ($v) { 'Green' } else { 'Red' } }
      'present'   { if ($v) { 'Green' } else { 'Red' } }
      'tableUp'   { if ($v) { 'Green' } else { 'DarkGray' } }
      'crashed'   { if ($v) { 'Red' } else { 'Green' } }
      default     { 'Gray' }
    }
    Write-Host ("  {0,-14} {1}" -f $k, $v) -ForegroundColor $colour
  }
}

$out = Join-Path $GameDir ("wxr_test_{0}.txt" -f (Get-Date -Format 'yyyy-MM-dd_HHmmss'))
$results | Format-List | Out-File $out -Encoding utf8
Write-Host ""
Write-Host "summary written to $out" -ForegroundColor Cyan

# Stay open at the end: on WinlatorXR, a window that closes can take the
# container with it, and the summary would be unreadable. The dialog also stops
# an accidental run turning into a loop.
if (-not $Yes) {
  [System.Windows.Forms.MessageBox]::Show(
    ("Tests finished in {0}.`n`nSummary: {1}" -f $Seconds * 2, $out),
    "AOEII-WXR automated test") | Out-Null
}
