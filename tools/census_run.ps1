<#
.SYNOPSIS
  Automated Spike S2 census run: deploy-check, mark, launch the game via
  WMI (survives this shell), collect N seconds, stop it, report a verdict.
  One command replaces: hand-writing markers, hand-launching, timing by
  eye, and reading the log by hand.

.PARAMETER GameDir
  The game INSTALL ROOT (the folder containing age2_x1\). The census
  marker and the DLL both belong beside the EXE that will run.

.PARAMETER Seconds
  How long to let it run after launch (default 150).

.PARAMETER AutoSkirmish
  Also replay tools\census_clicks.template.txt to drive menu -> skirmish
  (coordinates recorded 2026-12-01; if they miss, the census simply
  covers menu/intro frames and the report says so).

.PARAMETER ClicksFile
  Your own aoe2wxr_clicks.txt-format file instead of the template.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools\census_run.ps1 -GameDir "D:\path\to\Age of Empires II" -AutoSkirmish -Seconds 210
#>
param(
  [Parameter(Mandatory = $true)][string]$GameDir,
  [int]$Seconds = 150,
  [switch]$AutoSkirmish,
  [string]$ClicksFile,
  [string]$ExeRel = "age2_x1\age2_x1.exe",
  [switch]$Force
)

$ErrorActionPreference = "Stop"
$repo = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $GameDir $ExeRel
$exeDir = Split-Path $exe -Parent
$procName = [System.IO.Path]::GetFileNameWithoutExtension($exe)
if (-not (Test-Path $exe)) { Write-Error "title exe not found: $exe"; exit 2 }

# Freshness: the census hooks only exist in the current build. Compare
# hashes (the deploy script's job is freshness-vs-source; ours is
# deployed-vs-built) and refuse a stale DLL rather than census nothing.
$built = Join-Path $repo "build\out\d3d9.dll"
$deployed = Join-Path $exeDir "d3d9.dll"
if (-not (Test-Path $built)) { Write-Error "build first: build\build.bat ($built missing)"; exit 2 }
$hb = (Get-FileHash $built -Algorithm SHA256).Hash
$hd = if (Test-Path $deployed) { (Get-FileHash $deployed -Algorithm SHA256).Hash } else { "(missing)" }
Write-Host "built   : $hb"
Write-Host "deployed: $hd  ($deployed)"
if ($hb -ne $hd -and -not $Force) {
  Write-Error "deployed d3d9.dll is not the census build. Run: build\deploy.ps1 -GameDir `"$exeDir`" (or re-run with -Force to census anyway)."
  exit 2
}

$marker = Join-Path $exeDir "aoe2wxr_census.txt"
$clicksDst = Join-Path $exeDir "aoe2wxr_clicks.txt"
$clicksBak = "$clicksDst.censusbak"
$movedClicks = $false
try {
  New-Item -ItemType File -Path $marker -Force | Out-Null
  $clickSrc = if ($ClicksFile) { $ClicksFile } elseif ($AutoSkirmish) { Join-Path $PSScriptRoot "census_clicks.template.txt" } else { $null }
  if ($clickSrc) {
    if (Test-Path $clicksDst) { Move-Item $clicksDst $clicksBak -Force; $movedClicks = $true }
    Copy-Item $clickSrc $clicksDst -Force
    Write-Host "clicks  : $clickSrc -> $clicksDst"
  }
  Write-Host "marker  : $marker"
  Write-Host "launch  : $exe (WMI, ${Seconds}s budget)"
  $r = Invoke-CimMethod -ClassName Win32_Process -MethodName Create -Arguments @{
    CommandLine = "`"$exe`""; CurrentDirectory = $exeDir
  }
  if ($r.ReturnValue -ne 0) { Write-Error "WMI Create failed: $($r.ReturnValue)"; exit 3 }
  $deadline = (Get-Date).AddSeconds($Seconds)
  while ((Get-Date) -lt $deadline) {
    if (-not (Get-Process -Name $procName -ErrorAction SilentlyContinue)) {
      Write-Host "game exited early after $(([int]($Seconds - ($deadline - (Get-Date)).TotalSeconds)))s - continuing to report"
      break
    }
    Start-Sleep -Seconds 5
  }
} finally {
  Get-Process -Name $procName -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
  Start-Sleep -Seconds 2
  Remove-Item $marker -ErrorAction SilentlyContinue
  if (Test-Path $clicksDst) { Remove-Item $clicksDst -Force }
  if ($movedClicks -and (Test-Path $clicksBak)) { Move-Item $clicksBak $clicksDst -Force }
  Write-Host "cleanup : marker removed, clicks restored, game stopped"
}

$log = Get-ChildItem (Join-Path $exeDir "aoe2wxr*.log") -ErrorAction SilentlyContinue |
  Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $log) { Write-Error "no aoe2wxr log beside the exe - did the DLL load at all?"; exit 4 }
Write-Host ""
& (Join-Path $PSScriptRoot "census_report.ps1") -Log $log.FullName
