# NEXT_STEPS_TOOLING â€” VD2XrAPI05

State of the PC-side relay tool as of 2026-12-01, after a long live-tuning
session with the owner in the headset, with the 2026-12-02 agent pass in
section 0. This is the handover document: what the tool does now, the rules it
enforces, what is still broken, and the order to finish it in.

Tool: `tools/VD2XrAPI05` (`VD2XrAPI05.exe`, x64 Release, VS2022).
Purpose: read Virtual Desktop's **VDXR** OpenXR session on the PC and emit
XrAPI **0.4 / 0.5** UDP to `127.0.0.1:7872`, plus an optional in-headset
presentation of the desktop, a window, and a VS Code/OpenCode panel.

Hard scope, unchanged: 0.4 and 0.5 only, no 0.6/0.7, no sync pixel, no
stereo/SBS, no Android, no DRM work.

## 0. Update 2026-12-02 (agent, no headset)

Done in this pass; build green with 0 warnings, `-selftest` PASS:

- **Dead code removed**: `g_forceFlat` (set, never read - the leftover of the
  `Whole Desktop` freeze), `g_trayWindows`, `g_menuExit`, the `screenHeadlocked`
  and `panelHeadlocked` config fields, `startLocalMid`, the unused `pressHand`
  and `projectOnto` lambdas, the duplicated hover-cursor block, `SendMouseButton`,
  `ComposePose`/`InvertPose`/`ToAnchor`/`FromAnchor`, and `surfaceId` - the last
  leftover of the removed click owner (`-W4` had been warning about it).
- **Grab debug frame** is now a menu item, staged like everything else and on by
  default, and it is **one translucent quad** with a cyan border instead of four
  edge quads. The layer budget drove it: the four-bar version could push a frame
  to 13 layers and VDXR rejected 12 with `XR_ERROR_LAYER_LIMIT_EXCEEDED`, so a
  failure dropped the whole frame. It turns itself to face the eye, because a
  hand frame's +Z points away from the owner.
- **Docs**: `README.md` menu/preset/sprite sections brought up to date;
  `Docs/general_wxr/VD2XRAPI05.md` rewritten for owner-chosen modes, the input
  rules, layout presets, and the layer/`SYNCHRONIZED`/close-freeze pitfalls.
- **Menu layout verified by screenshot** with `-no-xr` plus `WM_HOTKEY` id 2
  posted to the process's first thread. The new checkbox fits, nothing overlaps,
  and Apply stays hidden until something is dirty.

Still needs the owner in the headset: everything in section 5 item 1, the Esc/X
freeze, and a 10-15 minute soak.

## 0b. Second pass, later on 2026-12-02

The pointer was rebuilt around what is actually rendered:

- **The cursor is no longer a composition quad.** It is composited into the
  captured panel image on the PC at the real Windows mouse position
  (`DrawCursorIntoLayer`), so it cannot drift against the image and always marks
  the click point. One cursor per frame, on the surface that owns the pointer.
  The panel capture no longer bakes the Windows cursor in (`captureCursor=false`).
- **Panels carry a 2 px white outline** baked into their images (`-no-outlines`),
  so their true size is visible.
- **Markers and lasers are coloured per hand** - red left, blue right - via a
  two-row texture selected with `subImage.imageRect` (no extra layers).
- **The built-in rig is now two 1.60 x 0.90 m panels at 2.2 m**, desktop below,
  VS Code above, 0.1 m gap. The owner's saved layout overrides it.
- **Dominance is sticky**: the dominant hand owns the cursor and only gives it up
  on trigger/A/B/X/Y/scroll, never on a laser crossing an edge, never mid-drag.
- **A grip gates that hand**: its trigger, buttons and stick reach nothing while
  it is held.
- **Chords**: L+R trigger + L+R stick click opens/closes the menu in flat mode;
  the VR chord is unchanged; both latch until release.
