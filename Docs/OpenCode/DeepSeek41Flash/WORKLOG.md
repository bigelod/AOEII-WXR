# Worklog

Append-only. One entry per build or decision, newest last. Each entry answers
"what changed, what did it cost, and what is still unproven" — the parts a diff
and `git log` do not carry.

Entries record the sha256 of the `d3d9.dll` that was built, because the
freshness guard proves *which* binary was deployed but not that it is this one.

---

## 2026-11-20 — Notes folder, and the hardening build (Step 1)

**Context.** First session under OpenCode / DeepSeek V4.1 Flash. Read
`general_wxr`, `ClaudeCode` and `MetaAI` in that order and wrote this folder.
The owner then set two rules — frozen archival docs, `general_wxr` authoritative
(`STANDING_ORDERS.md`) — and approved the plan in `NEXT_STEPS.md`, beginning
with the hardening build.

**Changed** (`src/`, all five items from `CODE_REVIEW.md`):

| Item | Change | Why |
|---|---|---|
| O1 | `static bool patched` → vtable-slot check, on both `IDirect3D9::CreateDevice` and the device hooks | the bool answers the wrong question; the slot check is idempotent on a shared vtable and still correct if a wrapper uses per-instance ones |
| O2 | `LogShutdown` no longer deletes the critical section, and disarms inside it | a game thread logging during `DLL_PROCESS_DETACH` used a deleted lock; the crash would have been blamed on the game |
| O3 | `aoe2wxr.log` rotates to `aoe2wxr.prev.log` at init | the crash log is the one worth having, and `CREATE_ALWAYS` destroyed it on the relaunch that precedes copying the file off the device |
| O4 | `OnDeviceLost()` / `OnDeviceReset()` seam around the real `Reset` | 5 resets in 49 s measured; the first `D3DPOOL_DEFAULT` resource otherwise fails a reset and takes the game with it |
| O5 | `LogBackbuffer()` at `CreateDevice` and after each `Reset` | `CreateDevice` arrives 0×0, so nothing knew the surface size — needed by Stage 6 UVs, Stage 8 HUD rects, and measurement C5 |

`OnDeviceReset` calls `LogBackbuffer`, so O4 and O5 share one call site rather
than each needing one.

No visible change: the magenta probe, the frame heartbeat and the log layout are
untouched. Only new log lines.

**Built.** `build\build.bat`, Win32 Release, clean at `/W4`.
`build\out\d3d9.dll`, 120,832 bytes,
sha256 `8697E53E41ACB4D0BED8FABA08738617E7B31CF6975964D434C63337841CE403`.

**Unproven until the owner runs it.** That the two new log lines appear and
that the image is unchanged. Specifically, the log should now carry:

```
backbuffer: 1024x768 fmt=22 (X8R8G8B8) after CreateDevice
Reset: 0x0 fmt=0 windowed=1
backbuffer: 1024x768 fmt=22 (X8R8G8B8) after reset
```

The actual numbers are the measurement — they are the first honest answer to
"what resolution is the table's texture", and they are what Stage 6 and Stage 8
need.

**Not done in this build**, deliberately: no `ws2_32.lib` (Stage 4), no cursor
hook (S1), no sync pixel (Stage 5). One change per deploy.

---

## 2026-11-29 — First desktop verification, and the pointer turns out not to be `GetCursorPos`

**Context.** Owner supplied the install path, then asked for two things that
changed the shape of the work: the startup movies must be **auto-skipped**, and
"are we sure it is not using DirectInput?" Both were right to raise.

### Verified on the desktop

- The hardening build ran: stamp on line 1, `backbuffer:` lines present,
  `aoe2wxr.prev.log` rotated. **The probe square is visible to the owner on
  screen**, at (16,16), 96×96.
- `backbuffer` is **800×600 at CreateDevice, 640×480 during the intro, 800×600
  at the menu** — so the surface size *changes mid-session* and cannot be cached
  once. `CODE_REVIEW.md` O5 was necessary, and Stage 6 must handle the change.
- `Reset` continues to arrive as `0x0` — the present parameters carry no size at
  all. The backbuffer query is the only source.

### Screenshots are not an instrument here

`CopyFromScreen` **and** `PrintWindow` both return the game's frame as black,
while our own clear is visible. The owner confirmed the game looks right on the
monitor. So: **a capture proves what our DLL draws and nothing about the game's
own content.** Do not diagnose from a screenshot in this project; ask the owner
and read the log. (Recorded because two sessions' worth of confusion came from
this.)

### The pointer: `GetCursorPos` is probably the wrong hook (C10)

- `age2_x1.exe` contains `DirectInputCreateEx` and `dinput.dll` adjacent at
  `0x281084` — a dynamic `LoadLibrary` + `GetProcAddress`, `empires2.exe` has
  neither. Stage A's import-table scan could not see it.
- The `GetCursorPos` IAT hook **installs correctly** (`hook=1`, real pointer
  resolved) and the game calls it **zero times** with the mouse swept across the
  title screen.
