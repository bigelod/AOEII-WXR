# AOEII-WXR - full unattended PC matrix (pointer + menu + transform).
#
# Runs pc_test.ps1 three times against the PC test copy:
#   1. pointer scenario, both titles (identity table)
#   2. menu scenario, both titles (posted-message channel)
#   3. pointer scenario, The Conquerors with a non-identity table transform
#      (table_yaw=35 table_scale=1.15 table_x=0.10 table_z=-0.05)
#
# Requires build\out\d3d9.dll already deployed to each title slot (pc_test.ps1
# freshness-checks it), and VD2XrAPI05 stopped (both want port 7872).
#
# Run overnight:
#   powershell -ExecutionPolicy Bypass -File tools\pc_test\run_pc_matrix.ps1 `
#       -GameDir "D:\path\to\Age of Empires II"
#
# Exit code 0 only if all three runs pass all checks.

param(
  [Parameter(Mandatory = $true)][string]$GameDir,
  [string]$OutDir = (Join-Path $env:TEMP 'aoe2wxr_pc_test'),
  [int]$WaitSeconds = 90,
  [switch]$Force,
  [switch]$SkipRelaySelftest
)

$ErrorActionPreference = 'Stop'
$runner = Join-Path $PSScriptRoot 'pc_test.ps1'
$stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$summaryPath = Join-Path $OutDir ("matrix_{0}.txt" -f $stamp)
if (-not (Test-Path $OutDir)) { New-Item -ItemType Directory -Path $OutDir -Force | Out-Null }

$runs = @(
  @{ name = 'pointer-x1';   args = @('-Title', 'x1',   '-Scenario', 'pointer') },
  @{ name = 'pointer-aok';  args = @('-Title', 'aok',  '-Scenario', 'pointer') },
  @{ name = 'menu-x1';      args = @('-Title', 'x1',   '-Scenario', 'menu') },
  @{ name = 'menu-aok';     args = @('-Title', 'aok',  '-Scenario', 'menu') },
  @{ name = 'transform-x1'; args = @('-Title', 'x1',   '-Scenario', 'pointer',
                                     '-TableYaw', '35', '-TableScale', '1.15',
                                     '-TableX', '0.1', '-TableZ', '-0.05') }
)

$lines = New-Object System.Collections.ArrayList
[void]$lines.Add("AOEII-WXR pc_test matrix $stamp")
$failed = 0
foreach ($r in $runs) {
  Write-Host ""
  Write-Host "================ MATRIX: $($r.name) ================" -ForegroundColor Cyan
  $argv = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $runner,
            '-GameDir', $GameDir, '-WaitSeconds', $WaitSeconds, '-OutDir', $OutDir) + $r.args
  if ($Force) { $argv += '-Force' }
  if ($SkipRelaySelftest) { $argv += '-SkipRelaySelftest' }
  $out = & powershell.exe @argv 2>&1 | Out-String
  $code = $LASTEXITCODE
  Write-Host $out
  if ($code -ne 0) { $failed++ }
  [void]$lines.Add("[$($r.name)] exit=$code")
  foreach ($ln in ($out -split "`r?`n")) {
    if ($ln -match '^\s*\[(PASS|FAIL)\]|^\s*FAIL:|^=== SUMMARY|^\s*report:|^\s*logs\s*:') {
      [void]$lines.Add("  $ln")
    }
  }
}

[void]$lines.Add("")
[void]$lines.Add("failed runs: $failed / $($runs.Count)")
$lines | Out-File -FilePath $summaryPath -Encoding utf8
Write-Host ""
Write-Host ("=== MATRIX SUMMARY: {0} run(s) failed; report {1}" -f $failed, $summaryPath) -ForegroundColor $(if ($failed -eq 0) { 'Green' } else { 'Red' })
exit $(if ($failed -eq 0) { 0 } else { 1 })