- **Routing keeps priority but only among visible surfaces** (1 mm occlusion
  epsilon), because a 6.55 m panel behind the desktop was swallowing clicks that
  visibly landed on the desktop.

Bugs found and fixed on the way, all of which are now pitfalls in
`Docs/general_wxr/VD2XRAPI05.md`: the process was not DPI-aware (clicks landed at
80% of the intended point); `window == g_menuHwnd` is true for the desktop when
the menu does not exist yet, which silently dropped every desktop click; and a
stale `twoHand`/`dragging` mask could own both hands for ever, starving the
desktop. Also fixed: `SendInput` was called before the cursor moved, so a click
landed wherever the hover pointer had left it.

Diagnostics added: `route left/right: menu=â€¦ panel=â€¦ plane=â€¦ -> â€¦` once a second,
`hover: <hand> laser entered the <surface> (count N)`, `-dump-frame PATH`,
`cursor:` and `press â€¦:` lines under `-verbose`, and a `clickdbg` line naming
exactly why a press did not dispatch.

Known, not fixed: `DestroySessionResources()` destroys the main, panel, marker,
laser and grab-frame swapchains but not the menu, cursor or grab-dot ones. Those
are destroyed at the next `CreateLayerSwapchain`, which can run after the
session is gone, so the destroy can fail on a stale handle. Harmless so far;
tighten it when the session-recreation path is next touched.

---

## 1. What the tool does today

### 1.1 Tracking relay

- `XrVersion04` = 29 values + 19 button chars + `Immersive SBS`; `XrVersion05`
  adds the 9-float suffix **before** the flags. Mixed precision exactly as the
  runtime: poses `%.3f`, sticks `%.1f`, IPD `%.4f`, FOV `%.2f`, `HMD_SYNC`
  integer `%d` wrapping 0..255. `client0` prefix included.
- `-selftest` still passes: 0.4 = 32 tokens, 0.5 = 41, order/precision/parser
  checks green.
- Receives `7278` (HMD_STATE: haptics, MODE_VR, MODE_3D, FOV) and `7728`
  (InputAPI `K,`/`M,`), with optional `-forward-input`, `-haptics`,
  `-strict-parse`, `-extra-ports`.
- Control command: `FORCE_VDWXR_VR,1` / `FORCE_VDWXR_VR,0` on the input port.

### 1.2 Presentation

- **Flat plane** (default): captured monitor, default pose
  `(-0.414, -0.204, -0.980)`, size `0.77 Ã— 0.43`.
- **VS Code panel**: WGC capture, 1.5Ã— supersampled swapchain
  (`-panel-ss`), default pose `(-1.553, 2.146, -3.578)`, size `6.55 Ã— 3.58`.
