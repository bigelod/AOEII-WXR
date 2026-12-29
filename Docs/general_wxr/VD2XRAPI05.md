# VD2XrAPI05 - the device runtime, on your PC

`tools/VD2XrAPI05` is a Windows x64 console relay. It opens an OpenXR session on
Virtual Desktop's **VDXR** runtime, reads real head and controller poses from a
headset, and emits them as **XrAPI 0.4 / 0.5** UDP packets to
`127.0.0.1:7872` - the same bytes WinlatorXR sends. It also listens on the two
ports a mod talks back on, so haptics, mode changes and InputAPI keyboard/mouse
messages reach something that reacts to them.

The point is not a simulator. The [XrAPI UDP Tester](TOOLS.md) invents poses;
this relay carries **your own head and hands**, through a real OpenXR
implementation, into your mod while the mod is an ordinary Windows window on
the desktop. See [TOOLS.md](TOOLS.md) section 3 for where it sits beside the
other tools.

---

## 1. What it emulates, and what it does not

| Device runtime | VD2XrAPI05 |
|---|---|
| WinlatorXR inside a container on the headset | A Windows process on the PC |
| XrAPI 0.4 / 0.5 ASCII packets | Byte-identical, same field order and per-field precision |
| `7872` tracking out | `7872` out, one target port |
| `7278` `HMD_STATE` in | `7278` in |
| `7728` `XSERVER_INPUT` in | `7728` in, 0.5 only, plus `-extra-ports` |
| Real Quest poses over the stream | **Real Quest poses over Virtual Desktop, VDXR** |
| Android input, X server, DRM | none - `-forward-input` maps `K`/`M` to `SendInput` |

It is **not** an emulator of WinlatorXR. There is no container, no Android, no
X server, no graphics translation. It replaces exactly one thing: the source of
the XrAPI packet. Everything downstream of the packet is your mod, unmodified.

Scope is hard: **0.4 and 0.5 only.** No 0.6/0.7, no locate spaces, no binary
packets, no `Z:/tmp/xr` handshake, no *drawn* sync pixel (the relay reads
`(5,5)` only to pick the AER eye in immersive presentation). A port that needs those is
testing something this tool does not carry, and the sync pixel in particular
must still be verified on device.

### Why not just the UDP tester

| | Synthetic tester | VD2XrAPI05 | Device |
|---|---|---|---|
| The code path runs | yes | yes | yes |
| Wire format is exact | often no | yes | yes |
| Poses are real | **no** | yes | yes |
| Buttons and sticks are real | **no** | yes | yes |
| Tracking loss, jitter, hand roll | **no** | yes | yes |
| Latency, comfort, compositor | no | no | **yes** |

The tester answers "does my parser run". The relay answers "are my numbers in
the right frame, with the right handedness, at the right scale". Neither
answers "does it feel right", which stays a hardware question.

---

## 2. Setup

1. **Virtual Desktop Streamer** on the PC, **Virtual Desktop** on the Quest,
   connected. In Streamer Options set **OpenXR Runtime = VDXR**; confirm the
   streamer overlay says `Runtime VDXR` before going further.
2. `powershell -ExecutionPolicy Bypass -File .\fetch_openxr.ps1` once, then
   `.\build.ps1`. Output is `bin\x64\Release\VD2XrAPI05.exe`.
3. Launch it. `run.cmd` starts it **in its own console window**, with
   `-log VD2XrAPI05.log`, which is what you want: the relay then has a taskbar
   button the owner can close, and closing it cannot take the agent's shell
   with it. **A bare launch (no parameters, `run.cmd` or double-clicked exe)
   opens straight onto the whole desktop - no window prompt.** For a specific
   game pass `-game-window "TITLE"` (quote titles containing spaces), or
   `-picker` to get the old numbered startup prompt back.
4. Start the mod as a normal desktop window and stream the desktop. Never route
   it through SteamVR or the Oculus runtime - the relay checks
   `xrGetInstanceProperties().runtimeName` and refuses anything that is not
   VDXR, loudly, rather than silently sending SteamVR poses.