- Module probes at 1, 5 and 10 s show **no `dinput.dll`**; `quartz.dll` appears
  with the movie. So the game has not loaded DirectInput by the time the intro
  ends — it may load it later with input init, or use `WM_MOUSEMOVE`.
- **Unresolved, and it gates Stage 7.** Next experiment: hook
  `DirectInputCreateEx` by name and count calls, then wrap `CreateDevice` and
  `GetDeviceState`.

### Intro skip (C11)

- Removing `Avi\` **hangs the game** — device created, one frame, then nothing.
  Restored.
- No config or command-line switch exists. ESC is the only mechanism.
- Implemented in `src/input/intro_skip.cpp`: one ESC, ~2 s after the first
  presented frame; **InputAPI `K,9`** on a headset, **synthetic key** only on a
  desktop with no `Z:\` (`STANDING_ORDERS.md`, `PC_INPUT.md` §5).
- Two defects found by using it:
  - **ESC went to the wrong window once.** A synthetic key goes to the
    *foreground* window. Now refused unless the foreground window belongs to the
    game's process.
  - **ESC was held for 2.5 s** because the release was driven from `Present`,
    which ticks slowly while the movie owns the screen. The release now runs on
    its own thread (120 ms).
- One ESC at ~4 s takes the game from 640×480 to 800×600 — the intro skip works.

### Operational: do not launch the game from `Start-Process` in a tool call

The process is reaped when the shell command returns, which looked exactly like
"the game quits itself ~12 s after the menu appears". Launch through WMI
(`Win32_Process.Create`) instead, and it survives.

### Seen once, not reproduced

`err: D3D9SwapChainEx: Failed to recreate swap chain` in the DXVK log after a
reset, with the game then presenting nothing. Not present in later runs, and
the swapchain recreated cleanly at 800×600. Recorded because if it recurs it
would present as "the menu never appears" and would be chased in the wrong
place for a long time.

### Base game first (owner directive, same day)

Switched the development target from `age2_x1.exe` to **`empires2.exe`**
(`STANDING_ORDERS.md` 3). First run on the base game:

- our DLL loads into it (log written in the **install root**, which confirms
  again that the DLL follows the exe),
- the mod's own ESC at **3.3 s** takes it from 640×480 to 800×600 — the intro
  skip works on the base game too,
- module probes at 1/5/10/20 s show **no `dinput.dll`**, as expected from the
  binary,
- **`GetCursorPos` is still never called** — including after sweeping the
  physical cursor across the window at the main menu.

That last one is the open question. It does not mean the hook is wrong; it means
the main menu does not poll the cursor. The decisive test needs a real game
running, not a menu. Until then S1 stays unproven for *both* executables.

---

## 2026-11-29 (later) — S1 answered: the mouse is in the message stream. The base game is broken for unrelated reasons.

### The pointer, settled

The owner moved the mouse and clicked **Options** in the base game's menu. The
`GetCursorPos` hook fired **zero times**. A new `PeekMessageA`/`GetMessageA`
instrumentation did fire immediately:

```
rects: client=800x600 window=(0,0)-(800,600) clientOrigin=(0,0) screen=800x600
msg(peek): move pt=(851,659) n=1
```

**So the mouse arrives as `WM_MOUSEMOVE` / button messages with CLIENT
coordinates in `lParam`, retrieved through `PeekMessageA`.** That is better than
the cursor hook: client coordinates are exactly what the table mapping
produces, and rewriting `lParam` on the way out of the peek is in-process state
supply (`PC_INPUT.md` 3.2), not synthesised OS input.

Instrumented in `src/input/msg_hook.cpp`: `PeekMessageA`, `GetMessageA`,
`GetKeyState`, `GetAsyncKeyState`, `GetKeyboardState`, `SetCursorPos` — all
pass-through, logging clicks and key-downs at normal level and everything else
behind the verbose flag. The owner asked for their input to be recorded, and
that is now the channel.

`GetCursorPos` remains hooked but is dead weight on the base game; keep it only
until the same test is run on `age2_x1`.

### The mod declined the EULA, and that broke the base game

The EULA screen was appearing on every launch, with `Screen Size = 1920` in the
registry and the error

> "Could not initialize graphics system. Make sure that your video card and
> driver are compatible with DirectDraw."

The cause was ours: the intro-skip ESC was gated on "the foreground window
belongs to our process", and the EULA dialog **belongs to the same process**. So
the skip pressed ESC into the licence dialog, which means **Decline**, and the
game then refused to initialise.

Fixed: `GameIsForeground()` now compares against the game's **render window**
(the HWND from `CreateDevice`), so a modal dialog of our own process can never
receive the key. This is the general lesson: a process-id test cannot tell a
game from its own dialog.

### The base game is broken independently of the mod

`empires2.exe` still fails with the DirectDraw message **after** the dialog, and
it does so in every configuration tried:

| Change | Result |
|---|---|
| our DLL present (DXVK) | fails |
| our DLL renamed away, cnc-ddraw present | fails |
| cnc-ddraw renamed away (system DirectDraw) | fails |
| `d3d9_real.dll` = Microsoft's, not DXVK | fails |
| registry settings backed up and deleted | fails |
| `player.nfo` / `player.nfz` deleted | fails |

`age2_x1.exe` **works** throughout in the same install, same files, same
session. So the failure is specific to the base-game executable's own state and
is **not** the mod, the renderer or cnc-ddraw.

**Parked** (owner: *"Expansion worked"*). Working target for now is
`age2_x1.exe`. Nothing about the failure is understood well enough to fix
blindly, and it should not absorb more session time until someone can watch the
error with a debugger attached.

### Desktop tests must not use the DXVK pin

`d3d9_real.dll` on this machine was DXVK 1.10.3, which is the **headset** pin.
On a 2026 NVIDIA driver (582.66, Vulkan 1.4) it logged
`D3D9SwapChainEx: Failed to recreate swap chain`. Microsoft's `d3d9` (shipped
in the install as `d3d9_real_pc.dll`) is the right renderer for desktop
testing — as `DEPLOY.md` already said. Copy it to `d3d9_real.dll` for desktop
runs and keep DXVK for the device.

### Intro skip, verified on the expansion

`age2_x1.exe`, current build: 640×480 intro at 1.75 s → ESC at 3.19 s → 800×600
menu at 3.28 s → **owner confirms the menu is on screen** ("Expansion worked").
The mod does the skip itself; nothing is pressed by hand.

### Operational, again

- Launch through `explorer.exe`, not `Start-Process` in a tool call: a child of
  the shell is reaped when the command returns, which read as "the game quits
  by itself".
- `PrintScreen`/`PrintWindow` are blind to this game's content; only our own
  overlay appears. Do not judge the game from a capture.
- Buttons in the EULA dialog are ordered **Decline, View Warranty, Accept**, and
  Decline is the default. Match by text, never by position or by pressing Enter.

---

## 2026-11-29 (evening) — the expansion's input does not come through the exe's import table

**In-game data, 130 s session, verbose on, owner played a skirmish and issued
orders.** This is the strongest evidence so far, and it is mostly negative:

| Observation | Value |
|---|---|
| skirmish loads at | 25.99 s — backbuffer **800×600 → 1920×1080** |
| frame rate in game | ~60 fps (600-frame heartbeat every ~1 s) |
| `GetKeyboardState` | **works** — `keyboard-state: held 1B` (ESC) at 98 s, 108 s, 118 s |
| `WM_MOUSEMOVE` / button messages | **zero** |
| `GetCursorPos` | **zero** |
| `dinput.dll` loaded | never, at 1/5/10/20/40 s |
| back to menu | 121 s, 800×600 |

The keyboard path is therefore confirmed: the expansion polls
`GetKeyboardState`, and our hook sees it. The mouse uses none of the channels we
instrument, over a full minute of real gameplay in which the player was moving
and clicking constantly.

There is exactly one import entry for `GetCursorPos`, `PeekMessageA` and
`GetKeyboardState` each in `age2_x1.exe` (checked), so the IAT patch is not
missing a duplicate slot.

**Open question, and it decides the next design:** when the harness moved the
OS cursor with `SetCursorPos`, did the *game's own cursor sprite* follow, or only
the Windows arrow? If the game follows, it reads the absolute cursor position
through some call we have not caught. If only the arrow moved, the expansion
reads a relative device we have not hooked.

**Next instrumentation, bounded:** hook the functions *process-wide* (inline
trampolines on `user32` exports) instead of patching the executable's import
table, and add a `LoadLibrary`/`GetProcAddress` watch for `dinput*`. That covers
calls from any module, including ones resolved at runtime, which is the only
remaining explanation consistent with all of the above.

### The mouse probe — injection reaches the game, and the mod can command units

Built `src/input/mouse_probe.cpp` at the owner's suggestion: press a key, and
the mod walks the cursor in a 120 px square, **right-clicks at the bottom and
left-clicks at the top**. Purpose was to test the input path with something a
human can describe, since screenshots are blind here.

First run, trigger ESC: left click worked, but the villager was **deselected
immediately**. Cause was the *trigger*, not the motion — **ESC clears the
selection in AoE2**. That is worth carrying to Stage 9: ESC is not a free key.

Switched the trigger to **F8** (unbound in game). Result, confirmed by the owner:

- the game's cursor follows the injected square — **relative mouse injection
  reaches the game's cursor**,
- **right-click at the bottom issues an order** to the selected villager,
- **left-click at the top deselects**, exactly as predicted,
- the villager stays selected while only motion happens.

So the pointer's *output* side works on the PC debug path: `mouse_event` motion
and buttons are honoured. What is still unknown is the *read* channel — the game
follows the OS cursor, yet never calls `GetCursorPos` and never receives
`WM_MOUSEMOVE` from the exe's import table. Both facts are true and the
explanation is still missing; it matters only for the **shipped** path, because
`PC_INPUT.md` forbids `SendInput`/`mouse_event` in release and InputAPI cannot
move the mouse.

**Design consequence, recorded before it is needed:** the desktop debug build may
use injection to prove the tabletop and the pointer. The device build may not.
The device pointer needs either the game's read (once found) or its internal
cursor coordinates in memory. Do not let a working desktop pointer hide that.

### Decision: the pointer only ever WRITES, so the read channel is not needed

Owner, same day: *"we don't really need to read where the mouse cursor is on
screen (we will always be setting it from our mod only)."*

Agreed, and it removes the open question from the critical path:

- the pointer's job is to place the cursor at a point derived from the ray, so
  only a write primitive is required;
- **a write primitive is proven** on the desktop (above);
- the device-side write is a separate, bounded problem for Stage 7
  (`InputAPI` cannot move the mouse; `PC_INPUT.md` forbids `SendInput` in
  release; the likely answer is the game's internal cursor position, which is a
  write, not a read);
- and none of it affects the tabletop, which needs no mouse at all.

**So stop work on the read channel.** `GetCursorPos` and the message hooks stay
as instrumentation only, and may be retired once the tabletop is up.

### InputAPI is device-only, so PC tests must use the debug path

Owner, same day: *"XrAPI Input API only works on WinlatorXR, not real Windows
PCs."*

Which is why the intro skip is split the way it is (`src/input/intro_skip.cpp`):
`Z:\` present means a headset and the InputAPI route; `Z:\` absent means a
desktop and the synthetic-key debug route, logged in capitals as DEBUG. The
InputAPI path **cannot be exercised on this machine** — it will only be proven
on the Quest. Do not "fix" the desktop branch to send InputAPI; it would look
successful and do nothing, which is the failure mode `PC_INPUT.md` describes.

### Stage 4 built and verified on the desktop

`src/xr/client.cpp` — binds 7872 (7873 is a duplicate), drains every datagram,
parses `client<prefix> <28 floats> <frame id> <bools> <HMD>`, normalises all
three quaternions unconditionally, and freezes on the last good pose by design
(state simply persists). Writes `version` = `0.5` and `vr` in the handshake dir,
reads `system` when present, and sends `0 0 1 0 <fovx> <fovy>` on 7278 every
frame.

Verified against a synthetic sender in PowerShell (no headset, no tester
needed):

```
xr: listening on 127.0.0.1:7872 dir=E:\xrtemp system=0
xr: first packet from 127.0.0.1 (98 bytes)
xr: buttons=TFFFFFFFFFFFFFFFFFF (19 chars)
xr raw: client0 0 0 0 1 ... 1.0 1.0 41 TFFFFFFFFFFFFFFFFFF META
xr: buttons=TFTFFFFFFFFFFFFFFFF (19 chars)      <- exactly when the bit moved
```

The button line is at normal level, which is what the Checkpoint 4 button table
will be built from.

### Stage 5 and 6a in

- **Sync pixel**: `RGB(frameId, 0, 0)`, 10×10 at (0,0), drawn last, by a sub-rect
  `Clear` (exact colour, no filtering or blending, and the same mechanism that
  was proven visible). The magenta probe is retired.
- **Stage 6a**: `src/render/composite.cpp` copies the backbuffer to a
  `D3DPOOL_DEFAULT` render-target texture with `StretchRect`, clears, and draws
  it back full-screen as an `XYZRHW` quad, with a `D3DSBT_ALL` state block
  restored afterwards. Deliberately identical image: it proves the machinery
  before anything moves in space.

Log confirms: texture created at 800×600, recreated at 640×480 across the intro
reset, recreated again after, **no `StretchRect` failure**, no errors, `Present`
continuous. Two things are unverified because **screen capture is blind here**:
that the image still looks right, and that the sync square is in a clean corner.
Both are in `QUESTIONS.md`.

### Stage 6b built: the frame is on a table in a room

`src/render/composite.cpp` now has two paths:

- **No pose, or `aoe2wxr_fullscreen.txt` present** → the frame is drawn
  full-screen exactly as before. This is the safe default on a desktop without
  the tester, and the escape hatch if the table ever looks wrong on a device.
- **A valid pose** → the frame is mapped onto a 1.6 × 1.2 m quad at 0.75 m
  height, 0.35 m in front of the player, inside a 90° perspective, with the
  camera built from the HMD pose.

The camera follows `XRAPI_V0_4_DESC.md` section 6 in order: rotate the canonical
axes by the quaternion, **then** flip Z for D3D's left-handed space, then add
the floor — never mirror the quaternion itself. `XrApi` positions are
head-centred, so `kEyeHeight = 1.60 m` supplies the floor that the data does not
contain. Every number is a named constant at the top of the file, because they
are the values a human will want to tune after seeing it.

Verified from the log with a synthetic identity pose:

```
composite: table up - eye=(0.00,1.60,-0.00) fwd=(0.00,0.00,1.00)
           table=1.60x1.20 y=0.75 z=0.35..1.55 fovY=90
