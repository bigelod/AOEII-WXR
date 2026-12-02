# VD2XrAPI05 â€” Virtual Desktop (VDXR) to XrAPI 0.5 relay

A small Windows console relay that reads headset and controller tracking from
Virtual Desktop's **VDXR** OpenXR runtime on the PC and sends it as **XrAPI
0.4 / 0.5** UDP packets to `127.0.0.1:7872`.

It exists so a WinlatorXR mod can be run in a **Virtual Desktop desktop window**
on the PC and still receive real 6DOF head and hand data. There is no Quest APK,
no WinlatorXR container, no SteamVR and no OpenVR. It is a development tool, not
a runtime replacement.

**Hard scope: 0.4 and 0.5 only.** No 0.6, no 0.7, no 0.3 or older, no binary
packets, no dynamic locate spaces, no reference-space definitions, no
controller definitions, no locate requests, no OpenXR-WXR, no `Z:/tmp/xr`
files. It never renders the game's frames and never draws a sync pixel; the
optional presentation (section 5.1) only re-presents captured windows as
composition layers. See *Known limitations*.

---

## 1. What it does

```
Quest 3
  |
  |  Virtual Desktop wireless stream
  v
Virtual Desktop Streamer on the PC
  |
  |  VDXR (OpenXR runtime)
  v
VD2XrAPI05.exe  ---> 127.0.0.1:7872  --->  the WinlatorXR mod on the PC
       ^                                          |
       |                                          | 127.0.0.1:7278 HMD_STATE
       +------------------------------------------+
       |                                          |
       +<--- 127.0.0.1:7728 XSERVER_INPUT (0.5) --+
```

The relay builds the same two arrays the Java runtime builds â€” `getAxes()` and
`getButtons()` â€” and passes them to an encoder. The wire string is never built
directly from OpenXR poses.

The code mirrors the Java class layout:

- `XrVersion04` is the base encoder: 29 values + 19 button characters + the
  immersive/SBS flag token.
- `XrVersion05` derives from it and appends the 9-float suffix **before** the
  flags, because the runtime's caller does `encode(...) + getFlags()`.
- One `UdpSender` is used for both versions.

---

## 2. Requirements

- Windows 10 or 11, x64.
- Visual Studio 2022 with **Desktop development with C++**.
- OpenXR SDK **1.1** headers and `openxr_loader.lib` / `openxr_loader.dll`.
  `fetch_openxr.ps1` downloads the pinned **1.1.65** package into
  `external/openxr`; nothing else is needed.
- Virtual Desktop Streamer on the PC and the Virtual Desktop app on the
  headset, connected.
- OpenXR Runtime set to **VDXR** in Streamer Options.
- No other wrapper layers. Do not run SteamVR or the Oculus runtime.

The relay checks `xrGetInstanceProperties().runtimeName` at startup and
**refuses to run** unless it contains `VirtualDesktopXR` or `VDXR` (the
explicit `-no-xr` diagnostic mode is the only exception). It does not silently
fall back to SteamVR or Oculus.

---

## 3. Build

```powershell
cd tools\VD2XrAPI05
powershell -ExecutionPolicy Bypass -File .\fetch_openxr.ps1
```

Then open `VD2XrAPI05.sln`, select **x64 / Release**, and build.

Or from a shell:

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

Output:

```
bin\x64\Release\VD2XrAPI05.exe
bin\x64\Release\openxr_loader.dll
```

The project links `openxr_loader.lib`, `ws2_32.lib`, `d3d11.lib` and
`dxgi.lib`. No other external dependencies.

Quick check without a headset:

```powershell
.\bin\x64\Release\VD2XrAPI05.exe -selftest
```

It prints a sample 0.4 packet (32 tokens) and 0.5 packet (41 tokens), checks
the runtime's exact per-field precision and token order, and exercises the
`K`/`M` parser quirks.

---

## 4. Virtual Desktop setup

1. Install Virtual Desktop Streamer on the PC and the Virtual Desktop app on
   the Quest. Connect the headset to the PC.
2. In **Streamer Options**, set **OpenXR Runtime** to **VDXR**.
3. Open the performance overlay and confirm it says **Runtime VDXR**. If it
   says SteamVR or Oculus, stop and fix that first â€” the relay will reject it.
4. Start `VD2XrAPI05.exe` (or `run.cmd`). It should print:
   - the runtime name (`VirtualDesktopXR`),
   - `VDXR detected: yes`,
   - the XrAPI mode, send port and open receive ports,
   - the session path: `D3D11 (presentation layers)` by default, or
     `headless` with `-tracking-only`, plus the capture it chose.
5. Run the mod in a normal desktop window, streamed to the headset. Do **not**
   launch it through SteamVR.
6. Keep the relay console in the background. Console hotkeys only work while
   the console has focus; with `-forward-input`, forwarded keys also go to the
   focused window.

Start order does not matter much, but starting the relay first makes the port
status easier to read. The relay keeps sending even when no mod is listening.

---

## 5. Usage and flags

```
VD2XrAPI05.exe [options]
```