No headset at hand? `-no-xr` keeps the receive ports open and sends nothing,
which is enough to exercise an InputAPI path; `-selftest` checks the encoder
with no runtime at all.

---

## 3. How it works

```
Quest -> Virtual Desktop stream -> VDXR (OpenXR runtime on the PC)
                                        |
                        xrLocateViews / xrLocateSpace (aim + grip)
                                        v
          XrVersion04 / XrVersion05 encoder  --(mixed precision, exact order)-->
                                        |
                                    UdpSender -> 127.0.0.1:7872

     mod -> 127.0.0.1:7278  HMD_STATE      (haptics, MODE_VR, MODE_3D, FOV)
     mod -> 127.0.0.1:7728  XSERVER_INPUT  (K,<codes>  M,<5 bools>)
```

- **One loop, no socket thread.** `MainLoop()` polls xrWaitFrame, locates poses,
  drains the receive queues, encodes and sends, then ends the frame. Input
  parsing happens on the main thread, the same separation
  `XrVersion05.consumeInputs` uses, so a malformed datagram can never race the
  encoder.
- **The encoder mirrors the Java classes.** `XrVersion04` writes 29 values,
  19 button characters, then the `Immersive SBS` token. `XrVersion05` appends
  its 9-float suffix **before** those flags, because the runtime's caller does
  `encode(...) + getFlags()`. Precision is the runtime's, not uniform `%.3f`:
  poses `%.3f`, sticks `%.1f`, IPD `%.4f`, FOV `%.2f`, `HMD_SYNC` an **integer**
  that wraps at 256.
- **`client0` is the prefix.** The runtime sends no HMD-name token; the official
  tester adds `META`. Parsers must match `client0` as a prefix and ignore
  trailing tokens.
- **Tracking loss holds the last pose.** A hand that drops out stops moving and
  has its buttons and sticks zeroed; the log says so once every two seconds.
  Nothing is ever sent as `0,0,0,0`.
- **Optional presentation (`-present`, the default).** The same process captures
  a window with Windows Graphics Capture and draws it into the headset as an
  OpenXR composition quad, plus a floating VS Code/OpenCode panel and controller
  markers/lasers. That is what makes the loop feel like a device run: you look
  through the headset at the mod, and at your editor beside it. `-no-display`
  (or `-tracking-only`/`-headless`) gives the old no-image behaviour - only on
  explicit request, never automatically. In that mode the tray icon stays with
  tooltip "Running VD2XrAPI in non-display mode", and right-clicking it offers
  exactly one choice: close the relay, or dismiss the popup and keep running.

### The presentation layer, in one paragraph

The image is a quad, and **you choose where it sits** - not the mod, and not
`MODE_VR`. Flat plane is the default: the built-in rig is two 1.6 x 0.9 m
panels at 2.2 m, desktop below and VS Code/OpenCode above, 0.1 m apart. A
`-screen-distance`/`-screen-fov` pair replaces that with a computed plane
instead. In flat mode the plane can be grabbed, scaled, turned and pushed like
the VS Code one, with a wireframe floor under the player as a fixed reference.
**VR mode** - the menu window, a hotkey
(`Ctrl+Alt+M`, falling back to `Ctrl+Alt+N`/`Ctrl+Shift+M`; the log names the one
that registered), `FORCE_VDWXR_VR,1` on the input port, or **L + R grip with
L + R thumbstick click** - turns it into a face-locked quad sized to the runtime's
FOV; the same chord toggles back. The face-locked quad carries no **roll**: it
follows the head's position, yaw and pitch with world up, because a mod that
rolls its own camera from the same pose would otherwise be double-rolled. `MODE_VR`
from the mod is logged and nothing more.

The editor panel (VS Code or OpenCode) is a second quad, 1.5x supersampled,
with its own placement.
Both rigs are stored **absolutely** in `VD2XrAPI05.layout` next to the exe, so a
good layout survives a restart: leaving VR saves the VR panel and restores the
flat rig, entering VR restores the VR panel. **Reset layout** and **Save layout
as default** in the menu are enabled only when they would change something.

