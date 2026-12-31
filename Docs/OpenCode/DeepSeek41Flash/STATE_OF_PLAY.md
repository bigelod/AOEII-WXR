# State of play – 2026-12-31 update (detail below is the 2026-12-19 refresh)

**2026-12-31 10:30 (both titles now mapped; see WORKLOG):**
- **Both `age2_x1.exe` (Conquerors 1.0c) and `empires2.exe` (Age of Kings 2.0a)
  have real selection, placement, and end-game mapping**; unknown exes still
  fall back safely.
  - Selection: AoC `exe+0x3A5FEC -> Player+0x268 (uint32)`;
    AoK `exe+0x33D160 -> Player+0x1218 (uint8)` (verified 0/1/2/3/4 selected).
  - Placement: AoC `exe+0x3912A0 -> UI+0x1E4 == 7`;
    AoK `exe+0x2633D4 -> UI+0x1E0 == 7` (command G mode = 113 must not match).
  - Summary/Game over: AoC `exe+0x2B4E24` is 1 on overlay + score screen;
    AoK same UI object at `UI+0x1DC` is 5 on the victory/Game-over overlay,
    0 on the menu/Achievements score screen, 4 in active play/placement.
    `UpdatePresentationState` forces FLAT with
    `mode: FLAT (... end-game summary) - MODE_VR=0`; status JSON has
    `summary.active`.
- **GRIP while placing** sends RIGHT-click cancel (`PLACE_CANCEL`, log
  `(grip placement right)`) and keeps the villager selected. Normal map GRIP
  still sends ESC only when selection > 0; HUD GRIP right-click unchanged.
- **Pause/menu flicker** fixed by the short-window present-rate gate
  (`g_recentFps >= 26`); F10 pause stays FLAT with no toggles.
- **Building placement trigger** sends LEFT click while placing (`PLACE`, log
  `(trigger PLACE left)`, no drag). `aoe2wxr_placement.txt` and
  `aoe2wxr_summary.txt` are pc_test-only overrides. Owner confirmed B hotkey is
  only for automation, so gameplay filter stays blocked (Enter/Space/X/Y/A/B).
- Final PC DLL `FEADD676...` (267,264 B) deployed to both Conquerors PC copy
  dirs and the Age of Kings root copy; `pc_test pointer -Title x1` **123/123
  PASS** and `pc_test pointer -Title aok` **123/123 PASS**. Both titles also
  verified live with real offsets/status JSON and raw frame dumps (active,
  placement, victory overlay, score screen, Play Again). **Not yet
  PCVR/device-verified by owner**; device staging still older.

**2026-12-31 01:00 (pause flicker + placement trigger; see WORKLOG):**
- Pause/menu flicker fixed by the short-window present-rate gate; building
  placement trigger wired to left click; 114/114 pc_test (superseded by 123/123).

**2026-12-29 later (agent analysis tooling; see WORKLOG 16:30-16:45):**
- Mod: optional `aoe2wxr_status.json` (gated by `aoe2wxr_analysis.txt`, off by
  default) written atomically once a second with mode/in-game/screen/table/
  camera/xr (valid, frame, age, buttons, sticks, hand positions)/selection/
  pointer/keys; build `7888D686...` (264,704 B), PC pointer-x1 **99/99 PASS**.
- Relay VD2XrAPI05: `-analysisMode` default off; queued frame requests with
  `source=main|panel|menu`, `duration_ms`/`fps`, `timeout_ms`, atomic PNGs,
  atomic `manifest.json`, once-a-second `status.json`, `events.jsonl`, capture
  stall evidence, stale folder cleanup. Fixed PNG Adler-32 checksum bug.
  Build `53C27283...`, selftest + `test_analysis_mode.ps1` PASS.
- **2026-12-30 PCVR test + fix:** owner confirmed 3D table/selection/border
  work, but gauntlets looked oversized and head roll/pitch were wrong on PC
  relay while device was fine. Root cause: relay WGC window capture attached
  at 800x600 menu size; game then reset to 1280x1024 match, WGC clipped to the
  old 800x600 frame pool, so the relay displayed the top-left 64%x59% crop
  stretched over the 102.7x90 quad (~1.6-1.7x zoom). Fixed `capture.cpp` to
  recreate the WGC frame pool on `frame.ContentSize()` change (relay
  `8AC39DB3...`). Reverted temporary 0.62 hand scale (original size now).
- Also added UI-panel trigger rule: over top resource bar, bottom
  command/minimap panel, or middle menu/modal, trigger always sends left click
  even with units selected (`UI_LEFT` in log/status). Mod build `6436958B...`
  installed in PC copy (not re-tested per owner); pointer pc_test now has the
  HUD left-click check.
- **Not yet live-PCVR-verified:** the WGC resize/pitch-roll fix and UI trigger
  rule; analysis frame capture/PNG/manifest metadata in live session; owner
  visual checks of hands/border/selection/grip controls; device staging still
  older `6D18642D...`.
- Existing docs/notes remain historical below.

**Earlier 2026-12-29 items (see WORKLOG for detail):**
- **Roll default flipped to +1** in `src/render/composite.cpp` (marker first
  byte '-' = -1 mirror). Owner report on the 9956F247 device run: with -1
  active the table rolled *with* the head. The 2026-12-19 "default -1
  correct" call was made while +1 was actually running from a stale
  `aoe2wxr_roll.txt=1` marker. Launcher checkbox now `Table roll: mirror to -1
  (unchecked = default +1)`; README updated.
- **Conquerors still fails, but one layer further:** deferred start fixed the
  death inside real `Direct3DCreate9`; MOD ON now reaches CreateDevice, device
  hooks and `Present: first frame`, then dies (~3 s) right after
  `runtime: start at first present (xr=1 pump=1)` with no `xr:` line.
- **Ladder stall:** nohooks / noskip / noxr / nopump / passive all stay alive
  60 s with the log ending at `CreateDevice: 800x600 ...` (before `device
  hooks:`); normal MOD ON does get past CreateDevice. The old ladder nested
  noxr/nopump under nohooks, so they never reached first Present.
- **2026-12-29 device logs 12:34-12:36 (DDDAE9B0):** resume worked across
  relaunches; **The Conquerors boots with MOD ON + noxr (PASS, table up,
  match reached)**; MOD ON and nohooks both crash **inside `bind()`**
  (`socket() returned 280`, `bind() -> fd=280 port=7872 len=16`, no
  `bind() returned`; 0xc0000005 tid = XR init, addr ...F9A8). Next staged
  build `6D18642D…` (234,496 B) logs `mswsock/wshtcpip/ntdll` bases and splits
  the post-bind log, and delays `age2_x1`'s XR init 3 s as a workaround test;
  PC matrix 0 failed of 5 (94/94 pointer, 11/11 menu, 95/95 transform).
  Open: click regression report (laser pointer/scroll) awaiting manual-play
  log; new owner request: one-grip off-table table grab + yaw and two-grip
  scale.
