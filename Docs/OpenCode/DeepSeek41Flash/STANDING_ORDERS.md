# Standing instructions for these notes

Given by the owner on **2026-11-20**, narrowed/extended by later owner
instructions, and restated **2026-12-17**.

## 1. Which folders are live and which are archival

- **Live/current:** this folder, `Docs/OpenCode/DeepSeek41Flash/`, and the
  shared `Docs/general_wxr/`.
- **Archival only, never edit, not kept current:**
  `Docs/MetaAI/`, `Docs/ClaudeCode/`, `Docs/OpenCode/TinselAlpha/`, and — for
  the historical entries only — the pre-2026-12-03 parts of this folder.
  They are read for reasoning and for defects already paid for. If one is
  wrong, the correction goes in the current pages here.

TinselAlpha joined the archival set on **2026-12-17** (owner instruction: my
notes are the live ones to update; other OpenCode sub-folders are archival).

## 2. Authority order

1. **The owner's current instruction in the conversation.**
2. **`Docs/general_wxr/`** — shared across the owner's ports, live. It outranks
   frozen docs and this folder's older notes. Re-read it when it changes.
3. **The code in `src/` / `tools/`, the built DLLs and the logs** — a built
   artefact beats any doc for what is actually deployed. Measure hashes and
   build stamps.
4. **Archival folders** — history, evidence, not current state.

If something in `general_wxr` is wrong, it is a shared-framework fix: say so
and fix the file, noting where it came from. One correction was made on
2026-12-17: `DEVELOPMENT_ADVICE.MD`'s symptom table said “check the mod sends
milliseconds on 7278”; `XRAPI_V0_4_DESC.md` §4 already establishes haptics are
an **amplitude/level, not a duration**, so the line was corrected to point at
that.

## 3. Targets and stack facts (as of 2026-12-17)

- **Expansion first, base game now unparked on the test copy.** `age2_x1.exe`
  (The Conquerors 1.0c) remains the primary VR target and the Quest-tested
  one. `empires2.exe` (Age of Kings) was unparked on 2026-12-07/08: the
  Nov 29 startup failure was specific to that old install/config; on the PC
  test copy it runs with the mod and passed the desktop parity checks (self
  test, menu posted pointer, skirmish reach, census). **Device (Quest) test
  of `empires2` is still owed.**
- **Not HD, not DE, not UserPatch. 32-bit, Win32, Release, in-process.**
- **Monocular VR only:** `MODE_VR = 1`, `MODE_3D = 0` in game. No SBS, no
  AER. Never treat stereo as a target.
- **XrApi 0.5** (file `version` = `0.5`), human-readable ASCII, InputAPI
  listener on 7728.
- **Desktop test stack** is the root `CLAUDE.md` pin: cnc-ddraw 7.1.0.0 with
  `renderer=direct3d9`, `nonexclusive=true`, our `d3d9.dll` →
  `d3d9_real.dll`. On the 2026 desktop copy `d3d9_real.dll` is Microsoft's
  `d3d9_real_pc.dll`; **DXVK 1.10.3** on that desktop fails swap-chain
  recreation for reasons unrelated to the mod, so do not diagnose the mod
  from that failure.
- **Device reality (measured 2026-11-30, T2):** Dd7to9 / DxWrapper 1.7,
  exclusive fullscreen (`windowed=0`), container display **1280×1024** since
  2026-12-08 (was 1400×1400), game's max stock mode 1280×1024. The root
  `CLAUDE.md` cnc-ddraw pin describes the desktop-proven stack, not the
  device; the log line (`CreateDevice: … windowed=`, `ddraw:`, `xr: system=`)
  beats any doc for what the device is doing. Amending root `CLAUDE.md` is the
  owner's call and has not been done.
- **Device pin:** DXVK 1.10.3 32-bit as `d3d9_real.dll` [owner].
- **PC relay:** canonical release is in its own repo,
  `D:\Daven Bigelow\Documents\GitHub\VD2XrAPI05\Release\VD2XrAPI05.exe`
  (2026-12-05, sha256 `B9EBEA61…CEC11C1`). The in-repo
  `tools/VD2XrAPI05_PreAlpha/` is a stale 2026-12-02 snapshot
  (`463999D0…592419`) — reference only. Never delete the owner's
  `VD2XrAPI05.layout`, and fix relay bugs in the external repo.
- **Future games** (SWGB, Tiberian Sun, RA2, StarCraft BW) are gated on AoE2
  Milestone 6. SWGB is the same Genie engine and its test exes have the same
  draw-string/xref patterns; addresses must be re-derived per binary when it
  starts. No DRM work, on any title.

## 4. Hard rules for changes

- **One change per deploy.** Nothing is “done” until the owner has verified
  it on hardware.
- **Instrument before theorising.** On a standalone headset there is no
  debugger; add the log line and read it. A log line beats a screenshot.
- **Keep diagnostics behind one verbose flag, off by default**, including
  file dumps.
- **Embed `__DATE__ __TIME__`**, log it on line 1, and refuse to deploy a
  binary older than the newest source (`build\deploy.ps1` freshness guard +
  SHA-256 match).
- **Expose tester-changeable settings in an in-game menu, not an INI** —
  editing files on a headset is painful. A saved config on the test device
  overrides a changed default; say so when handing over a build.
- **Measure offsets in the frame you will use them in.** If a tuned value only
  works where it was found, the frame is wrong.
- **Prefer the engine's own code paths over new ones**; keep the game's own
  2D rendering untouched and add a presentation layer in front of it.
- **No game assets, no game binary, no game install path** in this repository.
- **No DRM work, no authentication bypass, no online path**, on any title.
- **Never ship the relay in place of a device test.** The relay cannot answer
  comfort, frame time on device, or the sync pixel (it reads `(5,5)` only to
  pick the AER eye; it never draws or echoes one).
- **The sync pixel is never synthesized.** It echoes real `HMD_SYNC` ids; it
  reads 0 until packets flow. Do not invent ids to make tests pass.
- **Screenshots cannot see AoE2** (`CopyFromScreen`/`PrintWindow` show black
  for game content; our own clears/crosshair do show). The owner's eyes and
  the log are the instruments.
- **Launch helpers via WMI/`explorer.exe`/`run.cmd`, never `Start-Process`
  from a tool shell** if the process must outlive the shell; a relay started
  from the agent's shell dies with it. (Self-test scripts that wait use
  `Start-Process -Wait` deliberately.)
- **Clear transient test markers at startup; never delete settings.** The
  list is `tools/clear_markers.h` (shared by launcher and self-test).
- **Peer ports first:** `WXRKeyboard`, `XeRxKEYs`, HaloCEWXR, Shogo,
  `VD2XRAPI05.md`. Several answers are already written in a sibling project.

## 5. Where current truth lives

| Question | Answer |
|---|---|
| What is true today? | `STATE_OF_PLAY.md` (refreshed 2026-12-17) |
| What do I do next? | `NEXT_STEPS.md` |
| What did the owner decide? | `DECISIONS.md` |
| What changed, and when? | `WORKLOG.md` |
| Which doc disagrees with which? | `STATE_OF_PLAY.md` §7, `CORRECTIONS.md` |
| What are the open owner questions? | `QUESTIONS_FOR_OWNER.md` |
| What is the goal and why mono? | `Docs/ClaudeCode/PROJECT_OVERVIEW.md` (frozen) |
