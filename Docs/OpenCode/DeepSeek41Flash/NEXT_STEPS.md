# Next steps — ordered, with the reasoning

The rule that shapes all of this is unchanged: **one change per deploy, and
nothing is done until the owner has seen it on hardware.** Each step below ends
in a fact the owner can observe, not an assertion I can make.

The ordering differs from `CURRENT_STATUS.md`'s "next two actions" in one place
and I want to be explicit about why: **S1 should run before Stage 4**, because
it is the last unresolved critical-path risk and it needs no protocol code at
all. It is the cheapest available answer to the most expensive available
question. Stage 4 then arrives with the design already safe.

---

## Step 1 — Hardening build, no visible change — **built, awaiting verification**

`CODE_REVIEW.md` O1, O2, O3, O4, O5. This is the one place I would put five
things in one deploy, and the justification is that **none of them changes what
appears on screen**: O1 and O2 only change which pointer is compared and what
is not deleted; O3 only renames a stale file; O4 adds two empty functions; O5
adds one log line. The acceptance test is "same image, same square, plus the
new lines", so a failure is attributable without bisecting.

Why before Stage 4 rather than later: O1 and O5 both concern facts (which
device is hooked, how big the surface is) that Stage 4–6 will otherwise consume
as assumptions, and O4 is only free while there is nothing to leak.

**Verify:** `aoe2wxr.log` still exists beside the exe, line 1 is the new stamp,
and for the first time the log names the backbuffer size. Expected lines, with
the numbers being the measurement:

```
backbuffer: 1024x768 fmt=22 (X8R8G8B8) after CreateDevice
backbuffer: 1024x768 fmt=22 (X8R8G8B8) after reset
```

Also check that `aoe2wxr.prev.log` appears on the **second** run — that is the
rotation working, and it is the file to send if a run ever dies mid-session.

## Step 2 — Spike S1: steer the cursor with an IAT hook

Now narrowed by `CORRECTIONS.md` C2b to a single acceptable route. No XrApi, no
ray: return a **fixed point** and see whether the game's cursor obeys.

1. **Walk the import table of the main module** (`GetModuleHandleA(NULL)` — the
   game, whichever exe won) and replace the `GetCursorPos` thunk with our own.
   Not cnc-ddraw's copy of the function, and not an inline patch on `user32`:
   the game's own call site is the one that matters, and an IAT entry is called
   before any later layer.
2. **Check that it is actually an import first.** Stage A says it is
   **[measured]**, but confirm from the loaded image rather than the static
   file — if the game instead resolved it dynamically, the hook will not fire
   and that is a different (and important) answer.
3. **Return a screen coordinate, not a client one.** The game imports both
   `GetCursorPos` and `ScreenToClient` **[measured]**, so the likely shape is
   "read the screen point, convert to client" — meaning our value must be what
   the *screen* would have said. Compute in client pixels, then add the client
   origin ourselves, and log both plus the resulting client point. **Confirm the
   order from the log rather than assuming it** — instrumentation, not
   inference. If the two spaces are conflated the cursor lands off by the window
   origin, which is zero on a borderless fullscreen window: the bug would hide
   exactly where the test is easiest.
4. **Gate it with a flag file**, `aoe2wxr_spoof.txt`, whose contents are the
   point to return. That keeps the spike out of the shipped path by absence of
   a file, and lets the owner change the target without a rebuild.

**If it works:** `CORRECTIONS.md` C2b is confirmed, and Stage 7's design is
fixed.
**If it does not:** the answer is not "try `SetCursorPos`" — `PC_INPUT.md`
forbids that in a shipped path. It is "find the game's own cursor consumer and
supply its state", the §3.1 route, which costs a disassembly session. Worth
knowing before Stage 7 is being built on top of it.

**Verify (owner, device):** the in-game cursor sits at the file's point, and a
click there hits the intended button. A photo is sufficient.

## Step 3 — Stage 4: the XrApi 0.5 client

Design decisions worth taking before the first line, since the layout outlives
the feature (`PROJECT_OVERVIEW.md` §7a — this is the first of four ports).

### Where the code goes

Proposed, and cheap to adopt now because there is so little code:

```
src/xr/       handshake, socket, parser, pose maths     <- must never say "AoE2"
src/render/   D3D9 layer, sync pixel, tabletop          <- must never say "AoE2"
src/input/    cursor hook, key-state hook, ray          <- must never say "AoE2"
src/game/     the AoE2 adapter: HUD rects, scroll keys, unit state
```

That rule is grep-able, which is the point: it turns "is the layer shared?"
from a judgement into a check.

### The client itself

