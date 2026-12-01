# Questions for the owner (session of 2026-11-29/30)

Written while you slept, so the session could keep working instead of stopping.
Answer the ones that matter; the rest can wait.

## Blocking the device tests

1. **`windowed=0` persists on device.** Every device log says `CreateDevice: …
   windowed=0` even though the game folder's `dxwrapper.ini` has
   `FullscreenWindowMode = 1` under `[d3d9]`. On the PC the same file works
   (`windowed=1`). So the container is reading a *different* config. Do you know
   where WinlatorXR keeps its Dd7to9/dxwrapper settings — a per-container
   setting, or a file inside the image at
   `/data/user/0/com.winlator.cmod/files/imagefs/`?

2. **Container resolution.** Which do you want to ship: 1400x1400 (square, suits
   the panels, more pixels for our layer) or 1280x1024 (matches the game's own
   max mode exactly, no empty border)? The answer decides whether the table
   fills the capture.

3. **Can the `Avi` folder be renamed on the device install?** The cutscenes are
   Indeo IV50 and cannot decode — the game hangs on a black frame or exits. If
   missing movies are tolerated, renaming the folder removes the whole problem
   and the intro skip becomes unnecessary.

## Design confirmations

4. **Eye height default.** You said 1.5 m; the code currently uses 1.60. Confirm
   1.5 as the shipped default.

5. **Dominant hand.** Default right until a left click from the other hand, with
   a "never swap" option. Confirm the default for left-handed players is a
   launcher setting rather than a first-run question.

6. **One-handed mode.** Active hand's stick = size, hand twist = yaw. Confirm
   that "twist" means yaw about the table's up axis (not the hand's local axis).

7. **`H` on right stick click** — confirm that stays, and whether a double-tap
   should cycle idle villagers (so one press is not doing two jobs).

## For later, not now

8. **Radial capacity.** The pre-HD hotkey list has ~45 actions and the build
   menus alone have 17 entries under `B`. Four rings of eight cannot hold that:
   two-level rings (menu, then build category) or paged rings — your call.

9. **Table menu opener.** Y and B are radials, the left menu button is the game's
   ESC, grip and trigger are pointer/table. Nothing is free. Which input opens
   the in-game settings menu?

10. **Deselect on grip**: release-without-movement, or a radial sector? Grip is
    already the table's.

## Notes on what I did while you slept

- Fixed the selftest's A+X listener: the field counter skipped 29 tokens instead
  of 30, so it landed on the frame id instead of the bool string. It now reads
  the buttons correctly.
- Exported `KeyPulse` out of `msg_hook.cpp`'s anonymous namespace so other files
  can hold a key down.
- Tested on the PC only. Nothing on your install was deleted; every file we
  overwrite is ours, and the only game-original files touched are none.

## Added 2026-11-30, after the night's work

11. **Question 3 (rename the `Avi` folder) is now moot** - the movies are
    dismissed by a posted message, verified on both titles, including in passive
    mode. No need to touch the folder, and no need for the intro skip to depend
    on any input transport.

12. **The desktop test install has a local `ddraw.dll` + `dxwrapper.dll`.** That
    is Dd7to9, and the log now says so instead of warning. Confirm the headset
    install has the same pair *inside the container image*, not copied beside
    the exe - if you ever copied `Release\dxwrapper-1.7\` into the game folder on
    the headset, that is the second wrapper that crashed `age2_x1`.

13. **Where should the selftest's output land on the headset?** It writes beside
    the exe: `selftest_summary.txt` and up to eight `selftest_*.txt`. If that
    folder is awkward to get files out of, say so and I will write them to
    `Z:\tmp\xr\` instead, which is where the mod already handshakes.

14. **Which resolution do you want the container at** for the first successful
    table (1400x1400 or 1280x1024)? It only matters once the table is being
    tuned, but it decides what "the table fills the capture" means in the logs.

15. **Frame rate on device.** Nothing in the mod can measure it honestly - the
    self test kills the game, so `Present frames total` is never written. If
    WinlatorXR has a counter, that is the number to quote; otherwise I can log
    presents per 5 s at verbose, which is a different thing (it measures our
    Present, not the game's own loop).
16. **The idle pump is now on by default whenever the launcher starts a title**
    (`aoe2wxr_freerun.txt`). It is a second thread presenting the frame about
    70 times a second *only when the game has gone quiet for 120 ms*, which is
    what makes the menu table live instead of a frozen picture. It is off during
    the self test so a crash there is not confused with it. If you would rather
    have it off by default, delete the marker file and say so - but then the
    menu will be a photograph again.