| Flag | Default | Meaning |
|---|---|---|
| `-xrapi 0.4\|0.5` | `0.5` | Wire version. 0.4 sends the base packet and does **not** open 7728. |
| `-ip 127.0.0.1` | `127.0.0.1` | Bind and send address. |
| `-port-out 7872` | `7872` | Tracking send port. |
| `-port-in 7278` | `7278` | `HMD_STATE` receive port. |
| `-port-input 7728` | `7728` | InputAPI receive port, 0.5 only. |
| `-extra-ports a,b` | empty | Extra InputAPI listeners, 0.5 only. Ignored in 0.4. |
| `-forward-input` | off | Translate InputAPI `K`/`M` to Windows `SendInput`. |
| `-strict-parse` | off | Use Java `Boolean.parseBoolean` for `M` values. |
| `-space LOCAL\|STAGE` | `LOCAL` | Base reference space. Falls back to LOCAL if STAGE is unavailable. |
| `-immersive` | off | Send `Immersive=T` instead of `F`. |
| `-sbs` | off | Send `SBS=T` instead of `F`. |
| `-flipX -flipY -flipZ` | off | Mirror the final poses for diagnosis. Do not leave on. |
| `-haptics` | **on** | Forward the first two 7278 floats as haptic durations. |
| `-no-haptics` | off | Ignore the mod's haptics, for quiet desktop testing. |
| `-flags-before-suffix` | off | Put the 0.5 flag token before the 9-float suffix (literal brief / older parser compatibility). The default is the runtime's suffix-then-flags order. |
| `-no-xr` | off | Diagnostic: skip OpenXR entirely, send no tracking, but keep the 7278/7728 listeners for InputAPI testing. |
| `-no-hotkeys` | off | Disable the Q/R/S console hotkeys; Ctrl+C still quits. Useful with `-forward-input`. |
| `-low-cpu` | off | Sleep away most of `xrWaitFrame`'s busy wait. Cuts a tracking-only relay to ~20% of a core at the same rate; the presentation path stays busy inside VDXR's own compositor. |
| `-log PATH` | â€” | Also write every console line to `PATH`. The file is opened share-read, so an agent or `Get-Content -Wait` can follow it while the relay runs. |
| `-headless` | auto | Require `XR_MND_headless`; fail if unavailable. |
| `-d3d11` | auto | Require a D3D11 session with a dummy swapchain. |
| `-verbose` | off | Raw 7278/InputAPI packets, raw sticks, extension list, wire sample, per-stage loop timings and main-thread CPU. |
| `-selftest` | â€” | Print sample packets and run parser checks, then exit. |
| `-help` | â€” | Usage. |

**Console keys:** `Q` quit, `R` recenter, `S` toggle sending. `-no-hotkeys`
disables them (Ctrl+C still quits), which is useful when `-forward-input` is
on and the relay console has focus.

**Ctrl+C** requests a clean shutdown: end session, destroy spaces and
swapchain, destroy session, action set and instance, close all sockets, exit 0.
There is no hard kill.

### Defaults that are deliberate

- `0.5` is the default because it costs nothing over 0.4 and opens the
  InputAPI listener.
- Forwarding is **off** by default so a stray `K,`/`M,` message cannot type
  into the PC.
- `Immersive` and `SBS` are `F,F` because the desktop window is already a
  direct per-eye presentation; the flags exist for testing the runtime-owned
  paths.
- FOV is sent in **degrees**, matching the runtime's outbound FOV convention.
  If your mod treats the inbound FOV as tangents, it will look wrong â€” fix the
  mod or the test, not the default.
- The wire uses the runtime's own **mixed precision**, not a uniform `%.3f`:
  poses `%.3f`, thumbsticks `%.1f`, IPD `%.4f`, FOV `%.2f`, and `HMD_SYNC` as
  an **integer**. The integer sync is not cosmetic: SixDOFinator parses that
  token with `int.TryParse` and busy-waits until it changes, so `0.000` would
  hang it.

### 5.1 Presentation

Presentation is **on by default**. The relay opens a D3D11 OpenXR session,
captures a window with Windows Graphics Capture, and draws it into the headset
as composition layers while still sending tracking. `-tracking-only` (or
`-headless`) restores the old no-image relay.

| Flag | Default | Meaning |
|---|---|---|
| `-present` | on | Capture + present. Explicit, for scripts. |
| `-tracking-only` | off | No HMD image; tracking only. |
| `-game-window TITLE` | picker | Title substring to capture as the game view. `desktop`, `monitor` and `none` are special. |
| `-game-hwnd 0x...` | â€” | Capture this HWND instead of matching a title (launcher helpers). |
| `-game-monitor` | off | Project the whole primary monitor as the game view. |
| `-no-picker` | off | Skip the startup picker; use the desktop when nothing was named. |
| `-monitor N` | `0` | Monitor for the desktop/monitor fallback. |
| `-game-distance M` | `0.30` | Head-locked game quad distance. **Below the near plane it renders black**; 0.019 m (0.75 in) is inside it. Keep the angular size, change the distance. |
| `-screen-distance M` | `2.2` | Flat plane distance. |
| `-screen-fov DEG` | `58` | Flat plane width in degrees. |
| `-panel auto\|on\|off` | `auto` | VS Code/OpenCode panel quad. `auto` looks for a `Visual Studio Code` window and keeps looking if it appears later. |
| `-panel-title TEXT` | â€” | Title substring for the panel window. |
| `-panel-distance M` | `1.0` | Initial panel distance (closer than the plane). |
| `-panel-ss N` | `1.5` | Panel texels per capture pixel (1.0-2.0). |
| `-panel-width M` | `1.6` | Initial panel width. |
| `-panel-gap M` | `0.15` | Gap between the main view and the panel. |
| `-panel-side right\|left` | `right` | Initial panel side. |
| `-focus-panel` | off | Bring the panel window forward at startup. |
| `-no-markers` | off | Hide every sprite: controller markers, lasers, the drawn cursor, the grab spheres and the grab debug frame. |
| `-outlines` | off | Bake a 2 px white border into each captured panel image. |
| `-no-outlines` | — | Explicit off, for scripts that share a command line. |
| `-dump-frame PATH` | â€” | Write the first composited frame that contains the cursor as a 32-bit BMP, then keep running. Diagnostic. |
| `-no-hand-flip-z` | off | Do not apply the Quest 2-style 180Â° local-Z hand roll. |
| `-list-windows` | â€” | Print visible top-level windows and exit. |
| `-log PATH` | â€” | Also write the console log to `PATH`. |

How it draws:

- **You choose the mode, not the mod.** Flat plane is the default. **VR mode**
  (menu window, `Ctrl+Alt+M`, `FORCE_VDWXR_VR,1` on the input port, or the
  controller chord) makes the capture a face-locked quad sized to the runtime's
  FOV. The chord is **L + R grip and thumbstick click at the same time**, and it
  toggles back to the flat desktop. `MODE_VR` from the mod is logged but no
  longer drives the presentation.