1. **Start the thread from `Direct3DCreate9`, not from `DllMain`.** Our module
   loads at loader lock; spawning a thread there is legal but it will not run
   until `DllMain` returns, so nothing is gained and a deadlock is one mistake
   away. `Direct3DCreate9` is the first moment we are called outside it.
2. **Handshake:** `Z:\tmp\xr` when `Z:\` exists, otherwise `<drive of our
   module>:\xrtemp` — derived, not hardcoded (`CORRECTIONS.md` C9). Write
   `version` containing exactly **`0.5`** and `vr`. Read `system` for the
   headset; its existence is the "am I on a headset?" test, and missing means
   default to `META` / `QUEST 3` rather than failing.
   The runtime **wipes the directory at startup** **[runtime]**, so our writes
   must happen after it is up — they do — and a periodic re-check that `version`
   still exists is cheap insurance.
3. **Bind 7872 only.** 7873 is a duplicate, not a fallback. Drain every queued
   datagram per frame and keep the newest.
4. **Parse loosely:** match the `client` token as a prefix (`client0`), take 28
   floats, the frame id, the bool string and the HMD name, and **ignore
   trailing tokens**. Accept a 19-character bool run and the 21-character
   run-with-flags form, and bounds-check every index.
5. **Normalise every quaternion on ingest, unconditionally.** Tester packets are
   routinely several percent long and that reads as asymmetric hands.
6. **Freeze the last good pose** when packets stop; log the age on transition
   rather than every frame.
7. **Log the raw packet verbatim every ~5 s behind the verbose flag**, and log
   the bool string **on change at normal level** — that is the artefact the
   button table is built from at Checkpoint 4, and it is a handful of lines per
   session.
8. **Outbound `7278` every frame:** `0 0 1 0 <fovx> <fovy>`. Open, `sendto`,
   close — do not hold the socket without a measured reason. FOV in **degrees**,
   and see `CORRECTIONS.md` C7 for which degrees.

### What this step deliberately does not do

No rendering, no sync pixel, no camera. It parses and it logs. The desktop
tester is the whole test rig, and it proves the **code path**, never the
values.

**Verify (owner):** one raw Quest 3 packet in the log, field by field, and a
button table built from which indices actually moved. One minute of their time,
settled permanently.

## Step 4 — Stage 5: the sync pixel

It comes after Stage 4 because it needs `HMD_SYNC` from the packet, and
`Docs/general_wxr/CLAUDE.md` is right that it must come before the camera.

Replace the magenta probe with the sync square: `RGB(id, 0, 0)`, 10×10, at
(0,0), drawn **last**, filtering and blending off, id echoed exactly as
received with no rescale and no gamma. Blue stays 0 in mono. Then a green 10×10
below it as the free mode indicator.

Retire `aoe2wxr_noprobe.txt` at the same time, or repurpose it — a flag that
disables the sync pixel must never ship.

**Verify (owner, device):** not the square (it is near-black). At Step 6:
whether tracking feels *locked* or *swimmy*. Swimmy with correct maths means
the sync pixel.

## Step 5 — Stage 6: the tabletop

The project, and the first thing worth calling a milestone.

1. Copy the backbuffer to a texture at `Present`. No palette work — cnc-ddraw
   has already converted it.
2. One quad, tilted, at a chosen height, with the scale in **one constant**.
3. **Orientation first, then position.** Fewer variables while the axes are
   being got right.
4. Recentre on a button immediately; it is the most-used control on a table.
5. **Make the reset seam real** (`CODE_REVIEW.md` O4) and **settle the state
   policy** (`O6`) before the second thing is drawn, not after the third.
6. Send the FOV our projection actually covers (`C7`).

**Verify (owner, device):** the six questions at Checkpoint 6, and above all
*is the game readable?* Do not proceed until head tracking feels locked.

---

## What I would not do yet

- **No billboards.** Gated on S2, and the route is unknown. Writing a plan for
  Route C now is what `Docs/MetaAI/` did.
- **No HUD work.** It is nearly free once the frame is a texture, but it is
  Stage 8 and it wants the measured HUD rects.
- **No window code.** `nonexclusive=true` already produces a windowed device
  filling the display **[measured]**. Adding window management would fight
  cnc-ddraw for a window neither of us owns.
- **No stereo of any kind.** Mono is the design, not the first step, and SBS is
  never built.
- **No InputAPI.** Our clicks come from the cursor hook plus the game's own
  button state; InputAPI cannot move the mouse and adds a second input path to
  reason about.

## The one decision for the owner

**Adopt the four-directory split now (Step 3), or keep one flat `src/` until the
second port starts?**

My recommendation is now, because at ~500 lines it is a move, and at 5,000 it
is a refactor with a working device build to protect. But it is a real cost in
one-file convenience today, and it is the owner's call, not mine.
