# Questions for the owner

**All answered 2026-11-29.** Kept as the record of what was asked and what came
back; new questions go at the bottom.

| # | Asked | Answer |
|---|---|---|
| 1 | Image still correct after 6a/6b? | **Yes** - no flicker, table right way up, corner clean, frame rate great |
| 2 | Table where a table should be? | **Yes**, and the in-game cursor stays locked to it |
| 3 | Top-left corner clean for the sync pixel? | **Yes** |
| 4 | Frame rate drop? | **No** - "seemed great" |
| 5 | F8 as the debug probe key? | **Yes** |
| 6 | Auto-accept the EULA? | **Yes** - the mod already runs in a sandboxed Windows container, and a laser on a tiny dialog is not a real interaction. Not implemented yet |
| 7 | Base game: dig or park? | **Park** until the expansion is doing more |
| 8 | Expose table constants? | **Yes**, text file now, in-game VR menu later. **Done** (`aoe2wxr_table.txt`) |
| 9 | What counts as "the table works"? | Table in 3D is enough to move on; **pointer next**, so the 3-D laser maths can be worked on |

## Open questions

1. **Does the crosshair land where you point?** With the tester/headset, the
   yellow square should sit under the ray, and (on the desktop) the game cursor
   should follow it.
2. **Right-or-left wrist:** is the default owning hand right until a grip or
   trigger says otherwise? Currently right wins if both are held.
3. **Grip move/zoom axes:** which axes feel natural for the "move the table"
   gesture - horizontal plane only, or full X/Y/Z?

## Visual — needs your eyes

1. **After Stage 6a, does the game still look exactly as it did?** The frame is
   now copied into our own texture and drawn back full-screen
   (`src/render/composite.cpp`). If it looks identical, the machinery is sound
   and Stage 6b can move the quad into space. If it flickers, is black, or looks
   stretched, the fault is in the composite and not in any camera maths — and I
   want to know before building on it.

2. **Can you see the sync pixel?** It is 10×10 at the very top-left, red only,
   with the id coming from the packet (0–255, so usually very dark). At low ids
   it is near-black on purpose — "nothing to see" is the expected result. What I
   need to know is whether the corner is clean enough to hold it: no chrome, no
   letterbox, nothing else drawn there.

## Frame rate

3. **Does the menu feel slower than before?** I now capture a D3D state block
   every frame to restore the device after drawing. The log shows ~14 fps at the
   menu in one run and ~4 fps in an earlier one, so the menu rate is not a
   reliable signal. In game it was a steady ~60 fps before this change. If it
   has dropped in game, I will replace the state block with an explicit restore
   of only the states we touch.

## Behaviour

4. **Is F8 acceptable as the debug probe key?** It is what triggers the mouse
   square now. ESC was the original choice and it deselects in AoE2, which is
   fine to know but useless as a trigger.

5. **Do you want the EULA accepted automatically?** I can, but I do not think
   the mod should: it is a licence agreement, it is not ours to accept, and it
   only affects a dev machine. Currently it is accepted by hand and the base
   game is parked. Say if you disagree.

## Direction

6. **Base game: keep digging or leave it parked?** It fails after startup with a
   DirectDraw message in every configuration tried, `age2_x1` works in the same
   install, and I have run out of cheap experiments that do not need a debugger.
   My suggestion is to leave it until the tabletop works, then come back.

7. **Next milestone after this:** Stage 6b (the real tabletop — texture on a
   quad, in metres, with the head pose driving a camera) or Stage 5 verification
   first? They are now independent: 6a already proves the copy-and-draw path.

## Added after 6b was built

8. **Does the table appear, and is it where a table should be?** With a pose,
   the frame is now on a 1.6 × 1.2 m quad at 0.75 m height, 0.35 m in front of
   you, inside a 90° view. If it is missing, too low, too far, upside down or
   mirrored, say which — each maps to a different constant
   (`kEyeHeight`, `kTableY`, `kTableNear`, the two basis flips) and I would
   rather change the named constant than tune blindly.
   `aoe2wxr_fullscreen.txt` in the game folder forces the old full-screen view
   if you need the game back immediately.

9. **If the table looks right but the game is slower in game**, tell me the
   container/desktop fps rather than a guess: 60 fps before this change would
   make the `D3DSBT_ALL` state block the first suspect.