- **2026-12-29 (resume after crash):** selftest now writes
  `selftest_resume.txt` when a hard crash stops the run; after a container
  relaunch, Run Tests resumes at the next row (one row per boot) and carries
  the cumulative counts; deletes it when complete. Staged selftest
  `A943CCCB…` (158,720 B), README `53804120…` (13,619 B); d3d9 `DDDAE9B0…`.
  Tested on PC by seeded resume state (skipped AoK, ran x1 noxr, diagnosis,
  file removed). **Open owner report:** trigger click moving the map instead
  of selecting (possible click/drag regression) — awaiting match log.
- **2026-12-29 device run 10:28 (build 1EEA0B4C):** AoK PASS, roll +1 good.
  **Conquerors MOD ON crash pinned:** `[crash] unhandled code=0xc0000005
  tid=492` (tid = XR init thread) between `xr: WSAStartup ok` and `xr: bind
  ok` — socket()/sockaddr/htons/htonl/bind. Ladder rows then all stalled in
  DXVK `CreateDevice` (post-crash session poisoning); passive failing in the
  selftest contradicts Launch un-modded working — the popup's "problem below
  the mod" was wrong. New staged diagnostics: finer XrInit call logs +
  `ws2_32`/`wsock32` bases; selftest now skips the ladder on a hard crash and
  says the session may be poisoned / relaunch the container. Staged d3d9
  `DDDAE9B0…`, selftest `F7DA935A…`.
- **2026-12-29 (owner answers + opt-in double-click):** owner device test of
  1EEA0B4C confirms **roll +1 good on AoE2 normal**, **both sticks scroll,
  direction correct, 0.20 deadzone good**, and **modifier double-click works
  with 150 ms gap but must not be a launch default** — now opt-in via
  `aoe2wxr_dblclick.txt`. Newest staged d3d9 `1B037AB3…` (233,984 B), README
  `03EC2ED0…` (12,726 B), selftest `41957AAA…`, launcher `9E9A2FFF…`; PC
  matrix 0 failed of 5 — pointer x1/aok 94/94, menu 11/11, transform 95/95.
  Other answers: menu opener = radial sector; grip deselect = release without
  movement; table default = shipped + in-game Save; EULA-only modal dismiss;
  no 2D flash seen; base Quest test after Conquerors boots; root CLAUDE.md
  amended (desktop pin vs measured device stack); FutureGames boundary after
  Milestone 6.
- **2026-12-29 later:** launcher Run Tests now pops a message box when the
  self-test finishes (selftest writes `test_finished.txt` at exit; launcher
  polls, reads, deletes and shows it; process-exit fallback warning).
  Staged selftest `41957AAA…` (155,136 B), launcher `9E9A2FFA…` (123,904 B);
  d3d9 unchanged `1EEA0B4C…` (233,984 B). PC verified end to end (popup text
  read and dismissed by script).
- **Latest staged build `1EEA0B4C…`** (233,984 B) + selftest `E07A1E66…` +
  README `96465CA2…`: adds **modifier double-click** (A + right trigger, X +
  left trigger -> second synthetic InputAPI click after
  `aoe2wxr_dblgap_ms.txt`, default 150 ms) and a **PointerUpdate state
  snapshot fix** (no mid-frame g_state tear; a right-trigger press could use
  the stale left hand) on top of everything below. PC matrix 0 failed of 5:
  pointer-x1 90/90, pointer-aok 90/90, menu both 11/11, transform-x1 91/91.
  Previous same-night builds: `EFE2ED77…` (232,448 B) added **thumbstick map
  scroll** (either stick -> held arrow keys via state hooks + posted key
  messages with auto-repeat; deadzone 0.20, `aoe2wxr_deadzone.txt`; diagonals
  two keys; larger stick wins; PC matrix 0 failed, pointer 78/78,
  transform 79/79); `085E1412…` (229,888 B) + selftest
  `E07A1E66…` (crash filter, exit codes; PC matrix 0 failed), then
  `FBE85971…` (229,376 B): roll default +1, launcher
  `CBA2EA1D…`, selftest `C7CB3AE1…` (noxr/nopump single-variable rows, order
  nohooks → noxr → nopump → noskip → passive), README `0340E91C…`, plus
  instrumentation logs around CreateDevice real call/vtable patch, runtime
  start, XR init steps, pump thread entry, first-present continuation and
  module snapshot. Staged to `Release\Deployables` and `E:\tmp\AOE2`.
- **PC verified on `FBE85971…`:** desktop selftest 2/2 PASS; pc_test
  pointer-x1 64/64; pointer-x1 + transform 65/65.
- **Owed on device:** AoK roll stays level with +1; Conquerors diagnosis from
  the new log lines + noxr/nopump rows; why nohooks/passive stall at
  CreateDevice.

---

