# `tools\pc_test` — unattended PC test helper

Synthetic XrAPI 0.5 runtime + game launcher for testing the mod on the PC test
copy without a headset or the relay. **It is not a device/relay replacement:**
it cannot verify comfort, frame time, real tracking, or the sync pixel.

## Files

- **`xr_synth.cs`** — C# helper loaded with `Add-Type`:
  - sends a synthetic XrApi 0.5 pose/button stream to `127.0.0.1:7872` at
    100 Hz (21-char button string, normalised quaternions, frame id)
  - binds `7278` (captures the mod's `MODE_VR/MODE_3D/FOV` packets) and `7728`
    (captures the mod's InputAPI `M,`/`K,` messages)
  - aims a hand ray at a requested game pixel using the mod's table geometry
    (`TableToLocal/ToWorld` mirrored independently)
  - captures/restores the Windows display mode around each run
- **`pc_test.ps1`** — runner:
  - refuses stale deployed `d3d9.dll` (hash vs `build\out\d3d9.dll`)
  - runs the external relay `-selftest` preflight when its canonical release
    is beside the repo (`..\VD2XrAPI05\Release\VD2XrAPI05.exe`)
  - launches a title via WMI, waits for `mode: TABLE` (pointer) or the idle
    pump at the menu (menu), drives synthetic poses/buttons, asserts log lines,
    the InputAPI wire messages and outbound mode packets
  - backs up/restores transient markers, `aoe2wxr_clicks.txt` and
    `aoe2wxr_table.txt`; removes its own transient markers; stops the game;
    restores the display mode; copies the run log and writes a pass/fail report
- **`run_pc_matrix.ps1`** — runs pointer on both titles, menu on both titles,
  and a transformed-table pointer run on x1.

## Usage

```powershell
# one title, pointer state-machine checks in a skirmish
powershell -ExecutionPolicy Bypass -File tools\pc_test\pc_test.ps1 `
    -GameDir "D:\path\to\Age of Empires II" -Title x1 -Scenario pointer

# menu posted-message channel
powershell -ExecutionPolicy Bypass -File tools\pc_test\pc_test.ps1 `
    -GameDir "D:\path\to\Age of Empires II" -Title x1 -Scenario menu

# table transform check (temporarily writes table config, restores after)
powershell -ExecutionPolicy Bypass -File tools\pc_test\pc_test.ps1 `
    -GameDir "D:\path\to\Age of Empires II" -Title x1 -Scenario pointer `
    -TableYaw 35 -TableScale 1.15 -TableX 0.1 -TableZ -0.05

# full unattended matrix (pointer/menu both titles + transform x1)
powershell -ExecutionPolicy Bypass -File tools\pc_test\run_pc_matrix.ps1 `
    -GameDir "D:\path\to\Age of Empires II"
```

Default report directory is `%TEMP%\aoe2wxr_pc_test` (override with
`-OutDir`). The test copy path is deliberately not recorded in this repo.

## Requirements

- PC test copy with current `build\out\d3d9.dll` deployed to each title slot;
  Microsoft `d3d9_real.dll` (not DXVK) on the test PC; cnc-ddraw
  `renderer=direct3d9`, `nonexclusive=true`.
- **Stop `VD2XrAPI05` first**: this helper is a synthetic runtime and binds
  `7278`/`7728`, sending to `7872`. The runner refuses to run if the relay
  process is active. (The relay `-selftest` preflight is run without starting
  a session.)
- Interactive desktop (game must reach foreground for some input paths); it
  launches the game via WMI and restores display mode afterwards.

## What pointer scenario verifies (2026-12-17 baseline, `CEDDA783…`)

64 checks on an identity table (65 with the transform run's extra composite
line; both titles) covering: build stamp, XrApi listening/first-frame/first-packet,
table load/transform reported by both table and composite (near=0.55),
outbound `MODE_VR=1`/`MODE_VR=0` packets and **FOV matching render aspect**
(102.68x90 x1 / 121.28x90 aok), gameplay key filter (posted X swallowed),
left/right click InputAPI wire press+release, pixel-aim accuracy, press-pixel
commit, jitter below 1.5 cm not dragging, 8 cm ground drag with release
following the ground point, border clamps at `(8,8)` and `(w-9,h-9)`,
double-click synthesis within 300 ms aimed 10 px off (reuses first pixel),
one-hand-at-a-time refusal + latch + re-arm, right-stick click tap `H` vs hold,
left-hand ray/trigger on the first press, left menu button → F10 (done last,
since F10 opens the game menu), and no InputAPI failures.

**Notes (2026-12-17/18 builds):** first-press left-hand switch ordering fixed
in `pointer.cpp` (`UpdateRayHit` before `UpdatePress`); current `17E927DF…`
also has computed outbound FOV and gameplay key filter, tested here.
