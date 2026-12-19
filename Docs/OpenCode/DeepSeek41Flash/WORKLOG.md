# Worklog

Append-only. One entry per build or decision, newest last. Each entry answers
"what changed, what did it cost, and what is still unproven" — the parts a diff
and `git log` do not carry.

Entries record the sha256 of the `d3d9.dll` that was built, because the
freshness guard proves *which* binary was deployed but not that it is this one.

**Current status is `STATE_OF_PLAY.md` (refreshed 2026-12-17); next work is
`NEXT_STEPS.md`. Entries below 2026-12-03 are the first session's history;
the 2026-12-17 entry at the end records the refresh and the TinselAlpha intake.**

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

### Key delivery: the hook is half-built (state at end of session)

`Hooked_GetKeyboardState` now:

- **overlays keys we hold** onto the array *after* the real call, so ours wins;
- **returns TRUE even when the real call fails** — decisive on WinlatorXR, where the
  game window is often not foreground and the real call returns an empty array.

`KeyPulse(vk, polls)` exists and logs, but it is defined **inside `msg_hook.cpp`'s
anonymous namespace**, so `intro_skip.cpp` cannot link to it. Attempting to call it
produced `unresolved external symbol wxr::KeyPulse` and the DLL would not link; the
call was reverted to keep the build valid.

**Next, in order:**

1. Move `KeyPulse` out of the anonymous namespace (keep the pulse table inside, add a
   thin exported wrapper), rebuild, and confirm it links.
2. Wire the intro skip to `KeyPulse(VK_RETURN, 4)` instead of the InputAPI `K,36`.
3. **Test on the PC first**, where iteration is seconds: pulse `VK_F10` and see whether
   the game menu opens. If F10 works there, the same code works on device, because the
   hook is ours and does not depend on the container's input path.

**Why this is the right route at all:** InputAPI keyboard does not reach this game —
measured with `K,9` (ESC) and `K,36` (Enter) — while the runtime's *own* keys do, and
InputAPI **mouse** works. So keys must be delivered through the API the game reads, not
through the runtime's injection.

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

---

## 2026-11-30 (night) - the intro is a message problem, and the self test turns green on the desktop

**Context.** Owner reported three things: Conquerors still crashed, the base
game's table was stuck, and "Enter from the runtime skips the intro better than
clicks". Then went to bed and gave the session until 06:00.

### The intro: measured, not guessed

Added lines to the log that answer "who is even listening":

- the movie is a **separate window** (`AVIWnd32`, 320x240) owned by the
  Video-for-Windows player, not the game's 640x480 window;
- during the movie the game calls **`GetKeyboardState` zero times**, while that
  window pumps `GetMessageA` continuously;
- a `KeyPulse` (keyboard array) does nothing; a **posted `WM_KEYDOWN`
  `VK_RETURN`** plus a click clears the intro.

So `intro_skip.cpp` was rewritten: **post messages**, on its own thread, and
**stop driving anything from `Present`** while the movie plays (there are no
frames then). Both titles clear in **2 posted messages, 0 clicks**, in every
mode including passive.

The InputAPI click is now only a fallback, and only after 6 s, and never in
passive.

Why the earlier InputAPI keys failed is now explained rather than guessed: keys
sent through InputAPI are not delivered to this game at all. Mouse is.
Keyboard has to be written into the state array (hotkeys) or posted as a message
(the movie).

### Two dead locks removed

- The **EULA dismisser** and the **skip** were both started inside the input-hook
  branch, so `nohooks` and `passive` runs stalled at `waiting for
  Direct3DCreate9` behind an un-dismissed licence dialog. Both now start
  unconditionally in `DllMain`, and `IntroSkipInit(bool passive)` keeps the
  InputAPI client out of passive.
- `static bool useStateBlock = -1` forced the per-frame `D3DSBT_ALL` snapshot
  **on** in every build - the very cost that starves the intro under Box64.
  `int`, not `bool`.

### The self test (`aoe2wxr_selftest.exe`)

Runs both titles in four configurations - **MOD ON**, **+ nohooks**,
**+ nodraw**, **MOD OFF (passive)** - up to 120 s each (exits early if the game
is closed), preserves each run's raw log as
`selftest_<title>_<mode>_<timestamp>.txt`, and writes
`selftest_summary.txt`.

Bugs found in the harness itself, all fixed:

| Bug | Effect |
|---|---|
| markers written to the install root, not the exe's own folder | `nohooks` on `age2_x1` silently ran **active**; `MOD OFF` found no log at all |
| "hooks installed" counted the D3D9 `CreateDevice hook=1` line | passive looked like it had hooks; it always will, because we are d3d9.dll |
| `our drawing` keyed on `composite:` | matched texture creation, so passive looked like it drew |
| field counter in the A+X listener skipped 29 tokens instead of 30 | the chord never parsed |
| no way to run it unattended | `aoe2wxr_selftest.exe <seconds> auto` |

Desktop result, final build: **8 of 8 configurations pass**, and the intro
clears in all eight. That is the baseline the device run can now be compared
against.

### Other small decisions

- `ddraw: local ddraw.dll PRESENT` warned on every desktop launch even though
  that file **is** Dd7to9. It now checks for `dxwrapper.dll` beside it and only
  warns when the companion is missing.
- Right stick click -> `H` now goes through `KeyPulse`, not InputAPI (which
  does not deliver keys to this game).

**Built.** `build\out\d3d9.dll`, sha256
`8A8B57D29C07B31FF95D12FB748BA60D9CB0D9BAA86646658D378C5F5651DF76`;
self test `aoe2wxr_selftest.exe` rebuilt and copied to `Release\Deployables`.