**Stereo content (AER/SBS).** `MODE_3D` from the mod selects content only
(`1` = SBS, `2` = AER, anything else = mono); flat-vs-immersive stays yours.
Immersive SBS splits the captured game into per-eye half quads at full rate;
immersive AER keeps a double-wide living texture - the new frame's eye is
written, the other eye holds its last image - with the eye chosen by the sync
pixel at `(5,5)` (blue = left, green = not stereo, so mono immersive
fallback). **Force Monocular VR** (menu, persisted, with a left/right choice)
shows the chosen eye to both eyes in immersive AER/SBS and chops the other
half; flat mode still shows the full SBS/living image. **All of this requires
the mod's own window as the capture** (`-game-window TITLE`): on a
desktop/monitor capture stereo never engages and immersive silently stays
mono - the coding panel staying visible in immersive is the tell. The relay
reads the sync pixel; it does not draw one, project, reproject or
lens-correct.

Input, in the order that took the longest to get right:

- **The dominant hand owns the cursor**, and keeps it when a laser crosses a panel
  edge. There is no "if the dominant hand misses, the other one drives" fallback:
  that made the pointer jump between hands as lasers swept the edges, which read
  as the cursor not following the trigger. Dominance changes only on an explicit
  action - trigger, A/B, X/Y, or a thumbstick scroll - and never while a mouse
  button is held, so a drag cannot be stolen mid-way.
- **A grip gates that hand's PC input**: while it is down, that hand's trigger,
  buttons and thumbstick reach nothing; grip + stick still moves the surface.
- **A press is armed, then committed**: inside 1.5 cm of hand travel it is a click
  dispatched on release at the press pixel (hand jitter cannot nudge an icon);
  beyond that it becomes a drag. A second press from the SAME hand within 0.7 s is
  synthesised into a real double-click at the first click's pixel, because a laser
  cannot land twice inside Windows' 4x4 px box at two metres.
- **Priority, not distance, for the menu**: a laser that crosses the menu consumes
  the input outright, because the menu is drawn over everything. The VS Code
  panel comes second and the desktop third, and between those two the nearer
  surface wins - a panel hidden behind the desktop plane cannot capture the
  click. One surface per hand; no click-through. The menu exists only in flat
  mode: opening it from immersive leaves immersive first.
- **Grips are the only concurrent input**: a drag or a two-hand grab owns its
  hands and masks the other surfaces until it is released.
- **Mouse simulation is flat-mode only** (mono immersive keeps laser/clicks on
  the game plane). **In immersive mode the game plane is display-only**: it
  cannot be grabbed, pushed, scaled or turned - its size/distance are the
  menu's immersive sliders. Only the coding panel can be grabbed and rotated
  while immersive, whatever the mod sends; the menu exists in flat mode only.
- Menu clicks bypass the OS mouse (`ChildWindowFromPointEx`, `BM_CLICK`,
  `LB_ITEMFROMPOINT`), so focus and foreground cannot block them.

Manipulation: **grip** grabs a surface and moves it; **grip + thumbstick**
pushes it away or pulls it closer; **both grips** move, scale and turn it from
the line between the hands (5% scale dead zone, 0.5 degree rotation dead zone,
and a depth split over 6 cm suppresses zoom so a forward/back hand pair is a yaw,
not a zoom). A hand holding a grab owns that surface until it lets go. None of
this manipulation applies to the game plane in immersive mode (above); flat
mode is unaffected.

Capture is Windows Graphics Capture, not Desktop Duplication: Virtual Desktop is
always capturing the desktop, and a second duplication on the same output fails.

Sprites: the **cursor is composited into the captured image** on the PC, at the
real Windows mouse position, so it is always exactly where a click lands - one
cursor per frame, on whichever surface owns the pointer, never a 3D billboard
that can drift against the image. A shaded sphere marks each grab contact point.
The controller markers are coloured per hand - **red left, blue right** - and so
are the lasers; in immersive mode they only appear when the hand is over a panel.
A 2 px white outline can be baked into each panel with `-outlines` (off by
default) to make its true size visible. Every sprite is a composition layer, and
**layers are the scarce resource**: VDXR refused a 12-layer submission with
`XR_ERROR_LAYER_LIMIT_EXCEEDED`. That is why the grab frame is one translucent
quad rather than four edge bars. A quad only draws on its +Z side, so the panel,
plane and menu each get a yawed twin to stay readable from behind.

