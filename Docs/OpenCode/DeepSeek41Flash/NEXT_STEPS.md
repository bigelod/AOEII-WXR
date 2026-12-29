# Next steps — 2026-12-17 (relay-first work order)

> **2026-12-29:** staged build is `FBE85971…` (roll default +1, launcher
> mirror checkbox, x1 start-failure instrumentation, selftest ladder
> `nohooks → noxr → nopump → nohooks+noskip → passive`); selftest `C7CB3AE1…`,
> launcher `CBA2EA1D…`, README `0340E91C…`. PC verified: desktop selftest 2/2,
> pc_test pointer-x1 64/64, pointer+transform 65/65. Next device run: AoK roll
> stays level; Conquerors MOD ON/new rows give the diagnosis from the new log
> lines (see WORKLOG 2026-12-29). Old status text below predates this.

Owner direction (2026-12-07, reaffirmed 2026-12-17): **the PC relay is the
proper test loop now** — develop and verify on the PC via `VD2XrAPI05`, with
headset runs as the acceptance gate and for what only the device can answer.
**One change per deploy; nothing is “done” until the owner has verified it on
hardware; logs before theory.**

Build: `build\build.bat` → `build\out\d3d9.dll` (prints SHA-256).
Deploy: `build\deploy.ps1` (freshness guard + SHA-256 match).
Desktop renderer for tests: Microsoft `d3d9_real_pc.dll` copied to
`d3d9_real.dll`; device pin is DXVK 1.10.3.
Current artefacts (2026-12-18 later): `d3d9.dll` `17E927DF…` (226,304 bytes;
XrAPI shutdown, near=0.55, FOV from aspect, 2.2 cm crosshair, gameplay key
filter), selftest `B531083F…` (153,600; XrAPI cleanup + path fix), launcher
`8E7BACB5…`, table config `E0CD2A9E…` (near=0.55), README `4BD40DDC…`.
Staging copy updated to `17E927DF…`, `B531083F…`, `E0CD2A9E…`; still carries
`aoe2wxr_roll.txt = 1` in both (launcher checkbox starts **checked**; uncheck
to test default −1 — no text editing needed).

---

## 0. The PC relay loop — how to use it

Canonical relay: `D:\Daven Bigelow\Documents\GitHub\VD2XrAPI05\Release\
VD2XrAPI05.exe` (2026-12-05, sha256 `B9EBEA61…CEC11C1`). **Not** in-repo
`tools\VD2XrAPI05_PreAlpha` (stale 2026-12-02 snapshot).

1. **Setup (owner):** Virtual Desktop Streamer + Virtual Desktop connected;
   Streamer Options → OpenXR Runtime = **VDXR**; confirm streamer overlay says
   `Runtime VDXR`. Do not use SteamVR or Oculus runtime.
2. **Start relay:** `run.cmd -log` from the external Release folder (own
   console + taskbar; closing it cannot kill the agent shell). Add
   `-game-window "<exact title>"` so the mod's window is the presented capture
   (find title with `-list-windows` or `-picker`; `-game-window` is required
   for immersive stereo/AER; desktop capture silently stays mono). `-low-cpu`
   sleeps away VDXR `xrWaitFrame` spin. Read the relay log share-read.
   **Do not run relay and XrAPI UDP Tester together** (both want 7872).
3. **Run the mod (PC test copy):** 32-bit desktop build, `d3d9_real.dll` =
   Microsoft copy, cnc-ddraw 7.1.0.0 `renderer=direct3d9`, `nonexclusive=true`,
   PC test copy configured **1280×1024** (matches device). Logs beside DLL:
   `aoe2wxr.log` / `aoe2wxr_x1.log`; first line is build stamp; check hashes
   with `build\deploy.ps1` / `tools\census_run.ps1` freshness pattern.
4. **Read the logs, not the screenshot**, for facts: relay `N pps`, `hmd=` ,
   `state=FOCUSED`, `lastInput=`, `buttons:`, `cursor:`/`route`,
   `MODE_VR`/`MODE_3D`; mod `xr: listening`, `xr: first frame sent`,
   `xr: system=`, `mode: TABLE/FLAT`, `pointer:`, `camera:`, `table:`,
   `composite:`. Relay `-verbose` adds per-decision detail (`-forward-input`
   maps InputAPI `K`/`M` to OS input on PC — can type into focused console, so
   `-no-hotkeys` when needed).
