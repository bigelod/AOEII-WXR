# State of play — 2026-12-07 (Tinsel Alpha intake)

Tags as in the archival docs: **[owner]** stated/verified by the owner,
**[measured]** from a binary or hardware, **[code]** read from this repo,
**[runtime]**/**[spec]** from `general_wxr`, **[archival]** carried from a
frozen doc and not re-verified by me. Untagged = my summary of tagged claims.

HEAD at intake: `f407623` (2026-12-05). The last AoE2-mod code commit is
`0cbef95` (2026-12-01, "Progress on display in-game"); everything since is
the `VD2XrAPI05` relay (canonical release in its own repo,
`D:\Daven Bigelow\Documents\GitHub\VD2XrAPI05\Release\VD2XrAPI05.exe`
**[owner, 2026-12-07]**; the in-repo `tools/VD2XrAPI05_PreAlpha/` is a
2026-12-02 snapshot — T8) and `general_wxr` refreshes **[code]**.

---

## 1. The stack — desktop and device are no longer the same story (T2)

Desktop, proven end to end **[owner][measured]**:

```
age2_x1.exe → cnc-ddraw 7.1.0.0 (renderer=direct3d9, nonexclusive=true)
  → our d3d9.dll → d3d9_real.dll → window
```

- Device pin is DXVK 1.10.3, 32-bit, as `d3d9_real.dll` **[owner]**.
  For *desktop testing* Microsoft's `d3d9.dll` (shipped in the install as
  `d3d9_real_pc.dll`) is the right renderer: DXVK 1.10.3 on a 2026 NVIDIA
  driver logged `D3D9SwapChainEx: Failed to recreate swap chain`
  **[archival, WORKLOG 2026-11-29]**. Do not diagnose the mod from a
  DXVK-on-desktop failure.
- Early on, desktop and device logs were identical line for line
  **[owner]** — Wine/Box86/container introduced no difference *in that
  path*. That claim is path-specific; later findings (below) qualify it.

Device, as measured 2026-11-30 **[measured, WORKLOG/C16–C18]**:

- Container display was **1400×1400**, changed by the owner 2026-12-08 to
  **1280×1024** (exactly the game's maximum stock mode); the game runs
  **800×600 exclusive fullscreen at the menu** (`windowed=0` in every
  device log, whatever `dxwrapper.ini` says), matches up to 1280×1024.
- The wrapper in the container is **Dd7to9 (DxWrapper 1.7)**, not the
  cnc-ddraw beside the exe; the `dxwrapper-1.7` folder was never copied
  to the headset — only `Release\Deployables` was **[owner]**.
- Dd7to9 sets the display mode from the game's own request; the game's
  maximum is **1280×1024**, which is therefore the quality ceiling on
  device. No `dxwrapper.ini` key raises it: `CustomDisplay*` and
  `DdrawCustom*` are ignored; `DdrawOverride*` enlarges the device but
  the game draws 1:1 top-left and never leaves the movies (C16).
- Enlarging our backbuffer does not help either: Dd7to9 presents only
  the game's rectangle of it (C17, decisive red-fill test). An
  additional-swap-chain canvas fails on the fullscreen device
  (`0x8876086c`) and is moot there (C18). **1400×1400 as a game canvas
  is closed as a configuration problem**; it would need our own window/
  swapchain that the runtime captures — `src/probe_window.cpp` tests the
  premise, result not recorded in the archival docs.

## 2. Milestone truth table (corrected)

| # | Milestone | Real state | Evidence |
|---|---|---|---|
| 0 | Feasibility / intake | done | archival |
| 1 | Game runs in container | done | **[owner]** |
| A | Binary recon | done | **[measured]** — DD7 GUIDs absent, palette main path, `GetCursorPos` in imports |
| 2 | Code loads, logs, stamp | **done on device** | **[owner]** |
| S3 | Our pixels reach window | **closed on device** | **[owner]** 603 frames, probe visible |
| 3 | Borderless, display-filling | provisional by config | desktop `windowed=1` via `nonexclusive=true`; device is fullscreen (expected, C18); sync corner visually clean **[owner, 2026-11-29]** |
| 4 | XrApi 0.5 client | **built, synthetic-verified on desktop; real packets on device** | `src/xr/client.cpp`; device `system=` line + head poses in logs **[measured]** |
| 5 | Sync pixel | **drawn** `RGB(frameId,0,0)`, 10×10, last; absent on flat (`MODE_VR=0`) frames **[code]** | log-confirmed ids; corner clean **[owner]** |
| 6 | Tabletop, head tracking locked | **built (6a+6b); NOT closed** | desktop visual confirm **[owner]**; device pose reaches camera **[measured]**; "flashes back to 2D" instrumented, unexplained — Checkpoint 6 comfort judgement still owed |
| S1 | Pointer channel | **write side proven** (desktop + warp measured on device); read side unnecessary by owner's ruling | see §4 |
| 7 | Laser pointer | **first cut built** (`src/input/pointer.cpp`, 381 lines) | click semantics partially implemented — see §4 |
| 8 | Floating HUD | not built; specified (free 6DOF panels, grip-at-edge grab, mod-side persistence) | **[owner]** via DECISIONS/WORKLOG |
| 9 | Input mapping | partially: stick-click `.`/`H`, grip=right-click; radials **not built** | **[code]** |
| S2 | Blit census | **done at the D3D9 layer: WHOLE-FRAME verdict** | automated run 2026-12-07 (147 windows, menu+match): exactly 1 quad draw/frame in every window, 0 sprite-rect updates. Route C dead at presentation layer → Routes A/B. Raw-DD census (fallback wrapper) only if formal DD-level closure is ever wanted |
| 10 | Depth/comfort/settings | not started (table config file exists — a down-payment) | **[code]** `aoe2wxr_table.txt` |
| 11 | Billboards | gated on S2 | — |

**Milestone 6 is still the project**, exactly as both predecessors said.
Everything since is plumbing proving the plumbing can exist, plus one
unexplained device symptom (2D flash) sitting at Checkpoint 6.

## 3. What the code actually is now **[code]**

`src/` is no longer the ~500-line probe of DeepSeek's §3 (that section is
stale, T1). At intake, ~4,600 lines across 13 translation units plus
`tools/` (launcher, self-test, input probe, `VD2XrAPI05_PreAlpha` relay
snapshot — canonical build external, T8):

- `d3d9_proxy.cpp` (1331 lines) — forwarding, vtable-slot patching
  (O1 fix in), `CreateDevice`/`Present`/`Reset` hooks, device-lost/reset
  seam (O4), backbuffer logging (O5), **idle pump** (presents when the
  game goes silent ≥120 ms; launcher-written `aoe2wxr_freerun.txt`),
  canvas experiment (opt-in, off), swapchain-`Present` probe hook,
  `TABLE`/`FLAT` mode decision (resolution + present-activity → `MODE_VR`).
- `xr/client.cpp` (256) — bind 7872 only, drain, normalise quaternions,
  19-char button string, outbound `0 0 <MODE_VR> 0 <fovx> <fovy>` per
  frame; handshake dir is `Z:\tmp\xr` or `<drive>:\xrtemp` derived from
  our own module path. **No `WSAStartup` under loader lock** (C19 fix:
  socket setup moved to the skip thread).
- `render/composite.cpp` (705) + `table.cpp` (89) — frame→texture→quad;
  1.6×1.2 m table, eye height **1.50 m** (owner's shipped default, in
  code), `aoe2wxr_table.txt` re-read on timestamp change; explicit
  viewport/scissor save-restore; `D3DSBT_ALL` state block is **opt-in**
  (`aoe2wxr_stateblock.txt`) after C14 (`bool = -1`). Since 2026-12-07
  the table also has a transform in that file — `table_x/z/yaw/scale`
  (identity defaults; shared `TableToLocal/ToWorld` helpers used by both
  composite and pointer; maths-harness verified, visual check via relay
  still owed). In-game menu/grip gestures are the next slice.
- `input/` — `pointer.cpp` (ray→table→pixel, single owner = pressing
  hand, yellow crosshair, 8 px edge margin, stick-click `.` tap / `H`
  hold; since 2026-12-07 also relay-copied press logic: armed press with
  1.5 cm click/drag dead-zone, click commits at press pixel, 700 ms
  double-click reuse within 32 px, real InputAPI/posted press+release.
  **Drag is ground-only** (owner): sprite presses click-only, ground
  drags follow the table plane until release, borders clamped even
  mid-drag. Surface enum seam exists; billboards do not, so every hit
  is ground today), `msg_hook.cpp` (`PeekMessageA`/`GetMessageA` instrumentation,
  `KeyTap` posted messages + `GetKeyboardState` pulse `KeyPulse`,
  exported), `intro_skip.cpp` (posted `VK_RETURN` + click to the
  `AVIWnd32` movie window, own thread, never from `Present`),
  `cursor_hook.cpp` (hooks installed, game calls it zero times),
  `mouse_probe.cpp` (debug square + clicks; desktop-only value now).
- `monitor.cpp`, `click_script.cpp`, `probe_window.cpp` — desktop-test
  display restore / scripted clicks / own-window capture premise test.
- `log.cpp` — stamp line 1, rotation to `aoe2wxr.prev.log` (O3),
  critical section never deleted (O2), flushed per line. Nothing
  important deferred to `DLL_PROCESS_DETACH` **[owner][measured]**.

Build: `build\build.bat` (VS2022 Community x86, `/MT /GS- /W4`, prints
sha256). Deploy: `build\deploy.ps1` freshness guard + SHA-256 match.
Self-test: `tools/selftest` — QUICK on headset (1 run/title), FULL on
desktop (10 configs); desktop baseline **10/10** at last record
**[archival]**. Markers are cleared at startup by launcher/self-test
(`tools/clear_markers.h`); settings files (roll, table, edgemargin…)
are reported, never deleted **[owner, 2026-12-01]**.

## 4. Input — the measured channels (and the `PC_INPUT` tension, T3)

What is proven, per channel:

| Action | Shipped channel | Evidence |
|---|---|---|
| Cursor position (in game) | `SetCursorPos` warp from ray; `ClipCursor(NULL)` first | works in container when runtime mouse off; `MODE_VR=1` turns it off **[owner measured]** |
| Clicks in a live match | XrApi InputAPI `M,<5 bools>` on 7728 (latching) | commands units **[owner]**; comma form, not `M,TFFFF` |
| Clicks/keys in menus, movies | **posted** `WM_LBUTTON*` / `WM_KEYDOWN` (`KeyTap`) to the game/movie window | InputAPI clicks: 46 sent, 0 arrived at menu pump (C20); posted messages verified both titles, incl. passive |
| Hotkeys in a match | `KeyTap` post + `GetKeyboardState` pulse (ours wins; returns TRUE on real-call failure) | `msg(get): key-down vk=0x48` logged (2026-11-30) |
| Mouse *read* | not needed — pointer only writes **[owner ruling]** | `GetCursorPos` called 0× (both exes); `WM_MOUSEMOVE` 0× in `age2_x1` match; dynamic-`dinput` string exists but module never loads in probes (C10) |

`PC_INPUT.md` forbids posted messages and cursor warps in a shipped mod —
for XOPS, where the wndproc ignores keys. AoE2's pump demonstrably
differs, and `WXRKeyboard` (owner's own peer tool) independently uses
posted messages for the same reason (C21). These are recorded exceptions
for this game, **not** a repeal of the general rule, and new input work
should still prefer in-process state / the game's own consumer where one
is reachable. See `DIVERGENCES.md` T3.

Specified by the owner, **not yet in code** **[code-checked 2026-12-07]**:
trigger semantics by selection state (selected→right-click, UI→left,
none→left); grip deselect / move table / two-grip yaw+scale (code today:
grip = right-click, first pass, `pointer.cpp:321`); Y/B radials; hands
(gauntlet/ghost, edge-proximity grab); EULA auto-accept (specified
"accept always", not implemented — and note the EULA-ESC trap, WORKLOG
2026-11-29: a synthetic key gated on process-id presses Decline).

## 5. What is not yet answered, ordered by cost of discovering late

1. **The 2D flash on device** — table intermittently reverts to flat.
   Candidates instrumented: Dd7to9 presenting via an additional swap
   chain (bypassing `Hooked_Present`), stale frame texture. Next device
   log names it; building anything on Stage 6 comfort before this is
   known misattributes the fault.
2. **Does `age2_x1` survive active mode?** — died ~2 s twice pre-C19-fix;
   passive reached `CreateDevice`. The fix (no `WSAStartup` in
   `DllMain`) is in code; the one-run-per-title device test that proves
   it has not been recorded as run.
3. **Checkpoint 6 comfort** — "feels locked" is an owner-on-headset
   judgement; desktop visual confirmation does not close it, and the
   relay (`DEVELOPMENT_ADVICE.MD` §5) explicitly cannot answer it.
4. **Per-sprite blit existence (S2)** — gates all billboard routes.
   Expected answer is "dead" (software composite); one hour of logged
   gameplay settles it.
5. **Roll sign / residual squish** — `aoe2wxr_roll.txt=-1` experiment
   exists; screen-filling-circle measurement for the aspect hypothesis
   not recorded as done.
6. **1400×1400 capture via our own window** — premise test exists
   (`probe_window.cpp`); no result recorded. Ceiling until then:
   1280×1024 stretched to the 1400×1400 panel.
