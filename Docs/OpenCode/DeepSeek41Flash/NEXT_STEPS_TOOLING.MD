# NEXT_STEPS_TOOLING — VD2XrAPI05

State of the PC-side relay tool as of 2026-12-01, after a long live-tuning
session with the owner in the headset. This is the handover document: what the
tool does now, the rules it enforces, what is still broken, and the order to
finish it in.

Tool: `tools/VD2XrAPI05` (`VD2XrAPI05.exe`, x64 Release, VS2022).
Purpose: read Virtual Desktop's **VDXR** OpenXR session on the PC and emit
XrAPI **0.4 / 0.5** UDP to `127.0.0.1:7872`, plus an optional in-headset
presentation of the desktop, a window, and a VS Code/OpenCode panel.

Hard scope, unchanged: 0.4 and 0.5 only, no 0.6/0.7, no sync pixel, no
stereo/SBS, no Android, no DRM work.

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
  `(-0.414, -0.204, -0.980)`, size `0.77 × 0.43`.
- **VS Code panel**: WGC capture, 1.5× supersampled swapchain
  (`-panel-ss`), default pose `(-1.553, 2.146, -3.578)`, size `6.55 × 3.58`.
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

- **Cursor**: 32×32 arrow with a thin black outline, drawn on the surface with
  a 3 mm offset toward the eye; while dragging it sits exactly on the grab
  point so it matches the sphere.
- **Grab spheres**: shaded spheres at the contact points; two of them in a
  two-hand grab, scaled with the panel.
- **Debug picture frame**: four bars forming a rectangle whose width spans the
  hands, drawn only during a two-hand grab (layer-limit safe; a 12-edge
  wireframe exceeded VDXR's budget with `XR_ERROR_LAYER_LIMIT_EXCEEDED`).
- **Lasers**: hidden for a hand that is gripping, and **both hidden** while both
  grips are held.

---

## 2. Input rules (the part that took the longest)

1. **Pointer hand** — the mouse follows the hand whose laser is on a surface:
   the *dominant* hand if its laser hits, otherwise the other hand. There is no
   "dominant hand must be pointing or nothing happens".
2. **Either trigger clicks** at the pointing hand's laser position, and that
   hand becomes dominant. Dominance is only ever changed by a click, never by a
   grip.
3. **Priority, not distance** — for each hand: menu → VS Code → desktop. The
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
- The panel takes **deltas only** — translate by the midpoint delta, rotate by
  the frame delta (or follow the frame), scale only when the hands separate
  along the line they started on (5 % dead zone; a depth split > 6 cm
  suppresses zoom so a forward/back hand pair is yaw, not zoom).
- The basis forces **up = world up**; a degenerate frame (hand line parallel to
  forward) holds the previous orientation instead of snapping; rotation dead
  zone 0.5°.
- `Hand rotation fix` (menu) applies a 180° roll to the **next** two-hand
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
| **Esc / X freeze** | Still reproducible. A watchdog thread logs `watchdog: no frame progress for N s …` when the loop stalls; one timed reproduction is needed to tell a blocked `xrWaitFrame` from a compositor stall. |
| **`state=SYNCHRONIZED`** | Seen after focus changes; the runtime stops treating the session as foreground and the image looks frozen while tracking continues. Not ours to fix, but it must be named in the docs. |
| **Desktop clicks / drag** | The stuck global click owner was the blocker (`owner busy (surface 2 button 2)`) and has been removed; clicks now come from the pointing hand and either trigger. **Not yet retested.** |
| **VR toggle** | `g_forceFlat` used to disable face-lock permanently after picking "Whole Desktop"; removed, so VR mode should face-lock again. **Not yet retested.** |
| **Dead code** | `pressHand`, `projectOnto`, `startLocalMid`, `screenHeadlocked`, `startGripOrientation` usage, and any leftovers from the removed click owner. |
| **Debug frame toggle** | The picture frame is always drawn during a two-hand grab; it should get a menu item before shipping. |
| **Docs** | `README.md` is close; `Docs/general_wxr/VD2XRAPI05.md` still describes the old MODE_VR-driven presentation and needs the menu, presets, cursor, frame and input rules. |

---

## 5. Next steps, in order

1. **Confirm the current build** (`bin\x64\Release\VD2XrAPI05.exe`, green build,
   not yet retested):
   - desktop click and click-drag with either trigger while pointing with
     either hand;
   - dark menu, list selection, Close menu button, Apply gating and the
     revert-on-close behaviour;
   - VR toggle actually face-locking now that `g_forceFlat` is gone.
2. **Catch the Esc freeze**: reproduce once, note the time, read
   `%TEMP%\vd2_*.log` for `watchdog:` and `menu: Escape pressed`.
3. **Housekeeping**:
   - rewrite `Docs/general_wxr/VD2XRAPI05.md` and finish `README.md`;
   - delete dead code;
   - add a debug-frame menu toggle;
   - run `-selftest`;
   - soak 10–15 min with the menu opened/closed and two VR toggles, watching
     memory, pps and the watchdog;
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
- Live layout logging: `panel: pos=(…) size=(…) quat=(…)` and
  `desktop: …` whenever a surface moves, rate-limited to 400 ms.
- Click diagnostics: `click: desktop button N`,
  `click: trigger seen but not routed (… mask=… L=… R=…)`,
  `click: ignored, owner busy (surface …)`.
- `watchdog: no frame progress for N s …` when the loop stalls.
- `-verbose` adds per-stage `loop us/frame` timings and main-thread CPU.