Refreshed by OpenCode DeepSeek V4.1 Flash after reading `Docs/OpenCode/TinselAlpha/`
(work of 2026-12-07/08), all of `Docs/general_wxr/`, and re-checking the tree.
HEAD: **`8ebba49`** (2026-12-08 00:51, “Further progress on AoE2 WXR”), working
tree clean. Tags as in the archival docs: **[owner]** stated/verified by the
owner, **[measured]** from a binary/hardware/log, **[code]** read from this
repo, **[runtime]**/**[spec]** from `general_wxr`, **[archival]** carried from a
frozen doc and not re-verified this pass. Untagged = my summary of tagged claims.

---

## 0. Current artefacts (re-hashed 2026-12-19)

| Artefact | Size | SHA-256 |
|---|---|---|
| `build\out\d3d9.dll` | 228,864 | `9956F247497B30E4EB54E02F5129410A39D1354F515A6B03203F9252EA3ACE6C` |
| `Release\Deployables\d3d9.dll` | 228,864 | same - `9956F247…` |
| `Release\Deployables\age2_x1\d3d9.dll` | 228,864 | same - `9956F247…` |
| `Release\Deployables\aoe2wxr_selftest.exe` | 154,112 | `A91CE7A519EF89144DF03D3D5DDC4CD622D8A7D5ABFA48FCED95577C4BF27123` |
| `Release\Deployables\aoe2wxr_launcher.exe` | 122,368 | `E652DBF6F49DEDEB7757DD121F76925241ABE7842CFE045ACED5B120DB85EFB8` (rebuild with new transient markers) |
| `Release\Deployables\README.txt` | 11,655 | `323EE92C5084B1C500653F5EC0280F973332F5D316D220E48147DE9A00F3C52E` |
| `Release\Deployables\aoe2wxr_table.txt` (both slots) | 280 | `E0CD2A9E50059C551ECC0A714A00F0D5831EF7F52424D27BA00BF8F794D3BDCC` (near=0.55) |
| External relay `VD2XrAPI05\Release\VD2XrAPI05.exe` | 621,568 | `B9EBEA61101BED2BFD37B7ECBA06F1761831827E1A69AA3C755F305C4CEC11C1` |
| In-repo relay snapshot `tools\VD2XrAPI05_PreAlpha\Release\VD2XrAPI05.exe` | 606,720 | `463999D03D5C3412CAFA1F63C8916BA3165D7444FD103F7FB815312429592419` (stale 2026-12-02) |

Owner's Quest staging `E:\tmp\AOE2` (re-hashed read-only 2026-12-19): `d3d9.dll`
`9956F247…` both slots, selftest `A91CE7A5…`, launcher `E652DBF6…`, table
config `E0CD2A9E…` (near=0.55), README `323EE92C…`; **no `aoe2wxr_roll.txt`**
(both removed after the owner confirmed the default `-1` is correct).
Earlier on 2026-12-18, `17E927DF…` + selftest `B531083F…` were the device-tested
build. Older lineage: `0ACF0102…` (2026-12-17 pointer/F10), `CEDDA783…`
(2026-12-08 `XrInitAsync`).

> **Note on stale TinselAlpha text.** TinselAlpha's `WORKLOG.md` final
> paragraph names older hashes (`6F09588A…` d3d9 / `6C1374B6…` selftest) as
> staged. The tree, `build\out`, `Release\Deployables` and the staging copy all
> show `17E927DF…` and selftest `B531083F…` (2026-12-18). Older selftest
> notes referring to `BD189E70…` are superseded by the cleanup build. Also
> TinselAlpha's `STATE_OF_PLAY.md`/`NEXT_STEPS.md` were last edited before the
> late-night 12-08 device-debug fixes (deferred pump, `XrInitAsync`,
> responsive 800-wide detection, lean selftest). Where they conflict with this
> page, the code and hashes here win.

---

## 1. The stack

Desktop, proven end to end **[owner][measured]**:

```
age2_x1.exe → cnc-ddraw 7.1.0.0 (renderer=direct3d9, nonexclusive=true)
  → our d3d9.dll → d3d9_real.dll (Microsoft d3d9_real_pc.dll on the 2026 PC)
  → window
```

- The root `CLAUDE.md` pin is the desktop-proven stack. On the 2026 desktop,
  DXVK 1.10.3 as `d3d9_real.dll` fails swap-chain recreation for reasons
  unrelated to the mod (`D3D9SwapChainEx: Failed to recreate swap chain`,
  archival); use Microsoft's DLL for desktop tests. Do not diagnose the mod
  from a DXVK-on-desktop failure.
- **Device (Quest 3) measured stack, 2026-11-30 / 2026-12-08 [owner][measured]:**
  ```
  age2_x1.exe / empires2.exe → Dd7to9 (DxWrapper 1.7) → our d3d9.dll
    → d3d9_real.dll (DXVK 1.10.3, 32-bit) → exclusive fullscreen
    → container display → WinlatorXR capture → headset
  ```
  - Container display was **1400×1400**, changed by the owner on 2026-12-08 to
    **1280×1024** — exactly the game's maximum stock mode. The 1400×1400 canvas
    question is closed by configuration.
  - Every device log says `windowed=0` (exclusive fullscreen) whatever
    `dxwrapper.ini` says. Dd7to9 owns the mode switch; the game's max is
    1280×1024. No `dxwrapper.ini` key raises it: `CustomDisplay*` /
    `DdrawCustom*` ignored; `DdrawOverride*` leaves the game drawing 1:1
    top-left; enlarging our backbuffer is cropped; an additional swap chain
    fails on the fullscreen device (`0x8876086c`). Own-window 1400×1400 probe
    exists (`src/probe_window.cpp`) but is parked.
  - The device `Release\Deployables` copy does **not** contain `dxwrapper-1.7`
    (only the wrapper already in the container image); there is exactly one
    Dd7to9 on device.

**PC relay [owner, 2026-12-07]:** `VD2XrAPI05` release build lives in its own
repo (`D:\Daven Bigelow\Documents\GitHub\VD2XrAPI05\Release\VD2XrAPI05.exe`,
sha256 `B9EBEA61…CEC11C1`, 2026-12-05), run via its `run.cmd -log` (or
`-game-window TITLE` etc.). The in-repo `tools\VD2XrAPI05_PreAlpha` snapshot is
stale (2026-12-02) and is not the test build. Relay gives real Quest poses over
VDXR on the PC; it cannot answer comfort, device frame time, or the sync pixel,
and it does not draw/echo a sync pixel (reads `(5,5)` only for the AER eye).
Do not run relay and UDP Tester together (both want 7872). See
`NEXT_STEPS_TOOLING.MD`.

---

## 2. Milestone truth table

| # | Milestone | Real state | Evidence |
|---|---|---|---|
| 0 | Feasibility / intake | done | archival |
| 1 | Game runs in container | done | **[owner]** |
| A | Binary reconnaissance | done | **[measured]** — DD7 GUIDs absent, palette main path, `GetCursorPos` in imports |
| 2 | Code loads, logs, stamp | **done on device** | **[owner]**; stamp line 1 |
| S3 | Our pixels reach window | **closed on device** | **[owner]** 603 frames, probe visible |
| 3 | Borderless, display-filling | **satisfied by container now** | desktop `windowed=1` via `nonexclusive=true`; device is exclusive fullscreen at 1280×1024 = game max; container resized 2026-12-08 **[owner]**; matches run at 1280×1024 via resolution rule |
| 4 | XrApi 0.5 client | **built; real packets on device** | `src/xr/client.cpp`; device `system=` line + head poses; AoK confirmed manually 2026-12-08 and in the 2026-12-18 selftest (poses PASS); in `9956F247…` XrApi + idle pump start at the first `Present` instead of `Direct3DCreate9` to fix Conquerors (device retest owed) |
| 5 | Sync pixel | **drawn** `RGB(frameId,0,0)`, 10×10, last; absent in flat (`MODE_VR=0`) frames **[code]** | frame ids log-confirmed; corner visually clean **[owner, 2026-11-29]**; **no synthetic sync ids** (owner direction 2026-12-08) — stays 0 until real packets flow; device/relay verification still owed |
| 6 | Tabletop, head tracking locked | **built (6a+6b); NOT closed** | desktop visual confirm **[owner]**; real device poses reach camera (AoK manual play 2026-12-08 at 1280×1024); owner reports table **rolls with head roll** (direction uncertain; roll A/B staged); “table flashes back to 2D” in menus instrumented but unexplained; Checkpoint 6 comfort judgement not yet given |
| S1 | Pointer channel | **write side proven** (desktop + warp measured on device); read side ruled unnecessary by owner | §4 |
| 7 | Laser pointer | **first cut + press logic built** (`src/input/pointer.cpp`, ~740 lines) | §4; **press logic verified on PC** by `tools\pc_test` (64/64 identity both titles, 65/65 transform, 11/11 menu on `17E927DF…`); hand-switch ordering fixed, left menu → F10, FOV/key filter/2.2cm crosshair added 2026-12-17/18; relay/device real-hand visual pass still owed |
| 8 | Floating HUD | not built; specified (free 6DOF panels, grip-at-edge grab, mod-side persistence) | `DECISIONS.md` |
| 9 | Input mapping | partial: stick-click `.`/`H`, trigger=left / grip=right-click first pass; selection-dependent semantics, radials, hands **not built** | **[code]**; `DECISIONS.md` spec |
| S2 | Blit census | **DONE at the D3D9 layer: WHOLE-FRAME verdict** | 2026-12-07 automated run (147 windows, expansion menu+match): exactly 1 `DrawPrimitiveUP` quad (2 prims)/frame in every window, 0 sprite-rect surface updates, `SetTexture` 4/frame; 2026-12-08 base game run (534 windows) identical. Route C dead at the presentation layer → Routes A/B. Raw-DD census would need fallback wrapper, only for formal DD closure |
| 10 | Depth / comfort / settings | not started; table config file is a down-payment | `aoe2wxr_table.txt` with geometry + transform keys; in-game menu not built |
| 11 | Billboards | gated on S2 → now on Route A/B work | S2 whole-frame; Route B scan progress in §5 |

**Milestone 6 is still the project.** Everything else is plumbing proving the
plumbing can exist, plus the device boot/roll/flash questions that sit at
Checkpoint 6.

---

## 3. What the code actually is now **[code]**

`src/` is ~6,100 lines across 13 translation units (plus empty `src/main.cpp`
and `d3d9.def`); the TinselAlpha intake figure was ~4,600 before the
2026-12-07/08 additions. Line counts measured 2026-12-17:

- **`src/d3d9_proxy.cpp` (1,774 lines)** — forwarding; vtable-slot patching
  (O1 check on the slot itself); `CreateDevice`/`Present`/`Reset` hooks;
  device-lost/reset handling; backbuffer logging; **idle pump** now started by
  `StartPumpOnce()` from the `Direct3DCreate9` export (not `DllMain`; marker
  `aoe2wxr_freerun.txt`, 8 s gate); canvas experiment (opt-in, off by default);
  swapchain-`Present` probe hook; **mode decision**: `menuMode = g_srcW < 1280`
  plus `sustainedPresent` = presenting at ≥20 fps for >2 s at 800–1279 wide
  (covers 800×600 / 1024×768-configured matches; menus present nothing, movies
  are 640 wide). Enters TABLE 500 ms after match-like state, leaves FLAT after
  400 ms menu or silence; `CompositeGetRenderFovDeg()` derives the outbound
  7278 FOV pair from `fov_y` and the live frame aspect (`102.68 x 90` at
  1280×1024, `121.28 x 90` at 1920×1080; was hard-coded 90×90) and sends it
  with `g_inGame` every frame (logged on change). **S2 census
  hooks**, marker-gated (`aoe2wxr_census.txt`): `UpdateSurface`(30),
  `UpdateTexture`(31), `BeginScene/EndScene`, `SetTexture`(65),
  `DrawPrimitive`/`DrawIndexedPrimitive`/`DrawPrimitiveUP`/
  `DrawIndexedPrimitiveUP`(81–84), plus `StretchRect`; our own composite draws
  muted; one `CENSUS` line per 60 game presents; absent marker = no patches.
- **`src/xr/client.cpp` (333) + `.h` (65)** — binds 7872 only, drains, parses
  28 floats + frame id + 19 char bool string, normalises quaternions
  unconditionally, writes handshake `Z:\tmp\xr` (or `<drive>:\xrtemp`), reads
  `system`; outbound `7278` = `0 0 <MODE_VR> 0 <actual FOVx> <actual FOVy>`
  (degrees, mono). `XrShutdown()` in `DLL_PROCESS_DETACH` sends
  `0 0 0 0 90 90` and removes handshake `vr`/`input_version` (best effort).
  `XrInitAsync()` runs `XrInit` on its own detached thread off the export;
  `SendFirstFrame` sends one `MODE_VR=0` packet at init to awaken WinlatorXR;
  `EnsureInputApiClient()` lazily does `WSAStartup`/handshake at first actual
  InputAPI use (not thread start). **No socket/DLL/thread work under loader
  lock** — the C19 lineage extended for the 2026-12-08 device findings.
- **`src/render/composite.cpp` (797) + `table.cpp` (128) + `table.h` (92)** —
  frame→texture→quad; 1.6×1.2 m table, eye height **1.50 m**, `fov_y=90`,
  `table_y=0.75`, `table_near=0.55` (was 0.35; moved 20 cm farther 2026-12-18,
  shipped configs updated too); config `aoe2wxr_table.txt` re-read on
  timestamp change. Transform keys added 2026-12-07: `table_x`, `table_z`
  (signed centre offsets), `table_yaw` (deg, clamp ±180, + turns far edge
  toward +X), `table_scale` (clamp 0.3–3.0, ≤0 rejected); shared
  `TableCentre/HalfW/HalfD/ToLocal/ToWorld` so renderer and pointer cannot
  drift. Identity defaults keep old configs identical. Explicit viewport/
  scissor save/restore; `D3DSBT_ALL` state block opt-in
  (`aoe2wxr_stateblock.txt`) after C14. Crosshair rotates with table and is
  now 2.2 cm (s=0.011; was 4.4 cm). `CompositeGetRenderFovDeg()` exposes the
  true projection angular extent for outbound 7278 (C7).
  Launcher does **not** write `aoe2wxr_table.txt` yet (grep: no `table_` in
  `wxr_launcher.cpp`) — every slot ships the same shipped file.
- **`src/input/pointer.cpp` (686) + `.h` (62)** — ray→table→pixel; single
  pointer owner chosen by pressing hand (right wins if both, stable; a press
  locks its hand for the press duration); yellow crosshair; 8 px edge margin
  clamped; `ClipCursor` held twice a second only while game foreground;
  right-stick click tap `.` (VK_OEM_PERIOD) / hold ≥400 ms `H`; **relay-copied
  press logic** (2026-12-07): armed press (hand travel >1.5 cm converts to
  drag; `kDragTravelMetres`), click commits on release at the **press pixel**,
  double-click reuse within 700 ms and 32 px of last click pixel from same
  hand, press channel chosen at press: idle game = posted messages, presenting
  match = InputAPI `M,<L>,<R>,false,false,false` (all-false release; previous
  code never sent release), posted down/up min 30 ms; `ReleaseAllPresses` on
  pose-stream loss; **one hand clicks at a time** — while any press held, other
  press attempts refused and latched until physical release; **drag is
  ground-only** (owner): sprite presses click-only, ground drags follow the
  ground projection (separate `g_groundPx/Py` from surface hit, seam for Stage
  11) until release; borders clamped even mid-drag. Mapping today is still
  first pass trigger=left, grip=right-click; selection-dependent mapping and
  table-move gestures not built.
- **`src/input/msg_hook.cpp` (471) + `.h` (47)** — `PeekMessageA`/`GetMessageA`
  instrumentation; `KeyTap` posted messages + `KeyPulse` `GetKeyboardState`
  pulse; exported. **Gameplay key filter (2026-12-18):** while `AeInGame()`,
  ENTER, SPACE, X, Y, A, B are swallowed from message queue and zeroed from
  the key-state APIs (menus unaffected; logs `key-filter: gameplay ignores
  vk=0x..`).
- **`src/input/intro_skip.cpp` (532) + `.h` (55)** — posted `VK_RETURN` + left
  click to the `AVIWnd32` movie window; own thread, never from `Present`;
  lazy InputAPI client setup (`EnsureInputApiClient`) at first actual use;
  deletes stale `input_version`; passive mode writes no version/input_version
  and sends no packets.
- **`src/input/cursor_hook.cpp` (290)** — hooks installed, game calls
  `GetCursorPos` zero times (both exes); kept as instrumentation.
- **`src/input/mouse_probe.cpp` (130)** — debug square/clicks, desktop only.
- **`src/log.cpp` (146)** — stamp line 1, rotates to `aoe2wxr.prev.log`,
  critical section never deleted, flushed per line; nothing important deferred
  to `DLL_PROCESS_DETACH`.
- **`src/monitor.cpp` (120), `click_script.cpp` (101), `probe_window.cpp`
  (126)** — desktop test helpers: display restore, scripted clicks, own-window
  capture premise test (parked).

**Build / deploy:** `build\build.bat` (VS2022 Community x86, Release,
`/MT /GS- /W4`, prints sha256) → `build\out\d3d9.dll`.
`build\deploy.ps1` has freshness guard (refuses binary older than newest
source) and SHA-256 match to targets. Builds run clean at `/W4` except one
pre-existing C4189 in selftest noted 2026-12-07.

**Tools (`tools/`):**
- `launcher/wxr_launcher.cpp` (121,856-byte exe, `8E7BACB5…`): creates
  `freerun` marker on launch, clears transient markers, reports settings;
  **table-roll checkbox** (`Table roll: flip sign to +1`, unchecked = default
  −1) writes/removes `aoe2wxr_roll.txt` in both title folders at launch and
  before Run Tests.
- `selftest/wxr_selftest.cpp` (lean rewrite 2026-12-07, auto-bisect
  2026-12-08; current 153,600 bytes, `B531083F…` + CleanupXrSession) — one MOD ON run per installed title;
  writes freerun + click script; clicks recorded 800×600 menu→skirmish path to
  reach TABLE; desktop pose sweep (fwd-span pose gate, roll reported only);
  auto-bisect on MOD ON failure: `+nohooks` → `+nohooks+noskip` → `passive`,
  reporting `DIAGNOSIS: <title> boots with <config>`; markers cleared at start
  and end; summary `selftest_summary.txt` beside exe + raw logs preserved; no
  dialogs; wait defaults **45 s desktop / 60 s headset** (optional numeric arg
  overrides; legacy `quick`/`auto` accepted and ignored except numbers); device
  menu-only run reports poses `SKIP - menu only` instead of FAIL.
- `clear_markers.h` — shared transient-marker list (now includes census) and
  settings report list.
- `census_run.ps1`, `census_report.ps1`, `census_clicks.template.txt` — S2
  automation (hash-check deployed vs built DLL, auto-skirmish clicks, parse
  `CENSUS` lines, verdict). `census_run.ps1` parameterised for `-ExeRel
  empires2.exe`.
- `scan_strings.py`, `bp_trace.cpp` — Route B static scan (pefile+capstone;
  IDA Free 9.4 is GUI-only here) and next-probe scaffolding.
- `tools/pc_test/` — unattended synthetic PC test helper (2026-12-17):
  `xr_synth.cs` (100 Hz XrApi 0.5 stream + 7278/7728 capture + table-geometry
  aim + display restore), `pc_test.ps1` (pointer/menu scenarios, hash check,
  relay `-selftest` preflight, marker/table backup-restore), `run_pc_matrix.ps1`
  (pointer both titles + menu both titles + transform x1), `README.md`.
- `input_test`, `pc_pose.ps1`, `pc_shot.ps1`, `test_runner`, `launcher`.
- `tools/VD2XrAPI05_PreAlpha/` — stale 2026-12-02 snapshot; canonical relay is
  external.

---

## 4. Input — measured channels and owner design

Proven channels **[owner][measured][code]**:

| Action | Shipped channel | Evidence |
|---|---|---|
| Cursor position | `SetCursorPos` warp from ray; `ClipCursor(NULL)` first; edge-margin clamp | works in container when runtime mouse off; `MODE_VR=1` turns it off **[owner measured]** |
| Clicks in a live match | XrApi InputAPI `M,<5 bools>` on 7728 (latching, comma booleans e.g. `M,true,false,false,false,false`) | commands units **[owner]**; release form now sent (all-false), old code latch-only |
| Clicks/keys in menus, movies | **posted** `WM_LBUTTON*` / `WM_KEYDOWN` to game/movie window | InputAPI clicks 46 sent/0 arrived at menu pump (C20); posted verified both titles incl. passive |
| Hotkeys in a match | `KeyTap` post + `GetKeyboardState` pulse (`KeyPulse`) | `msg(get): key-down vk=0x48` logged; our pulse wins, returns TRUE on real-call failure |
| Mouse *read* | **not needed** — pointer only writes **[owner]** | `GetCursorPos` called 0× both exes; `WM_MOUSEMOVE` 0× in `age2_x1` match; dynamic DInput string exists in expansion but module never loads (C10) |

- **InputAPI wire note:** AoE2's working form is the comma-boolean
  `M,true,false,false,false,false` (initial DeepSeek notes); the runtime's
  `T/F` form is documented in `WINLATORXR_DESC.md` and works for shipping
  clients. Our code uses comma booleans (`pointer.cpp:236`,
  `intro_skip.cpp:136`). InputAPI keyboard (`K,`) does **not** reach this
  game — `K,9`/`K,36` ignored; keyboard uses posted messages + `GetKeyboardState`.
- **Button indices:** 0 L-grip, 1 L-menu, 2 L-stick-click, 3–6 L-stick
  directions, 7 L-trigger, 8 X, 9 Y, 10 A, 11 B, 12 R-grip, 13 R-stick-click,
  14–17 R-stick, 18 R-trigger, 19 IS_IMMERSIVE, 20 IS_SBS. String is 19 chars;
  flags separate token (see `XRAPI_V0_4_DESC.md` §3). Our client collects
  19+ chars / ignores trailing tokens.
- **Scroll block is unconditional** (not drag-only): pointer held ≥8 px inside
  frame on every ray hit and every click (`aoe2wxr_edgemargin.txt` overrides,
  0 disables); `ClipCursor` inside same margin twice a second while foreground,
  released when game not foreground.
- **Owner-specified interactions, code status checked 2026-12-17:**
  - **Not built:** trigger semantics by selection state (selected → right-click,
    UI → left, none → left); grip priority (radial-open > moving panel >
    deselect); two-grip yaw+scale; Y/B paged radials; gauntlet/ghost hands with
    edge-proximity grab; table transform menu/grips (slice B).
  - **Built:** stick-click `.`/`H`; left menu button → F10 in-game main menu
    (`KeyTap`+`KeyPulse`, added 2026-12-17); EULA auto-accept in
    `intro_skip.cpp` (`EulaThread` clicks the dialog's `Accept` button; log
    `eula: accepted automatically`, previously mislabelled not-built); table
    config; `TABLE`/`FLAT` mode switching `MODE_VR`; eye height 1.50;
    single-owner pointer with fresh-hit ordering before `UpdatePress`; press
    logic/drag rules above; roll sign switch `aoe2wxr_roll.txt` (default −1).
- **Marker files** (beside exe): `aoe2wxr_freerun.txt` (idle pump; launcher
  sets), `passive`, `nohooks`, `nodraw`, `verbose`, `noskip`, `keytest`,
  `clicks`, `census`, `stateblock`, `canvas`, `noprobe`, `probe`, `redtest`,
  `nofocus`; settings never deleted: `roll`, `monitor`, `edgemargin`, `table`,
  `spoof`, `flat`, `fullscreen`. Full list in `tools/clear_markers.h`.

---

## 5. Device evidence and the current unknowns

**Earlier (2026-11-30) [archival]:** AoE2 boots, skips intro, draws table and
tracks head in every mode on device; sync corner clean; frame rate “great”.
`age2_x1` died pre-device in active mode; C19 deferred `WSAStartup` from
`DllMain`. AoE2 and expansion desktop logs identical line-for-line.

**2026-12-07/08 TinselAlpha pass (all in its `WORKLOG.md` and this tree):**

1. **S2 D3D9 census** — expansion auto-skirmish run (210 s) and base-game run
   (150 s) both produced **WHOLE-FRAME** verdict: every captured window has
   exactly 1 quad draw/frame; zero sprite-rect updates. Route C dead at D3D9
   presentation layer. `census_report.ps1` verdict fixed; parser tested on
   synthetic logs.
2. **Route B static scan** — `age2_x1` and `empires2` have identical Genie
   engine method strings but different addresses. `scr_game::draw` string push:
   `age2_x1` `0x0052224B`, `empires2` `0x004E201B`. Sprite core identified by
   9 call sites with `add esp,34h` and 13-arg prototype: `age2_x1` `sub_5589E0`,
   `empires2` `sub_4A7AC0`. The `draw_frame_3d_square_front/back` functions
   draw only square outline (GDI lines), not the sprite blit; the projection
   helper (`age2_x1` `0x5858A0` / `empires2` `sub_4824C0`) computes
   world→screen, not the blit. Next IDA target: per-object loop inside
   `scr_game::draw`'s phases. SWGB exes (`E:\tmp\Q3Mods\SWGB\Game\
   Battlegrounds.exe` and `battlegrounds_x1.exe`) share the same strings and
   xref counts; addresses must be re-derived per binary; SWGB still gated on
   AoE2 Milestone 6.
3. **Base game unparked (2026-12-07 evening)** — `empires2.exe` startup
   failure was specific to the old install/config; with a fresh test copy
   (Dd7to9 + Microsoft d3d9) it boots, the mod loads, and it reaches the menu.
   Automated debugger trace `tools/bp_trace.cpp` showed all DirectDraw gates
   return 0 and no MessageBox site hit. Desktop parity completed same night:
   selftest QUICK **3/3 PASS**, menu pointer posted channel PASS, skirmish
   reach PASS (clicks template, 1920×1080 backbuffer), census PASS
   (534 windows, whole-frame). **Remaining base unknowns:** in-match InputAPI
   click path (desktop has no 7728 listener) and `empires2` on Quest
   (untested).
4. **First device test (2026-12-08 ~00:00)** — **Age of Kings: PASS** on
   everything except poses, which was expected design: run stayed in menu where
   `MODE_VR=0` stops pose stream; selftest fixed to report `SKIP - menu only`
   on device when TABLE never reached. **The Conquerors: total FAIL** — stamp
   line present (DLL loaded), zero `Direct3DCreate9` calls, process exits
   cleanly at ~2.06 s.
5. **Conquerors diagnosis chain (2026-12-08 00:00 → 00:42):**
   - Log showed clean shutdown at 2.06 s, zero `Direct3DCreate9`, pre-C19
     signature. Root cause candidate: `SkipWatchThread` still did `WSAStartup` at
     thread start, which can run under loader lock. Fix: lazy
     `EnsureInputApiClient()` at first actual use. Retested — **still dies**.
   - Selftest gained automatic bisect (no manual marker work on headset).
     Device run: **boots ONLY in passive**; `nohooks` and `nohooks+noskip`
     both die at ~2.1 s → hooks and skip/EULA threads exonerated.
   - Suspect: pump thread created in `DllMain` calling `timeBeginPeriod`
     (winmm load) under loader lock. Fix: `StartPumpOnce()` from
     `Direct3DCreate9` export; also added `SendFirstFrame` and sustained-800
     TABLE detection (needed because an 800×600 match never triggered the old
     `width<=800` rule, leaving `MODE_VR=0` and sync 0). Rebuilt `E2847D54…`,
     desktop smoke 2/2 PASS, device retest — **Conquerors still dies**.
   - Remaining active-only code before SDK log line: inline `XrInit()` in our
     `Direct3DCreate9` export (WSAStartup/bind/thread on game init thread at
     exact death moment). Fix: **`XrInitAsync()`** — `XrInit` on a detached
     thread from the export. Rebuilt **`CEDDA783…`**, staged both slots + PC
     test copy, desktop smoke 2/2 PASS. **No device retest of this build has
     been recorded yet.**
   - On the same 00:42 run **AoK manually played and confirmed XR mode + TABLE
     at 1280×1024 with real packets from 25.18 s** [owner][measured].
   - **Roll:** owner reported the table rolls with head roll, direction
     uncertain; log proves sign `-1` (mirror) was active; `aoe2wxr_roll.txt = 1`
     staged in both slots for A/B comparison (delete file to restore code
     default −1). Owner to report same-way vs opposite under each sign.
6. **Container resized 1400×1400 → 1280×1024 on device [owner, 2026-12-08].**
   PC test copy also configured 1280×1024 and verified both titles reach
   `mode: TABLE (1280x1024 …)` via click script.
7. **PC automation 2026-12-17 — `tools\pc_test` built and run.** Synthetic
   XrApi runtime + WMI launch + log/wire assertions; matrix results on
   `CEDDA783…`: pointer x1 62/62, pointer aok 62/62, menu x1 11/11, menu aok
   11/11, transform x1 63/63, relay `-selftest` PASS each run; cleanup verified
   (no processes/markers left, table config restored). Its finding — first
   press switching active hand used the previous active hand's hit pixel — was
   **fixed later same day** (`UpdateRayHit` before `UpdatePress`), and the left
   menu button → F10 was added; final build `0ACF0102…` re-verified by the
   same matrix (0 failed runs, pointer 62/62 both titles, transform 63/63,
   menu 11/11 both; `left trigger uses left-hand aim on first press` and
   `left menu button -> F10` PASS on both).
8. **Self-test rewritten lean (2026-12-08)** — old DeepSeek-era multi-config
   harness replaced: one MOD ON run per title, freerun + click script, desktop
   pose sweep, log checks, auto-bisect ladder on failure, marker cleanup, no
   dialogs. Desktop smoke 2/2 PASS, exit 0, no markers left. Current binaries
   in `Release\Deployables` and staging: selftest `B531083F…` (2026-12-18:
   cleanup path fix + `CleanupXrSession()` sends MODE_VR=0 to 7278 and deletes
   `vr`/`input_version` after each run and at exit), d3d9 `17E927DF…`.
9. **Device test report 2026-12-18 (owner):** Run Tests works; XrAPI was not
   shut down on exit so the launcher reappeared in full PCVR mode (stretched);
   default table too close; table still distorts as view rotates; yellow
   crosshair too big; ignore ENTER/SPACE/X/Y/A/B during gameplay. Fixed same
   day in `17E927DF…` + selftest `B531083F…`: `XrShutdown`/self-test cleanup,
   `table_near=0.55`, FOV outbound actual (`102.68x90` / `121.28x90`) instead
   of hard-coded `90x90`, crosshair 2.2 cm, gameplay key filter; PC matrix
   64/64 both pointer, 11/11 both menu, 65/65 transform, 0 failed; cleanup
   verified with a 7278 UDP capture.
10. **Device logs from 2026-12-18 23:54 (`E:\tmp\AOE2\DeviceTest`, build
    `17E927DF…` + selftest `B531083F…`)** — owner supplied the copied logs and
    confirmed **default roll `-1` is correct**:
    - **AoK PASS on device**: full boot, intro skipped, table up, poses PASS
      (10 camera lines, fwd span 0.47); `xr: outbound FOV 102.68 x 90.00 deg`
      at 1280×1024 (106.26 at 800×600) confirms the C7 FOV fix is live;
      `key-filter: gameplay ignores vk=0x0D` fires in the match; near=0.55 in
      the table line.
    - **The Conquerors still FAILS MOD ON**: all active modes (`on`, `nohooks`,
      `nohooks+noskip`) died at ~2.1 s immediately after `real d3d9: … -> …`
      and before `Direct3DCreate9(sdk=32) -> …`, with zero `xr:` lines; passive
      booted (CreateDevice, first Present, clean exit). This disproves the
      earlier WSAStartup/loader-lock and async-init theories: `XrInitAsync`
      was already in place and it still died. Passive differs from
      active+nohooks+noskip only by **not starting the XR init thread and the
      idle pump thread** (both were started inside the `Direct3DCreate9`
      export). Fix attempt in `9956F247…`: **remove both starts from the
      `Direct3DCreate9` export and call `StartRuntimeOnce()` at the first
      `Present`**, after the game owns a live device. Added diagnostic markers
      `aoe2wxr_noxr.txt` / `aoe2wxr_nopump.txt` and two extra selftest bisect
      modes (`MOD ON + nohooks + noskip + noxr`, `… + nopump`) so the next
      device run identifies which component still matters if Conquerors still
      fails. Desktop selftest 2/2 PASS and PC matrix green on `9956F247…`.
    - **Roll log text was wrong**: `composite.cpp` printed `aoe2wxr_roll.txt
      present/absent` from `rollSign < 0`, so a `1` marker logged "absent" and
      an absent marker logged "present". Fixed to report the actual marker
      state/value. The log at 23:54 ran with **roll sign +1** because staging
      still had `aoe2wxr_roll.txt = 1` (launcher log: `roll: +1 (…=1) written`).
      Owner confirmed default `-1` is correct; both staging markers deleted,
      so the launcher checkbox now starts unchecked and default `-1` is in
      force.
    - **Virtual cursor in 2D/flat mode** (owner: "mouse cursor is invisible
      after title screen when we return to 2D mode for UI menus etc."):
      `composite.cpp` now hides the OS cursor once for the mod's whole life
      (`HideOsCursorOnce`) and draws its own pointer in both presentations —
      the 2.2 cm yellow table square, and a small yellow arrow with dark
      outline in the FLAT/fullscreen branch at the real OS cursor's client
      position, fitted and roll-rotated through the same canvas transform.
      Logs `composite: flat virtual cursor drawn at client (x,y) -> canvas
      (x,y)`. Verified path on PC (pointer 64/64 both, menu 11/11 both incl.
      menu logs `flat virtual cursor drawn at client (400,300)`), transform
      65/65, 0 failed; device eyes still owed.
    - **Selftest is still used**: the launcher's Run Tests button launches
      `aoe2wxr_selftest.exe`; keep both deployed. New selftest `A91CE7A5…`
      adds the noxr/nopump ladder and still clears markers/cleanup.

**Still unproven / ordered by cost:**

1. **Device verification of `9956F247…` + `A91CE7A5…`:** Conquerors must boot
   MOD ON (deferred XR/pump start at first Present); if it still dies, the
   selftest's new +noxr / +nopump rows identify which of the two threads is
   the trigger. AoK: confirm 0.55 m table distance, FOV/distortion gone,
   2.2 cm crosshair, virtual arrow cursor in 2D menus (no more invisible
   cursor), gameplay ENTER/SPACE/X/Y/A/B ignored, and Run Tests returns to
   flat launcher.
3. **The 2D flash** — “not sure” it recurred; instrumented lines (`swapchain:
   Present` counts, `composite: draw failed`, stale texture rebuild) remain the
   arbiter if device log shows it.
4. **Sync pixel on device** — drawn and corner clean before, but the new
   packet-flow path (`TABLE`/`MODE_VR` fix, `SendFirstFrame`) and relay cannot
   verify actual sync id reading; device verification owed after Conquerors
   boots.
5. **Pointer press logic — verified synthetically on PC 2026-12-19.**
   `tools\pc_test` passed 64/64 pointer checks on both titles (65/65 with a
   transformed table) and 11/11 menu checks on `9956F247…`, including outbound
   FOV matching render aspect, gameplay key filter (posted X swallowed), and
   the flat virtual cursor path (menu log: flat virtual cursor drawn):
6. **Table transform** — pointer math + config/composite reporting verified on
   PC synthetic (2026-12-18: yaw 35°, scale 1.15, x 0.10, z −0.05, 65/65);
   transform maths harness passed (`TABLE TEST PASS`); **visual quad rendering
   with a non-identity table still needs owner eyes/relay**. Launcher still
   does not write `aoe2wxr_table.txt` (config edited/restored only by tests).
7. **Base game device test** — `empires2` on Quest; in-match InputAPI click
   path on base (desktop has no 7728 listener).
8. **S2 at raw DirectDraw layer** — only if formal DD-level closure wanted;
   D3D9-layer whole-frame already kills Route C there.

---

## 6. Divergences / stale-doc register (condensed; full detail in TinselAlpha `DIVERGENCES.md` T1–T10)

- **T1 (DeepSeek §3 stale):** this page §3 is the current code shape; old
  `STATE_OF_PLAY` history is archival.
- **T2 (root `CLAUDE.md` pin vs device):** root `CLAUDE.md` pins cnc-ddraw
  7.1.0.0 + `renderer=direct3d9` + `nonexclusive=true`, true for desktop;
  measured device is Dd7to9 exclusive fullscreen at 1280×1024 (see §1). Trust
  the log line on device; root `CLAUDE.md` amendment is owner's call.
- **T3 (`PC_INPUT.md` vs AoE2 shipped channels):** general rule forbids
  `SendInput`, `mouse_event`, `keybd_event`, posted `WM_*`, cursor warps.
  AoE2 ships posted messages (keys/menu clicks/movie skip) and `SetCursorPos`
  warps, each measured necessary on this game's pump; recorded as scoped
  exceptions, not a repeal. New input work should prefer in-process
  state/consumer where reachable (e.g. `GetKeyboardState` hook).
- **T4 (pointer read channel):** DeepSeek C2b (IAT-hook `GetCursorPos`) was
  falsified by zero calls; owner ruled read channel unnecessary (write side
  only). `cursor_hook.cpp` remains instrumentation.
- **T5 (C items):** still live C4, C5, C7, C10, C12, C13, C14, C15, C16–C18,
  C19, C20, C21, C22. Resolved/superseded: C2a (state hook instead of
  `keybd_event`; stick-scroll spec vs code now covered by sustained-present
  detection), C2b (T4), C2c (moot), C11 (superseded by C12). There is no C9 in
  the original numbering (preserved).
- **T6 (owner spec vs code):** `DECISIONS.md` is requirements, not status;
  radials/hands/table-move grips/trigger semantics/menu slice B still not
  implemented as of 2026-12-17. EULA auto-accept and left-menu → F10 are
  implemented (corrected 2026-12-17).
- **T7 (ClaudeCode status lists):** archival `PROJECT_PLAN` tick-list and
  `CURRENT_STATUS` are stale; design content (mono argument, billboard routes,
  pointer arbitration, HUD slicing) remains settled reference.
- **T8 (general_wxr move 2026-12-05):** haptics corrected to amplitude/level,
  not duration (`XRAPI_V0_4_DESC.md` §4 verified runtime source 2026-12-02);
  relay canonical external release (see §0); in-repo PreAlpha snapshot stale.
  One residual general_wxr inconsistency was fixed 2026-12-17:
  `DEVELOPMENT_ADVICE.MD` symptom row now says non-zero level on 7278.
- **T9 (shared layer intention):** FutureGames intend one shared integration
  surface + thin adapter for Genie-engine titles; current code is mostly
  folder-separable but not yet a library or adapter boundary. Acceptable
  pre-Milestone-6; record the AoE2 commit when SWGB starts.
- **T10 (tree litter):** `src/main.cpp` is 0 bytes (harmless, not built);
  `tools/VD2XrAPI05_PreAlpha` snapshot; `Exrtemp/version` (`0.5`) is a desktop
  fallback handshake leftover in repo root; test copy binaries not tracked
  outside `Release`. Not defects.

**General_wxr application note:** the relay docs (`VD2XRAPI05.md`,
`DEVELOPMENT_ADVICE.MD`) now describe the external relay; run the canonical
release, not `tools/VD2XrAPI05_PreAlpha`, and never use the relay to answer
comfort/frame-time/sync-pixel questions.
