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
## Presentation model (corrected by the owner, 2026-11-30)

I had this wrong once, so it is written down properly.

- **The 3D render stays.** XOPS displays a full 6DOF 3D scene *inside* the flat
  quad - it is 6DOF monocular VR, not a 2D game on a screen. Our table is the
  same idea and is the **default** presentation.
- **The roll is a counter-rotation of the finished image**, not a replacement for
  the 3D. It exists so the HMD's own transform cannot shear the picture when the
  head rolls - the `SpriteRoll` idea. Applied once, to the world image.
- **Hands are counter-rotated against that image roll** so they do not roll with
  it. (XOPS changed its mind on this once - the code comments record a device
  report that said rolling the hands was wrong - so treat the exact treatment as
  a device-tuned detail, not a settled fact.)
- **Our own UI must not be rolled.** Panels, radials and text are drawn after the
  roll, in screen space, exactly as XOPS draws its HUD after the sprite.

Open question this leaves: whether the residual squish on roll is our roll sign
composing badly with the runtime's, or an aspect mismatch in the runtime's quad.
`aoe2wxr_roll.txt` = `-1` is the one-variable experiment for the first; a
screen-filling circle in our canvas is the measurement for the second.
## Game keys and menu facts (measured on the PC, 2026-12-01)

- **F10** opens/closes the main game menu.
- **F3** pauses the game (a pause overlay, not the main menu).
- **The title menu is 800x600 and does not present after it is drawn** - so
  presentation cannot rely on the game presenting; our flat draw is what keeps
  it on screen.
- **A match runs at 1920x1080 on this desktop** (the game takes the desktop
  resolution, not its configured 1280x1024). Loading screens stay at the match
  resolution with 0 fps.
- Therefore presentation state is keyed on **resolution**, not frame rate:
  <= 800 wide means menu/movie, anything larger means a match. A paused or
  loading match must not drop to flat.
- Clicks to reach a match (800x600 client space, in order as observed):
  (441,349), (570,357), (365,87), (537,171), (79,564) - intent not yet
  confirmed by the owner, so they are coordinates only, not a script.