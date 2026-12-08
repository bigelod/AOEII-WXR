# Next steps — 2026-12-07

Ordered by what unblocks what. One change per deploy; nothing is "done"
until the owner has verified it on hardware; logs before theory.
Build: `build\build.bat` → `build\out\d3d9.dll` (prints sha256).
Deploy: `build\deploy.ps1` (freshness guard + SHA-256 match). Desktop
renderer for testing is Microsoft's (`d3d9_real_pc.dll` copied to
`d3d9_real.dll`); DXVK 1.10.3 is the device pin (T2).

## 1. The gating device run (DeepSeek's plan, still owed)

One MOD ON run per title — the self-test's QUICK mode on a headset —
to answer, in one session:

1. Does `age2_x1` survive active mode (post-C19 `WSAStartup` fix)?
2. Does the intro clear hands-off (posted messages)?
3. Which layer owns any failure — read the **last log line before
   silence** (`waiting for Direct3DCreate9` → `DllMain`/wrapper;
   after `CreateDevice` → `Present`/drawing; repeating `CreateDevice:`
   → recursion). Full decision table: DeepSeek `NEXT_STEPS.md` §1,
   still valid.
4. Does the table flash back to 2D — and if so, do the swapchain-`Present`
   counts / `composite: draw failed` lines name the bypass?

Before deploying, narrow what can be narrowed on PC with the relay —
**release build (owner, 2026-12-07):**
`D:\Daven Bigelow\Documents\GitHub\VD2XrAPI05\Release\VD2XrAPI05.exe`
(its own repo; see T8). Run it via its `run.cmd -log`, not the in-repo
`tools/VD2XrAPI05_PreAlpha` snapshot, which is older: real poses/buttons via
VDXR, `-selftest` for the wire. Relay cannot answer comfort, sync-pixel
or device frame-time — leave those for the headset (`DEVELOPMENT_ADVICE`
§5). Do not run relay and UDP Tester together (both want 7872).

## 2. Close Checkpoint 6 — or learn why it won't close

Owner judgement on device: table still when head still, no swim on quick
turns, lean right way/right amount, horizon level, readable. If the 2D
flash reproduces, its instrumented log lines are the diagnosis — fix
that before tuning table geometry. If it doesn't, Checkpoint 6 closes
and Milestone 6 (the FutureGames gate) is met.

## 3. Then, in build order (owner-specified; see DIVERGENCES T6)

1. **Table transform + in-game menu** — saved default owned by the
   launcher, live adjust + reset/save in VR. Eye height already 1.50.
   Needs a free button decision from the owner (Y/B = radials, left menu
   currently ESC/main-menu, grip/trigger taken — both-sticks is the
   recorded VR-menu chord in DECISIONS).
2. **Trigger/grip semantics** — trigger: selected→right-click,
   UI→left, none→left; grip priority rules (radial-open > moving panel >
   deselect) from WORKLOG 2026-11-29/12-01. Code today: grip = right-click.
3. **Surface-aware hit testing** — HUD bands/panels/billboards/table,
   nearest hit wins; this is also the prerequisite for stopping the
   continuous cursor warp in menus.
4. **Radials on Y (left) / B (right)** — laser or stick selection into
   one "chosen sector"; grip closes, does not move table; paged build
   menus per DECISIONS. Double-click (A/X modifiers) gap is a device
   tuning value, not a guess.
5. **Hands** — gauntlet (active) / ghost box (idle), edge-proximity
   grab only, two-handed yaw+scale by deltas, dominant-hand rules as
   recorded. Note the 180° hand-roll is visual-only (ray unaffected).
6. **HUD panels** — sub-rectangle quads, free 6DOF, mod-side persistence,
   reset-to-defaults in-game only. Cheap in content; do after 3.
7. **S2 blit census** — one logged hour of gameplay; gates billboards.
   Expected: Route C dead → Routes A/B (game-state / sprite-draw hook).

## 4. Owner decisions outstanding

Carried from DeepSeek's `QUESTIONS_FOR_OWNER.md` / `DECISIONS.md` —
confirm before building the item that needs them, not before:

- What opens the in-game table/VR menu (chord vs radial sector)?
- Deselect: grip-release-without-movement vs radial sector?
- Container presentation: accept 1280×1024-in-1400×1400, or fund the
  own-window canvas experiment (probe exists, result pending)?
- EULA auto-accept implementation (specified yes; mind the
  process-id→Decline trap) — and whether modal dialogs generally
  should auto-dismiss.
- Root `CLAUDE.md` stack pin vs measured Dd7to9 device reality (T2) —
  amend, or leave as desktop-pin statement?

## 5. Discipline that has already paid for itself

- Screenshots cannot see this game (`CopyFromScreen`/`PrintWindow` show
  black for game content; our own clears/crosshair *do* show). Owner's
  eyes + log are the instruments. A capture proving our pixels is not
  evidence about the game's.
- Launch helpers via WMI/`explorer.exe`/`run.cmd`, never `Start-Process`
  from a tool shell — the child is reaped with the shell and reads as
  "the game quits itself".
- A handler must never depend on the thing it exists to unblock
  (EULA-on-`Present`, skip-on-`Present` — each cost a night).
- Measure who listens before sending input (T3): the intro was fixed by
  logging `GetKeyboardState` calls = 0 and the `AVIWnd32` window, not by
  trying another key.
- Markers live beside the *exe*, settings beside the DLL's module dir
  logic — check `ModuleDir` before concluding a flag "does nothing".
- Peer ports first: `WXRKeyboard`, `HaloCEWXR`, runtime Java source,
  `VD2XRAPI05.md` pitfalls. Several AoE2 answers were already written
  down in a sibling project.
