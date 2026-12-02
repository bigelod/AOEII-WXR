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
## Paused/modal presentation and the pointer (owner, 2026-12-01)

- **Every pop-up stops the game rendering.** Measured for Alt+D diplomacy, the
  F10 main menu, the F3 pause screen and loading. So "the game is not
  presenting" is a sufficient and simple definition of paused, and it needs no
  key tracking.
- **Policy: paused = non-VR (MODE_VR 0), running = VR (MODE_VR 1).** The state
  is resolution AND presents: a match resolution (wider than 800) that is
  presenting means the table; anything else is flat. 500 ms to enter, 400 ms of
  quiet to leave.
- **The scroll block is unconditional, not drag-only.** The pointer is held
  8 px inside the frame on every ray hit and every click
  (`aoe2wxr_edgemargin.txt` overrides, 0 disables), and `ClipCursor` holds the
  OS cursor inside the same margin twice a second while the game is foreground,
  so a mouse moved by anybody - our warp, the runtime, Virtual Desktop - cannot
  reach the game's edge-scroll zone. The clip is released whenever the game is
  not the foreground window, so it can never trap the desktop cursor.
- **Later: grip-drag the map.** A grip on the flat map should "grab the map" and
  move it with the hand's X/Z motion (6DOF), the natural VR replacement for edge
  scrolling. Not built.
## Stale markers are cleared at start-up (owner, 2026-12-01)

- **The launcher and the self test clear transient test markers before they do
  anything**, in BOTH title folders, and log what they removed. A crashed run
  used to leave `nohooks`/`nodraw`/`freerun` behind, and the next run then
  measured the wrong thing with nothing in the log to say why.
- The list is in `tools/clear_markers.h` (shared by both exes): freerun,
  passive, nohooks, nodraw, noprobe, probe, canvas, verbose, nofocus, clicks,
  keytest, redtest, noskip, stateblock.
- **Settings are never deleted, only reported**: roll, monitor, edgemargin,
  table, spoof, flat, fullscreen. They are choices, and `aoe2wxr_roll.txt` in
  particular is what the roll question writes - a stale value has to be visible
  in the log rather than silently removed.