- The flat plane is a panel in fixed space - a 58Â° wide screen 2.2 m away -
  and behaves exactly like the VS Code panel: grab it, scale it, turn it, push
  it. A `-game-window` capture is only attached **once the mod sends a packet**,
  so a launcher or auto-updater that shares the game's title is not presented.
- The VS Code panel opens closer (1.0 m) and slightly above the plane's centre.
  Its swapchain is 1.5x the capture (`-panel-ss`), so text is as sharp as the
  stream allows.
- **Grip** grabs a surface and moves it; **grip + thumbstick** pushes it away or
  pulls it closer; **both grips** move/scale/turn it - one hand forward yaws,
  one hand up pitches, twisting in its plane rolls (2Â° rotation and 5% scale
  dead zones, and a depth split over 6 cm suppresses zoom). A hand holding a
  grab owns that surface until it lets go.
- **Without a grip**, pointing a laser at a surface: trigger = left click,
  **A/X = right click**, **B/Y = middle click**, **thumbstick = scroll wheel**
  for that window. These mouse interactions are flat-mode only; in VR mode the
  panel still moves but nothing clicks into the desktop.
- **One surface per hand, by priority and visibility.** The **menu** always wins
  when the laser crosses it - it is a popup drawn over everything, so it must not
  lose to something nearer. Then the **VS Code panel**, then the **desktop
  plane**; between those two the nearer surface wins and a panel hidden behind the
  desktop does not capture the click (it is 6+ m wide, and that rule exists
  because it used to swallow desktop clicks). The menu is flat-mode only:
  opening it from immersive leaves immersive first, and entering immersive
  closes it.
- **Pointer ownership**: the *dominant* hand owns the cursor. It changes only
  when a hand presses trigger, A/B, X/Y or scrolls its thumbstick - never
  because a laser crosses a panel edge, and never while a mouse button is held,
  so a drag cannot be stolen. The **drawn cursor** is composited into the
  captured image at the real PC mouse position, so it always shows exactly where
  a click lands.
- **Grip gates the PC**: while a grip is down, that hand's trigger, A/B/X/Y and
  thumbstick deflection are ignored by the PC - that hand is manipulating a
  panel. Grip + stick still pushes and pulls the surface.
- **Panel outlines** are **off by default**; `-outlines` bakes a 2 px white border
  into each captured image so the true size of every panel is obvious.
- **Menu clicks bypass the OS mouse**: the laser's UV is resolved with
  `ChildWindowFromPointEx`, buttons are clicked with `BM_CLICK` and the list
  with `LB_ITEMFROMPOINT`, so focus and foreground cannot block them.
- **Grab spheres**: while a surface is gripped, a shaded sphere sits on it where
  each hand grabbed - two in a two-hand grab - so the grab reads as a hand
  touching the surface at a distance.
- **Grab debug frame**: a translucent rectangle spanning the two hands while a
  two-hand grab is active, showing the frame the panel's rotation is taken from.
  Menu: **Show grab debug frame** (on by default). It is **one** quad with a
  cyan border and a faint fill baked into a 128x128 texture, not four edge
  quads: composition layers are the scarce resource (VDXR rejected a 12-layer
  submission with `XR_ERROR_LAYER_LIMIT_EXCEEDED`), and a single quad also
  shows the plane while leaving the window behind it readable. It turns itself
  to face the eye, because a hand frame's +Z points away from the owner.
- Lasers appear on both hands in the flat view and on the panel; in the
  face-locked view a hand's laser appears only while it points at a surface. A
  gripping hand loses its laser, and both are hidden while both grips are held.
- **Back faces**: the plane, the panel and the menu quad each get a reversed
  twin with the same image, so they stay readable from behind.
- **Layout presets**: the flat and VR rigs are stored separately and
  **absolutely**, in `VD2XrAPI05.layout` next to the exe. Leaving VR saves the
  VR panel placement and restores the flat rig; entering VR restores the VR
  panel. **Reset layout** and **Save layout as default** in the menu are enabled
  only when they would change something.
- Layers composite in submission order, so the panel and markers draw over the
  face-glued game quad regardless of distance.
- Closing the panel window is not fatal: it is picked up again within a couple
  of seconds and the swapchain is recreated if the size changed.

### 5.2 Menu window and control command

The tray icon (double-click) and a hotkey - **Ctrl+Alt+M**, or **Ctrl+Alt+N** /
**Ctrl+Shift+M** when M is already taken (the log says which registered, and
only one of the three does) - open "VirtualDesktop to WinlatorXR XrAPI V0.5".
It is an always-on-top window with its own taskbar entry and, in the headset, a
captured panel you can scale and click with the laser. It is a real window on
purpose: a `TrackPopupMenu` context menu is modal and stalls the frame loop,
freezing the stream while it is open. The console and the title bar use the
PC-on-wheels icon; the title bar is dark and the list is owner-drawn dark with a
blue selection, because a light list made the selected row unreadable.

| Control | Behaviour |
|---|---|
| VR mode (face-locked) | pending until Apply |
| Debug logging window | pending until Apply; shows/hides the console. QuickEdit is off, because selecting text in a console blocks every write and freezes the relay |
| Hand rotation fix | pending until Apply; applies a 180 degree roll to the **next** two-hand rotation, not the current pose |
| Show grab debug frame | pending until Apply; the picture frame drawn between the hands during a two-hand grab |
| Show whole desktop / Show one window | radio pair; the list appears for the second |
| Window list | taskbar programs only - visible, unowned, not tool windows, not cloaked, not this process - shown as `Window Name \| exe.exe` |
| Apply | visible only while there are unsaved changes; disabled after applying |
| Reset layout | enabled only when the rig differs from the built-in default |
| Save layout as default | enabled only when the rig differs from the preset it would overwrite |
| Exit VD2XrAPI05 (bottom-left) | Yes/No confirm, then exit |
| Close menu (bottom-right) | same as the caption X; Yes/No confirm when changes are pending |