**Still unproven.** Everything device-side: whether the container's Wine creates
`AVIWnd32` (the 640x480 fallback covers it, time-bounded), whether
`windowed=1` holds there, whether `age2_x1` survives active mode, and whether
the head-pose yaw bug is in the pose or in the camera maths.
### The "stuck table" is the game not presenting, and a pose test proves the camera maths

Measured on the desktop with a synthetic pose injected on UDP 7872:

- After the menu settles, the game stops calling `Present` **completely** - no
  presents on mouse movement, none on hover. Our table, pointer and sync pixel
  all live inside `Present`, so the menu is a frozen photograph. That is the
  owner's "stuck table", and it is a 1999 DirectDraw menu behaving normally.
- Everything we draw is therefore driven by a clock of our own when the game is
  silent: `aoe2wxr_freerun.txt` starts a ~70 Hz pump that presents only when the
  game has not presented for 120 ms, under a critical section shared with
  `Hooked_Present` and `Hooked_Reset`. Measured: 60 idle presents per 0.92 s,
  and the game's own 180 intro presents still happen normally.
- With the pump on, `camera:` heartbeats continue once a second at the menu, and
  a yaw quaternion changes `fwd` from `(0,0,1)` to `(-1,0,0)` - so the camera
  maths is right, and the device's "head yaw does nothing" is either "the pose
  is not arriving" or "nothing is presenting", which the heartbeat now tells
  apart.

The launcher sets the freerun marker on every launch, in the **exe's own
folder** (markers are read from `ModuleDir`, so a marker in the install root is
invisible to `age2_x1\age2_x1.exe`). The self test clears it, so a boot result
measures the mod and not a second thread on the device.

**Built.** `d3d9.dll` sha256
`936C2D8A1838B3189E1B37AC4ACE8604AD2D566207C7CAD9884E90C636ABC69A`;
launcher and self test rebuilt. Desktop self test still **8 of 8**.
**Proven with a screenshot, not inferred.** A `PrintWindow` capture of the game
window with a synthetic pose shows the menu on a perspective table at the bottom
of the screen, and two captures 35 degrees of yaw apart differ in 953 sampled
pixels - the table really does follow the head while the game is idle. The same
capture caught a bug before it shipped: the idle pump was copying the backbuffer
into the frame texture on its own frames, which would have fed our composite back
into itself. `CompositeCapture` now takes the backbuffer only when `fromGame` is
true. Final `d3d9.dll` sha256 `EDDB8905...`, desktop self test 8 of 8.
**Recovery, not surrender.** The pump's first version stopped permanently on
the first failed Present. Measured on `age2_x1`: the device is legitimately lost
during the startup movies (`0x88760868` at 3.1 s, real recovery by 5.5 s), so
the pump died for the whole session and the table was frozen again. It now backs
off, retries on the next game present, and only gives up after 200 consecutive
failures. Verified on the expansion: three failures during the movies, then 65
Hz at the menu, with `composite: table up` and the camera heartbeat resuming.

Final build `B6B4CCE667201634D2C395051451E1F0E6E9C47CB13103BF203B22633218ADA0`
(the pump-recovery fix plus `KeyTap`); desktop self test 8 of 8 again.
### Keys, for real: posted messages reach the game's own pump

The keyboard-state pulse alone was unproven. Measured at the menu with the
`aoe2wxr_keytest.txt` marker (ten pulses of H, logged):

- `key-state: pulsing vk=0x48 for 192 ms` - our side fires;
- the game does **not** call `GetKeyboardState` at the menu, so nothing was
  proved by the pulse there;
- **`msg(get): key-down vk=0x48 (72) scan=0x23`** appears within a second of a
  `KeyTap` - a posted `WM_KEYDOWN`/`WM_KEYUP` is delivered into the game's own
  message pump, the same channel that dismisses the startup movies.

So `KeyTap(vk)` is now the primary route for hotkeys (right stick click sends
both `KeyTap('H')` and a state pulse). The pulse is kept because a running match
may read the array, but the evidence we have is in favour of the message.

This also removes the last dependency on InputAPI for anything except mouse
clicks, which are the one thing it has been proven to carry.
### The 1400x1400 canvas: the wrapper cannot do it

Owner is on 1400x1400 on the headset and 1920x1080 on the desktop, and asked
whether we can render at the larger size while the game thinks 1280x1024.

Measured, in order:

1. `[d3d9] CustomDisplayWidth/Height` (what the launcher writes, and what our
   README claimed forces the size): **no effect at all**. Device stays at the
   game's own 800x600.
2. `[Dd7to9] DdrawCustomWidth/Height`: also no effect.
3. `[Dd7to9] DdrawOverrideWidth/Height`: **works**, the device comes up at the
   requested size - and the game then draws 640x480 in the top-left corner of it
   (screenshot evidence) and **never performs its 640x480 -> 800x600 mode
   change**. No `Reset:` line at all; 45 seconds on the movies. Short valid
   AVIs substituted for the four movies made no difference, so it is the mode
   switch, not the movie content.
4. `DdrawUseNativeResolution=1`: same shape, device at 1920x1080, stuck.

So the "scale the game up into a bigger canvas" idea cannot be done by
configuration. Doing it properly means **our own swap chain at 1400x1400 with
the game's frame scaled onto it** - a real change to the presentation path, and
it is not yet known whether the runtime captures a window whose swap chain is
ours rather than the game's.

Also fixed while testing: the wrapper report looked for `ddraw.ini` and
`cnc-ddraw.ini` but not `dxwrapper.ini` - the file DxWrapper actually reads - so
that whole check reported nothing on every run. It now logs the ini it read and
the effective values:

```
ddraw: ini 'dxwrapper.ini' we read: Override=0x0 Custom=0x0 UseNative=0 | FullscreenWindowMode=1 CustomDisplay=1280x1024
```

That one line is the answer to "what does the device actually see" if the
container supplies its own file.
### The canvas experiment: mechanism right, output blocked