5. **Relay cannot answer:** device comfort, device frame time, or the sync
   pixel (it reads `(5,5)` only to choose the AER eye; never draws/echoes one).
   Those remain device/log checks. `pc_pose.ps1` holds one synthetic pose at
   7872 when no headset/relay is running (do not run with relay); `pc_shot.ps1`
   captures the game window (note PrintWindow shows black for game content on
   some setups, our clears/crosshair show — owner eyes + logs are instruments).

---

## 1. Existing build on the PC — automated checks and what remains manual

**Automated 2026-12-17 via `tools\pc_test\` (new helper; no mod code changed):**
```
powershell -ExecutionPolicy Bypass -File tools\pc_test\run_pc_matrix.ps1 `
    -GameDir "<PC test copy>"
```
Matrix result on final `d3d9.dll` `17E927DF…` (2026-12-18 later) — **0 failed
runs**:
- `pointer-x1` **64/64 PASS** (1280×1024; includes FOV, key filter, near=0.55,
  fixed first-press left-hand aim and left menu → F10)
- `pointer-aok` **64/64 PASS** (1920×1080 on the desktop copy; FOV 121.28×90)
- `menu-x1` **11/11 PASS**, `menu-aok` **11/11 PASS**
- `transform-x1` (yaw 35°, scale 1.15, x 0.10, z −0.05) **65/65 PASS**
- external relay `-selftest` PASS each run.
Earlier `0ACF0102…` baseline was 62/62 pointer, 11/11 menu, 63/63 transform
before the 2026-12-18 device-report fixes. Self-test cleanup verified with UDP
capture on 7278 (MODE_VR=0 packets; `vr`/`input_version` removed).
`pc_test.ps1` wraps the synthetic XrApi runtime (`xr_synth.cs`), launches via
WMI, re-checks DLL hashes, backs up/restores markers + table config + display
mode, writes reports in `-OutDir` (default `%TEMP%\aoe2wxr_pc_test`).

**What the automated matrix already proves (x1 + aok, identity + transform):**
- boot stamp, `xr: listening`, `xr: first frame sent`, packet receipt,
  `mode: TABLE`, `composite: table up`; table geometry/transform reported by
  both table loader and composite;
- outbound `MODE_VR=0` before TABLE and `MODE_VR=1` at TABLE (7278 capture);
- exact InputAPI wire strings on press/release (`M,true/false,false,false,false,false`,
  `M,false,true,false,false,false`, all-false release);
- click at aim pixel, press-pixel commit, 5 mm jitter not dragging, 8 cm
  ground drag with release following the ground point, border clamps at
  `(8,8)`/`(w-9,h-9)`;
- double-click reuse within 700 ms aimed 10 px off, one-hand refusal + latch +
  re-arm, right-stick tap `.` / hold `H`, left-hand ray/trigger after
  activation, menu posted-message channel; no InputAPI failures.

**Still manual (relay/device/owner eyes):**
1. **Real relay session** — owner in headset via Virtual Desktop + VDXR,
   external relay `run.cmd -log -game-window "<title>"`: confirm real tracking
   and relay capture/stereo behave as documented; relay cannot prove comfort,
   sync pixel or device frame time.
2. **Pointer feel / real-hand observations** — cursor warp feel, real hand
   aiming at targets, ground drag across a real skirmish, double-click
   ergonomics (the synthetic matrix covers the state machine/wire; the
   active-hand switch first-press issue was fixed 2026-12-17 and is asserted
   in the helper).
3. **Table transform visual** — pointer math + config/composite reporting are
   automated PASS; the quad actually rendering at yaw/scale and crosshair
   rotating with it still wants owner eyes/relay. Config re-read live is in
   code; identity defaults already exercised.
4. **Roll / horizon sanity** — confirm table rolls with head roll and horizon
   looks level; final roll sign A/B (`aoe2wxr_roll.txt` −1 default vs staged 1)
   is still an owner device report.
5. **Base game desktop parity** — selftest QUICK/menu posted/skirmish/census
   PASS before; pc_test now also PASSes pointer+menu on aok. In-match InputAPI
   on a real runtime remains the unknown (our synthetic 7728 capture now
   verifies the wire strings both titles).