- **Menu panel**: our own settings window, captured with `PrintWindow`
  (WGC refuses our own process's window), default 1.4 m wide at 1.5 m.
- **Back faces**: plane, panel and menu each get a reversed twin quad with the
  same image, so they are readable from behind.
- **VR mode** (`MODE_VR` no longer drives it): face-locked quad; toggled by the
  menu, the chord, or `FORCE_VDWXR_VR`.
- **Layout presets**, stored **absolute** in `VD2XrAPI05.layout` next to the
  exe: flat (panel + plane) and VR (panel only). Leaving VR saves the VR panel
  and restores flat; entering VR restores the VR panel. Menu has
  `Reset layout` / `Save layout as default`, each enabled only when it would
  change something.

### 1.3 Sprites

- **Cursor**: 32Ã—32 arrow with a thin black outline, drawn on the surface with
  a 3 mm offset toward the eye; while dragging it sits exactly on the grab
  point so it matches the sphere.
- **Grab spheres**: shaded spheres at the contact points; two of them in a
  two-hand grab, scaled with the panel.
- **Grab debug frame**: one translucent quad, cyan border and faint fill, width
  spanning the hands, drawn only during a two-hand grab and toggleable in the
  menu. It replaced four edge quads (a 12-layer submission was rejected by VDXR
  with `XR_ERROR_LAYER_LIMIT_EXCEEDED`).
- **Lasers**: hidden for a hand that is gripping, and **both hidden** while both
  grips are held.

---

## 2. Input rules (the part that took the longest)

1. **Pointer hand** â€” the mouse follows the hand whose laser is on a surface:
   the *dominant* hand if its laser hits, otherwise the other hand. There is no
   "dominant hand must be pointing or nothing happens".
2. **Either trigger clicks** at the pointing hand's laser position, and that
   hand becomes dominant. Dominance is only ever changed by a click, never by a
   grip.
3. **Priority, not distance** â€” for each hand: menu â†’ VS Code â†’ desktop. The
   menu wins even though the plane is physically closer.
4. **One surface per hand**; no click-through to a surface behind another.
5. **No global click owner.** Per-surface, per-button held flags are enough;
   the earlier global owner could get stuck (seen in the log: `owner busy
   (surface 2 button 2)` blocking every later click) and has been removed.
6. **Grips are the only concurrent input.** An active drag or two-hand grab
   *owns* its hands: ray routing is ignored and other surfaces are masked out
   until the grip is released.
7. **Mouse simulation is flat-mode only.** In VR the panels can still be
   grabbed, scaled and turned; only the menu takes clicks.
8. **Menu clicks bypass the OS mouse**: `ChildWindowFromPointEx` + `BM_CLICK`
   for buttons, `LB_ITEMFROMPOINT` + selection for the list. Focus and
   foreground cannot block them.
9. **Menu window content is captured client-only**
   (`PW_CLIENTONLY | PW_RENDERFULLCONTENT`); capturing the title bar shifted
   every click down by the caption height.

### 2.1 Two-hand manipulation

- Starting the second grip **spawns a virtual frame**: midpoint between the
  controllers, basis from the hand line plus their average forward, span = the
  distance between them.
- The panel takes **deltas only** â€” translate by the midpoint delta, rotate by
  the frame delta (or follow the frame), scale only when the hands separate
  along the line they started on (5 % dead zone; a depth split > 6 cm
  suppresses zoom so a forward/back hand pair is yaw, not zoom).
- The basis forces **up = world up**; a degenerate frame (hand line parallel to
  forward) holds the previous orientation instead of snapping; rotation dead
  zone 0.5Â°.
- `Hand rotation fix` (menu) applies a 180Â° roll to the **next** two-hand
  rotation, not the current pose.

---

## 3. Menu window

Title: **VirtualDesktop to WinlatorXR XrAPI V0.5**. Own taskbar entry, PC-on-
wheels icon (explicit `app.rc`, resource id 1), dark title bar and owner-drawn
dark list.

Contents, top to bottom:

| Control | Behaviour |
|---|---|
| VR mode (face-locked) | pending until Apply |
| Debug logging window | pending until Apply; shows/hides the console |
| Hand rotation fix | pending until Apply; next two-hand rotation only |
| Show whole desktop / Show one window | radio pair; list appears for the second |
| Window list | taskbar programs only, `Window Name \| exe.exe`, dark with a clear selection |
| Apply | visible only while there are unsaved changes; disabled after applying |
| Reset layout | enabled only when the rig differs from the built-in default |
| Save layout as default | enabled only when the rig differs from the preset it would overwrite |
| Exit VD2XrAPI05 (bottom-left) | Yes/No confirm |
| Close menu (bottom-right) | same as the caption X; Yes/No confirm when changes are pending |

**Nothing applies until Apply.** VR mode, the debug window, the hand rotation
fix, the capture choice and the radio pair are all staged; closing without
applying discards them and the controls revert to the live values on reopen.
The caption X is not always present, so **Close menu** is the reliable way out.

The list is dark (`LBS_OWNERDRAWFIXED`, dark rows, blue selection) and the
window uses a dark title bar (`DWMWA_USE_IMMERSIVE_DARK_MODE`), because a light
list made the selected row impossible to see.

Closing without applying discards everything and reverts the controls.
Chord reminder in the window: *L + R grip and thumbstick click at the same
time* toggles VR.

Tray icon double-click and **Ctrl+Alt+N** open it (Ctrl+Alt+M is taken on this
machine; the code tries M, then N, then Ctrl+Shift+M and logs which registered).

---

## 4. Open issues

| Issue | State |
|---|---|
| **Esc / X freeze** | **Closed 2026-12-02**: the owner re-tested after the input rework and it is good; not reproducible. The watchdog stays as the tripwire if it returns. |
| **`state=SYNCHRONIZED`** | **Deprioritised** by the owner (2026-12-02). Still the runtime's behaviour after a focus change, not ours; named in the docs, nothing to fix here. |
| **Desktop clicks / drag** | **Verified 2026-12-02** against XOPS and a two-button test form: clicks and drags arrive on the desktop plane and on the VS Code panel. |
| **VR toggle** | **Verified 2026-12-02**: face-lock toggles from the menu and the chord, and the chord no longer starts a grab. |
| **Dead code** | **Done 2026-12-02**: `g_forceFlat`, `g_trayWindows`, `g_menuExit`, the two unused config fields, `startLocalMid`, `pressHand`, `projectOnto`, the duplicate hover block, `SendMouseButton`, the anchor-pose helpers and `surfaceId` are gone; the build is warning-free at `/W4`. |
| **Debug frame toggle** | **Done 2026-12-02**: menu item (on by default) and the frame is one translucent quad instead of four layers. Not yet seen in a headset. |
| **Docs** | **Done 2026-12-02**: `README.md` updated; `Docs/general_wxr/VD2XRAPI05.md` rewritten. |
| **Layer budget** | The four-bar frame could reach 13 layers; VDXR rejected 12. The frame is now one layer. The `quads.size() <= 9` gate remains. |

---

## 5. Next steps, in order

1. **Confirm the current build** (`bin\x64\Release\VD2XrAPI05.exe`, green build,
   not yet retested):
   - desktop click and click-drag with either trigger while pointing with
     either hand;
   - dark menu, list selection, Close menu button, Apply gating and the
     revert-on-close behaviour;
   - VR toggle actually face-locking now that `g_forceFlat` is gone.
2. **Esc freeze**: closed on 2026-12-02 - the owner re-tested and it is good.
   The watchdog stays as the tripwire; if it returns, read `watchdog:` and
   `menu: Escape pressed` from the log.
3. **Housekeeping** (mostly done 2026-12-02):
   - ~~rewrite `Docs/general_wxr/VD2XRAPI05.md` and finish `README.md`~~ done;
   - ~~delete dead code~~ done, `/W4` is clean;
   - ~~add a debug-frame menu toggle~~ done, as a single translucent quad;
   - ~~run `-selftest`~~ PASS (32/41 tokens, order, precision, parser);
   - soak 10â€“15 min with the menu opened/closed and two VR toggles, watching
     memory, pps and the watchdog - **not done**, needs the headset;
   - then commit (the repo also carries unrelated pre-existing modifications
     that must not be swept in).
4. **Optional polish**: menu list legibility at distance, per-surface
   face-lock toggle, saving the debug-frame preference in the layout file.

---

## 6. Files

| Path | What |
|---|---|
| `tools/VD2XrAPI05/src/main.cpp` | everything: OpenXR loop, presentation, input, menu, layout presets |
| `tools/VD2XrAPI05/src/xrapi.cpp` | 0.4/0.5 wire format, precision, sync |
| `tools/VD2XrAPI05/src/capture.*` | Windows Graphics Capture, window enumeration |
| `tools/VD2XrAPI05/src/input_forward.cpp` | InputAPI `K`/`M` to `SendInput` |
| `tools/VD2XrAPI05/app.rc` | icon resource (id 1) |
| `tools/VD2XrAPI05/assets/make_icon.ps1` | regenerates `icon.ico` (32/64/128/256) |
| `tools/VD2XrAPI05/run.cmd` | start in its own console with `-log` |
| `tools/VD2XrAPI05/test/send_state.ps1` | haptics/modes/FOV into 7278 |
| `tools/VD2XrAPI05/test/send_inputapi.ps1` | `K`/`M` quirk cases into 7728 |
| `tools/VD2XrAPI05/test/sniff_xrapi.ps1` | live packet, token count, precision |
| `Docs/general_wxr/VD2XRAPI05.md` | the general how-to (needs the rewrite above) |

Build: `powershell -ExecutionPolicy Bypass -File .\build.ps1`.
Stop the running exe first or the link fails on the locked file.
Launch: `run.cmd` (own console, `-log`), or via WMI when an agent must survive
its own shell.

---

## 7. Testing aids

- `-log PATH` writes the console log share-read, so it can be tailed while the
  relay runs; every diagnostic below lands there.
- Live layout logging: `panel: pos=(â€¦) size=(â€¦) quat=(â€¦)` and
  `desktop: â€¦` whenever a surface moves, rate-limited to 400 ms.
- Click diagnostics: `click: desktop button N`,
  `click: trigger seen but not routed (â€¦ mask=â€¦ L=â€¦ R=â€¦)`,
  `click: ignored, owner busy (surface â€¦)`.
- `watchdog: no frame progress for N s â€¦` when the loop stalls.
- `-verbose` adds per-stage `loop us/frame` timings and main-thread CPU.

### Presentation polish (later on 2026-12-02)

- **Captures are darkened** in the capture pixel shader only (pow(gamma) * scale,
  default 1.28 / 0.84): VDXR lifts midtones and greys the blacks, and only UNORM
  swapchain formats are offered. Cursor, sprites and the floor use a different
  shader, so their colours stay exact. -capture-gamma / -capture-scale tune it
  live. Measured first: the composited layer is byte-identical to a screen grab,
  so the washout is the compositor's, not the relay's.
- **A wireframe floor** replaced the head-locked skybox (which made the owner
  seasick). 10 m square, 2 m cells, 1 px vector core with a 2 px Gaussian halo,
  dark green, 1.5 m below the eye, world-locked, flat mode only: the player's
  only fixed reference in a world of face-locked quads.
- **Immersive quad** has scale (0.90-1.25) and distance (0.25-1.00 m, default
  0.40) sliders. A laser click sets a slider; the thumbstick nudges it.
- **Triggers and grips** count as pressed past 0.5 of their analog travel.
- **Haptics** are on by default and use the device's millisecond semantics.
- **Double-click** is synthesised from the same hand within 700 ms, at the exact
  pixel of the first click.

### Release, end of 2026-12-02

- **	ools/VD2XrAPI05/Release/** holds the shippable build: VD2XrAPI05.exe,
  openxr_loader.dll, un.cmd and a user-facing README.txt (what it is,
  setup, controller controls, tips, honest scope, credits). The folder is
  tracked on purpose - .gitignore has an explicit exception for it because
  binaries and Release/ are ignored everywhere else.
- **Input priority is settled and documented**: the menu always consumes a
  laser that crosses it, the VS Code panel is second, the desktop/game last;
  between panel and desktop the nearer surface wins, and a panel hidden behind
  the desktop cannot capture. The menu only exists in flat mode - opening it
  from immersive leaves immersive first, entering immersive closes it.
- **Presentation is settled**: roll-free face-locked quad, immersive scale and
  distance sliders (persisted in the layout file with the grab-frame toggle),
  darkened captures, and the wireframe reference floor.
- **Verified against XOPS-WXR 0.4** and a two-button test form for clicks,
  drags, double-clicks, dominance, haptics and MODE_VR.