Owner's instruction mid-session: "move away from assuming we can control Dd7to9
via dxwrapper.ini". Correct - and the session then proved it twice over.

Built: the canvas override in our own hooks (device backbuffer larger than the
game's mode, window resized borderless to match, composite scales the frame).
It works exactly as designed - `sizes: backbuffer=1920x1080 source=800x600`,
the game's mode switches still happen (640x480 movie -> 800x600 menu), the idle
pump runs at 65 Hz - and then a whole-canvas red fill appears on screen as an
exact 800x600 rectangle. Dd7to9 presents only the game's own rect.

Along the way, two false trails worth remembering: the viewport was still
800x600 so our draw was clipped (that was the "game drawn in the corner" image,
not the wrapper), and PrintWindow captures were taken while the game had
switched the display to 800x600.

Canvas is now opt-in (`aoe2wxr_canvas.txt`: `display` or `WxH`), default off,
and the desktop self test is still 8 of 8. The launcher no longer writes
CustomDisplayWidth/Height at all.

StretchRect on the device is now hooked (log only) so we can see the wrapper
scale if it ever does - it never did, which is how the 1:1 truth was found.

Open: whether the runtime captures a window that is ours rather than the game's.
That is the make-or-break for a 1400x1400 canvas.
### Assumption corrected: the device is always fullscreen

Owner, same session: the device says `windowed=0` on every run, so assume
exclusive fullscreen. That reframes the canvas work correctly:

- in fullscreen the DISPLAY MODE is the output - there is no client rect, so the
  window-resize fight is pointless there and is now skipped when the device is
  fullscreen;
- the extra swap chain is harmless but cannot change the capture without a
  window to fill;
- the mode is Dd7to9's to set, from the game's own request, and the game's
  maximum is 1280x1024 - so that is the ceiling.

The self test now reports `windowed / fullscreen` as a fact rather than failing
on it (`FULLSCREEN (expected on device)`). 10 of 10 on the desktop, including
the canvas configuration.
### First real device run: both titles, ten configurations

Owner reported back with all ten logs. What they say:

- **The container display is 1400x1400** - our own client logs
  `xr: system='OCULUS EUREKA 14 2026-10-06 1400x1400 840x880 BINARY_UDP'`. The
  game runs **800x600 exclusive fullscreen** inside it, so the runtime stretches
  an 800x600 image to the panel. That is the quality ceiling at the menu, and
  the only lever is the game's own resolution.
- **The intro skip works on device**: three posted messages, `Reset 640x480 ->
  800x600`, then it stops poking. No ESC, no InputAPI key.
- **Real head tracking reaches the camera**: `camera: roll=+1.0, +14.7, -34.5,
  +10.5 deg` with the eye and forward vector moving. That is the owner's head,
  not a synthetic sweep.
- **The table renders** (`composite: table up`, eye 1.61 m, fwd near +Z).
- **The canvas experiment fails on device**: `CreateAdditionalSwapChain
  800x600 FAILED hr=0x8876086c` - additional swap chains are not available on
  that fullscreen device. It is moot: the runtime stretches the capture anyway.
- **`age2_x1` still dies in active mode at ~2 s**, but passive reaches
  `CreateDevice`. With nohooks also dying, the only shared difference from
  passive is the InputAPI handshake started in `DllMain` - `WSAStartup` under
  the loader lock. Deferred to the skip thread (C19).

Also confirmed from the runtime's own packet: the button string is **19**
characters, not 21 - indices 19/20 (IS_IMMERSIVE / IS_SBS) are not sent.
### Three fixes from the video and the logs

1. **Trigger clicks at the title screen did nothing.** 46 InputAPI clicks, zero
   button messages at the game's pump - menus ignore that transport while a
   match does not. Clicks now post a real button message when the game is idle
   and use InputAPI when it is presenting (C20).
2. **The table flashes back to 2D.** Not reproduced on the desktop, so the two
   candidates are instrumented instead of guessed: a `swapchain: Present` hook
   (if Dd7to9 presents through an additional swap chain, those frames bypass us)
   and a self-healing composite that rebuilds a stale frame texture and logs
   `composite: draw failed` when it happens. The next device log will name it.
3. **The pump was 77 Hz, not 72.** `1000/72` is 13.9 ms, so a fixed 13 ms Sleep
   ran fast. Nine periods of 14 ms and one of 13 average 13.9 exactly, with
   1 ms timer resolution; measured 60 presents per 0.83 s.

Desktop self test 10 of 10; `d3d9.dll` 420BE150...
### The device suite is now two runs, not ten

The four bisect configurations have finished their job, and the logs prove it:

| Configuration | AoE2 | Conquerors |
|---|---|---|
| MOD ON | device + table | was the failure under test |
| MOD ON + nohooks | device + table | same failure |
| MOD ON + nodraw | device | same failure |
| MOD OFF | device | device - worked |

So AoE2 needs neither the nohooks nor the nodraw bisect any more, and
Conquerors' three non-passive modes cannot be useful until MOD ON boots. A
device run that repeats them costs ~12 minutes and answers nothing.

`aoe2wxr_selftest.exe` now defaults to **QUICK on a headset** (one run per
title, MOD ON with the 6DOF check, ~2 minutes) and **FULL on a desktop**, with
`quick` / `full` to force either. Both verified: quick 2 of 2, full 10 of 10.

Two harness fixes came with it: the pump's startup gate dropped from 10 s to 8 s
so a short run has time to show a heartbeat, and a run under 20 s REPORTS the
camera metrics instead of failing them.

---

## 2026-12-17 — Notes refresh: intake of TinselAlpha + general_wxr; no code changed

**Context.** Owner welcomed this session, asked me to read the work of OpenCode
Tinsel Alpha first and then the `general_wxr` docs, and to update my own notes
in `Docs/OpenCode/DeepSeek41Flash` — noting these can be out of date and
overwritten with the newest information. Other OpenCode sub-folders (including
TinselAlpha), `Docs/MetaAI/` and `Docs/ClaudeCode/` are archival only and are
not to be edited.

**Read.**
- `Docs/OpenCode/TinselAlpha/`: `README`, `STATE_OF_PLAY`, `DIVERGENCES`
  (T1–T10), `NEXT_STEPS`, `WORKLOG` (695 lines, through the late 2026-12-08
  device-debug/lean-selftest work).
- `Docs/general_wxr/`: all 12 files in full (`CLAUDE.md`, `README`,
  `XRAPI_V0_4_DESC`, `TIPS`, `FIRST_STEPS`, `TOOLS`, `VD2XRAPI05`,
  `DEVELOPMENT_ADVICE`, `PC_INPUT`, `WINLATORXR_DESC`, `XRAPI_UPGRADE`,
  `PROJECT_PLAN`).
- Tree at HEAD `8ebba49` (2026-12-08 00:51, “Further progress on AoE2 WXR”),
  working tree clean. Re-read current `src/` behaviour at key seams (mode
  detection, census hooks, `XrInitAsync`/`SendFirstFrame`, pointer press
  machine, table transform) and `tools/selftest` / `clear_markers.h`.

**Verified by measurement on disk (2026-12-17).**
- `build\out\d3d9.dll` = `Release\Deployables\d3d9.dll` =
  `Release\Deployables\age2_x1\d3d9.dll` = 215,040 bytes, sha256
  `CEDDA7836F8D0413ACCA7A20725391D4BE9D2B509FEE2E59C0F28F13D79C02E7`
  (2026-12-08 00:46) — matches the `XrInitAsync` build.
- `Release\Deployables\aoe2wxr_selftest.exe` = 153,088 bytes, sha256
  `BD189E7087851A6563E990E6D1D028F0D9062D2DDCD8AB71DC399348E33514F8`
  (2026-12-08 00:31); launcher `22F5DFAD…A902CA`; table config `AFA38175…`.
- Owner staging copy (checked read-only): same d3d9 `CEDDA783…` in both
  slots, same selftest `BD189E70…`, and `aoe2wxr_roll.txt = 1` in both slots.
- External relay release at `D:\…\VD2XrAPI05\Release\VD2XrAPI05.exe` = 621,568
  bytes, sha256 `B9EBEA61101BED2BFD37B7ECBA06F1761831827E1A69AA3C755F305C4CEC11C1`;
  in-repo `tools\VD2XrAPI05_PreAlpha\Release\VD2XrAPI05.exe` = stale 2026-12-02
  `463999D0…592419`.

**Discrepancies found in the archival notes (not edited there; corrected here).**
- TinselAlpha `WORKLOG.md` final paragraph names `6F09588A…` d3d9 and
  `6C1374B6…` selftest as staged; actual build/staging/repo is `CEDDA783…` +
  `BD189E70…`. Treat the tree/hashes as authoritative.
- TinselAlpha `STATE_OF_PLAY.md` and `NEXT_STEPS.md` were last edited before
  the late-night 2026-12-08 device fixes (deferred pump, `SendFirstFrame`,
  sustained-800 detection, `XrInitAsync`, lean selftest); they present the
  device-run plan as still owed and omit the Conquerors diagnosis chain. This
  folder's `STATE_OF_PLAY.md` §5 has the full timeline.
- Selftest device default wait is 60 s in code (45 s desktop), not the 30 s
  mentioned earlier; code comment/values checked.
- Found one stale phrase in live `general_wxr/DEVELOPMENT_ADVICE.MD`:
  “check the mod sends milliseconds on 7278” contradicts `XRAPI_V0_4_DESC.md`
  §4 (haptics are amplitude/level, not duration). Corrected that line to say
  non-zero level on 7278 and cite §4, per `general_wxr/CLAUDE.md` (“fix the
  file”). No other general_wxr change made.

**Wrote / rewrote in this folder.**
- `README.md` — current role, authority order (owner > general_wxr > code/logs
  > archival), map, one-paragraph truth for 2026-12-17.
- `STANDING_ORDERS.md` — archival set now includes TinselAlpha; targets and
  stack facts (both titles, device 1280×1024, relay external); hard rules
  unchanged plus no synthetic sync pixel.
- `STATE_OF_PLAY.md` — full rewrite: artefacts/hashes, desktop/device stack,
  corrected milestone table, code shape (~6,100 lines, 13 TUs), input channels
  and owner spec status, 2026-12-07/08 evidence timeline, unproven list,
  condensed divergences T1–T10.
- `NEXT_STEPS.md` — full rewrite: immediate Conquerors device retest of
  `CEDDA783…` + roll A/B + 2D flash watch + Checkpoint 6; relay verification
  of pointer/table transform; build order (slice B menu/grips, trigger/grip
  semantics, surface hit-testing, radials, hands, HUD, billboards Routes A/B
  with mapped anchors, EULA, base-game device test); owner decisions.
- `DECISIONS.md` — consolidated owner decisions through 2026-12-08, newest
  superseding older (1280×1024 replaces 1400×1400; ground-only drag; one hand
  at a time; roll A/B; no synthetic sync).
- `CORRECTIONS.md` / `CODE_REVIEW.md` — historical evidence kept, status
  banner added; `NEXT_STEPS_TOOLING.MD` rewritten to the canonical external
  relay location + current reference + what the 2026-12-07/08 pass added about
  the relay (presentation/stereo, input rules, reusable external-repo code
  survey anchors, pitfalls); `QUESTIONS.md` and `QUESTIONS_FOR_OWNER.md`
  refreshed to current settled/open items.
- This entry appended.

**Cost.** One read/verification pass. No source changed, no builds run, no
deploy. One one-line doc fix in live `general_wxr/DEVELOPMENT_ADVICE.MD`.

**Unproven / owed (unchanged by a notes pass).** Device retest of
`XrInitAsync` on `age2_x1`; roll sign A/B; 2D flash; sync-pixel device check
with real packets; relay interactive verification of press logic; table
transform visual check; base `empires2` on Quest; billboards Route A/B.

---

## 2026-12-17 (later) — Reordered plan to PC-relay-first; no code changed

**Owner direction.** “Now that we know we have a way to test on PC more
properly, update any docs you need … then list next steps.” The PC relay
(`VD2XrAPI05`) is the proper development/test loop; headset runs are the
acceptance gate and the home of device-only questions.

**Changed (docs only).**
- `NEXT_STEPS.md` reordered:
  - §0 concrete PC-relay loop (canonical external release, `run.cmd -log`,
    `-game-window` needed for real capture/stereo, `-low-cpu`, no UDP Tester
    simultaneously, desktop renderer copy, 1280×1024 PC test copy, what relay
    cannot answer);
  - §1 verify existing build on relay first: boot/connect smoke, interactive
    pointer press logic (click/drag/dead-zone/double-click/one-hand lock/
    release semantics/channel choice), table transform visual + pointer
    agreement, roll/horizon sanity, base-game desktop parity;
  - §2 feature build order (slice B menu + grips first; trigger/grip selection
    semantics; surface hit testing; radials; hands; HUD; billboards Routes A/B
    with anchors; EULA; base Quest);
  - §3 device acceptance gate (Conquerors `XrInitAsync` retest, roll A/B, 2D
    flash, sync-pixel check, Checkpoint 6 comfort);
  - §4 owner decisions; §5 discipline.
- `NEXT_STEPS_TOOLING.MD` expanded with what the 2026-12-07/08 pass added
  about the relay (presentation/stereo capture conditions, input rules,
  external-repo reusable code survey anchors, pitfalls).
- `WORKLOG.md` this entry.
- Other status pages (`STATE_OF_PLAY.md`, `DECISIONS.md`, etc.) needed no
  factual change on re-read.

**Cost.** One pass. No source, no build, no deploy. **Next action for the
owner:** a relay session to run §1 against the PC test copy (owner in the
headset via Virtual Desktop + VDXR), starting with boot/TABLE and pointer
press logic.

---

## 2026-12-17 (overnight) — PC test helper built and run; no mod source changed

**Owner direction.** “Work on a test helper so you can automate some of the PC
testing where possible”, allowed to work overnight while the owner sleeps.

**Built in `tools/pc_test/` (new, committed candidate, no source changes):**

- `xr_synth.cs` — C# helper loaded by PowerShell `Add-Type`:
  - synthetic XrApi 0.5 stream to `127.0.0.1:7872` at 100 Hz (29 floats +
    21-char button string + META; frame id increments; quaternions normalised)
  - binds `7278` to capture the mod's `MODE_VR/MODE_3D/FOV` packets and `7728`
    to capture InputAPI `M,`/`K,` wire messages
  - independent mirror of the table geometry (`TableToLocal/ToWorld`) to aim a
    hand ray at a requested game pixel — used to verify the mod's pointer math
  - Windows display mode capture/restore (`PcDisplay`) around each run
- `pc_test.ps1` — fresh-hash check vs `build\out\d3d9.dll`; external relay
  `-selftest` preflight; refuses to run while `VD2XrAPI05` is active; WMI game
  launch; backups/restores transient markers, `aoe2wxr_clicks.txt` and
  `aoe2wxr_table.txt`; copies the mod log; writes a per-run report to `-OutDir`.
  - `-Scenario pointer` (auto-skirmish click script, waits for `mode: TABLE`):
    62 checks (63 with transform): build stamp, XrApi listen/first-frame/first
    packet, table geometry/transform reported (table + composite), outbound
    `MODE_VR=1`/`MODE_VR=0` wire packets, left/right InputAPI press+release
    wire strings, pixel-aim accuracy, press-pixel commit, 5 mm jitter not
    dragging, 8 cm ground drag with release following ground, border clamps
    `(8,8)` / `(w-9,h-9)`, double-click reuse within 300 ms aimed 10 px off,
    one-hand-at-a-time refusal + latch + re-arm, right-stick tap `H` vs hold,
    left-hand ray/trigger after activating left hand, no InputAPI failures.
  - `-Scenario menu` (no click script; idle pump at title menu): 11 checks for
    idle present, aim, posted `WM_LBUTTONDOWN/UP` + `via POSTED` channel,
    outbound `MODE_VR=0` and no InputAPI traffic.
  - `-TableYaw/-TableScale/-TableX/-TableZ` temporarily writes and restores
    `aoe2wxr_table.txt`; transform run verifies rotated/scaled pointer aim.
- `run_pc_matrix.ps1` — overnight matrix: pointer x1 + aok, menu x1 + aok,
  transform x1; writes aggregate report.
- `README.md` — usage, coverage, requirements, known observation.

**Verified on the PC test copy (d3d9 `CEDDA783…`, all runs zero failures):**
- `pointer-x1` 62/62 PASS (1280×1024)
- `pointer-aok` 62/62 PASS (1920×1080 on the desktop copy)
- `menu-x1` 11/11 PASS, `menu-aok` 11/11 PASS
- `transform-x1` (yaw 35°, scale 1.15, x 0.10, z −0.05) 63/63 PASS
- external relay `-selftest` PASS each run
- all five runs: cleanup verified (no game process, no leftover markers, x1
  table config byte-identical restored, root table file absent as before).

**Finding from the helper (not fixed; owner decision/spec):**
- First press that switches active hand uses the **previous active hand's last
  hit pixel**. In `PointerUpdate`, `UpdatePress` runs before the ray/hit update;
  with active right and left trigger pressed, the press frame uses right-hand
  `g_hit` (`pointer: LEFT down ... pixel=(576,563)`), while the same frame's hit
  becomes left hand `(384,512)`. The click commits at the old press pixel.
  Subsequent left-hand presses are correct (left hand is active). Recorded in
  `NEXT_STEPS.md`, `QUESTIONS_FOR_OWNER.md`, and a comment in `pc_test.ps1`;
  not asserted as a pass/fail check because the desired semantics are the
  owner's call.
- Pointer press logic (armed click/drag, 5 mm jitter, 8 cm ground drag,
  double-click reuse, border clamps, one-hand lock latch, stick click, InputAPI
  press+release wire, left-hand ray after activation) is now **verified on
  the PC** synthetically; still worth a relay session for real hands/visual
  and a device pass for the actual runtime.

**Cost.** New tool files only; no changes to `src/`, `build\out`, or the PC
test copy DLLs. Overnight runtime ~4 minutes (5 runs). Reports/logs in the
temp `-OutDir` used for the runs, not committed.

---

## 2026-12-17 (later still) — Pointer hand-switch ordering fix + left menu → F10

**Owner direction.** “Continue developing and I’ll review in the morning.”

**Changed (`src/input/pointer.cpp` only):**

1. **Active-hand switch first press fixed.** Extracted the ray/hit computation
   into `UpdateRayHit(active, st)` and call it **before** `UpdatePress` in
   `PointerUpdate`, after the active-hand selection. A press on the frame a
   trigger switches the active hand now uses the new hand's fresh hit (left
   trigger from right-active lands on the left-hand ray pixel), while the
   helper's early returns no longer skip releases or stick clicks when the ray
   misses. This resolves the finding the 2026-12-17 helper recorded and
   tightens `tools\pc_test\pc_test.ps1` to assert the first-press left-hand aim
   directly.
