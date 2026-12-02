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
packets, no `Z:/tmp/xr` handshake, no sync pixel. A port that needs those is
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
   with it.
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
  through the headset at the mod, and at your editor beside it. `-tracking-only`
  (or `-headless`) gives the old no-image behaviour.

### The presentation layer, in one paragraph

The image is a quad, and **you choose where it sits**. Flat plane is the
default: a 58° screen 2.2 m away, a panel in fixed space that can be grabbed,
scaled, turned and pushed like the VS Code one. **VR mode** - menu window,
`Ctrl+Alt+M`, `FORCE_VDWXR_VR,1` on the input port, or **L + R grip with
L + R thumbstick click** - turns it into a face-locked quad sized to the
runtime's FOV; the same chord toggles back. `MODE_VR` from the mod is logged
but no longer drives the presentation.

The VS Code panel is a second quad at 1.0 m, above the plane's centre, with a
1.5x supersampled swapchain: right grip drags it, the wrist swing tilts it,
grip plus thumbstick pushes it away, both grips move/scale/turn it (one hand
forward yaws, one hand up pitches, twisting in plane rolls). Your hands touch
the surface you grabbed: a shaded sphere marks each grab point, two of them in
a two-hand grab. In the flat view a drawn arrow cursor follows the hand that
clicked last - trigger left, A/X right, B/Y middle, thumbstick scroll - because
the Windows cursor never appears in a capture. Windows Graphics Capture is used
rather than Desktop Duplication because Virtual Desktop is already capturing
the desktop; a second duplication on the same output fails. Everything the UI
needs is a real window, never a modal menu: a modal loop stalls the frame loop
and freezes the stream.

> Quads closer than the runtime's **near plane render black, not clipped**. A
> 0.75 in (0.019 m) game quad did exactly that. Keep the game quad around
> 0.3 m (`-game-distance`); the same angular size looks identical at any
> distance, so there is nothing to gain from being closer.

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
| `-haptics` | `7278` haptics forwarded to the controllers |
| `-immersive` / `-sbs` | the runtime-owned presentation flags |
| `-flipX/-flipY/-flipZ` | a mirrored mod; find which axis, then fix the mod |
| `-space STAGE` | a mod that expects a floor origin |
| `-tracking-only` | the pre-presentation relay, no HMD image |
| `-low-cpu` | sleep away `xrWaitFrame`'s busy wait: ~20% of a core instead of a full one on the tracking path |
| second instance | `-port-out 7873 -port-in 7279 -port-input 7729` |

Do **not** run the relay and `XrAPIUDPTester` at once: both want `7872`, and the
second one silently gets nothing.

### Deterministic checks an agent can assert on

```powershell
.\bin\x64\Release\VD2XrAPI05.exe -selftest
# 0.4 = 32 tokens, 0.5 = 41 tokens, order PASS, precision PASS,
# legacy tail PASS, input parsing PASS, selftest: PASS

powershell -ExecutionPolicy Bypass -File .\test\sniff_xrapi.ps1
# token count, HMD position, HMD_SYNC, flag token, per-field precision

powershell -ExecutionPolicy Bypass -File .\test\send_inputapi.ps1
# K,50,38 ; M,1,0,0,0,0 ; K,999 ; K,abc ... and what the relay made of them

powershell -ExecutionPolicy Bypass -File .\test\send_state.ps1 -Haptics 30 -FovX 100
# haptics, MODE_VR, MODE_3D and FOV into 7278; the status line shows them
# within a second - no headset motion required
```

Two behaviours are testable with nothing but a throwaway window, which is what
makes this loop usable while the owner is away: **close the captured game
window** and the relay falls back to the full monitor within two seconds
(`present: game window closed; falling back to the full monitor`), and **close
the panel window** and it is picked up again when you reopen it
(`present: panel window closed` / `present: panel reopened`). Tracking keeps
running through both.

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
    named window, and `MODE_VR` decides face-locked versus flat afterwards.

---

## 6. Where it lives

| Path | What |
|---|---|
| `tools/VD2XrAPI05/src/main.cpp` | OpenXR loop, presentation, panel, markers |
| `tools/VD2XrAPI05/src/xrapi.cpp` | 0.4/0.5 wire format, precision, sync |
| `tools/VD2XrAPI05/src/input_forward.cpp` | InputAPI `K`/`M` to `SendInput` |
| `tools/VD2XrAPI05/src/capture.*` | Windows Graphics Capture, window enumeration |
| `tools/VD2XrAPI05/test/send_state.ps1` | haptics/modes/FOV into 7278 |
| `tools/VD2XrAPI05/test/send_inputapi.ps1` | `K`/`M` quirk cases into 7728 |
| `tools/VD2XrAPI05/run.cmd` | start it in its own console, with `-log` |
| `tools/VD2XrAPI05/README.md` | Full flag list, wire tables, troubleshooting |
| `tools/VD2XrAPI05/assets/icon.ico` | The PC-on-wheels icon, drawn by `make_icon.ps1` |

Build: `.\build.ps1`. Test: `-selftest`. Run: `run.cmd`.

---

## 7. What this does not let you skip

The relay runs the mod's **XrAPI client** honestly. It cannot tell you whether
the device compositor likes the result, what the frame time is, or whether the
comfort is acceptable - those need the headset, and per `CLAUDE.md` the owner
is the one who verifies them. Use the relay to arrive at hardware with the
protocol, the frame, the handedness and the input path already correct, so that
the device session is spent on the things only the device can answer.