```

That is exactly right for a head at the origin looking down +Z: straight ahead,
1.6 m up, table below and in front. What it does **not** prove is that it looks
right — no screenshot can see this game. That is question 1 in `QUESTIONS.md`.

**Deliberate choices, so they are not re-litigated:**

- Linear filtering on the table (point sampling was for the pixel copy); a
  magnified map wants interpolation, and the runtime resamples anyway.
- `D3DSBT_ALL` state block around the draw, because the game's next frame uses
  the same device and restoring our own ~20 states by hand is one missed state
  away from a subtle corruption. If it costs frames in game, the fix is an
  explicit save/restore of exactly the states we touch — measured, not assumed.
- No recentre yet. Recentre and the eye-height feel belong with the camera
  tuning pass, not with the first table.

### Owner's verdict on the table, and the pointer decision

Confirmed by the owner watching the real screen and a photo of the monitor: **no
flicker, correct way up, top-left corner clean, frame rate great**, and — the
important one — *"the mouse cursor in-game accurately stays locked to the
rotated-in-3D table display"*, because in game the cursor is part of the game's
own frame. On the **title screen** the cursor does *not* follow the table, and
that is expected: it is the Windows cursor, which lives in screen space and
knows nothing about our projection. That is precisely what the mod's pointer
replaces.

**Table is visually verified. Stage 6 is done apart from real head tracking.**

### Table geometry is now a config file

`aoe2wxr_table.txt` beside the DLL (`src/render/table.cpp`): `eye_height`,
`table_y`, `table_w`, `table_near`, `table_d`, `fov_y`. Missing file, missing
key or nonsense value falls back to the default and says so in the log. The file
is **re-read when its timestamp changes**, so tuning needs no rebuild.

### Stage 7 first cut: the pointer

`src/input/pointer.cpp`. Ray from the owning controller, intersected with the
table plane, converted to table UV and then to a game pixel; a yellow 4.4 cm
crosshair is drawn on the table at the hit point, and on the desktop the OS
cursor is driven to the mapped pixel (debug path only - it refuses where `Z:\`
exists).

Ownership is the owner's rule: **whichever controller is pressing the trigger or
grip owns the pointer**, and a held button keeps ownership. Verified by accident
and then on purpose: a packet with the *left grip* held made the pointer choose
the left hand (flat, so no hit - correct refusal), and with the **right trigger**
held it produced:

```
pointer: ray hand=1 q=(-0.342,0,0,0.940) p=(0.20,-0.20,-0.30)
         origin=(0.20,1.40,0.30) dir=(0.000,-0.643,0.766) dist=1.011