2. **Left menu button (index 1) → F10 (in-game main menu).** Owner decision
   2026-11-30 remapped it to the main menu rather than ESC; F10 is AoE2's
   main-menu key (measured 2026-12-01). Press edge posts `VK_F10` (`KeyTap`)
   and pulses `GetKeyboardState` (`KeyPulse`) like the stick hotkeys; logs
   `input: left menu button -> F10 (main menu)` after the `keytap:` line.
   `pc_test.ps1` presses button 1 last (F10 opens the game menu and ends TABLE
   presenting) and asserts both log lines.

**Built.** `build\build.bat` clean `/W4`: `build\out\d3d9.dll`, 215,552 bytes,
sha256 `0ACF010264759B533DBCDA4976A673E39F99F259DAF1C1E8AB6EB79002218B54`.
Deployed to PC test copy root/age2_x1, `Release\Deployables` root/age2_x1 and
`E:\tmp\AOE2` staging root/age2_x1 (all hashes match). Earlier intermediate
pointer-order-only build was `A2D2317144AA0AC2EAB44CAFF2F421214140C0F655A132318259BA1F4BDCCAAD`
(60/60 pointer x1 PASS) before F10 was added.

**Verified by `tools\pc_test\run_pc_matrix.ps1` on `0ACF0102…` (0 failed
runs):** pointer x1 **62/62**, pointer aok **62/62**, menu x1 **11/11**, menu
aok **11/11**, transform x1 **63/63**, relay `-selftest` PASS each run. New
check `left trigger uses left-hand aim on first press` PASS on both titles;
`left menu button -> F10` + `keytap: posted key vk=0x79` PASS on both titles.
Cleanup verified after the matrix (no game process, markers removed, table
config restored).

