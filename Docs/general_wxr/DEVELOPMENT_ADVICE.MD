# DEVELOPMENT_ADVICE - the PC relay as the main loop

This is not a description of the tool (that is
[VD2XRAPI05.md](VD2XRAPI05.md)). This is **why and how to use it**, written for
the agent doing the work.

The short version: a WinlatorXR port is normally tested by building for the
device, copying to the headset, launching the container, and reading a log
afterwards. Each of those iterations costs minutes and cannot be observed while
it runs. `tools/VD2XrAPI05` moves that loop onto the PC, where it costs seconds
and the owner can watch it in the headset in real time. **Almost everything that
can be learned from a deploy can be learned from the relay first.**

---

## 1. What it removes from the loop

| With the device | With the relay |
|---|---|
| Build 32-bit, copy APK/EXE, start the container | Build the desktop binary |
| Wait for Winlator to start, then the game | Start the game window; the relay sees it |
| No debugger, no console, log after the fact | Console and share-read log line by line |
| A crash means another deploy | A crash is a restart |
| A wrong number means guess, rebuild, deploy, repeat | Read the number, change it, restart |
| Owner must re-enter the game for every test | Owner stays in the headset the whole time |
| Frame pacing/comfort questions only on device | Still only on device - see section 5 |

The mod does not change. It is the same `d3d8.dll`/`dxgi.dll`-style client, the
same XrAPI parser, the same camera maths, running as an ordinary Windows program
against a real OpenXR runtime (VDXR) instead of the container's.

---

## 2. It is also a way to *play* standalone experiences over PCVR

This is worth stating plainly, because it is not obvious and it is genuinely
useful: a mod built for WinlatorXR can be played on the PC, in Virtual Desktop,
with real tracking, and with the desktop and your editor floating in the same
space.

That means an owner with a Quest and a PC can try a "standalone" WXR experience
without a configured container at all - useful for demonstrating a port, for
someone who does not want to sideload, for checking behaviour on a different GPU,
and for the long tail of "does this even feel right before I invest in the
container path". The relay supplies tracking, the mod supplies the game, and
Virtual Desktop supplies the display. Nothing else is required.

The limits are honest: no Android layer, no container, no graphics translation,
no DRM path (see section 6), and the relay's presentation is a development view,
not the runtime's compositor. It is a way to run the mod, not a replacement for
the device.

---

## 3. The pattern that actually saves time

1. **Build the desktop binary.** 32-bit if that is the shipping target -
   32-bit code that works here works there.
2. **Start the relay** with a log: `run.cmd -log`, or
   `VD2XrAPI05.exe -log out.log -game-window "<title>"`. The log is opened
   share-read, so `Get-Content out.log -Wait` follows it while it runs.
3. **Read the wire, not the picture.** `test/sniff_xrapi.ps1` prints the live
   packet, the token count and the per-field precision. `-selftest` proves the
   encoder without any headset at all.
4. **Instrument, then look.** The relay already logs `N pps`, `hmd=`, the
   session state, the mod's `MODE_VR`/`MODE_3D`/FOV on 7278, InputAPI messages
   on 7728, and - under `-verbose` - which hand owned a click, which surface it
   routed to, and why a press did not dispatch. If a question can be answered by
   a log line, do not answer it with a screenshot.
5. **Change one thing, restart, re-read the same lines.** The relay restarts in
   about a second; a deploy does not.
6. **Leave the acceptance test for the device.** When the numbers agree, deploy.

A useful default for a game that speaks 0.4 (XOPS-WXR and most older ports):

```
VD2XrAPI05.exe -xrapi 0.4 -game-window "X operations" -no-hotkeys
```

and for anything that sends InputAPI, add `-forward-input` so `K,`/`M,` reach
real Windows input.

---

## 4. What the relay is good at answering

- **Is the wire right?** token count, order, precision, integer `HMD_SYNC`.
- **Is the frame right?** handedness, axis flips, scale, recenter, the pose
  being applied twice, a quaternion that is never normalised.
- **Is the input path right?** every one of the 19 buttons, both sticks, the
  deadzone, the quirks of `M,` parsing.
- **Does the mod talk back?** `MODE_VR`, `MODE_3D`, FOV, haptics on 7278, and
  InputAPI on 7728.
- **Does it survive reality?** tracking loss and recovery, a dropped hand,
  headset sleep, a Virtual Desktop reconnect, packet loss.

Because the owner is in the headset while it runs, it also answers questions a
log cannot: "does the camera turn the way my head turns", "is the horizon
level", "does this scale feel one-to-one". Those are judgement calls, and the
relay makes them cost a sentence instead of a deploy.

---

## 5. What the relay cannot answer - do not pretend otherwise

- **Comfort and latency.** There is no container, no translation layer and no
  device compositor in the path.
- **Frame time on the device.** Measure on the device, with Android tooling. Do
  not build frame timing into the mod; per `CLAUDE.md` it cannot see where the
  time goes.
- **The sync pixel.** The relay does not render the game's frame and does not
  echo a red pixel; the mod must still draw and verify it on device.
- **SBS/AER presentation is not the runtime's.** With the mod's window
  captured (`-game-window`), the relay splits SBS halves and holds AER eyes
  as flat per-eye quads in immersive, reading the sync pixel for the AER eye
  (never drawing one, never projecting/reprojecting). On a desktop capture
  it stays mono. Stereo comfort and pacing still belong to the device.
- **Anything DRM-shaped.** The relay is a tracker relay. It has no path for
  authentication and must never grow one.

If a defect only reproduces on device, the relay has still usually narrowed it:
it tells you whether the packet, the pose or the input was already wrong before
the container ever saw it.

---

## 6. Ground rules for the agent

- **Never ship the relay in place of a device test.** Nothing is done until the
  owner has verified it on hardware.
- **One change per deploy**, and one change per relay restart if you can manage
  it: a restart is cheap but attributing a fix is not.
- **Diagnostics behind one verbose flag**, off by default. The relay follows
  this; keep it that way when adding lines.
- **Read the state from the log, not from the desktop.** `state=FOCUSED` means
  the session is the one the compositor shows; `state=SYNCHRONIZED` after a
  focus change is the runtime, not your bug.
- **Keep the owner's rig.** Layouts and preferences live in
  `VD2XrAPI05.layout` next to the exe; do not delete it to "clean up".
- **The PC relay is also the fastest way to demo.** If the owner wants to show
  someone a port, this runs it on a PC with a headset and a Virtual Desktop
  connection, no container required.

---

## 7. Where to look first when something is wrong

| Symptom | Start here |
|---|---|
| The game does not move at all | `-selftest`, then `sniff_xrapi.ps1`, then the mod's own packet log |
| The camera moves but the wrong way | `-flipX/-flipY/-flipZ` one at a time; then fix the mod's frame |
| Buttons dead | `-verbose` `buttons:`/`clickdbg` lines; check grip gating, then the bindings |
| Clicks land in the wrong place | `-outlines`, `-dump-frame`, and the `cursor:`/`route` lines |
| Washed-out image | `-capture-gamma` / `-capture-scale`; the relay's own image is byte-exact |
| Haptics missing | they are on by default; check the mod sends a non-zero level on 7278 (haptics are amplitude/level, not duration - `XRAPI_V0_4_DESC.md` section 4) |
| The relay logs nothing | the headset display is asleep: VDXR holds `xrWaitFrame` and the stream pauses |

The tool's own documentation carries the detail; this page only tells you when to
reach for it, and what it is worth.