Everything the UI needs is a real window, never a modal menu: a modal loop
stalls the frame loop and freezes the stream.

> Quads closer than the runtime's **near plane render black, not clipped**. A
> 0.75 in (0.019 m) game quad did exactly that. The face-locked quad defaults to
> 0.40 m (`-game-distance`), and the menu offers a distance slider; the same
> angular size looks identical at any distance, so there is nothing to gain from
> being closer. The companion slider (**immersive quad scale**) sizes the quad
> relative to the FOV, so >1 overscans past the edges of the view.

---

## 4. Using it as a closed loop

This is the pattern that makes it worth having. Everything below runs on the
PC, with no deploy to the headset.

1. **Build the mod** for the desktop, 32-bit if that is the shipping target.
2. **Start the relay** with `run.cmd` (or the exe directly), `-log` on, and note
   the lines that say the runtime is VDXR, the ports opened, and the session
   path - `headless` or `D3D11`. The log file is written share-read, so
   `Get-Content VD2XrAPI05.log -Wait` follows it while the relay runs.
3. **Run the mod.** Point it at `127.0.0.1` if it has a desktop fallback, or let
   it use the `Z:/tmp/xr` path if that already works on the PC.
4. **Read the relay log**, not the screenshot, for the facts:
   - `-selftest` proves the wire is 32 tokens (0.4) / 41 (0.5);
     `test/sniff_xrapi.ps1` shows the live packet with its token count;
   - `N pps` and `hmd=(x, y, z)` - the loop is running and the pose is arriving;
   - `state=FOCUSED` - the session is the one the compositor is showing;
   - `lastInput=K,50,38` / `M,...` - the mod's InputAPI path is live;
   - `left/right: tracking lost` - the hand is gone, so absence of markers and
     lasers is correct behaviour, not a bug.
5. **Screenshot the headset** with the controller overlay on when the question
   is spatial. The relay cannot tell you what the image looked like.
6. **Change one thing**, rebuild, restart, re-read the same lines.

### Reproducing the awkward cases on purpose

| Flag | Reproduces |
|---|---|
| `-xrapi 0.4` | base packet only, `7728` not opened |
| `-flags-before-suffix` | a parser written against the brief's literal order |
| `-strict-parse` | `Boolean.parseBoolean` mods where `M,1` means **false** |
| `-no-xr` | ports only; no tracking, for InputAPI work |
| `-no-haptics` | a mod's haptics ignored (they are forwarded by default) |
| `-immersive` / `-sbs` | the runtime-owned presentation flags |
| `-flipX/-flipY/-flipZ` | a mirrored mod; find which axis, then fix the mod |
| `-space STAGE` | a mod that expects a floor origin |
| `-tracking-only` | the pre-presentation relay, no HMD image |
| `-no-display` | data-only relay, no HMD image - explicit request only, never automatic (tray icon: tooltip "Running VD2XrAPI in non-display mode", right-click = close-or-dismiss) |
| `-picker` | ask which window to capture at startup (a bare launch otherwise = whole desktop, no prompt) |
| `-low-cpu` | sleep away `xrWaitFrame`'s busy wait: ~20% of a core instead of a full one on the tracking path |
| `-game-window TITLE` | the mod's window as the presented image, instead of the desktop |
| `-game-distance M` / `-game-scale S` | face-locked quad too close / too small; >1 scale overscans |
| `-capture-gamma G` / `-capture-scale S` | a washed-out or too-dark capture (compositor colour handling) |
| `-outlines` | a panel whose real size is not obvious |
| `-dump-frame PATH` | the exact composited image, as a BMP, for measuring cursor placement |
| `-analysisMode 1` | opt-in agent tooling: `%TEMP%\VD2XrAPI05_<pid>\` frame requests + PNG manifest, once-a-second `status.json`, `events.jsonl`, automatic capture-stall evidence (off by default) |
| second instance | `-port-out 7873 -port-in 7279 -port-input 7729` |

Do **not** run the relay and `XrAPIUDPTester` at once: both want `7872`, and the
second one silently gets nothing.

### Deterministic checks an agent can assert on

```powershell
.\bin\x64\Release\VD2XrAPI05.exe -selftest
# 0.4 = 32 tokens, 0.5 = 41 tokens, order PASS, precision PASS,
# legacy tail PASS, input parsing PASS, frame request parsing: PASS,
# png checksums PASS, selftest: PASS