**Also corrected in notes:** EULA auto-accept was already implemented in
`src/input/intro_skip.cpp` (`EulaThread` accepts a dialog whose title contains
License/Licence by clicking its `Accept` button; seen in PC logs as
`eula: accepted automatically (button 'Accept')`). Older TinselAlpha/DeepSeek
notes said “not implemented” — that was stale and is corrected in
`STATE_OF_PLAY.md`, `DECISIONS.md` and `README.md`. Remaining EULA question is
only whether other modal dialogs should also auto-dismiss.

**Not done / owner review:** nothing here has been on the Quest 3 yet; the
heading/pointer ordering matches `A2D23171…` + F10 addition, to verify on
hardware. Slice B (menu + grips) not started — menu opener/grip semantics
still await owner confirmation. Device acceptance gate unchanged.

---

## 2026-12-18 — Launcher roll-sign checkbox (no text files on the headset)

**Owner request.** “I'm not editing a text file on the VR device, is this part
of the launcher? … for a quick test, can we make that an option I choose as it
starts up?” (`aoe2wxr_roll.txt` was a marker beside the DLL; launcher did not
touch it.)

**Changed (`tools/launcher/wxr_launcher.cpp` only):**
- Added checkbox **IDC_ROLLPLUS**: `Table roll: flip sign to +1  (unchecked =
  default -1)`. Window enlarged to 560×396; Run Tests/Quit shifted to y=244,
  status to y=292.
