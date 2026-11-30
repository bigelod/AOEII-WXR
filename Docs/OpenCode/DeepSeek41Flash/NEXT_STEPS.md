# Plan and the next on-device test

Rewritten 2026-11-29 after the input question was settled on hardware. The
history is in `WORKLOG.md`; this file is only what to do next.

---

## 1. The next on-device test

**Goal:** prove the mod can move the game cursor and click the game. Everything
below depends on it, and nothing else is worth building until it is answered.

### Before launching

- Copy `Release\Deployables` to `D:\Win\Age of Empires II` (root **and**
  `age2_x1\` — both need the five files).
- Start `aoe2wxr_launcher.exe`, choose **Age of Kings** (`empires2.exe`).
- Accept that a lock file `/Win/Age of Empires II/aoe2wxr_table.txt` edit is not
  needed for this test — defaults are fine.

### The tests, in order

| # | Do this | Pass means |
|---|---|---|
| 1 | Reach the menu | InputAPI **keys** work on device (`skip: InputAPI ESC sent 3x` in the log, then the menu appears) |
| 2 | Start a skirmish, point at the table | The **yellow crosshair** sits on the table where you point → ray maths is right on real poses |
| 3 | Look at the in-game cursor | It follows the crosshair → `SetCursorPos` warp wins inside the game |
| 4 | Press the trigger | A click happens in the game → InputAPI clicks reach the game, not just the probe |

### Answers we need, and what each failure means

| Symptom | Meaning | Next |
|---|---|---|
| No crosshair at all | ray missed the table on every frame | `pointer: ray …` line at verbose shows origin/dir; check eye height and table bounds |
| Crosshair right, cursor still | runtime or game reclaiming the mouse | check `MODE_VR = 1` is being sent; check the runtime's mouse toggle |
| Cursor right, trigger does nothing | clicks land on the desktop but not in the game | the game reads input some way InputAPI does not reach; go to the message-rewrite path, which `empires2.exe` demonstrably uses |
| Everything works | pointer is functionally complete | move to §3 |

**Log lines to read:** `pointer: hit hand=… uv=… pixel=…`, `inputapi: LEFT click
sent`, `pointer: warping the cursor via SetCursorPos`, `skip: InputAPI ESC sent
3x`.

---

## 2. Known-good facts (do not re-derive)

- `SetCursorPos` warps work in the container whenever the runtime's mouse is off,
  and **`MODE_VR = 1` turns it off**. Measured on device.
- InputAPI clicks work in VR mode on device. The message form is
  **`M,true,false,false,false,false`** — comma-separated `true`/`false`, not the
  `M,TFFFF` in the docs. `XrVersion05` uses `Boolean.parseBoolean`.
- InputAPI keyboard is `K,<x11 keycode>`; ESC = 9. `input_version` is **never
  read by the runtime** — do not manage it for correctness, only for tidiness.
- Button indices: 0 L-grip, 1 L-menu, 2 L-stick-click, **3-6 L-stick
  left/right/up/down**, 7 L-trigger, 8 X, 9 Y, 10 A, 11 B, 12 R-grip, 13
  R-stick-click, **14-17 R-stick directions**, 18 R-trigger, 19 IS_IMMERSIVE,
  20 IS_SBS.
- `empires2.exe` takes the mouse as **window messages** (`msg(peek): move
  pt=…`); `age2_x1.exe` does not. The base game is therefore the easier target
  for pointer work.
- The base game runs in the container; it only failed on the *desktop*.

---

## 3. Build order after the test passes

1. **Selection state** — trigger means left click, right click with a unit
   selected, double click with A/X held. All three branches need to know what
   the game has selected. This is a game-state read: do it once, properly, with
   Cheat Engine, and it also serves the scroll keys.
2. **Modifier + double click** — A (right controller) or X (left) held with that
   controller's trigger sends two clicks with a **measured** gap. The gap is a
   tuning value, not a guess: InputAPI already spends 50 ms per press.
3. **Radials on Y (left) and B (right)** — pointer hits take priority over game
   input; stick+trigger is the alternative; Y/B again or grip closes. Grip is
   **modal**: while a radial is open it closes it and does not move the table.
4. **Table manipulation** — single grip moves, both grips scale and yaw. Deltas
   only, yaw only.
5. **Table menu** — reset to the launcher default, or save the current transform
   as the new default. Default eye height **1.5 m**.
6. **Mode switching** — `MODE_VR = 1` in game, `0` for menus, in **one**
   function that owns both the outbound packet and the handshake files.
7. **Launcher** — pre-flight checks, config file, then the updater ported from
   `XOPS-WXR/launcher-xr`.

---

## 4. Open decisions (owner's call, not mine)

- **What opens the in-game table menu.** Y and B are now radials; the left menu
  button is ESC; grip and trigger are the table and the pointer. Nothing is free.
- **Deselect: grip release-without-movement, or a radial sector?** Grip is
  already the table's.
- **The double-click gap**, once measured, as a default vs a setting.

---

## 5. Discipline that has already paid for itself

- One change per deploy; nothing "done" until the owner has seen it on hardware.
- Logs before theory. Tonight: two of the three bugs found were ours (ESC into
  the EULA dialog; ESC held 2.5 s), and both were visible in a log line.
- Screenshots cannot see this game; the owner's eyes and the log are the
  instruments.
- A process launched from a tool call is reaped when the call ends — launch the
  game through `explorer.exe`, never `Start-Process`.
- Logs are written per line and flushed: the sandbox is killed, not shut down.
