# Questions and settled answers

**Refreshed 2026-12-17.** Historical Q&A from 2026-11-29/30 was answered by
the owner and is in `DECISIONS.md`; the remaining open owner items are in
`QUESTIONS_FOR_OWNER.md`. This page records the settled technical answers
that new sessions would otherwise re-ask.

## Stack / environment

| Question | Settled answer |
|---|---|
| Device renderer/wrapper? | Dd7to9 (DxWrapper 1.7), exclusive fullscreen; container 1280×1024 since 2026-12-08; game's max stock mode 1280×1024 |
| Desktop test renderer? | cnc-ddraw 7.1.0.0 `renderer=direct3d9`, `nonexclusive=true`; `d3d9_real.dll` = Microsoft `d3d9_real_pc.dll` on 2026 PC (DXVK-on-desktop fails for unrelated reasons) |
| Relay canonical build? | `D:\Daven Bigelow\Documents\GitHub\VD2XrAPI05\Release\VD2XrAPI05.exe` `B9EBEA61…CEC11C1`; in-repo PreAlpha snapshot is stale |
| Why did `age2_x1` die on device at ~2.1 s? | Active-mode init before `Direct3DCreate9`; bisect showed passive boots, hooks/skip threads exonerated, pump deferral not enough; latest fix `XrInitAsync()` on detached thread (build `CEDDA783…`) — **device retest pending** |
| Why did `empires2.exe` fail at startup before? | Specific to old install/config, not the exe; fresh test copy works with the mod; desktop parity passed; Quest test pending |
| What resolution should matches use? | 1280×1024 on device (and PC test copy mirrored); 800–1279 sustained presenting detection covers configured smaller matches |
| Why is sync 0 when nothing happens? | `MODE_VR=0` in menus stops pose stream; sync echoes real `HMD_SYNC` only, never synthesised. `SendFirstFrame` + correct TABLE detection make packets flow once TABLE engages |

## Input / pointer

| Question | Settled answer |
|---|---|
| How do clicks reach the game? | Match: InputAPI `M,` comma-booleans on 7728 (latching; now also release). Menus/movies: posted `WM_LBUTTON*`/`WM_KEYDOWN`. |
| How do keys reach the game? | Posted messages (`KeyTap`) + `GetKeyboardState` pulse (`KeyPulse`). InputAPI `K,` is ignored by this game. |
| How does the pointer read the mouse? | It does not — owner ruled read channel unnecessary. Pointer only writes (`SetCursorPos`, buttons). `GetCursorPos` called 0×. |
| When is drag allowed? | Ground-only. Sprite press is click-only; a ground drag follows the ground projection until release, clamped at borders even mid-drag. |
| Double-click? | Same hand within 700 ms and 32 px reuses first click pixel (slop bound); game detects timing. |
| Concurrent presses? | One hand clicks at a time; refusing press latched off until physical release; owning hand stays pointer hand for press duration. |
| Pointer press logic tested? | Yes — automated synthetic PC suite `tools\pc_test\run_pc_matrix.ps1` passed 2026-12-18: pointer 64/64 both titles (65/65 transform), menu 11/11 both, relay `-selftest` PASS; includes FOV + key filter. |
| Active-hand switch first press? | Fixed 2026-12-17 (`UpdateRayHit` before `UpdatePress` in `PointerUpdate`); first left-trigger press now lands on left-hand aim, asserted by `tools\pc_test` (64/64 both titles on `17E927DF…`). |
| Left menu button? | In-game main menu (not ESC); implemented 2026-12-17 as `VK_F10` KeyTap + KeyPulse, tested. |
| EULA auto-accept? | Implemented in `intro_skip.cpp` (`EulaThread`, accepts License/Licence dialog via Accept button; log `eula: accepted automatically`). |
| Stick click? | Right stick click tap `.` (idle villager), hold ≥400 ms `H` (Town Center). |
| Cursor edge scroll? | Unconditional scroll block: 8 px margin + `ClipCursor` while game foreground; released when not foreground. |
| Left menu button? | In-game main menu (not ESC); implemented 2026-12-17 as F10, tested. |

## Rendering / table / census

| Question | Settled answer |
|---|---|
| Can we get 1400×1400 canvas? | Closed by owner 2026-12-08: container is 1280×1024 = game's max; own-window 1400×1400 probe parked |
| Is there a per-sprite blit at D3D9 layer? | No — S2 census verdict WHOLE-FRAME: exactly 1 `DrawPrimitiveUP` quad (2 prims)/frame, 0 sprite-rect updates across expansion and base runs. Route C dead at presentation layer; Routes A/B remain. |
| Is the sprite blit in `draw_frame_3d_square_front/back`? | No — those draw only square outline via GDI lines. Projection helper `0x5858A0`/`sub_4824C0` is world→screen, not blit. Sprite core 13-arg: `age2_x1` `sub_5589E0`, `empires2` `sub_4A7AC0`. Next target: `scr_game::draw` phases. |
| Table transform? | `table_x/z/yaw/scale` in `aoe2wxr_table.txt`, identity defaults, yaw only (no tilt), shared `TableToLocal/ToWorld`; maths harness PASS; visual relay check owed. |
| Table eye height? | 1.50 m shipped. |
| State block? | Opt-in `aoe2wxr_stateblock.txt` after `bool = -1` C14 incident; default off. |
| How to read logs on device? | Per-line flush, stamp on line 1; markers beside exe, settings reported not deleted; logs beside exe. |
| Why no screenshot evidence? | `CopyFromScreen`/`PrintWindow` black for game content; our own draw shows. Owner eyes + log are instruments. |