- Initial state reads existing `aoe2wxr_roll.txt` (root first, then `age2_x1`)
  with the same first-byte rule as `composite.cpp` (`-` → -1, anything else →
  +1; absent → unchecked default -1).
- On title launch **and** on Run Tests, `ApplyRollSign()` writes `"1\r\n"` to
  `aoe2wxr_roll.txt` in **both** title folders (checked) or deletes it from
  both (unchecked, code default −1). Logs initial value, checkbox clicks, and
  each folder apply; `ClearStaleTestMarkers` still leaves roll as a setting.
- `Release\Deployables\README.txt` updated: launcher checkbox description and
  corrected roll-marker semantics (absent = default −1, `"1"` = alternate).

**Built.** `tools\launcher\out\aoe2wxr_launcher.exe`, 121,856 bytes, sha256
`8E7BACB5633B2E6069F813FC9B50D87964B287DD04BC61E009DB134A27CE27BC`.
Copied to `Release\Deployables`, `E:\tmp\AOE2` staging, and the PC test copy
(all hashes match). Updated `README.txt` hash `4BD40DDC…84550F` copied to
staging too. `d3d9.dll` unchanged `0ACF0102…`.

**Verified by UI automation on the PC test copy (actual launcher window,
`GetDlgItem`/`BM_CLICK`/`BM_GETCHECK`):**
- Existing `aoe2wxr_roll.txt=1` in both folders → checkbox starts **checked**;
  uncheck → log `roll: launcher choice -> -1 (default, XOPS)`; click The
  Conquerors → both markers **removed**, log `roll: default -1 (marker
  removed)` in both folders.
