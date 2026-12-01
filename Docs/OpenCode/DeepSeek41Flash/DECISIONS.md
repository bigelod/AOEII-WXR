# Decisions from the owner (2026-11-30)

Answers given in conversation, newest first. This file is the record of what was
decided; the reasoning behind each is in `WORKLOG.md` and `CORRECTIONS.md`.

## Device and display

- **Whatever the container does, we mimic on the PC.** If a setting cannot be
  controlled on the device, the route is dead rather than something to work
  around. A debug line now prints the `dxwrapper.ini` path and the effective
  values the process actually read.
- **The `dxwrapper-1.7` folder was never copied to the headset install** - only
  `Release\Deployables` was. So there is exactly one Dd7to9 on device, and the
  earlier "two wrappers crashed `age2_x1`" theory does not apply to the device
  (it remains true for a desktop folder that has both).
- **Resolution: 1400x1400 on the headset; the PC monitor is 1920x1080.** The
  1400x1400 target is device-only. If the wrapper cannot produce a 1400x1400
  canvas for the game, we change tactics rather than settle for 1280x1024.
- **Self-test output stays beside the EXE** (not `Z:\tmp\xr`).

## Idle pump

- Stays on by default for normal play (the launcher writes the marker).
- Later it can also be enabled during the self test.

## Controls

- **Right stick click**: a **tap** sends `.` (find idle villager), a **hold**
  (>= 400 ms) sends `H` (Town Center). Idle villagers are the more frequent
  action, so they get the short press.
- **VR menu**: click both sticks at once.
- **Left menu button**: remapped to the in-game main menu (not ESC).
- **Grip** deselects, but only when the player is not moving a panel and has no
  radial open on that hand. If a radial is open on that hand, grip closes the
  radial instead.
- **Radials are paged**, like the game's own UI, e.g.
  `Build Civilian -> Home / Mill / Stone Mine / Lumber Camp / ...`,
  `Build Military -> Barracks / Archery Range / Stable / Siege Workshop / ...`,
  `Repair`, `Garrison`.

## Confirmed as-is

- Eye height **1.5 m** shipped (code currently 1.60).
- Dominant hand: right by default, swap on a click from the other hand, a
  "never swap" option, chosen in the launcher rather than asked at first run.
- One-handed "hand twist" is yaw about the **table's** up axis.

## Intro movies

- Audio is audible while the AVIs play, so the player is running; the goal is
  simply to reach the title screen. On PC ESC worked; on device it did not.
- Therefore: keep sending Enter/click until the title screen is reached. (The
  current build posts `WM_KEYDOWN VK_RETURN` plus a click to both the movie and
  the game window, every 500 ms for 12 s.)

## Not important yet

- Frame rate on device. It matters only once the game is playable this way.

## Hands and device roll (owner, 2026-11-30)

- The "hand flip" in the other ports (XOPS `handFlip`, Halo CE) is **visual only**:
  it points the rendered hand and weapon the right way. On a Quest 2 and a Pico 4
  Ultra the controller pose is commonly **rolled 180 degrees in Z** - upside
  down - while still facing the right way.
- Consequence for our port: the **pointer ray is unaffected**, because a 180
  degree roll about the controller's forward axis leaves the forward vector
  alone. Only the rendered gauntlet box needs the correction, so it waits until
  hands are drawn.
- The roll SIGN for the *presented world* is a separate thing and now has its
  own switch: `aoe2wxr_roll.txt` with `-1` mirrors the camera roll (reference
  ports use -1). `camera: roll sign -1` appears in the log when it is active.