**Nothing applies until Apply.** The VR mode, the debug console, the hand
rotation fix, the grab frame, the capture choice and the radio pair are all
staged; closing the window discards them, and the controls reload the live
values on reopen. Both confirmations (unsaved changes, and exit) are drawn
inside the window, not as modal message boxes, so tracking never stops. The
caption X is not always present in the streamed desktop, so **Close menu** is
the reliable way out - neither one exits the relay.

The menu quad is captured with `PrintWindow` (`PW_CLIENTONLY |
PW_RENDERFULLCONTENT`) because Windows Graphics Capture refuses a window owned
by the calling process. Capturing the whole window instead of the client area
shifted every menu click down by the caption height.

An agent or script can set the mode directly by sending one of these to the
input port (`7728` by default):

```
FORCE_VDWXR_VR,1     face-locked VR view
FORCE_VDWXR_VR,0     flat desktop plane
```

Both are logged (`control: FORCE_VDWXR_VR,1 -> VR mode (face-locked)`) and raise
a tray balloon.

---

## 6. Wire format

One ASCII line per packet, space-separated, no commas, no scientific notation.
The runtime does not format all values the same way; the relay matches its
encoder exactly. See section 6.2 for the per-field precision.

### 6.1 Prefix

Real captures start with `client0`, and working clients match that token as a
prefix. The HTML field table does not list it, but the relay sends it:

```
client0
```