**Finding — fixed 2026-12-17:** `PointerUpdate` used to call `UpdatePress`
before the ray/hit update; on the first left trigger press after right-active,
the click landed on the previous right-hand hit pixel. Fixed by extracting
`UpdateRayHit` and calling it before `UpdatePress` (releases/stick clicks still
work when the ray misses). `pc_test` now asserts the first press lands on the
left-hand aim pixel and it PASSes both titles on `0ACF0102…`. Also added same
day: left menu button → F10 in-game main menu (owner remap), tested.

---

## 2. Next feature work in build order

1. **Slice B — in-game VR/table menu + table manipulation** (owner priority
   from 2026-12-07; slice A transform landed).
   - Menu drawn in our layer; **Reset / Save** writes `aoe2wxr_table.txt`;
     enable Reset/Save only when something would change (relay's
     `SaveLayout` pattern). Open question: which input opens it — record was
     both-stick click, TinselAlpha listed chord vs radial sector as still to
     confirm.
   - **No text renderer exists in either repo** — menu text needs new work;
     GDI→texture bitmap font is the obvious route (`ID3DXFont`/`d3dx9` is one
     option; `TOOLS.md` notes DirectX SDK, or pure D3D9 text to avoid
     dependency).
   - Then grip gestures: one-hand move/yaw/scale, two-hand yaw+scale from the
     relay's start-line gate/dead-zone maths — **extract yaw only; owner spec
     forbids tilt**. Launcher currently does not write the table file; decide
     launcher-owned default vs in-game Save.
2. **Trigger / grip semantics by selection state** — trigger: selected unit/
   object → right-click, UI → left, none → left; grip priority: radial-open >
   moving panel > deselect. Today first pass: trigger=left, grip=right-click.
   Needs reading game selection state (not yet available).
3. **Surface-aware hit testing** — HUD bands/panels/billboards/table, nearest
   hit wins; prerequisite for stopping continuous cursor warp in menus.
   Pointer ground projection is already separate from surface hit.
4. **Radials on Y (left) / B (right)** — paged build menus; pointer hits take
   priority; grip closes a radial and does not move table; double-click (A/X
   modifiers) gap device-tuned, not guessed.
5. **Hands** — gauntlet active / ghost box idle; edge-proximity grab only;
   two-handed yaw+scale; dominant-hand rules; hand-flip-Z visual-only on device
   (relay already applies to outgoing poses — do not double-apply in relay
   sessions).
6. **HUD panels** — sub-rectangle quads, free 6DOF, mod-side persistence,
   reset-to-defaults in-game only; after item 3.
7. **Billboards (Stage 11) — Routes A/B after S2 WHOLE-FRAME verdict.**
   Next technical target: per-object loop inside `scr_game::draw`'s phases
   (`age2_x1` string push `0x0052224B`, `empires2` `0x004E201B`), with Route A
   automated memory scanner in parallel. Known anchors:
   - `age2_x1`: sprite core `sub_5589E0` (13 args, 9 call sites with
     `add esp,34h`, recursive `0x558E32`); projection helper `0x5858A0`
     (not blit); `stat_obj::draw_frame_3d_square_front/back` are outline-only
     GDI (`0x4CFE03`/`0x4CFC36`).
   - `empires2`: `scr_game::draw` `sub_4E1FD0` (vtable `0x62391C` slot 12) →
     `sub_4A32D0` → `sub_4A0FD0` → `sub_460770`/`sub_4602A0`; sprite core
     `sub_4A7AC0`; projection helper `sub_4824C0`; string pushes
     `0x005D5CB4`/`0x005D640D`.
   - Raw-DD census only for formal DirectDraw-level closure; SWGB same Genie
     patterns but re-derive addresses, gated on Milestone 6.
Now implemented and tested (2026-12-17): `VK_F10` posted + pulsed on left menu
button press; EULA auto-accept in `intro_skip.cpp` (`EulaThread`).
9. **Base game on Quest** — `empires2.exe` Quest test + in-match InputAPI
   click path (desktop without runtime has no 7728 listener).

---

## 3. Device acceptance gate (when the owner runs the headset)

