# Tooling — the PC relay (`VD2XrAPI05`)

**Updated 2026-12-17.** The relay moved out of this repo into its own project;
the canonical release is always:

```
D:\Daven Bigelow\Documents\GitHub\VD2XrAPI05\Release\VD2XrAPI05.exe
```

Verified 2026-12-17: 621,568 bytes, 2026-12-05 14:40, sha256
`B9EBEA61101BED2BFD37B7ECBA06F1761831827E1A69AA3C755F305C4CEC11C1`, beside
`openxr_loader.dll`, `run.cmd`, `README.txt`, `VD2XrAPI05-AlphaV0.5.zip`, and
the owner's `VD2XrAPI05.layout` (do not delete the layout). External repo HEAD
`a61b229` at intake.

The in-repo `tools\VD2XrAPI05_PreAlpha\` is a **stale 2026-12-02 snapshot**
(`463999D0…592419`, 606,720 bytes) kept for reference only. Fix relay bugs in
the external repo, not here. Older notes in this repo saying
`tools/VD2XrAPI05` mean that folder after the 2026-12-05 rename (`67ebe28`).

## Using it (the default PC test loop — `DEVELOPMENT_ADVICE.MD`)

- Requirements: Virtual Desktop + **VDXR** runtime active (it refuses SteamVR /
  Oculus runtime by name). No headset? `-no-xr` still runs the receive ports
  for InputAPI paths.
- Start with `run.cmd -log` (own console, share-read log); add `-game-window
  "<title>"` to capture the mod's window as the headset image (required for
  embedded AER/SBS and proper capture behaviour), `-picker` for a prompt;
  `-low-cpu` if tracking loop spins a core; `-selftest` for wire encoder test.
- `-forward-input` maps InputAPI `K,`/`M,` to `SendInput` on PC; can type into
  whatever has focus — use `-no-hotkeys` if console focused.
- Do **not** run the relay and XrAPI UDP Tester simultaneously — both want
  port 7872.
- Read the relay log, not the screenshot, for facts: `N pps`, `hmd=`,
  `state=FOCUSED`, `last=…`, `buttons:`, `cursor:`/`route`, `MODE_VR`/`MODE_3D`
  logged. A live VDXR session costs a core and it is not your loop; an idle
  headset (display asleep/paused stream) holds `xrWaitFrame` and looks like a
  hang.
- Relay **cannot** answer: device comfort, device frame time, the sync pixel
  (it does not draw/echo one; reads `(5,5)` only to pick the AER eye), or
  container/translation-layer cost. Stereo/SBS presentation in the relay needs
  `-game-window` capture; desktop capture stays mono.

Full current reference: `Docs/general_wxr/VD2XRAPI05.md` (flag matrix, log
contract, pitfalls) and `Docs/general_wxr/DEVELOPMENT_ADVICE.MD` (why/how).
The historical 2026-11-20 → 2026-12-02 relay notes are in this file's git
history and in TinselAlpha WORKLOG's 2026-12-07 reusable-code survey.

## Unattended synthetic PC test helper (2026-12-17)

`tools\pc_test\` now automates PC checks that do not need the headset/relay:
`xr_synth.cs` (synthetic XrApi 0.5 stream + 7278/7728 capture),
`pc_test.ps1` (pointer and menu scenarios), `run_pc_matrix.ps1` (both titles +
transform), `README.md`. It refuses to run while `VD2XrAPI05` is active (both
bind 7872/7278/7728), runs the external relay `-selftest` as a preflight, and
restores markers/table/display. Current baseline `d3d9.dll` `0ACF0102…`:
pointer 62/62 both titles, menu 11/11 both, transform 63/63, all clean.
See `STATE_OF_PLAY.md` §3/§5 and `NEXT_STEPS.md` §1.

## What the 2026-12-07/08 pass added to my knowledge of the relay

- **Canonical repo move / release:** the relay is now an independent repo
  (`VD2XrAPI05`, HEAD `a61b229` at intake, `src/main.cpp` 8,098 lines vs the
  in-repo snapshot's 7,503); release build always in its `Release\` folder
  (hash in `STATE_OF_PLAY.md` §0). In-repo `tools\VD2XrAPI05_PreAlpha` is
  reference-only; bugs are fixed in the external repo.
- **Presentation layer grew up:** Windows Graphics Capture (not Desktop
  Duplication, because Virtual Desktop already duplicates the desktop);
  captured desktop/editor/game-window quads; `-game-window TITLE` is required
  for the mod's window to be the capture, and only then do immersive AER/SBS
  (`MODE_3D` 1/2, Force Monocular VR) engage; desktop/monitor capture silently
  stays mono (visible coding panel is the tell). Layout presets live in
  `VD2XrAPI05.layout` next to the exe, saved absolutely; reset/save controls
  enabled only when something would change. `-no-display`/`-tracking-only`
  only on explicit request; `-low-cpu` sleeps away `xrWaitFrame` busy-wait.
  The relay reads sync `(5,5)` only to choose the AER eye — it never draws,
  echoes, projects or reprojects a sync pixel, and cannot answer comfort,
  device frame time or sync validation.
- **Input rules in the relay** (now documented in `VD2XRAPI05.md`): sticky
  dominance (cursor owner changes only on explicit action, never mid-drag);
  grip gates that hand's other PC input; armed press 1.5 cm / release-at-press
  / 700 ms double-click synthesis; menu priority beats distance, one surface
  per hand, no click-through; immersive game plane is display-only, coding
  panel still grabbable; menu exists in flat mode only; menu clicks bypass OS
  mouse (`ChildWindowFromPointEx`/`BM_CLICK`); `-forward-input` maps InputAPI
  `K`/`M` to `SendInput` on PC (can type into focused console).
- **Reusable code surveyed in external `src/main.cpp`** (adapt, do not
  transplant whole): two-hand manipulation maths (`QuatFromHands` ~L594,
  grab logic ~L4264–4390; midpoint-delta translation, start-line scale gate
  alignment >0.9 + 5% dead zone, clamp 0.25–4.0, ~0.5° rotation dead zone,
  degenerate-frame hold) — **extract yaw only for AoE2, no tilt**; armed
  press/click-drag/double-click (~L3793–4221) — already copied into
  `src/input/pointer.cpp` 2026-12-07; sticky-dominance pattern ~L3868–3963;
  `SaveLayout/LoadLayout` ~L3128–3218; hand-flip-Z ~L5617–5626 (relay applies
  it to outgoing poses; `-no-hand-flip-z` turns it off — do not double-apply
  in relay sessions); `Recenter` ~L691 / `ApplyRecenter` ~L5611 (share-only
  origin; model for AoE2's future recentre binding); `IntersectPanel` ~L619
  (generic ray-vs-quad for HUD panels/radials).
- **Not transferable:** OpenXR session, WGC capture, composition layers,
  Win32 menu/tray, shaders, `xrapi.cpp` encoder (test-sender material). The
  relay has **no in-headset text renderer** — its menu is a captured Win32
  window — so AoE2's slice-B VR menu text (GDI→texture bitmap font is the
  obvious route) is new work.
- **Known pitfalls carried from `VD2XRAPI05.md` §5:** shell-launched relay
  dies with the shell; 0.75 in quad below near plane renders black; nearer
  composition layer does not occlude a farther one (layer order matters;
  VDXR rejected 12 layers with `XR_ERROR_LAYER_LIMIT_EXCEEDED`); hand poses
  arrive rolled 180° on local Z and the relay flips by default; controllers
  drop while head tracks; two mod instances flip-flop `MODE_3D`; Esc/caption-X
  freeze remains unreproduced (prefer Close menu); DPI awareness required;
  `nullptr` is a valid window handle trap; idle headset holds `xrWaitFrame`
  and burns a core.
