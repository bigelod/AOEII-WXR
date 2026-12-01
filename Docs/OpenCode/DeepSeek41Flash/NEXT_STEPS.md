# Plan and the next on-device test

Rewritten 2026-11-30. The history is in `WORKLOG.md`; this file is only what to
do next, and what each result would mean.

**Device state as of 2026-11-30 (evening):** AoE2 boots, skips, draws the table
and tracks the head in every mode. Conquerors still died in active mode before
the `WSAStartup` fix (C19); the next device run is one MOD ON per title. Clicks
at the title screen were InputAPI-silent and now post real messages (C20).

**Desktop baseline as of 2026-11-30:** `aoe2wxr_selftest.exe` reports **8 of 8
configurations pass** - both titles, MOD ON / +nohooks / +nodraw / MOD OFF - and
the startup movies are cleared by our own posted messages in all eight. Any
device failure from here is a difference in the container, not in the code.

---

## 1. The next on-device test

**Goal:** answer, in one session, the four questions that have each cost a
deploy cycle:

1. does the container give us a **borderless** device (`windowed=1`);
2. does **`age2_x1`** survive active mode (it did not, twice, before the lock
   fix);
3. does the intro clear on device **without the player touching anything**;
4. if something fails, **which layer** is responsible.

### Before launching

