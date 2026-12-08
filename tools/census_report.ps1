<#
.SYNOPSIS
  Spike S2 verdict from a census log. Parses the CENSUS window lines our
  d3d9.dll emits (marker aoe2wxr_census.txt) and answers, for the D3D9
  layer: per-sprite submission or whole-frame?

.PARAMETER Log
  Path to aoe2wxr.log / aoe2wxr_x1.log (or its .prev rotation).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools\census_report.ps1 -Log <path>
#>
param([Parameter(Mandatory = $true)][string]$Log)

if (-not (Test-Path $Log)) { Write-Error "log not found: $Log"; exit 2 }
$lines = Get-Content $Log
$rx = 'CENSUS win=(?<win>\d+) frames=(?<frames>\d+) draws=(?<draws>\d+) drawsIdx=(?<drawsIdx>\d+) drawsUP=(?<drawsUP>\d+) drawsIdxUP=(?<drawsIdxUP>\d+) prims=(?<prims>\d+) updSurf=(?<updSurf>\d+) updWhole=(?<updWhole>\d+) updSprite=(?<updSprite>\d+) updMed=(?<updMed>\d+) updLarge=(?<updLarge>\d+) updTex=(?<updTex>\d+) stretch=(?<stretch>\d+) setTex=(?<setTex>\d+) begin=(?<begin>\d+) end=(?<end>\d+)'

$wins = @()
foreach ($l in $lines) {
  if ($l -match $rx) {
    $wins += [pscustomobject]@{
      Win = [int]$Matches.win; Frames = [int]$Matches.frames
      Draws = [int]$Matches.draws + [int]$Matches.drawsIdx + [int]$Matches.drawsUP + [int]$Matches.drawsIdxUP
      Prims = [int]$Matches.prims
      UpdSurf = [int]$Matches.updSurf; UpdWhole = [int]$Matches.updWhole
      UpdSprite = [int]$Matches.updSprite; UpdMed = [int]$Matches.updMed; UpdLarge = [int]$Matches.updLarge
      UpdTex = [int]$Matches.updTex; Stretch = [int]$Matches.stretch
      SetTex = [int]$Matches.setTex; Begin = [int]$Matches.begin; End = [int]$Matches.end
    }
  }
}

Write-Host "== census report: $Log"
$hits = $lines | Select-String -Pattern 'census: (ON|hooks)'
foreach ($h in $hits) { Write-Host ("  log:    " + $h.Line.Trim()) }
$bb = $lines | Select-String -Pattern 'backbuffer:.*1920|backbuffer:.*1280' | Select-Object -First 1
if ($bb) { Write-Host ("  match?: " + $bb.Line.Trim() + "  (large backbuffer = a match, not the 800x600 menu)") }

if ($wins.Count -eq 0) {
  Write-Host ""
  Write-Host "VERDICT: NO CENSUS DATA - no CENSUS window lines in this log."
  Write-Host "Check: marker aoe2wxr_census.txt was beside the EXE at launch,"
  Write-Host "the deployed d3d9.dll is the census build (stamp/hash), and the"
  Write-Host "game actually presented >= 60 frames in one stretch."
  exit 1
}

$frames = ($wins | Measure-Object Frames -Sum).Sum
$sum = {}
function S($p) { ($wins | Measure-Object $p -Sum).Sum }
$drawsPer = (S Draws) / $frames
$maxWinDraws = ($wins | ForEach-Object { $_.Draws / $_.Frames } | Measure-Object -Maximum).Maximum
$setTexPer = (S SetTex) / $frames
$updPer = (S UpdSurf) / $frames
$updTexPer = (S UpdTex) / $frames
$wholeFrac = if ((S UpdSurf) -gt 0) { (S UpdWhole) / (S UpdSurf) } else { 0 }
$spritePer = (S UpdSprite) / $frames
$beginPer = (S Begin) / $frames

Write-Host ""
Write-Host ("windows={0} frames={1}" -f $wins.Count, $frames)
Write-Host ("draws/frame        avg={0:N2}  max-window={1:N2}" -f $drawsPer, $maxWinDraws)
Write-Host ("prims/frame        avg={0:N1}" -f ((S Prims) / $frames))
Write-Host ("SetTexture/frame   avg={0:N2}" -f $setTexPer)
Write-Host ("BeginScene/frame   avg={0:N2}" -f $beginPer)
Write-Host ("UpdateSurface/fr   avg={0:N2}  (whole={1:P0}, sprite-rects={2:N2}/fr, med={3}, large={4})" -f $updPer, $wholeFrac, $spritePer, (S UpdMed), (S UpdLarge))
Write-Host ("UpdateTexture/fr   avg={0:N2}" -f $updTexPer)
Write-Host ("StretchRect/fr     avg={0:N2}" -f ((S Stretch) / $frames))
Write-Host ""

if ($drawsPer -ge 20) {
  Write-Host "VERDICT: PER-SPRITE at the D3D9 layer (avg draws/frame >= 20)."
  Write-Host "Something submits many small draws per frame - a sprite-level"
  Write-Host "interception exists HERE (route C/D at this layer is worth a"
  Write-Host "closer look at WHICH draws/textures they are)."
} elseif ($maxWinDraws -le 5) {
  # Draws are the decisive signal (2026-12-07 real log: exactly 1.00 quad
  # draw/frame in every window, menu and match; SetTexture was a constant
  # 4/frame from the wrapper's stage setup, which said nothing). Every
  # window at <=5 draws means no per-sprite submission anywhere in the run.
  Write-Host "VERDICT: WHOLE-FRAME at the D3D9 layer (every window <=5 draws/frame, max=$maxWinDraws)."
  Write-Host "Route C (blit scraping) is dead at the presentation layer:"
  Write-Host "the frame arrives as one texture/quad. Billboards must come"
  Write-Host "from game state (Route A) or the game's sprite-draw function"
  Write-Host "(Route B). Note: this layer is cnc-ddraw->D3D9; a raw-DD census"
  Write-Host "would need the fallback wrapper (see WORKLOG 2026-12-07)."
} else {
  Write-Host "VERDICT: INCONCLUSIVE (middle numbers) - read the per-window"
  Write-Host "lines by hand; the menu (800x600, few presents) and a match"
  Write-Host "behave differently, so re-run with -AutoSkirmish match data."
}