Staging now has current `d3d9.dll` `9956F247…` (XrApi + idle pump start at
first Present instead of Direct3DCreate9; virtual arrow cursor in FLAT/menu;
correct roll log text; plus XrAPI shutdown, near=0.55, FOV from aspect, 2.2 cm
crosshair, gameplay key filter), selftest `A91CE7A5…` (adds noxr/nopump
bisect rows), launcher `E652DBF6…` (clears the new diagnostic markers), README
`323EE92C…`, table config `E0CD2A9E…`. Both `aoe2wxr_roll.txt` markers were
**removed**: owner confirmed default `-1` is correct; launcher checkbox starts
unchecked. If the device folders still hold `aoe2wxr_roll.txt = 1` from the
earlier test, uncheck the launcher checkbox once (it removes the marker).

1. **Conquerors boot after deferred start** — run `aoe2wxr_selftest.exe`
   (launcher Run Tests) on headset; default 60 s/title. On MOD ON failure the
   ladder is now: `+nohooks` → `+nohooks+noskip` → `… +noxr` → `… +nopump` →
   passive. Logs to read for `age2_x1`: does `Present: first frame` appear and
   does the log reach `runtime: start at first present (xr=1 pump=1)`? If it
   still dies before `Direct3DCreate9(sdk=32)`, the +noxr/+nopump rows say
   whether the XR thread or the pump thread is responsible.
2. **Roll sign + distortion** — default `-1` confirmed correct. Check whether
   the 2026-12-18 FOV fix removed the rotate skew; if residual squish remains,
   try the `aoe2wxr_flat.txt` control and keep the log lines `xr: outbound FOV`.
3. **Virtual cursor in 2D menus** — after returning from a match/table to 2D
   menus/modals, confirm the yellow arrow follows the pointer instead of the
   cursor being invisible.
4. **2D flash watch** — owner "not sure" it recurred. If yes, preserve log:
   `swapchain: Present` counts, `composite: draw failed` / stale texture.
5. **Sync-pixel device check** — with TABLE engaged and real packets flowing,
   verify runtime reads sync (log/visible behaviour). Relay cannot verify this.
6. **Checkpoint 6 comfort judgement** — table still when head still, no swim
   on quick turns, lean right way/amount, horizon level, readable. Only owner
   closes this (FutureGames gate).
7. **Newer fixes check** — table near 0.55 feels right; 2.2 cm crosshair
   size; ENTER/SPACE/X/Y/A/B ignored in match; Run Tests returns to flat
   launcher (MODE_VR=0 cleanup).

---

## 4. Owner decisions outstanding

1. Roll sign A/B report / default choice.
2. ~~Active-hand switch first press~~ — fixed 2026-12-17 (`UpdateRayHit` before
   `UpdatePress`); helper asserts first-press left-hand aim and passes.
3. In-game VR/table menu opener — both-stick click chord recorded, or radial
   sector? Confirm before slice B.
4. Grip deselect rule — release-without-movement vs radial sector (priority
   radial-open > moving panel > deselect recorded).
5. 2D flash — did it recur?
6. EULA auto-accept is implemented (`intro_skip.cpp`); only modal dialogs
   generally remains open.
7. Root `CLAUDE.md` stack pin vs measured Dd7to9 device reality — amend or
   leave as desktop-pin statement?
8. Base game Quest test priority.
9. Double-click gap default vs setting once measured.
10. Table default ownership — launcher UI writes `aoe2wxr_table.txt` vs
    shipped file + in-game Save writing it.

---

## 5. Discipline that has paid for itself

- One change per deploy; verify build stamp line 1 and hashes before reading
  any log.
- Instrument before theorising; screenshots show black for game content —
  owner eyes + logs are instruments.
- Launch helpers via WMI/`explorer.exe`/`run.cmd`, never `Start-Process` from a
  tool shell when the process must outlive the shell (self-test scripts using
  `Start-Process -Wait` deliberately wait).
- A handler must never depend on the thing it exists to unblock
  (EULA-on-`Present`, skip-on-`Present` — each cost a night).
- Measure who listens before sending input (intro fixed by logging
  `GetKeyboardState` calls = 0 and `AVIWnd32`).
- Markers beside exe, settings reported never deleted; clear transient markers
  at start (`tools/clear_markers.h`).
- Peer ports first: `WXRKeyboard`, `HaloCEWXR`, `XeRxKEYs`, runtime Java
  source, `VD2XRAPI05.md`; no synthetic sync ids; no DRM work.