- Copy `Release\Deployables` into `D:\Win\Age of Empires II` - root **and**
  `age2_x1\` (a DLL loads from the folder of the exe being run).
- Start `aoe2wxr_launcher.exe`. It recreates `dxwrapper.ini` every launch; player
  preferences live elsewhere and survive.
- Press **Run Tests** (debug menu). It runs `aoe2wxr_selftest.exe`, which:

  - warns first, with **No** as the default button;
  - runs both titles four ways: **MOD ON**, **+ nohooks**, **+ nodraw**,
    **MOD OFF (passive)**;
  - waits up to **120 s per run**, ending early if you close the game;
  - writes `selftest_summary.txt` and keeps each run's raw log as
    `selftest_<aoe2|aoe2_x1>_<on|nohooks|nodraw|off>_<timestamp>.txt` beside the exe.

- You do not have to play. If you can, **skip to the title screen and quit** for
  each run - that proves more than a kill at the deadline.

### The tests, in order

| # | Do this | Pass means |
|---|---|---|
| 1 | Let the selftest run, hands off | Intro clears by itself; three MOD ON variants reach a device |
| 2 | Hold **A + X** during a run if the game will not exit normally | the harness records `USER REPORTED: could not click EXIT` and fails that run |
| 3 | Bring back all `selftest_*.txt` | the logs are the evidence; the summary alone is a scoreboard |
| 4 | Then play: start a skirmish, point at the table | the crosshair and the game cursor agree with where you point |

### Answers we need, and what each failure means

For each title:

| MOD ON | + nohooks | + nodraw | MOD OFF | Conclusion | Next |
|---|---|---|---|---|---|
| FAIL | **PASS** | FAIL | PASS | an **IAT write** kills it | stop patching that exe's import table; hook at API level |
| FAIL | FAIL | FAIL | PASS | dies **before** hooks and drawing: `DllMain`'s own work | bisect inside `DllMain` (log init, EGL, threads) |
| FAIL | FAIL | **PASS** | PASS | the **drawing** path | `composite:` lines: state block, StretchRect, texture recreate |
| PASS | - | - | - | booting is solved for that title | move to the table/head controls |
| - | - | - | **FAIL** | not us: the game or the container | nothing in the mod to fix |

Also read, in every failing log, **the last line before silence**:

- ends at `waiting for Direct3DCreate9` → our `DllMain` or the wrapper, before
  any D3D9 call;
- ends after `Direct3DCreate9` but before `CreateDevice` → the CreateDevice hook;
- ends after `CreateDevice` → `Present`/drawing;
- repeating `CreateDevice:` lines → recursion (the report counts them);
- `Reset: 640x480` with nothing after → the movie window, not the game.

**Log lines to read:** `ddraw:`, `skip: transport=`, `skip: intro cleared after N
posted messages`, `CreateDevice: ... windowed=`, `composite: per-frame state
block`, `xr: listening`, `camera: q=... fwd=...`.

---

## 2. Known-good facts (do not re-derive)

### Input

- InputAPI **mouse** works on device; `M,true,false,false,false,false` is the
  form (comma-separated booleans, not `M,TFFFF`). Buttons **latch** until the
  all-false message, so drags are possible.
- InputAPI **keyboard does not reach this game**: `K,9` (ESC) and `K,36` (Enter)
  were both ignored, while the runtime's own keys work.
- The game reads **`GetKeyboardState`** once a game is running, so keyboard
  actions are delivered by writing that array (`KeyPulse(vk, polls)`), not
  through InputAPI.
- While a **movie** plays, the game calls `GetKeyboardState` **zero** times. The
  movie is its own `AVIWnd32` window pumped by `GetMessageA`, so the skip is
  **`PostMessage(WM_KEYDOWN VK_RETURN)` + a click** to that window. Verified on
  both titles; no focus needed; works in passive mode.
- Button indices: 0 L-grip, 1 L-menu, 2 L-stick-click, 3-6 L-stick directions,
  7 L-trigger, 8 X, 9 Y, 10 A, 11 B, 12 R-grip, 13 R-stick-click, 14-17 R-stick,
  18 R-trigger, 19 IS_IMMERSIVE, 20 IS_SBS.

### Rendering

- **The game's menu presents nothing** once it settles - measured: no presents
  on mouse movement, none on hover. Everything we draw lives inside `Present`,
  so at a menu the table is a frozen picture unless the **idle pump** runs
  (`aoe2wxr_freerun.txt`, which the launcher creates). With it: ~70 Hz, and
  `camera:` heartbeats continue once a second.
- The camera maths is **proven correct on the desktop** with an injected pose:
  yaw 90 deg turns `fwd` from `(0,0,1)` to `(-1,0,0)`. So if the device's table
  does not follow the head, it is either **no pose arriving** (`q` constant) or
  **nothing presenting** (no heartbeats at all) - and the log now says which.
- `SetCursorPos` warps work whenever the runtime's mouse is off, and **MODE_VR =
  1** turns it off. Measured on device.
- `dxwrapper.ini` must carry `Dd7to9 = 1` under `[Compatibility]` and
  `FullscreenWindowMode = 1` under `[d3d9]`. Wrong section = silently ignored.
- Per-frame `D3DSBT_ALL` is **opt-in** (`aoe2wxr_stateblock.txt`) because under
  Box64 it starves the frame loop. If a log says `state block ON` without the
  marker, that is a bug (it was: `bool = -1`).
- "Passive" removes the **input** hooks, the XrApi client and our draw. It does
  **not** remove the D3D9 hooks - we are `d3d9.dll`, always.

### Modes (marker files, in the game folder)

| File | Effect |
|---|---|
| `aoe2wxr_passive.txt` | logging only: no input hooks, no XrApi, no draw, no packets |
| `aoe2wxr_nohooks.txt` | active, minus the three input IAT installs |
| `aoe2wxr_nodraw.txt` | active, minus `PointerUpdate` and `CompositeDraw` |
| `aoe2wxr_verbose.txt` | verbose logging, including the camera heartbeat |
| `aoe2wxr_noskip.txt` | let the startup movies play |
| `aoe2wxr_freerun.txt` | present the frame ourselves when the game has gone quiet (the launcher sets this) |
| `aoe2wxr_keytest.txt` | pulse and post H ten times, logging each - the keyboard probe |

---

## 3. Build order after the boot test passes

1. **Table menu and preferences** - table transform with a saved default, reset
   in-game, launcher-owned defaults (eye height 1.5 m).
2. **Surface-aware hit testing** - HUD bands, panels, billboards, table, in that
   priority order. This is the prerequisite for stopping the continuous cursor
   warp, which is still the honest behaviour for menus.
3. **Radials on Y (left) and B (right)** - pointer hits take priority; grip
   closes a radial and does not move the table.
4. **Hands** - gauntlet box for the active hand, ghost for the idle one, physical
   grab at panel/table edges, two-handed rotate/zoom.
5. **Billboards** - cylindrical, yaw only, up = table up; a line from directly
   above.
6. **Mode switching** - `MODE_VR = 1` in game, `0` for menus, in one function
   that owns both the outbound packet and the handshake files.

---

## 4. Open decisions (owner's call, not mine)

- **What opens the in-game table menu.** Y and B are radials; the left menu
  button is ESC; grip and trigger are the table and the pointer. Nothing is free.
- **Deselect: grip release-without-movement, or a radial sector?**
- **Container resolution:** 1400x1400 or 1280x1024. The table fills the capture
  only in the second case.
- **Double-click gap** as a default versus a setting, once measured.

---

## 5. Discipline that has already paid for itself

- One change per deploy; nothing "done" until the owner has seen it on hardware.
- Logs before theory. This session: the intro skip was fixed by *measuring who
  listens*, not by trying another key.
- Screenshots cannot see this game; the owner's eyes and the log are the
  instruments.
- A handler must never depend on the thing it is supposed to unblock. Two
  instances of that bug (EULA on `Present`, skip on `Present`) each cost a night.
- A test that measures the wrong thing is worse than no test: the self test
  reported "hooks installed" from a line every mode prints.
- Logs are written per line and flushed: the sandbox is killed, not shut down.