The runtime's own encoder does **not** append an HMD name token. The official
`XrAPIUDPTester` does append `META`, so tester captures show it; the relay
matches the runtime and omits it. A parser that reads the token after the
button string as the HMD name (this project's own `src/xr/client.cpp` does)
will read the `TF` flag token instead and ignore the rest. That is harmless.

### 6.2 V0.4 base packet

```
client0 <29 values> <19 button chars> <immersive><sbs>
```

The 29 values are 28 floats plus `HMD_SYNC`, which is written as an integer.

Float order and precision (0-based index in the float array). These are the
exact formats from `XrVersion01.encode`:

| Index | Field | Format |
|---|---|---|
| 0-3 | `L_QX L_QY L_QZ L_QW` | `%.3f` |
| 4-5 | `L_THUMBSTICK_X L_THUMBSTICK_Y` | `%.1f` |
| 6-8 | `L_X L_Y L_Z` | `%.3f` |
| 9-12 | `R_QX R_QY R_QZ R_QW` | `%.3f` |
| 13-14 | `R_THUMBSTICK_X R_THUMBSTICK_Y` | `%.1f` |
| 15-17 | `R_X R_Y R_Z` | `%.3f` |
| 18-21 | `HMD_QX HMD_QY HMD_QZ HMD_QW` | `%.3f` |
| 22-24 | `HMD_X HMD_Y HMD_Z` | `%.3f` |
| 25 | `HMD_IPD` | `%.4f` |
| 26 | `HMD_FOVX` | `%.2f` |
| 27 | `HMD_FOVY` | `%.2f` |
| 28 | `HMD_SYNC` | `%d` (integer) |

Button string, exactly 19 `T`/`F` characters, one token:

```
L_GRIP L_MENU L_THUMBSTICK_PRESS
L_THUMBSTICK_LEFT L_THUMBSTICK_RIGHT L_THUMBSTICK_UP L_THUMBSTICK_DOWN
L_TRIGGER L_X L_Y
R_A R_B R_GRIP R_THUMBSTICK_PRESS
R_THUMBSTICK_LEFT R_THUMBSTICK_RIGHT R_THUMBSTICK_UP R_THUMBSTICK_DOWN
R_TRIGGER
```

Flag token, exactly two characters, one token:

```
Immersive SBS
```

`F,F` by default. `-immersive` and `-sbs` override them for testing only.
The runtime's `getFlags()` prepends a space, so the 0.4 wire is
`...<19 buttons> TF`. The official UDP Tester instead sends 21 unbroken
characters; parsers that collect `T`/`F` across whitespace handle both. The
relay matches the runtime's spelling.

### 6.3 V0.5 suffix

V0.5 puts the 9 extra floats **after the 19 button characters and before the
immersive/SBS flag token**:

```
client0 <29 values> <19 button chars> <9 suffix values> <immersive><sbs>
```

This is the authoritative order. `XrInput` sends
`xrAPI.encode(axes, buttons, 0) + xrAPI.getFlags()`, and
`XrVersion05.encode()` already contains the suffix, so the flags are last.
Do **not** append the suffix after the flag token: that would not match the
runtime and a 0.5 parser reading the suffix positionally would read the flags.
The HTML table order agrees (floats, buttons, suffix, flags); the brief's
"append to the complete V0.4 packet" wording does not. The relay follows the
runtime, because the goal is the on-device wire. Use
`-flags-before-suffix` only to feed a parser written against the brief's
literal order; it is not what WinlatorXR sends.

The suffix, in order:

```
HMD_ALTITUDE
LG_QX LG_QY LG_QZ LG_QW
RG_QX RG_QY RG_QZ RG_QW
```

- `HMD_ALTITUDE` is HMD Y in **STAGE** space when a STAGE space exists,
  otherwise HMD Y in the base space.
- `LG`/`RG` are the **grip** quaternions only, no position. If a grip pose is
  unavailable, the relay falls back to the aim quaternion.
- All 9 are `%.3f`, as in `XrVersion05.encode`.
- The suffix is 9 values, so a 0.5 packet is `32 + 9 = 41` tokens.
- Token positions in 0.5: 0 = prefix, 1-29 = values, 30 = buttons,
  31-39 = suffix, 40 = flags.

### 6.4 Value rules

- OpenXR poses as-is: right-handed, +Y up, metres, one base space for HMD and
  controllers.
- No axis flips by default. `-flipX/-flipY/-flipZ` are for diagnosing a
  mirrored mod; they are a true mirror (position axis negated, the other two
  quaternion vector components negated).
- Every quaternion is normalised before sending. `0,0,0,0` is never sent; a
  degenerate quaternion becomes the identity `0,0,0,1`.
- On tracking loss the last good pose is held, that hand's buttons and sticks
  go false/zero, and the loss is logged once per two seconds.
- `HMD_IPD` is the distance between the two `xrLocateViews` eye positions.
  Fallback `0.063`.
- `HMD_FOVX` is `angleRight - angleLeft`, `HMD_FOVY` is
  `angleDown - angleUp`, both converted from radians to degrees.
  Fallback `90, 90`.
- `HMD_SYNC` starts at `0`, increments by one per **sent** packet, and wraps at
  `256` (values `0..255`). It is emitted as an integer (`%d`), not as `0.000`,
  exactly as `XrVersion01.encode` does. The sync pixel is a red byte, so
  0..255 is the useful range.
- `R` performs a **software** recenter: the current HMD yaw and XZ position
  become the origin for subsequent packets. OpenXR has no portable
  "recenter" call, so this is a relay-side offset. Height is not changed.

---

## 7. Ports

| Version | Tracking out | `HMD_STATE` in | `XSERVER_INPUT` in | Extra InputAPI |
|---|---|---|---|---|
| 0.4 | `7872` | `7278` | **closed** | ignored |
| 0.5 | `7872` | `7278` | `7728` | `-extra-ports` |

A second instance uses `-port-out 7873`. The receive ports are **not**
auto-bumped: if both instances run, give the second one different receive ports
explicitly, for example:

```powershell
VD2XrAPI05.exe -port-out 7873 -port-in 7279 -port-input 7729
```

The real runtime sends every packet to **both** 7872 and 7873; the relay sends
to the single `-port-out` target. That is enough for every client that binds
one port, and it makes a second instance explicit.

`SO_REUSEADDR` is deliberately not set. Binding a receive port that is already
in use is logged as a failure; it is a configuration error, not something to
paper over.

Do **not** run the relay and `XrAPIUDPTester` on `7872` at the same time. Both
want the same tracking port.

---

## 8. Receive side: 7278 `HMD_STATE` (0.4 and 0.5)

The relay listens on `127.0.0.1:7278`, UDP, non-blocking. The mod may send
nothing; the relay does not require this port.

Expected ASCII float fields:

```
L_HAPTICS R_HAPTICS MODE_VR MODE_3D HMD_FOVX HMD_FOVY
```

- `L_HAPTICS` / `R_HAPTICS`: vibration duration in **milliseconds**, exactly as WinlatorXR's `XrInputProcessHaptics` treats it.
- `MODE_VR`: `0` disabled, `1` VR, `2` screen mode, `3` screen mode with
  head tracking mapped to mouse.
- `MODE_3D`: `0` no 3D, `1` SBS, `2` AER, `-1` user controlled.
- `HMD_FOVX` / `HMD_FOVY`: the FOV the mod is rendering with, in degrees.

The relay **logs** the mode values and keeps sending tracking. It does not
render, so `MODE_VR`/`MODE_3D` cannot change its output. The last values are
shown once per second. In verbose mode the raw packet is logged.

The first two values are forwarded with `xrApplyHapticFeedback`: duration =
the value in milliseconds (clamped 1..1000), frequency 150 Hz, amplitude 1, the
same parameters the device runtime uses. This is **on by default**;
`-no-haptics` turns it off for quiet desktop testing.

---

## 9. Receive side: 7728 `XSERVER_INPUT` (0.5 only)

The relay listens on `127.0.0.1:7728`, UDP, non-blocking, plus any
`-extra-ports`. Each datagram is queued raw under a mutex in the socket poll
stage. The main loop drains the queue and parses it in `ConsumeInputs()`, the
same separation `XrVersion05.consumeInputs` uses. Parsing never happens in a
socket thread because there is no socket thread.

### 9.1 `K,<codes>`

```
K,50,38          press SHIFT_L and A together
```

Each id after `K` is parsed with **Java `Byte.parseByte` semantics**: optional
sign, decimal digits, value `-128..127`, and no surrounding whitespace or
trailing junk. A non-number or an out-of-range value becomes `KEY_NONE`, is
logged, and is skipped. An empty message or a message with no valid codes is
logged and does nothing.

When forwarding is enabled, all mapped keys are pressed together, held for
**50 ms**, then released together. That is the runtime's
`setKeyPress / sleep(50) / setKeyRelease` behaviour.

### 9.2 `M,<5 booleans>`

```
M,1,0,0,0,0
M,true,false,false,false,false
```

Order: `BUTTON_LEFT`, `BUTTON_RIGHT`, `BUTTON_MIDDLE`,
`BUTTON_SCROLL_UP`, `BUTTON_SCROLL_DOWN`.

**Default tolerant parsing** treats these as true:
`1`, `true`, `True`, `TRUE`, `T`.
These are false: `0`, `false`, `False`, `FALSE`, `F`.
Missing trailing values are false. An unknown token is false and is marked
with `?` in the log.

**`-strict-parse`** reproduces Java `Boolean.parseBoolean`: only the literal
`true`, case-insensitive, is true. `1`, `T`, `yes`, and everything else are
false. So `M,1,0,0,0,0` parses as left **false** in strict mode, matching
`XrVersion05`. This flag exists to test mods written against that quirk.

The raw string and parsed result are logged for every `M` and `K` message.
Forwarding is **off** unless `-forward-input` is given.

---

## 10. Optional `-forward-input` mapping

This path translates InputAPI messages to Windows `SendInput`. There is no
XServer on the PC, so this is the only way to exercise an InputAPI mod without
WinlatorXR. It is opt-in because a stray message would otherwise type into
whatever window has focus.

Keyboard presses use scancodes (`KEYEVENTF_SCANCODE`) with the extended flag
where needed, falling back to the virtual key if the layout has no scancode.
The mapping assumes a **US layout**.

| X11 keycode | XServer name | Windows VK |
|---|---|---|
| 9 | `KEY_ESC` | `VK_ESCAPE` |
| 10-19 | `KEY_1`..`KEY_0` | `1`..`0` |
| 20 | `KEY_MINUS` | `VK_OEM_MINUS` |
| 21 | `KEY_EQUAL` | `VK_OEM_PLUS` |
| 22 | `KEY_BKSP` | `VK_BACK` |
| 23 | `KEY_TAB` | `VK_TAB` |
| 24-35 | `KEY_Q`..`KEY_BRACKET_RIGHT` | `Q`..`]` |
| 36 | `KEY_ENTER` | `VK_RETURN` |
| 37 | `KEY_CTRL_L` | `VK_LCONTROL` |
| 38-46 | `KEY_A`..`KEY_L` | `A`..`L` |
| 47 | `KEY_SEMICOLON` | `VK_OEM_1` |
| 48 | `KEY_APOSTROPHE` | `VK_OEM_7` |
| 49 | `KEY_GRAVE` | `VK_OEM_3` |
| 50 | `KEY_SHIFT_L` | `VK_LSHIFT` |
| 51 | `KEY_BACKSLASH` | `VK_OEM_5` |
| 52-58 | `KEY_Z`..`KEY_M` | `Z`..`M` |
| 59 | `KEY_COMMA` | `VK_OEM_COMMA` |
| 60 | `KEY_PERIOD` | `VK_OEM_PERIOD` |
| 61 | `KEY_SLASH` | `VK_OEM_2` |
| 62 | `KEY_SHIFT_R` | `VK_RSHIFT` |
| 63 | `KEY_KP_MULTIPLY` | `VK_MULTIPLY` |
| 64 | `KEY_ALT_L` | `VK_LMENU` |
| 65 | `KEY_SPACE` | `VK_SPACE` |
| 66 | `KEY_CAPS_LOCK` | `VK_CAPITAL` |
| 67-76 | `KEY_F1`..`KEY_F10` | `VK_F1`..`VK_F10` |
| 77 | `KEY_NUM_LOCK` | `VK_NUMLOCK` |
| 78 | `KEY_SCROLL_LOCK` | `VK_SCROLL` |
| 79-91 | keypad `7 8 9 - 4 5 6 + 1 2 3 0 .` | `VK_NUMPAD*`, `VK_SUBTRACT`, `VK_ADD` |
| 95-96 | `KEY_F11`, `KEY_F12` | `VK_F11`, `VK_F12` |
| 104 | `KEY_KP_ENTER` | `VK_RETURN` (extended) |
| 105 | `KEY_CTRL_R` | `VK_RCONTROL` |
| 106 | `KEY_KP_DIVIDE` | `VK_DIVIDE` |
| 107 | `KEY_PRTSCN` | `VK_SNAPSHOT` |
| 108 | `KEY_ALT_R` | `VK_RMENU` |
| 110 | `KEY_HOME` | `VK_HOME` |
| 111-114 | `KEY_UP`, `KEY_PRIOR`, `KEY_LEFT`, `KEY_RIGHT` | arrows / Page Up |
| 115-117 | `KEY_END`, `KEY_DOWN`, `KEY_NEXT` | End / Down / Page Down |
| 118-119 | `KEY_INSERT`, `KEY_DEL` | `VK_INSERT`, `VK_DELETE` |

The real `XKeycode.java` table ends at `KEY_DEL(119)`, so anything else â€”
including 127 â€” is `KEY_NONE`: logged and skipped. The relay's table is the
authoritative one, not a superset.

Mouse mapping:

| InputAPI value | Windows |
|---|---|
| left | `MOUSEEVENTF_LEFTDOWN` / `LEFTUP` |
| right | `MOUSEEVENTF_RIGHTDOWN` / `RIGHTUP` |
| middle | `MOUSEEVENTF_MIDDLEDOWN` / `MIDDLEUP` |
| scroll up | `MOUSEEVENTF_WHEEL`, `+WHEEL_DELTA` |
| scroll down | `MOUSEEVENTF_WHEEL`, `-WHEEL_DELTA` |

True buttons are pressed, held 50 ms, then released. Wheel ticks are sent with
the same hold. Forwarding goes to the **focused** window; if the relay console
has focus, forwarded input can reach the console itself. Keep the game
focused.

`SendInput` fails against an elevated window when the relay is not elevated
(UIPI), and some anti-cheat/raw-input games ignore injected input entirely.
That is a Windows limitation, not an XrAPI one.

---

## 11. Testing

### 11.1 No headset: encoder self-test

```powershell
.\bin\x64\Release\VD2XrAPI05.exe -selftest
```

Expected: 0.4 = 32 tokens, 0.5 = 41 tokens, `order PASS`, `precision PASS`,
`legacy tail: ... PASS`, `input parsing: PASS`, `selftest: PASS`. The self-test
also checks that the default 0.5 suffix is before the flag token, that
`-flags-before-suffix` produces the opposite order, and that `HMD_SYNC` has no
decimal point.

### 11.2 Runtime and ports

1. Connect the Quest through Virtual Desktop, set VDXR in Streamer, verify the
   overlay says `Runtime VDXR`.
2. Run the relay in 0.5 mode and confirm:
   - no SteamVR process is needed,
   - `OpenXR runtime: "VirtualDesktopXR"`,
   - `VDXR detected: yes`,
   - `XSERVER_INPUT listening on 127.0.0.1:7728`.
3. In 0.4 mode, confirm `XSERVER_INPUT 7728 closed (XrAPI 0.4)` and that
   `-extra-ports` is ignored.

### 11.3 Sniff the tracking packet

```powershell
powershell -ExecutionPolicy Bypass -File .\test\sniff_xrapi.ps1
```

It binds 7872, prints token count, HMD position, `HMD_SYNC`, the flag token,
and the per-field precision. Move the headset and controllers and watch the
numbers change.

Expected token counts: **32** for 0.4, **41** for 0.5.

### 11.4 InputAPI quirks

With the relay running in 0.5 mode (or with `-no-xr` if no headset is
connected â€” it keeps the receive ports open and sends no tracking):

```powershell
powershell -ExecutionPolicy Bypass -File .\test\send_inputapi.ps1
```

It sends:

```
K,50,38
M,1,0,0,0,0
M,true,false,false,false,false
K,999
K,abc
```

Verify the relay logs all of them. In tolerant mode `M,1,...` is `L=1`; in
`-strict-parse` mode the same message is `L=0`. Out-of-range and non-numeric
`K` ids log `KEY_NONE` and do not crash. Without `-forward-input`, nothing
reaches Windows; with it, the mapped input arrives with a 50 ms hold.

### 11.5 Tracking and buttons

1. Run the mod in a Virtual Desktop desktop window, not in SteamVR.
2. Verify the mod camera follows the headset.
3. Verify each controller moves the expected hand.
4. Verify both thumbsticks are analog and that directions trigger at Â±0.7
   after the 0.15 deadzone.
5. Verify all 19 booleans toggle in the relay console's `last=` field and in
   the mod.
6. Test `R` recenter, controller out-of-view and recovery, headset sleep and
   wake, and a Virtual Desktop reconnect.
7. Test a second instance on 7873 if needed, with different receive ports.

### 11.6 Presentation, without moving anything

The whole presentation path can be checked with the headset sitting still:

1. Start `run.cmd`. The log should name VDXR, the session, the game swapchain,
   the panel swapchain and the marker/laser swapchains, then reach
   `state=FOCUSED` with a steady `~60 pps`.
2. `-log` is written share-read: `Get-Content VD2XrAPI05.log -Wait` follows it.
3. **Panel reopen:** start with `-panel-title Calculator` and no Calculator.
   The log says `panel capture failed`; open Calculator and it says
   `present: panel reopened "Calculator"` plus a new swapchain. Close it and it
   says `present: panel window closed`; reopen it and the panel comes back.
4. **Game window fallback:** start with `-game-window "<some title>"`, confirm
   `present: game window "<title>"` and a swapchain the size of that window,
   then close the window. Within two seconds: `present: game window closed;
   falling back to the full monitor` and a monitor-sized swapchain. Tracking
   keeps running throughout.
5. **CPU:** `-verbose` prints `loop us/frame` and `main thread cpu` once a
   second / five seconds. A tracking-only relay with `-low-cpu` should sit near
   20% of one core; presentation stays near a core because the cost moves into
   VDXR's compositor, not because of the relay's own work.
6. **Black instead of an image:** the quad is inside the near plane. Restart
   with `-game-distance 0.3` (the default) and keep the angular size.

---

## 12. Known limitations

- **0.4/0.5 only.** 0.6 and 0.7 are deliberately absent. There are no analog
  trigger/squeeze fields on the wire, no FPS, no recenter field, no velocity,
  no space list and no binary packet.
- **It does not render the mod.** The relay never draws the game's frames; it
  produces tracking and consumes state/InputAPI. The optional presentation only
  re-presents a captured window as a flat composition quad.
- **No sync pixel and no SBS/AER presentation.** Those remain the mod's and
  the runtime's job.
- **Presentation is the default now.** A D3D11 session is opened and a capture
  is shown in the headset. `-tracking-only` (or `-headless`) keeps the old
  headless relay; `XR_MND_headless` is used when the runtime offers it.
- **Software recenter.** `R` offsets yaw and XZ in the relay. It is not the
  runtime's system recenter, and it does not change height.
- **`client0` prefix is included; the HMD name token is not.** The field table
  omits both. Real clients expect the prefix. The runtime's encoder does not
  send an HMD name; the official tester appends `META`.
- **`HMD_SYNC` is an integer in 0..255.** It is `%d` in the runtime encoder
  and loops at 256, matching the red sync-pixel byte. A relay that sent
  `0.000` would break `int.TryParse` clients; SixDOFinator busy-waits on that
  value.
- **Mixed precision is deliberate.** Poses `%.3f`, sticks `%.1f`, IPD `%.4f`,
  FOV `%.2f`, sync `%d`, suffix `%.3f`. A uniform `%.3f` is not the runtime's
  wire format.
- **V0.5 suffix before flags.** The runtime's `XrInput` appends `getFlags()`
  after `XrVersion05.encode()`, so the 9 suffix values come before the
  immersive/SBS token. The brief's "append to the complete V0.4 packet" wording
  would put them after; the relay follows the runtime. `-flags-before-suffix`
  reproduces the brief's order for a parser that needs it.
- **FOV is degrees.** A client that expects tangents will mis-project.
- **No `Z:/tmp/xr` handshake.** There is no version file, no `system` file and
  no `vr`/`sbs` flag file. This is a relay, not a container runtime.
- **`MODE_VR = 0` does not stop the relay.** The real runtime would stop
  sending. The relay keeps sending so a developer can keep watching tracking.
- **Haptics are on by default.** The two floats are milliseconds, matching the
  actual 72-90 Hz frame clock.
- **InputAPI forwarding is opt-in, US-layout, focused-window only**, and a
  `K` or `M` message blocks the frame loop for 50 ms while it holds the keys.
  This matches the runtime's own behaviour but can cost a frame or two. If the
  relay console has focus, forwarded keys can reach the console and trigger
  `Q`/`R`/`S`; use `-no-hotkeys` or keep the game focused.
- **Reconnect behaviour depends on the runtime event.** `LOSS_PENDING` is
  recreated in place. `EXITING` and instance loss end the relay cleanly, as the
  lifecycle rules require; restart it after a full runtime restart.
- **One receive-port owner.** A second instance must use different
  `-port-in`/`-port-input` values; `SO_REUSEADDR` is not set.
- **`-no-xr` is a diagnostic.** It skips the VDXR check and sends no tracking;
  use it to exercise 7278/7728 and `-forward-input`, not to test a mod's
  tracking path.
- **An idle headset pauses the frame loop.** With the display asleep or the
  stream paused, VDXR holds `xrWaitFrame` for a minute or more and keeps
  busy-waiting, so the log goes quiet and the process uses a core. It resumes
  on its own when the headset wakes, and the relay logs how long it held.
- **Virtual Desktop only.** The relay rejects any runtime whose name does not
  contain `VirtualDesktopXR` or `VDXR`.

---

## 13. Troubleshooting

| Symptom | Cause / fix |
|---|---|
| `OpenXR runtime: "SteamVR"` then exit | Streamer Options > OpenXR Runtime is not VDXR. Set it, restart the stream. |
| `xrGetSystem failed: XR_ERROR_FORM_FACTOR_UNAVAILABLE` | No headset connected or asleep, or VDXR is not the active runtime. Wake the headset and reconnect. |
| `VDXR detected: NO` | Another runtime is active. The relay will not fall back. |
| `XSERVER_INPUT ... FAILED` | Port 7728 is already bound, often by `XrAPIUDPTester` or another relay. Close it or change `-port-input`. |
| `HMD_STATE ... FAILED` | Another process owns 7278. The mod may not send state at all; this port is optional, but two listeners are not. |
| Tracking moves but buttons do not | The session may not be focused, or the runtime is not supplying the Oculus Touch profile. Check the verbose extension/binding logs. |
| Hands are mirrored | Try `-flipX`, `-flipY` or `-flipZ` in isolation, then fix the mod's convention. Do not leave the flags on. |
| The headset goes black in D3D11 mode | The dummy swapchain is being composited. Use a runtime with `XR_MND_headless`; the relay prefers it automatically. |
| `M,1` shows `L=0` | You are in `-strict-parse`, which matches `Boolean.parseBoolean`. Drop the flag for tolerant parsing. |
| `K,50,38` does nothing on the PC | `-forward-input` is off by default. Add it, and keep the target window focused. |
| `HMD_SYNC` parse or hang in a mod | The relay sends an integer, matching the runtime. If a mod still hangs, check it is reading 7872 and not a stale `0.000` packet from another tool. |
| Relay CPU is high | **VDXR busy-waits inside `xrWaitFrame` until its next display tick**, so one core is normal while a session is live - `-verbose` prints `loop us/frame` and `main thread cpu` to confirm where it goes. `-low-cpu` sleeps most of that wait away (tracking-only drops to ~20% of a core at the same rate); the presentation path remains busy inside VDXR's own compositor. Also check `-verbose` is off, and do not run two relays against the same 7872. |
| Tracking stops for a minute, the log goes silent, then `runtime held xrWaitFrame for N s` | The headset display went idle/asleep and Virtual Desktop paused the stream. VDXR then blocks inside `xrWaitFrame` - while still busy-waiting - until frames resume. Not a crash: wake the headset, or start another session, and the relay continues. |
| The headset shows a launcher or updater instead of the game | A named `-game-window` is only attached **after the mod sends its first packet**, so a launcher sharing the title is ignored. If it is still wrong, the mod is not sending on 7278/7728 - check `-verbose` and the mod's own log. |

---

## 14. Files

```
tools/VD2XrAPI05/
  VD2XrAPI05.sln
  VD2XrAPI05.vcxproj
  VD2XrAPI05.vcxproj.filters
  fetch_openxr.ps1          pinned OpenXR 1.1.65 loader/headers
  build.ps1                 x64 Release build
  run.cmd                   start in its own console window, with -log
  README.md
  assets/
    icon.ico                PC-on-wheels icon, embedded in the exe
    make_icon.ps1           redraws icon.ico (no image tools needed)
  src/
    main.cpp                OpenXR, frame loop, 7278/7728, presentation, console
    xrapi.h / xrapi.cpp     XrVersion04 base + XrVersion05 derived, encode
    udp.h / udp.cpp         non-blocking Winsock helpers
    input_forward.h/.cpp    optional InputAPI -> SendInput mapping
    capture.h / capture.cpp Windows Graphics Capture, window enumeration
  test/
    sniff_xrapi.ps1         print token count and HMD position from 7872
    send_inputapi.ps1       send the K/M quirk cases to 7728
    send_state.ps1          send haptics/modes/FOV to 7278
  Release/                  ready-to-ship build: VD2XrAPI05.exe,
                            openxr_loader.dll, run.cmd and a plain-text
                            README for the user (tracked on purpose)
  external/openxr/          generated by fetch_openxr.ps1, gitignored
```

---

## 15. Provenance

Protocol facts were taken from:

1. `XrVersion01.java` through `XrVersion05.java` (cmod_bionic) â€” the actual
   encode chain, including `%.3f`/`%.1f`/`%.4f`/`%.2f`/`%d` and `getFlags()`.
2. `XrInput.java` â€” `encode(...) + getFlags()`, which proves the 0.5 suffix
   comes **before** the flag token.
3. `xrapi05.html` â€” field names only, not packet order.
4. `XrActivity.java` â€” lifecycle only.
5. `XrAPIUDPTester` â€” parsing style, opposite direction.
6. `SixDOFinator` (`ReadPosData.cs`) â€” `int.TryParse` on `HMD_SYNC`, the
   evidence that the sync token must be an integer.
7. `Shogo-VR-WXR`, `HaloCEWXR` and `xops-bak` â€” real 0.4 parsers used to check
   prefix tolerance and button-string handling.

`xrapi.html` is V0.6 and was deliberately not used. The X11 keycode table was
reconciled against WinlatorXR's `XKeycode.java`; the `SendKeys`-style names and
the `K,50,38` / `M` examples come from `XKeycode.cs` and the InputAPI notes in
`Docs/general_wxr/WINLATORXR_DESC.md`.

Nothing here is verified on hardware until the owner runs it with a headset.



