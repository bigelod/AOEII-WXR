# Decisions from the owner

Consolidated 2026-12-17 from the 2026-11-29 → 2026-12-08 decisions. Newest
decisions supersede older text where they conflict (noted inline). This is the
record of what was decided; reasoning and evidence are in `WORKLOG.md` and
`STATE_OF_PLAY.md`.

## 2026-12-29 — owner answers while testing build 1EEA0B4C on device

- **Roll default +1 confirmed on device** (owner: "roll is good on first test
  with AoE2 normal"). The `-1` mirror stays an A-B marker only.
- **Thumbstick scroll confirmed:** both sticks scroll the map; direction
  correct (+Y = up, +X = right); 0.20 deadzone feels good.
- **Modifier double-click:** works in game (A + right trigger / X + left
  trigger), gap 150 ms works — **but must NOT be a launch default** ("we don't
  want to keep that shortcut at launch"). Now opt-in via
  `aoe2wxr_dblclick.txt`; absent = plain trigger click. Keep 150 ms default.
- **In-game table/VR menu opener: radial sector** (supersedes the recorded
  both-stick click). Which radial/hand and sector is TBD when slice B starts.
- **Grip deselect rule: release without movement** (priority radial-open >
  moving panel > deselect).
- **Table default ownership: shipped `aoe2wxr_table.txt` + in-game Save**
  (launcher stays read-only).
- **Modal auto-dismiss: EULA only** (keep current).
- **2D flash: not seen** on this run (settled for now).
- **Base game (empires2) Quest test: after Conquerors boots.**
- **Root `CLAUDE.md`: amended to note both stacks** — desktop pin cnc-ddraw
  7.1.0.0/direct3d9/nonexclusive; measured device Dd7to9 exclusive fullscreen
  1280×1024.
- **FutureGames shared-layer boundary: after Milestone 6** (unchanged).

## Device and display

- **Whatever the container does, we mimic on the PC.** If a setting cannot be
  controlled on the device, the route is dead rather than something to work
  around.
- **The `dxwrapper-1.7` folder was never copied to the headset install** —
  only `Release\Deployables` was. There is exactly one Dd7to9 on device. The
  earlier “two wrappers crashed `age2_x1`” theory does not apply to device
  (it remains true for a desktop folder that has both).
- **Container display resolution: 1280×1024 on device** (owner, 2026-12-08),
  changed from 1400×1400 — exactly the game's maximum stock mode, so no
  stretch mismatch and matches can run 1280×1024. *Supersedes the earlier
  1400×1400 target; the own-window 1400×1400 canvas experiment is parked.*
- **Canvas: accept 1280×1024 ceiling for now** (owner, 2026-12-07); the
  1400×1400 question is closed by configuration.
- **Self-test output stays beside the EXE** (not `Z:\tmp\xr`).
- **Device run deferred behind relay work** (owner, 2026-12-07): development
  proceeds via the PC relay; the headset run becomes an acceptance gate.
- **No synthetic sync pixel** (owner, 2026-12-08): sync remains real HMD frame
  IDs only, 0 until packets flow. Do not invent frame ids to exercise the
  sync path.
- **2D flash: unknown** (“not sure” it recurred, owner 2026-12-07); the
  instrumented log lines are the arbiter if it appears on device.

## Presentation and camera

- **Monocular VR only**: `MODE_VR = 1`, `MODE_3D = 0` in game. No SBS, no
  AER. Never build SBS.
- **Menus are flat** (`MODE_VR = 0`), which stops the pose stream and restores
  the runtime's own mouse; `MODE_VR = 1` in a running match turns the runtime
  mouse off so `SetCursorPos` warps work. Paused/modal = no presents → flat;
  running match = table. State is resolution + presenting: menu/movie width
  <1280; sustained presenting (>20 fps >2 s) at 800–1279 wide is a match
  (2026-12-08 fix for 800×600-configured matches).
- **Roll sign (corrected 2026-12-29):** default is **+1** (`composite.cpp`) —
  the camera takes the head's own up vector, table stays level in the world.
  `aoe2wxr_roll.txt` first byte '-' selects −1 (mirror; table rolls WITH the
  head — owner report 2026-12-29 on the 9956F247 device run with -1 really
  active). The launcher checkbox is now `Table roll: mirror to -1 (unchecked
  = default +1)` and writes/removes the marker in both title folders. The
  2026-12-19 "default −1 confirmed" note was made while +1 was actually
  active from a stale marker=1 (old log text misreported it as absent).
- **The 3D render stays.** The table/6DOF presentation is the default; the
  finished image is counter-rolled as a whole (roll sign default −1,
  `aoe2wxr_roll.txt` overrides / launcher checkbox chooses; owner A/B under way
  2026-12-08).
- **Eye height default 1.50 m** shipped; table geometry lives in
  `aoe2wxr_table.txt` (text file now, in-game VR menu later - not built).
  Default **table_near 0.55 m** (owner, 2026-12-18: default position was too
  close; was 0.35). Shipped configs in Release/Deployables and staging updated
  too.
- **Roll sign default −1 confirmed (owner, 2026-12-19).** Staging
  `aoe2wxr_roll.txt` markers removed; launcher checkbox remains an option to
  flip to +1 and writes/removes the marker in both folders. The 2026-12-18
  device log ran with +1 only because the old marker was still 1.
- **XR client + idle pump start at the first `Present` (2026-12-19)**, not in
  `Direct3DCreate9`. Evidence: on device `age2_x1` died during the real
  `Direct3DCreate9` in every active mode (even `nohooks+noskip`, even with
  `XrInitAsync`) but passive booted; those threads were the only remaining
  active-only work. `StartRuntimeOnce()` runs at the first game Present;
  `aoe2wxr_noxr.txt` / `aoe2wxr_nopump.txt` are diagnostic bisect markers.
- **Virtual cursor in FLAT/menu frames (owner, 2026-12-19):** the mod hides the
  OS cursor once and draws its own pointer in both presentations: table yellow
  square, and a small yellow arrow with dark outline at the OS cursor's client
  position in flat/menu/modal frames, mapped through the same fit/roll
  transform. Fixes the invisible cursor after returning from the table to 2D.
- **Outbound FOV** (2026-12-18): send the projection actually rendered -
  horizontal derived from `fov_y` and live frame aspect (102.68 at 1280x1024 /
  121.28 at 1920x1080, vertical 90), not a hard-coded 90x90; was causing
  skew/distortion when the head rotates.
- **XrAPI shutdown** (2026-12-18): clean exit sends MODE_VR=0 and removes
  `vr`/`input_version`; self-test does the same after terminating each game and
  at exit so Run Tests returns to a flat launcher instead of remaining in full
  PCVR mode.
- **Table transform** (2026-12-07): table position/yaw/scale saved default
  owned by launcher, live adjust + Reset/Save in VR (slice B, not built).
  Yaw only about table/up axis — **no tilt**.
- **Roll / presentation:** our own UI (panels, radials, text) is drawn after
  the image roll, in screen space, not rolled.
- **Later: grip-drag the map** — a grip on the flat map grabs/moves the map
  with hand X/Z (6DOF) instead of edge scrolling. Not built.

## Idle pump and markers

- **Idle pump stays on by default for normal play** (launcher writes
  `aoe2wxr_freerun.txt`); presents when game silent ≥120 ms, waits 8 s after
  first real present (10 s gate earlier), so menus stay live. Off during old
  self-test bisect except where needed; current selftest sets it for MOD ON
  runs.
- **Stale markers are cleared at startup** by launcher and self-test in both
  title folders; **settings are never deleted, only reported** (`roll`,
  `monitor`, `edgemargin`, `table`, `spoof`, `flat`, `fullscreen`). A stale
  setting must be visible in the log, not silently removed.

## Controls (owner specification — implementation status in `STATE_OF_PLAY.md` §4)

- **Pointer ownership:** dominant/active hand owns the pointer; default right
  (right wins if both pressed). Swap on explicit click from the other hand
  (owner 2026-11-30); a “never swap” option is a launcher setting rather than
  first-run question (confirm). **One hand clicks at a time** (2026-12-07):
  while a press is held, the other hand cannot start a click or drag; the
  refusing press latches off until physical release; owning hand stays locked
  for the press.
- **Clicks and drags (2026-12-07):**
  - Armed press: within 1.5 cm hand travel, release is a click at the press
    pixel (no jitter nudging icons).
  - **Drag is ground-only**: a press on a sprite (future billboards: trees,
    rocks, berries, animals, buildings, units) is click-only; a press on the
    ground that travels past the dead-zone becomes a drag.
  - A ground drag **continues along the ground while the trigger is held,
    until released**, following the ray∩table-plane projection,
    uninterrupted by sprites crossed on the way.
  - The mouse is **stopped at the borders even during a drag** (8 px edge
    margin + cursor clip) so screen scrolling does not trigger.
  - Double-click synthesis: second press from same hand within ~700 ms and
    within 32 px (slop bound; relay reused unconditionally) reuses the first
    click pixel; game detects double-click by timing.
  - Release commits at the up pixel (ground point for drags; press pixel for
    clicks).
- **Right stick click:** tap sends `.` (idle villager), hold ≥400 ms sends `H`
  (Town Center) — idle villagers are more frequent, so short press gets them.
- **Left menu button:** remapped to the in-game main menu (not ESC).
  **Implemented 2026-12-17:** press edge sends `VK_F10` via `KeyTap` +
  `KeyPulse`; verified by `tools\pc_test` (`keytap: posted key vk=0x79`).
- **Gameplay keyboard ignore list (owner, 2026-12-18):** **ENTER, SPACE, X, Y,
  A, B** are ignored during gameplay so controller XrAPI face buttons can be
  used without triggering the game's normal behaviour for those keys. Menus
  still receive them. Implemented in `msg_hook.cpp` for message queue and key
  state APIs; PC test posts X during a match and asserts `key-filter`.
- **Cursor crosshair (owner, 2026-12-18):** yellow square reduced from 4.4 cm
  to **2.2 cm** now; later hide entirely and add a basic laser pointer for the
  active clicking hand (not built yet).
- **VR/table menu opener:** recorded 2026-11-30 as clicking both sticks at
  once; TinselAlpha 2026-12-07 listed “chord vs radial sector” as still to
  confirm before slice B — treat as **confirm before building**.
- **Trigger semantics (not built):** selection state decides: selected unit/
  object → right-click, UI → left, none → left.
- **Grip (not built as gestures yet):** deselects when the player is not
  moving a panel and has no radial open on that hand; if a radial is open on
  that hand, grip closes the radial instead. Priority rules from
  2026-11-29/12-01: **radial-open > moving panel > deselect**. Two-grip
  manipulation moves/scales/yaws the table from the hands' line (relay delta
  maths extracted yaw only; dead zones; no tilt). One-hand twist = yaw about
  the **table's** up axis.
- **Radials on Y (left) / B (right):** paged build menus, e.g. Build Civilian
  → Home / Mill / Stone Mine / Lumber Camp / …, Build Military → Barracks /
  Archery Range / Stable / Siege Workshop / …, Repair, Garrison. Pointer hits
  take priority; grip closes a radial and does not move table.
- **Hands:** gauntlet for active hand, ghost box for idle; physical grab at
  panel/table edges only (edge proximity); two-handed yaw+scale; dominant-hand
  rules as above. Hand-flip-Z (180° local-Z roll) is **visual only** — the
  pointer ray is unaffected. Relay already applies it (`-no-hand-flip-z` turns
  it off); on device the mod would need its own flip for rendered gauntlet.
- **Double-click (A/X modifiers) gap** is a device-tuned value, not a guess.
- **EULA:** auto-accept **yes** (owner 2026-11-29; sandboxed container, laser
  on tiny dialog is not real interaction). **Implemented** in
  `src/input/intro_skip.cpp` (`EulaThread`: dialog title containing
  License/Licence, button text `Accept`, never Decline/Enter; logs
  `eula: accepted automatically`). Remaining owner question: whether other
  modal dialogs generally should auto-dismiss.
- **HUD panels:** free 6DOF panels, grip-at-edge grab, mod-side persistence,
  reset-to-defaults in-game only. Not built.
- **Scroll block unconditional** (not drag-only): pointer held 8 px inside
  frame on every ray hit/click (`aoe2wxr_edgemargin.txt` overrides, 0
  disables), `ClipCursor` holds OS cursor inside same margin twice a second
  while game foreground, released when not foreground.

## Intro movies and input transport

- **Intro movies:** audio is audible, player is running; goal is reaching the
  title screen. On device ESC did not work; keep sending Enter/click until
  title is reached. Implemented as posted `VK_RETURN` + click to `AVIWnd32`
  movie window and game window for 12 s (every 500 ms), plus InputAPI click
  fallback; verified both titles incl. passive on desktop. No need to rename
  the `Avi` folder.
- **Input transport facts/decisions:** InputAPI mouse works on device and
  latches until all-false — use for live-match clicks; menus ignore InputAPI
  (46 sent/0 arrived) → posted messages for menus/movies; InputAPI keyboard
  does not reach the game (`K,9`/`K,36` ignored) → keyboard via posted
  messages + `GetKeyboardState` pulse; cursor read channel not needed (owner
  2026-11-29) — write side only. These are **measured scoped exceptions** to
  general `PC_INPUT.md` rules (recorded in `STATE_OF_PLAY.md` §6); new input
  work still prefers in-process consumer/state when reachable.

## Base game / future games

- **Base game (`empires2.exe`) was parked 2026-11-29, unparked 2026-12-07**:
  startup failure was specific to the old install/config, not the exe. Works
  on fresh test copy with mod; desktop parity passed. **Owner confirmed 2026-12-07:
  “works just fine”**; device test remains owed.
- **Future games** (SWGB, Tiberian Sun, RA2, StarCraft BW) gated on AoE2
  Milestone 6. SWGB is same Genie engine; addresses re-derived per binary
  when started, record AoE2 commit adapted from. **No DRM work, on any
  title.** No game assets or install path committed.

## Not important yet

- **Frame rate on device** — matters only once playable; measure with device
  tooling, do not build frame timing into the mod.

## 2026-12-29 — click/deselect mapping and radial priority (owner)
- In-game TRIGGER: select (left) until a unit is selected, then GO (right).
- In-game GRIP: always deselect; implementation sends posted ESC only when
  selection count > 0 (so an empty grip does not open the menu).
- Radial menus (not built yet): TRIGGER chooses; GRIP closes the radial and
  must NOT send ESC or grab the table while a radial is open. Priority remains
  radial-open > moving panel/table grab > deselect.
- Selection-state offsets found in ge2_x1.exe: exe base + 0x3A5FEC =>
  Player*; Player + 0x268 = selectedUnitsCount (see WORKLOG 2026-12-29).
  empires2.exe offsets not yet probed; fallback old mapping.