- Markers absent → checkbox starts **unchecked**; check → log `+1 (alternate)`;
  click Age of Kings → both markers written with content `1`, log `roll: +1
  (aoe2wxr_roll.txt=1) written` in both folders.
- Test game processes killed; roll markers removed afterwards; PC test copy
  returned to no-roll-marker state. Launcher log is in the PC test copy only.

**Note for staging:** `E:\tmp\AOE2` still has `aoe2wxr_roll.txt = 1` in both
slots from the earlier A/B, so the new launcher will start with the checkbox
**checked**; the owner can uncheck it to return to default −1 without editing
files. Launcher was only tested on the PC desktop copy, not on device yet.

---

## 2026-12-18 (later) — Device-test fixes: XrAPI shutdown, table distance, FOV, crosshair, gameplay key filter

**Owner report from device test (2026-12-18):**
1. Run Tests works, but XrAPI was not shut down as the tests close, so the
   launcher reappeared while still in full PCVR mode (stretched full display).
2. Default table position relative to the HMD too close — move a little further.
3. Table still distorts as the view rotates, hard to tell if roll is correct.
4. Yellow cursor square a bit too big — smaller now, later hide/laser pointer.
5. Ignore keyboard keys ENTER, SPACE, X, Y, A, B during gameplay so controller
   XrAPI face buttons can be used without triggering normal game actions.
6. Asked whether `aoe2wxr_selftest.exe` is still used or only the launcher.

**Changed:**
- **XrAPI shutdown (`src/xr/client.cpp/.h`, `src/d3d9_proxy.cpp`,
  `tools/selftest/wxr_selftest.cpp`):**
  - new `XrShutdown()`: sends `0 0 0 0 90 90` (MODE_VR=0) and deletes
    handshake `vr` + `input_version`; called from `DLL_PROCESS_DETACH` before
    `IntroSkipShutdown()`/`LogShutdown()`.
  - self-test `CleanupXrSession()` sends three MODE_VR=0 packets to 7278 and
    deletes `vr`/`input_version`; called after every `RunOne` (games are killed
    by `TerminateProcess`, so detach does not run) and once at the end of
    `WinMain` before summary. Also fixed the self-test's fallback path bug
    (`"%cxrtemp"` -> `"%c:\\xrtemp"`, which had been writing/deleting in
    `Exrtemp` instead of `E:\xrtemp`).
  - Verified on PC with UDP capture on 7278 while running
    `aoe2wxr_selftest.exe 15`: 1296 packets total — 1285 menu `MODE_VR=0`
    (fov 106.26x90) + 11 explicit cleanup `0 0 0 0 90.00 90.00`; after exit
    both `E:\xrtemp\vr` and `input_version` were absent; summary 2/2 PASS.
- **Default table distance (`src/render/table.cpp`, `src/render/table.h`,
  `aoe2wxr_table.txt`):** `table_near` default **0.35 → 0.55 m** (20 cm farther
  from the HMD; table centre z now 1.15 m). Updated shipped configs in
  `Release\Deployables` (both slots), `E:\tmp\AOE2` staging (both slots), and
  PC test copy `age2_x1\aoe2wxr_table.txt`. Existing device config files had
  to be updated too, because a saved `table_near=0.35` overrides the code
  default.
- **Distortion on head rotation (`src/render/composite.cpp/.h`,
  `src/d3d9_proxy.cpp`):** outbound 7278 FOV was hard-coded `90.00 90.00`
  while the projection actually renders vertical 90° and horizontal
  `2*atan(aspect*tan(45°))` — **102.68° at 1280×1024, 121.28° at 1920×1080**
  (violating C7 "send the FOV you actually render with"). New
  `CompositeGetRenderFovDeg()` derives both from live texture/frame aspect and
  `Table().fovY`; `PresentFrame` sends those every frame and logs
  `xr: outbound FOV %.2f x %.2f deg` on change. PC tests confirm wire values
  `102.68 90.00` (x1) and `121.28 90.00` (aok); menu = `106.26 90.00`.
  Device verification of the skew is still owed.
- **Crosshair (`src/render/composite.cpp`):** half-size `0.022 → 0.011 m`
  (4.4 cm → **2.2 cm** square); full hide + basic active-hand laser pointer
  left for later as requested.
- **Gameplay keyboard filter (`src/input/msg_hook.cpp`):** while
  `AeInGame()!=0` (a match), **ENTER, SPACE, X, Y, A, B** are swallowed from
  message queue (`PeekMessageA`/`GetMessageA`, including WM_CHAR) and zeroed
  from `GetKeyState`/`GetAsyncKeyState`/`GetKeyboardState`; menus/modals are
  unaffected. Logs `key-filter: gameplay ignores vk=0x..` (rate-limited).
  `tools\pc_test` now posts a real `WM_KEYDOWN/UP X` to the game window during
  a match on both titles and asserts `key-filter: gameplay ignores vk=0x58`.
- **Selftest:** still present and still used — the launcher's Run Tests button
  launches `aoe2wxr_selftest.exe`; keep it deployed. Answer to owner: use
  launcher for play/roll option; selftest runs behind Run Tests (and can be
  run standalone for boot acceptance).