pointer: hit hand=1 uv=(0.625,0.396) pixel=(500,237) world=(0.20,0.75,1.07)
```

which matches the hand calculation to the centimetre. The OS cursor hidden on
the table, so the only pointer is ours.

**Not yet done, and the owner has specified them:**

- **Trigger semantics:** with a unit selected, trigger = **right click**; aiming
  at game UI, trigger = **left click**; with nothing selected, trigger = **left
  click**.
- **Grip:** deselect, and/or move the table in X/Y/Z.
- **Both grips:** rotate and zoom the table in 6-DOF.
- **Device input path** is still unsolved: the desktop drives the OS cursor,
  which `PC_INPUT.md` forbids shipping, and `InputAPI` cannot move the mouse.
- **EULA auto-accept** (owner: *"accept it always"* - the mod already runs in a
  sandboxed Windows container on WinlatorXR, and a 6-DOF laser on a tiny dialog
  is not a real interaction). Not implemented yet.

### The device input question is answered by measurement

Owner, testing the probe on the headset: **"warp 4 corners worked when I disabled
mouse controls from WinlatorXR's pop-up menu, so we definitely can override the
mouse position when it's not actively being controlled."**

That is the fact the whole of Stage 7 was waiting for:

- `SetCursorPos` **works inside the container** — the API is not the problem;
- what blocks it is WinlatorXR's own mouse control, which reclaims the cursor;
- and in **`MODE_VR = 1` the runtime suppresses its own mouse**, which is the
  mode this mod already sends in every outbound packet.

So the pointer's *motion* path is solved for the shipped configuration, with no
memory writing and no DirectInput hooking: warp with `SetCursorPos`, with
`ClipCursor(NULL)` first because the game sets its own clip rectangle and would
silently swallow warps near the edges.

`src/input/pointer.cpp` no longer refuses to drive the cursor on a headset — that
gate existed because `PC_INPUT.md` warns about `SendInput`, and the measurement
shows `SetCursorPos` is a different case in VR mode. It now warps unconditionally
and logs the fact once.

### Table transform: defaults from the launcher, adjusted in a 3D menu

Owner, 2026-11-29. The table is no longer a fixed geometry — it becomes a
**transform with a saved default**, and the player can move it and then decide
whether to keep that:

- An **in-game menu drawn in our own 3D layer**, floating in space, offering:
  - **Reset** to the position the player set in the launcher, and
  - **Save** the current position and rotation as the new default.
- **Recentre defines the origin.** `XrApi` positions are head-centred, so after
  a WinlatorXR recentre `(0,0,0)` *is* the player's head. That makes the default
  eye height an assumption rather than a measurement: **1.5 m** unless the
  player says otherwise (the code currently uses 1.60 — the owner's 1.5 becomes
  the default).
- The launcher owns the **saved default** (it runs before the game and can edit
  files safely — the sandbox is destroyed on exit, so nothing is locked). The
  mod reads it, applies live adjustments, and on "save" writes back through the
  same file.

Treat the table as `{position xyz, yaw, scale}` in the room frame, with the
geometry (`table_w`, `table_d`, `fov_y`) staying in the config as it is now.
Rotation beyond yaw is deliberately out of scope: a tilted *table* stops being a
table, and the owner's "grip with both hands rotates" gesture can map to yaw and
scale only.

Two things this forces, worth knowing before writing it:

- **A free button.** The left menu button is spoken for (ESC), trigger and grip
  are the pointer's, and the sticks scroll. Opening a menu needs either a chord
  (both grips) or a radial sector — and both grips is already proposed for
  rotate/zoom, so the chord is taken. That conflict needs the owner's decision.
- **The menu must be readable at any head angle**, so it faces the player and
  sits at a fixed distance from the *recentre origin*, not from the table —
  otherwise moving the table moves the menu.

### HUD panels: free-floating, individually adjustable, resettable in-game

Owner, 2026-11-29. Stage 8, not built. Requirements as given:

- HUD elements are lifted from the captured frame into **their own panels floating
  around the player** — resource bar, command panel, minimap.
- **Unlike the table, a panel is free in all six degrees**: any position, any
  size, any angle. The player decides; there is no "correct" orientation to
  enforce.
- **Grip grabs a panel** and moves it.
- **Not editable in the launcher.** Panels are reset to defaults from the
  in-game view only — the launcher's job stays the table default.

Three consequences worth having straight before it is built:

- **It is nearly free in content terms.** The panels are sub-rectangles of the
  texture we already have: a quad each, with per-panel UV bounds and its own
  transform. No sprite work, no game state. That is why it belongs immediately
  after the table rather than late.
- **Grip needs a priority rule**, because grip is currently right-click and is
  also slated to close radials and move the table. The clean ordering is the
  same one the radials already need: **the ray tests surfaces, nearest hit
  wins** — a panel under the ray means grip grabs *it* and suppresses the right
  click; nothing under the ray means grip behaves as before. One rule, three
  consumers.
- **Persistence is mod-side, not launcher-side.** Panel transforms therefore
  need their own file (or a section of one) that the mod both reads and writes,
  and "reset to defaults" is simply discarding the player's stored values.
  Worth deciding whether that save is immediate or only on an explicit save, as
  with the table.

And the known flaw, unchanged from the original plan: AoE2 draws its HUD *over*
the world, so slicing the HUD out leaves those pixels in the table's strip. The
ranked mitigations remain: a higher game resolution, cropping the table to the
world region, or accepting it.

### Hands: physical grabbing, not laser grabbing

Owner, 2026-11-29, superseding the early "no hands in view" decision:

- **Render basic 3D box hands** for the controllers.
- **Grip grabs only when the hand is physically near an edge** of a panel or the
  table. A laser pointed at something from across the room does not grab it.

What this fixes and what it changes:

- **It removes an ambiguity that was going to bite.** With a laser, grip has to
  mean right-click, grab, and close-radial at once, and "which object did you
  mean" is unknowable at a distance. Proximity answers it with the same
  information a real hand would use.
- **Pointing and manipulating become different gestures on different data**: the
  ray (direction) drives the pointer; the hand (position) drives grabbing. Same
  pose, two roles - do not blur them into one implementation.
- **The edge rule is what makes it forgiving.** Grabbing anywhere on the table
  would fight the pointer, which lives on the table's surface. An edge is
  somewhere the pointer never wants to be, so the two gestures stop competing.
- **Two hands near opposite edges** is the natural gesture for scale and yaw on
  the table - so that falls out rather than needing its own mode.
- **Hands are visible now**, which the original design avoided. Acceptable
  because they are small boxes at the controller's real position, the grab rule
  depends on the player seeing them, and in monocular there is no stereo cue to
  make them look wrong.

Cheap to settle on device: the proximity threshold (start at 10 cm), and whether
hands are always drawn or only when something is in reach - always drawn is more
predictable and costs two boxes.

**Visual language, owner 2026-11-29:** the **active** hand is a gauntlet; the
idle hand is a small ghost-like box (wireframe is acceptable). **Two gauntlets
appear only during the two-handed rotate/zoom gesture.** So the hands double as
the indicator of which hand owns the pointer - the same information the UI
otherwise has to say in words, delivered for free.

The draw-call saving from wireframing an idle hand is negligible at two boxes;
the reason to do it is *legibility*, and it is worth being honest about that so
nobody optimises it later for a reason that does not exist. Wireframe is
`D3DRS_FILLMODE = D3DLINE`, a render state that the existing state block already
restores.

**Dominance and grabbing, owner 2026-11-29 - the state machine:**

| Situation | Gauntlets shown | Laser |
|---|---|---|
| Two hands grabbing a table or panel | **both** | off |
| **Dominant** hand grabbing | dominant only | **disabled** |
| **Non-dominant** hand grabbing | **both** | off |
| Nothing grabbed | last dominant hand | both pointers active |

- **Dominant hand** = whichever hand last sent a real left click to the game. It
  stays dominant until the *other* hand clicks, not until released - so it
  persists across grabs.
- **Laser pointer and sprite highlight stay live on both hands always**, whatever
  the gauntlet state. The gauntlet says who is *acting*; the ray says who is
  *aiming*, and those are different questions.
- **The one exception:** while the dominant hand is grabbing, its laser is
  disabled. Which also means the **cursor warp must stop while anything is
  grabbed** - otherwise moving the table drags the game cursor across the map,
  and the player watches a unit get selected by accident.

Rule 3 is the subtle one and worth keeping: a *non-dominant* hand grabbing shows
**both** gauntlets, because the grab is about to hand relevance to a hand that
was not the actor - the visual says "both hands are in play now".

### Combo bindings: modifiers, double click, radial menus

Owner, 2026-11-29. Face buttons act as per-hand modifiers, which is the only way
to get more than a handful of actions out of eight physical inputs:

| Combo | Effect |
|---|---|
| **A + right trigger** | double click on the target unit |
| **X + left trigger** | double click on the target unit |
| **Y** (left hand) | open the radial menu on the left controller |
| **B** (right hand) | open the radial menu on the right controller |

Consequences that need to be designed rather than discovered:

- **A double click is timing, not a message.** The game detects it by the
  interval between two clicks, and every InputAPI click costs the runtime's own
  50 ms press-and-release. So the pair has to be sent as two messages with a
  measured gap, and that gap is a *tuning value to establish on device* — too
  tight and they merge, too loose and the game reads two single clicks. It
  cannot be guessed from the protocol.
- **The modifier must gate the click type, not the pointer owner.** Holding A
  while *the other* hand presses a trigger must not produce a double click: the
  modifier belongs to the hand that owns the pointer, which is the same
  single-owner rule as everything else here.
- **Y and B are no longer free for anything else.** They were candidate bindings
  for middle click and right click in the probe; in the mod they become the
  radial triggers. That is consistent with the earlier plan of four radials on
  the four face buttons, now two per hand exactly as the physical layout
  suggests.
- **A radial must not disturb the pointer.** Opening one should not steal the
  cursor, and closing it should restore whatever the trigger did before - which
  is the same "release every held key when a menu opens" discipline stage 9
  already requires for the sticks.

**Radial interaction, owner 2026-11-29 (supersedes the stick-only design):**

- The **laser pointer works on the radial** and its hits **take priority over
  game input**: a ray that meets the ring selects a sector instead of clicking
  the world. This is the same rule as Stage 8's "the ray tests the HUD quads
  too, nearest hit wins" - one surface list, not a special case.
- **Or** the thumbstick selects and the trigger commits, for players who prefer
  not to point. Both routes must resolve to *one* "chosen sector" value, so the
  action is executed in one place; two parallel code paths is how a menu ends up
  inconsistent between input methods.
- **Closing:** the same Y/B button again, or **grip on that controller**.

That last one is a real collision worth stating: grip is also "move the table".
The rule has to be **modal - while a radial is open, grip closes it and does not
move the table**. Accepting that costs nothing (the table can wait half a
second) whereas letting one press do both would move the world under the menu.

### Table manipulation: single grip moves, both grips scale and rotate

Owner, 2026-11-29. This is the interaction spec, and it is continuous — the
player will be adjusting the table constantly, so it has to be smooth rather
than modal:

| Gesture | Effect |
|---|---|
| **One grip** | **move the table** in the room (translate) |
| **Two grips** | **zoom/size** and **rotate** it |

Design consequences that matter more than the mapping itself:

- **Work in deltas, never absolute positions.** On the frame a grip is pressed,
  record the hand's position; afterwards apply the *change* to the table. An
  absolute mapping makes the table jump to the hand the instant the button goes
  down, which is the classic "grab" bug and is very unpleasant in VR.
- **Both grips: scale from hand separation, yaw from the angle between the
  hands.** Compute both from the same pair each frame, using the ratio and angle
  *change* since the grab. Clamp the scale — a table scaled to zero is
  unrecoverable without a reset, which is a good argument for the reset option
  existing at all.
- **Yaw only, no tilt.** Two hands can express pitch and roll as well; refuse
  both. A tilted table stops reading as a table, and it also breaks the
  ray-to-table maths in a way that would be blamed on the pointer.
- **One owner at a time, like the pointer.** A table being moved by one hand
  must not be yawed by the other; the second grip starting while a single-grip
  move is active should either be ignored or end the move cleanly, and that
  choice should be made once and written down.
- **Grip is also "deselect the unit"** in the earlier control plan. That
  collision needs resolving: either deselect happens on grip *release with no
  movement*, or it moves to a radial sector. Do not let a short grip press
  both deselect and nudge the table.

### Design settled: pointer position by warp, actions by InputAPI, menus flat

Owner, 2026-11-29, and this is the split to build:

| Channel | Mechanism | Why |
|---|---|---|
| **Cursor position, in game** | `SetCursorPos` warp from the ray | measured to work in the container when the runtime's mouse is off, and `MODE_VR = 1` turns it off |
| **Clicks and keys** | **XrApi InputAPI** (`M,…`, `K,…`, port 7728) | the runtime's own supported input path; already proven on device by the intro-skip ESC |
| **Menus, title screens, pause** | **flat non-VR panel** (`MODE_VR = 0`) | the runtime's own mouse works there, so no mapping work and nothing to fight |

Consequences to honour when Stage 7 is written:

- The mod must **switch modes with the game state**, not stay in VR permanently:
  `1` in game, `0` in menus. `XRAPI_V0_4_DESC.md` §4's two cautions apply —
  keep sending the outbound packet while at `0`, and hold the last pose across
  the gap when returning to `1`.
- Clicks go through InputAPI, so the trigger/grip semantics are *messages*, not
  `SendInput`. That means the mod does not need to synthesise OS mouse buttons at
  all.
- The only thing still needing the packet's button indices confirmed is which
  physical button is which — the probe logs the string, so one press of each
  settles it.

**Correction to that last line, same day:** the button indices are **statically
mapped**, not something to discover. Owner supplied the references —
`HaloCEWXR/HaloCEVR/VR/WinXrApi.cpp` (the canonical client) and
<https://winlatorxr.github.io/xrapi05.html>. The table we already carry is the
right one and is now settled rather than assumed:

| Index | Control | Index | Control |
|---|---|---|---|
| 0 | left grip | 11 | B |
| 1 | left menu | 12 | right grip |
| 2 | left stick click | 13 | right stick click |
| 7 | left trigger | 18 | right trigger |
| 8 | X | 19 | IS_IMMERSIVE (flag, not a button) |
| 9 | Y | 20 | IS_SBS (flag) |
| 10 | A | | |

So the probe's job is only to prove packets arrive and InputAPI lands — not to
map buttons. Do not spend a device session on it.

### The InputAPI probe tool (`tools/input_test`)

A standalone GUI that needs no game: it **sends** InputAPI messages and
**listens** for the resulting mouse events, so one click answers the whole
question.

- Buttons: left, right, middle, scroll up/down, ESC key, burst ×10.
- F1–F7 do the same while another window has focus; F12 quits. (That matters if
  the probe has to run behind something else - `RegisterHotKey` is system-wide.)
- Big grey target area: clicking there reaches the window, whereas clicking a
  *control* is swallowed by it - the first local test failed on exactly that and
  the layout was changed to leave a real target.
- Logs to the on-screen list **and** to `D:\mousetest.txt` (falling back to the
  exe's own folder when there is no `D:`), so the result can be read without a
  screenshot.
- Handshake: `version` 0.5 and `input_version` 0.1 in `Z:\tmp\xr`, or
  `<drive>:\xrtemp` on a desktop, refreshed every 5 s.

Verified on the desktop end to end: `SENT left click M,TFFFF` immediately
followed by `RECEIVED LEFT DOWN ... injected click arrived`.

**What the device result means:** every received event is now tagged by
**timing**, which is the whole point:

```
RECEIVED LEFT DOWN at (312,289)  no recent send -> WinlatorXR's own mouse
SENT left click    M,TFFFF
RECEIVED LEFT DOWN at (432,319)  AFTER OUR SEND -> InputAPI injection arriving
RECEIVED wheel     vertical +120  AFTER OUR SEND -> InputAPI injection arriving
```

- **Before any send**: it was WinlatorXR delivering its own mouse. Proves the
  runtime path into the container works, which is useful but not the question.
- **Within a second after a send**: it is our InputAPI message arriving.

So one run answers it: click the grey area first (runtime mouse confirmed), then
press F1 and see whether a second click appears immediately after the `SENT`
line. Moves are logged too, counted and rate-limited to 250 ms, with the same
tag, and the wheel logs its direction and delta.

### Where the project stands at the end of 2026-11-29

Proven on a running game:

- `age2_x1.exe` → cnc-ddraw 7.1.0.0 → our `d3d9.dll` → DXVK → screen,
- the mod skips the intro by itself and survives every device reset,
- the mod **commands units** via injected mouse input,
- the log carries build stamp, backbuffer size (800×600 menu, 1920×1080 in
  game), module list and input evidence.

Not yet built: the tabletop proper (Stage 6b), the pointer (Stage 7), the HUD
(Stage 8).

Known unknowns, in order of what blocks what: the device input path (Stage 7
only), the base game's DirectDraw failure (parked), and whether the read channel
can be found at all.