powershell -ExecutionPolicy Bypass -File .\test\sniff_xrapi.ps1
# token count, HMD position, HMD_SYNC, flag token, per-field precision

powershell -ExecutionPolicy Bypass -File .\test\send_inputapi.ps1
# K,50,38 ; M,1,0,0,0,0 ; K,999 ; K,abc ... and what the relay made of them

powershell -ExecutionPolicy Bypass -File .\test\send_state.ps1 -Haptics 30 -FovX 100
# haptics, MODE_VR, MODE_3D and FOV into 7278; the status line shows them
# within a second - no headset motion required
```

### Agent tooling (`-analysisMode`)

Off by default so normal play has no automation overhead. With
`-analysisMode 1`, the relay creates `%TEMP%\VD2XrAPI05_<pid>\`:

- `request.txt` - queueable `key=value` frame requests. Keys: `frames=N`
  (`count`), `interval_ms=M` (`interval`), `delay_ms=D` (`delay`),
  `duration_ms=T` with `fps=F` (default 10), `name=ID`, `source=main|panel|menu`,
  `timeout_ms=T`. Requests queue instead of cancelling each other; each frame is
  an atomic `<name>_r<id>_<nnn>.png`.
- `manifest.json` - atomically rewritten on queue/start/frame/complete/timeout
  with request states `queued`/`capturing`/`complete`/`timeout` and per-frame
  metadata: time, dimensions, HMD position, look pitch/yaw/roll, 19-button
  string, MODE_VR/MODE_3D, capture source and capture age (ms).
- `status.json` - atomic once-a-second relay snapshot: pps, HMD, buttons, modes,
  hand tracking/buttons/triggers/sticks, capture layer state and frame age,
  stalled flag, frame-queue counts and last InputAPI message.
- `events.jsonl` - event stream: requests, button down/up, InputAPI messages,
  mode/VR mode changes, capture attach/fallback/panel events, capture
  stalled/resumed.
- `stall_NN.png` + `stall_NN.json` - automatic evidence when WGC stops delivering
  a new main-layer frame for 3 s (one snapshot per stall episode).

`-no-xr -analysisMode 1` is enough to test `status.json`/`events.jsonl` and
PID stale-folder cleanup; frame requests require a live presented session. The
folder is deleted on clean exit, and stale dead-PID folders are removed on the
next `-analysisMode` start. `test\test_analysis_mode.ps1` automates those
checks (default off, JSON validity, mode/InputAPI events, stale cleanup).

Two behaviours are testable with nothing but a throwaway window, which is what
makes this loop usable while the owner is away: **close the captured game
window** and the relay falls back to the full monitor within two seconds
(`present: game window closed; falling back to the full monitor`), and **close
the panel window** and it is picked up again when you reopen it
(`present: panel window closed` / `present: panel reopened`). Tracking keeps
running through both.

The menu window is testable with no headset at all: run with `-no-xr` and post
`WM_HOTKEY` with `wParam = 2` to the process's first thread - `RegisterHotKey`
with a null window delivers it to the thread queue - then screenshot the window.
That is how the control layout was checked after it last changed, and it catches
overlaps and missing controls without a session.

---

## 5. Pitfalls that cost a session

1. **A relay started from the agent's shell dies with the shell.** It inherits
   the console; closing that console kills the parent too. Use `run.cmd`, or let
   the exe allocate its own console, so it has a taskbar entry.
2. **`0.75 in from the face` renders black.** Inside the near plane. Keep
   distance and angular size separate; only the second one is visible.
3. **A nearer composition layer does not occlude a farther one.** Layers
   composite in submission order, which is why a face-glued game quad does not
   hide the VS Code panel submitted after it. Do not build depth-dependent
   effects on layer order.
4. **Two windows, one title.** A launcher can expose a helper window that
   Graphics Capture rejects (`CreateForWindow 0x80070057`). Use `-list-windows`
   and `-game-hwnd`, or fall back to `-game-monitor`.
5. **Hands arrive rolled 180 degrees on local Z.** Quest 2/VDXR convention;
   the relay flips it by default, `-no-hand-flip-z` shows you the raw values.
6. **Controllers drop while the head tracks.** VDXR does this when they are
   still, covered, or out of view. Markers and lasers disappear because they
   need a pose; the log names the hand.
7. **`-forward-input` types into whatever has focus.** Including the relay
   console. Keep `-no-hotkeys` in mind when the console is focused.
8. **A live VDXR session costs a core, and it is not your loop.** VDXR
   busy-waits inside `xrWaitFrame` until its next display tick; with a D3D11
   session its compositor adds the rest. `-verbose` prints `loop us/frame` and
   `main thread cpu`, which is how this was pinned down: the main thread was
   88% until the wait was slept away, and the total stayed near a core, so the
   remainder belongs to the runtime. `-low-cpu` fixes the part the relay owns.
   Do not chase it in the capture or blit code - both were measured at
   microseconds.
9. **An idle headset looks like a hang, and burns a core while it does.**
   With the display asleep or the stream paused, VDXR holds `xrWaitFrame` for
   a minute or more and keeps spinning: no log lines, one core gone. The relay
   prints `runtime held xrWaitFrame for N s` when it resumes, so a gap in an
   agent's log is explained rather than guessed at. Leave it running; it
   continues when the headset wakes.
10. **A launcher can share the game's window title.** XOPSVR's updater is
    literally `XOPS-WXR`, the same as the game, so a title match proves
    nothing. The relay waits for the mod's first packet before attaching a
    named window; playback mode is the owner's choice, not the mod's.
11. **`state=SYNCHRONIZED` looks like a frozen image with live tracking.** The
    runtime stops treating the session as foreground after a focus change, and
    the compositor stops presenting while `xrWaitFrame` keeps ticking. It is
    not the relay's to fix: note it, and take focus back.
12. **Layers are the scarce resource.** A 12-layer `xrEndFrame` was rejected
    with `XR_ERROR_LAYER_LIMIT_EXCEEDED` and the whole frame was dropped, not
    just the offending layer. Count layers before adding sprites - every
    visible quad, including the back-face twins, is one.
13. **Esc / the caption X can freeze the image.** The window close path is
    still the one unreproduced defect: a watchdog thread logs
    `watchdog: no frame progress for N s …` when the loop stalls, and one timed
    reproduction is needed to tell a blocked `xrWaitFrame` from a compositor
    stall. Until then, prefer **Close menu** in the window over the caption X,
    and read the log rather than guessing.
14. **Be DPI-aware, or every click lands at 1/scale.** A desktop tool that maps
    captured pixels to `SetCursorPos` must call
    `SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)` before creating any
    window. Otherwise `GetWindowRect`/`ClientToScreen` return virtualised pixels
    while `SetCursorPos` takes physical ones, and on a 125% display every click
    lands at 80% of the intended point - an offset that grows with distance from
    the screen origin. Verify with `GetProcessDpiAwareness` (2 = per-monitor).
15. **`nullptr` is a valid window handle.** A guard like
    `if (window == g_menuHwnd)` is true for the *desktop* surface when the menu
    window has never been created, because both are `nullptr`. The desktop then
    takes the menu's "click the control directly" path and silently drops every
    click. Always test `window && window == g_menuHwnd`.
16. **A grab state must expire with its grip.** If a surface keeps a
    `dragging`/`twoHand` flag while its hands are routed elsewhere, it can mask
    the other surfaces for ever, and the early-return that skips the update is
    exactly what prevents it from clearing. Force-own hands only while the grip
    that started the grab is still down, and always update a surface that has an
    active grab, even with no hands routed to it.
17. **A 6.5 m panel at 5 m is 66 degrees wide.** Quad sizes are metres; do the
    angle arithmetic before blaming the hit test. A panel that looks like it
    ends on screen can extend well past what the eye judges, and a fixed
    priority order (menu, panel, desktop) will then route clicks to something
    that is physically behind the thing being pointed at. Priority has to mean
    "among surfaces that are actually visible".
18. **Two mod instances flip-flop `MODE_3D`.** Two copies of the mod, each
    sending 7278 at its own mode, make the relay log alternate
    `MODE_3D=1`/`MODE_3D=0` (or 2) every packet, and presentation follows
    whichever arrived last. If modes strobe, count processes first: exactly
    one mod instance and one relay.
19. **Desktop capture silently stays mono in immersive.** AER/SBS (and Force
    Monocular VR) only engage when the main capture is the mod's own window
    (`-game-window TITLE`); a desktop/monitor capture has no sync pixel to
    read, so immersive falls back to mono and the coding panel stays visible.
    That visible panel in "immersive" is the tell that stereo never engaged -
    check the capture before blaming the mod's mode switch.
20. **A mod that reads Unity Input instead of XrApi buttons will not respond
    to buttons through the relay.** Some samples (SixDOFinator's gameplay
    scripts) read keyboard/mouse (`Enter`/`Space`/mouse buttons) and parse
    the XrApi booleans only for debug logging. On PC the only path into Unity
    Input is the relay's laser clicks, which the sample maps to its
    mouse-hand - so a fist squeeze can fire the "wrong" gun. Verify booleans
    in the relay log (`last=`) or the mod's debug log instead of concluding
    the wire is wrong; on device the WinlatorXR runtime does the
    controller-to-mouse/keyboard translation, and the relay deliberately
    does not synthesise it (see `PC_INPUT.md`).

---

## 6. Where it lives

| Path | What |
|---|---|
| `tools/VD2XrAPI05/src/main.cpp` | OpenXR loop, presentation, panel, input, menu, layout presets |
| `tools/VD2XrAPI05/src/xrapi.cpp` | 0.4/0.5 wire format, precision, sync |
| `tools/VD2XrAPI05/src/input_forward.cpp` | InputAPI `K`/`M` to `SendInput` |
| `tools/VD2XrAPI05/src/capture.*` | Windows Graphics Capture, window enumeration |
| `tools/VD2XrAPI05/test/send_state.ps1` | haptics/modes/FOV into 7278 |
| `tools/VD2XrAPI05/test/send_inputapi.ps1` | `K`/`M` quirk cases into 7728 |
| `tools/VD2XrAPI05/test/sniff_xrapi.ps1` | live packet, token count, precision |
| `tools/VD2XrAPI05/run.cmd` | start it in its own console, with `-log` |
| `tools/VD2XrAPI05/README.md` | Full flag list, wire tables, troubleshooting |
| `tools/VD2XrAPI05/Release/` | Shippable build: exe, `openxr_loader.dll`, `run.cmd`, user `README.txt` |
| `tools/VD2XrAPI05/app.rc` | icon resource (id 1), embedded in the exe |
| `tools/VD2XrAPI05/assets/icon.ico` | The PC-on-wheels icon, drawn by `make_icon.ps1` |
| `VD2XrAPI05.layout` | Saved rig presets, written next to the exe |

Build: `.\build.ps1`. Test: `-selftest`. Run: `run.cmd`.

---

## 7. What this does not let you skip

The relay runs the mod's **XrAPI client** honestly. It cannot tell you whether
the device compositor likes the result, what the frame time is, or whether the
comfort is acceptable - those need the headset, and per `CLAUDE.md` the owner
is the one who verifies them. Use the relay to arrive at hardware with the
protocol, the frame, the handedness and the input path already correct, so that
the device session is spent on the things only the device can answer.