**Built / deployed:**
- `d3d9.dll` 226,304 bytes sha256
  `17E927DF18881C2EF157B656AF491B1AA4D4231DF18942B2554B9B20B8BC973B`
  (build\out, Release\Deployables both slots, E:\tmp\AOE2 both slots, PC test
  copy both slots).
- `aoe2wxr_selftest.exe` 153,600 bytes sha256
  `B531083FC2D01A9A8CCB909290D3C5D16F5C15BD599BE9FF8E73018541F84EFA`
  (tools\selftest\out, Release\Deployables, E:\tmp\AOE2, PC test copy).
- `aoe2wxr_table.txt` 280 bytes sha256
  `E0CD2A9E50059C551ECC0A714A00F0D5831EF7F52424D27BA00BF8F794D3BDCC`
  (Release\Deployables both, E:\tmp\AOE2 both, PC test copy age2_x1).
- Launcher unchanged `8E7BACB5…`; README unchanged `4BD40DDC…`.

**Verified via `tools\pc_test\run_pc_matrix.ps1` on `17E927DF…` — 0 failed runs:**
pointer x1 **64/64**, pointer aok **64/64**, menu x1 **11/11**, menu aok
**11/11**, transform x1 **65/65**; relay `-selftest` PASS each; includes new
FOV and key-filter checks and updated near=0.55 config. Helper default config
near updated to 0.55 too (otherwise base game aim math assumed 0.35 and 11
base checks failed until fixed).

**Unproven:** all on Quest to verify — mode 0 cleanup after Run Tests, table
distance feel, whether correct FOV removes the head-rotation skew (if not,
try `aoe2wxr_flat.txt` control and inspect logs), smaller crosshair, whether
the gameplay filter catches whatever input the runtime/controller sends for
those keys (PC test confirms messages/state hooks; device runtime path still
needs observation).
---

## 2026-12-19 — Device logs read: roll default confirmed, Conquerors still fails active, deferred runtime start + flat virtual cursor

**Owner supplied copied device logs (E:\tmp\AOE2\DeviceTest, run 23:53–23:55 on
build 17E927DF… / selftest B531083F…) and stated: the default roll value is
correct.**

**What the logs show:**
- AoK PASSES on device: full boot, intro skipped, table up, poses PASS
  (10 camera lines, fwd span 0.47), xr: outbound FOV 102.68 x 90.00 deg
  (1280x1024; 106.26 at 800x600), key-filter: gameplay ignores vk=0x0D
  observed in the match, table line near=0.55.
- The Conquerors STILL FAILS MOD ON: on, 
ohooks, 
ohooks+noskip each
  stop immediately after eal d3d9: … -> 7A420000 (~2.1 s), before
  Direct3DCreate9(sdk=32) -> …, with no xr: lines; passive boots fully
  (CreateDevice, first Present, clean exit). XrInitAsync was already in the
  failing build, so the loader-lock/async-XR theories are dead. Active+nohooks+
  noskip vs passive differed only in two threads started inside our
  Direct3DCreate9 export: the XR init thread and the idle pump thread.
- The 23:54 run actually used roll sign +1 because staging still had
  oe2wxr_roll.txt = 1 (launcher log wrote +1 at 23:53:25), and the mod log's
  "aoe2wxr_roll.txt absent/present" text was wrong because it was derived from
  ollSign < 0.

**Changes made (build 9956F247…):**
- src/d3d9_proxy.cpp: Direct3DCreate9 no longer starts XR or the pump.
  New StartRuntimeOnce() runs at the first Hooked_Present, calling
  XrInitAsync() and StartPumpOnce() after the game owns a live device.
  Diagnostic markers oe2wxr_noxr.txt / oe2wxr_nopump.txt (g_noxr,
  g_nopump, read in ReadFlags) isolate the two components if needed; log
  untime: start at first present (xr=1 pump=1).
- src/render/composite.cpp/.h: **virtual cursor in FLAT/fullscreen frames** —
  HideOsCursorOnce() hid the OS cursor once for the whole mod; flat branch
  draws a small yellow arrow with dark outline at the OS cursor's client
  position mapped through the frame's fit and roll rotation
  (DrawFlatCursor), logs composite: flat virtual cursor drawn at client
  (x,y) -> canvas (x,y). Fixes the cursor being invisible after returning
  from the table to 2D menus (owner report). Roll-sign log now reports actual
  marker state/value ("absent" / "= 1 (flipped)" / "= -1").
- 	ools/selftest/wxr_selftest.cpp: ladder extended with
  kNoXr (
ohooks+noskip+noxr) and kNoPump (
ohooks+noskip+nopump)
  before passive; mode labels, expectations and marker cleanup updated.
- 	ools/clear_markers.h: new markers added to the transient cleanup list;
  launcher rebuilt (E652DBF6…) so it clears them.
- Staging E:\tmp\AOE2 roll markers removed (both slots) per owner's default
  -1 confirmation; README updated (323EE92C…).
- Selftest B531083F… -> A91CE7A5…; d3d9 17E927DF… -> 9956F247….

**Verified on PC:** pointer x1/aok 64/64, menu x1/aok 11/11, transform x1
65/65, 0 failed matrix runs on 9956F247…; menu log shows
composite: flat virtual cursor drawn at client (400,300) -> canvas (400,300);
desktop selftest 2/2 PASS, exit 0.

**Unproven:** device run of 9956F247… + A91CE7A5… — does Conquerors boot
MOD ON with first-Present runtime start; if not, +noxr/+nopump rows name the
trigger; virtual arrow visibility/tracking in menus; FOV/roll/distortion,
0.55 m table, 2.2 cm crosshair, key filter on device; Run Tests cleanup.
