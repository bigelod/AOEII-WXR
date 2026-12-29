# Hand-over note — for the next DeepSeek V4.1 Flash session

**2026-12-29 device 12:34-12:36 + staged `6D18642D…`:** resume worked;
Conquerors **MOD ON + noxr PASSES** (table up, match reached) — the blocker is
solely the XR client's `bind()`, where MOD ON / nohooks crash (log shows
`socket() returned 280`, `bind() -> fd=280 port=7872 len=16`, no `bind()
returned`; 0xc0000005). New d3d9 `6D18642D…` adds module-base logs, splits the
post-bind log, and delays `age2_x1` XR init 3 s as a workaround test; PC matrix
0 failed. Open: click/scroll regression report (need manual-play log), new
owner table-grip request (one grip off-table translate+yaw, two-grip scale).

**2026-12-29 resume + open click report:** selftest resume across container
relaunches implemented (`selftest_resume.txt`, staged selftest `A943CCCB…`,
README `53804120…`; d3d9 `DDDAE9B0…`). **Open owner report:** trigger click
moving the map instead of selecting; need the match log before changing input
code.

**2026-12-29 device run 10:28 + staged `DDDAE9B0…`:** AoK PASS + roll +1
confirmed good by owner. Conquerors MOD ON crash pinned by crash filter to
the **XR init thread** (`tid=492`, code 0xc0000005) between `xr: WSAStartup
ok` and `xr: bind ok` (socket/sockaddr/bind). Later ladder rows (incl.
passive) stalled in DXVK `CreateDevice` — post-crash session poisoning, which
contradicted the owner's working "Launch un-modded"; selftest now skips the
ladder after a hard crash with an honest DIAGNOSIS. New staged d3d9
`DDDAE9B0963FFA81E55D91B208061739053836DCA22A8ABB07B7016ADEC9DF0D`, selftest
`F7DA935A…`; next device run's new XR logs (`socket() ->` / `returned`,
`bind() ->` / `returned`, ws2_32/wsock32 bases) name the exact faulting call.

**2026-12-29 owner answers — staged build `1B037AB3…`:** d3d9
`1B037AB32A05FC4A61B0E59030638F1782D58757138250D7EE0EB79E169E2AE1` (233,984 B)
+ README `03EC2ED0…` (12,726 B) + selftest `41957AAA…` + launcher `9E9A2FFF…`.
Modifier double-click is now **opt-in** (`aoe2wxr_dblclick.txt`, absent =
plain trigger click) per owner answer; owner confirmed on device roll +1
good (AoK normal), both sticks scroll with correct direction and 0.20
deadzone, double-click works with 150 ms gap. PC matrix 0 failed of 5 —
pointer x1/aok 94/94, menu 11/11, transform 95/95. Other answers in
DECISIONS.md (radial-sector menu opener, grip deselect release-no-move,
shipped+in-game Save, EULA only, no 2D flash, base Quest after Conquerors,
root CLAUDE.md amended, FutureGames after M6). Conquerors device results from
the 1EEA0B4C run still pending.

**2026-12-29 later — launcher self-test popup staged:** selftest
`41957AAA524DE528F4B6E6537B80A94C4B63DC2795C3DDD99D17140FD7BC0A69`
(155,136 B) writes `test_finished.txt` at exit; launcher
`9E9A2FFAAF61A68802A234E0E0BDF1902A8E9BE3E4BAFBCA184DDA6CD445096A`
(123,904 B) polls it, deletes it and shows a topmost popup with the result
(plus a warning popup if the selftest process ends without the file). PC
verified end-to-end. d3d9 stays `1EEA0B4C…`, README `96465CA2…`.

**2026-12-29 overnight update — staged build is `1EEA0B4CCE8F3E68D29D98F513F5B6BF1AD7E16CCDD1AB17390BEB4B021AD850`**
(233,984 B) + README `96465CA2…` (12,476 B). It adds
**modifier double-click** (A + right trigger / X + left trigger -> second
synthetic InputAPI click after `aoe2wxr_dblgap_ms.txt`, default 150 ms — tune
on device) and a **pointer state snapshot fix** (no mid-frame `g_state` tear)
on top of the overnight features below: thumbstick map scroll (build
`EFE2ED77…`, PC matrix 0 failed, pointer 78/78, transform 79/79), crash filter
/ exit codes (`085E1412…`, matrix green), roll default +1 + diagnostics
(`FBE85971…`). Final matrix on `1EEA0B4C`: 0 failed of 5 — pointer x1/aok
90/90, menu both 11/11, transform-x1 91/91; desktop selftest 2/2.
Notes to confirm on device: stick +Y assumed UP (flip y sign in
`UpdateStickScroll` if vertical scroll is reversed); double-click gap default
150 ms; roll +1 keeps table level; the x1 diagnostics (crash filter, exit
code, new logs, noxr/nopump rows).

**2026-12-29 update (supersedes the 12-28 artefacts/blocker text
below):** build `FBE85971EBB5B40A2D23148F38F8BEF39C1E388DCF489F1171B10881E39DBA4B`
(229,376 B) staged in `Release\Deployables` and `E:\tmp\AOE2` (both slots),
selftest `C7CB3AE1F9935E3591E12FD824AE27DF23DFE42DAF80DF2C3EE5115080D2D225`,
launcher `CBA2EA1D94565D7CFC163E79C3F3A0CBECC72514C294F860ADEC56DD330DE3F8`,
README `0340E91C76054EAA93F2185B61A652D20652D0E9FE7A6C467C58B4E88570C839`.
Changes: **roll default flipped to +1** (owner report: with -1 active on
9956F247 the table rolled WITH the head; the 12-19 "default -1 correct" was
actually +1 via stale marker=1); launcher checkbox inverted to "mirror to
-1"; instrumentation logs around CreateDevice real call/vtable patch,
StartRuntimeOnce steps, first-Present continuation, XrInit steps, pump thread
entry, module snapshot; selftest ladder now `nohooks → noxr → nopump →
nohooks+noskip → passive` where noxr/nopump are single-variable NORMAL-mode
rows. PC verified on FBE85971: desktop selftest 2/2 PASS, pc_test pointer-x1
64/64, pointer+transform 65/65. Device logs 2026-12-29: AoK PASS but roll
wrong with -1; Conquerors MOD ON now reaches `Present: first frame` then dies
right after `runtime: start at first present (xr=1 pump=1)`; all nohooks/
noskip/noxr/nopump/passive ladder rows stay alive 60 s with the log ending
at `CreateDevice: 800x600 ...` before `device hooks:`. Device retest of
FBE85971 is the next gate. See WORKLOG 2026-12-29.

**Prepared (original note):** 2026-12-28 by the previous DeepSeek V4.1 Flash session.
**Repo state at hand-over:** `main` at `0dd9713` ("Further testing"), working
tree clean. That commit contains all work through 2026-12-19.
**Rule:** this file is a fast-start summary; if it conflicts with code, build
artefacts or logs, the code/artefacts/logs win. `STATE_OF_PLAY.md` and
`WORKLOG.md` are the fuller live record; `Docs/MetaAI/`, `Docs/ClaudeCode/` and
`Docs/OpenCode/TinselAlpha/` are archival and must not be edited.

---

## 0. Read first (short path)

1. Root `CLAUDE.md` + `Docs/general_wxr/CLAUDE.md` (hard constraints, stack).
2. `Docs/ClaudeCode/{PROJECT_OVERVIEW,CURRENT_STATUS,PROJECT_PLAN,BUG_FIXES}.md`
   — frozen context and paid-for lessons (some status text is old, 2026-11-02).
3. This folder: `STANDING_ORDERS.md` → `STATE_OF_PLAY.md` → `NEXT_STEPS.md` →
   `DECISIONS.md` → `QUESTIONS_FOR_OWNER.md` → latest `WORKLOG.md` entry
   (2026-12-19) → `QUESTIONS.md` → `README.md`.
4. Then the code map in section 8 below.

**Never** edit `Docs/MetaAI/`, `Docs/ClaudeCode/`, `Docs/OpenCode/TinselAlpha/`.
Live notes are `Docs/OpenCode/DeepSeek41Flash/` and `Docs/general_wxr/`.

---

## 1. What this project is (one paragraph)

WinlatorXR VR port of **Age of Empires II: The Conquerors 1.0c** (`age2_x1/age2_x1.exe`,
primary target; `empires2.exe` = Age of Kings also runs). 32-bit Win32 release,
in-process `d3d9.dll` proxy; monocular VR only (`MODE_VR=1`, `MODE_3D=0`, never
SBS); XrApi 0.5; the game's 2D rendering is untouched and we own only the
presentation (`Present`) layer: capture the game frame, draw it on a 1.6×1.2 m
table with 6DOF head tracking, plus pointer / sync pixel. Device stack measured:
Dd7to9 (DxWrapper 1.7) → our `d3d9.dll` → pinned DXVK 1.10.3 as `d3d9_real.dll`
→ exclusive fullscreen at 1280×1024. Desktop test stack uses cnc-ddraw 7.1.0.0
`direct3d9` + Microsoft `d3d9_real.dll`. Nothing is "done" until the owner
verifies it on the Quest; one change per deploy; logs before theory; no game
assets or game install paths in the repo; no DRM work ever.

---

## 2. Current artefacts (verified at hand-over, 2026-12-28)

| File | Size | SHA-256 / notes |
|---|---:|---|
| `build\out\d3d9.dll` | 228,864 | `9956F247497B30E4EB54E02F5129410A39D1354F515A6B03203F9252EA3ACE6C` |
| `Release\Deployables\{,age2_x1\}d3d9.dll` | 228,864 | same `9956F247…` |
| `Release\Deployables\aoe2wxr_selftest.exe` | 154,112 | `A91CE7A519EF89144DF03D3D5DDC4CD622D8A7D5ABFA48FCED95577C4BF27123` |
| `Release\Deployables\aoe2wxr_launcher.exe` | 122,368 | `E652DBF6F49DEDEB7757DD121F76925241ABE7842CFE045ACED5B120DB85EFB8` |
| `Release\Deployables\README.txt` | 11,655 | `323EE92C5084B1C500653F5EC0280F973332F5D316D220E48147DE9A00F3C52E` |
| `Release\Deployables\{,age2_x1\}aoe2wxr_table.txt` | 280 | `E0CD2A9E50059C551ECC0A714A00F0D5831EF7F52424D27BA00BF8F794D3BDCC` (`table_near=0.55`) |

`E:\tmp\AOE2` (owner staging, verified same hashes on 2026-12-28):
- `d3d9.dll` in root and `age2_x1\` = `9956F247…`
- `aoe2wxr_selftest.exe` = `A91CE7A5…`, `aoe2wxr_launcher.exe` = `E652DBF6…`,
  `README.txt` = `323EE92C…`
- both `aoe2wxr_table.txt` = `E0CD2A9E…` (near=0.55)
- **No `aoe2wxr_roll.txt`** (both removed after owner confirmed default −1 is
  correct). Only `aoe2wxr_table.txt` remains as an `aoe2wxr*.txt` in staging.
- `E:\tmp\AOE2\DeviceTest\` holds the owner's last copied device logs
  (2026-12-18 23:20 / 23:21 / 23:54). **No device logs for `9956F247…` yet.**

External relay (owner's repo): `D:\Daven Bigelow\Documents\GitHub\VD2XrAPI05\Release\VD2XrAPI05.exe`
(`B9EBEA61…CEC11C1`). In-repo `tools\VD2XrAPI05_PreAlpha` is a stale snapshot.

**No game install path is recorded in the repo** (rule). The PC test copy path
is supplied by the owner / current conversation and passed to `tools\pc_test`
as `-GameDir`; do not commit it.

---

## 3. What is verified, and what is not

### Verified before hand-over
- **PC synthetic suite** (`tools\pc_test`) on `9956F247…` (2026-12-19): 0 failed
  runs — `pointer-x1` **64/64**, `pointer-aok` **64/64**, `menu-x1` **11/11**,
  `menu-aok` **11/11**, `transform-x1` **65/65**; relay `-selftest` PASS each.
  Includes outbound FOV matching render aspect, gameplay key filter (posted X
  swallowed), near=0.55, pointer first-press/left-hand, left-menu → F10, table
  transform, and the flat virtual-cursor code path
  (`composite: flat virtual cursor drawn at client (400,300) -> canvas
  (400,300)` in menu run).
- **Desktop selftest** on `9956F247…` (2026-12-19): **2/2 PASS**, exit 0.
- **Selftest XrAPI cleanup** verified on PC with UDP capture on 7278: after a
  run `0 0 0 0 90.00 90.00` packets sent and `E:\xrtemp\vr` +
  `input_version` removed; also fixed the earlier `%cxrtemp` path bug.
- **Device logs 2026-12-18 (build `17E927DF…`, selftest `B531083F…`)**:
  - **Age of Kings PASS** on Quest: boot, intro skip, table up, poses PASS
    (10 camera lines, fwd span 0.47), `xr: outbound FOV 102.68 x 90.00 deg`
    at 1280×1024 (106.26×90 at 800×600; C7 fix live), `table_near=0.55`, and
    `key-filter: gameplay ignores vk=0x0D` seen in the match.
  - **The Conquerors FAILED MOD ON** — the open blocker (section 4).
  - Owner confirmed **default roll value −1 is correct** (2026-12-19).
  - The 23:54 run was actually executed with roll **+1** because the old
    staging marker `aoe2wxr_roll.txt=1` was still present (launcher log wrote
    +1); staging was cleared afterwards.

### Not yet verified on device (owed)
- Everything in the 2026-12-19 build `9956F247…` + selftest `A91CE7A5…`:
  Conquerors boot, virtual arrow cursor in 2D menus, FOV/roll/distortion,
  table distance 0.55, 2.2 cm crosshair, gameplay key filter, Run Tests
  returning to a flat launcher.
- Also still open from earlier: base game (`empires2.exe`) on Quest,
  sync-pixel runtime reading on device, "2D flash" observation, Checkpoint 6
  comfort ("feels locked", horizon level, no swim), non-identity table visual
  check, real-hand pointer feel.

---

## 4. The open blocker: The Conquerors (`age2_x1`) MOD ON

**Device symptom (from 2026-12-18 logs, confirmed on both `0ACF0102…` and
`17E927DF…`):**
- Active modes (`MOD ON`, `+nohooks`, `+nohooks+noskip`) die at ~2.1 s
  immediately after `real d3d9: … -> 7A420000 …` (loaded `d3d9_real.dll`) and
  **before** `Direct3DCreate9(sdk=32) -> …` appears; no `xr:` lines.
- `MOD OFF (passive)` boots fully: `Direct3DCreate9(sdk=32)` → `CreateDevice`
  → first `Present` → clean exit.
- AoK survives under the exact same active build.

**Already disproved theories:** loader-lock WSAStartup in DllMain; inline
XrInit on the game thread; deferred pump out of DllMain; `XrInitAsync` (still
in the failing build). Since active `nohooks+noskip` vs passive differed only
by **the XR init thread and the idle pump thread started inside our
`Direct3DCreate9` export**, the 2026-12-19 build changed that:

**Change in `9956F247…` (`src/d3d9_proxy.cpp`):**
- Removed `XrInitAsync()` and `StartPumpOnce()` from the `Direct3DCreate9`
  export.
- Added `StartRuntimeOnce()` called on the first `Hooked_Present` (after the
  game owns a live device); it calls `XrInitAsync()` and `StartPumpOnce()` and
  logs `runtime: start at first present (xr=1 pump=1)`.
- Added diagnostic markers `aoe2wxr_noxr.txt` (skip XR init; pump only) and
  `aoe2wxr_nopump.txt` (skip pump; XR only), read in `ReadFlags()` into
  `g_noxr` / `g_nopump`.
- `tools\selftest\wxr_selftest.cpp` ladder now runs, on MOD ON failure:
  1. `+nohooks`
  2. `+nohooks+noskip`
  3. `+nohooks+noskip+noxr` (pump only)
  4. `+nohooks+noskip+nopump` (XR only)
  5. `passive` (control)
  It reports the first passing rung as `DIAGNOSIS: … boots with …`.
- `tools\clear_markers.h` lists the new markers as transient; launcher was
  rebuilt (`E652DBF6…`) only to clear them.

**If the next device test still fails MOD ON, read the ladder result:**
- `+noxr` passes → the **idle pump thread** is the trigger. Next look at
  `IdlePresentThread` start (`timeBeginPeriod(1)`, thread creation timing).
- `+nopump` passes → the **XR init thread** (`XrInitAsync` / `XrInit`) is the
  trigger. Consider starting XR even later than first Present, or splitting
  its file/socket work.
- Only passive passes → something else in the active path still matters
  (`g_passive` branch differences, drawing setup, etc.) — do not guess; add a
  log line and/or another marker before changing production logic.
- If MOD ON passes: Conquerors is fixed. Then verify everything listed in
  section 3 on the headset and ask the owner about feel.

**Run Tests cleanup:** `CleanupXrSession()` in selftest sends three
`0 0 0 0 90.00 90.00` packets to `127.0.0.1:7278` after every run and at exit,
and deletes `vr`/`input_version` from the handshake folder. PC-verified; device
"launcher comes back flat" still needs confirmation.

---

## 5. Recent code changes from 2026-12-18/19 to know about

- **FOV (2026-12-18):** `CompositeGetRenderFovDeg()` derives outbound 7278 FOV
  from `Table().fovY` (90) and live frame aspect; `PresentFrame` sends it
  every frame and logs on change:
  - 1280×1024 → `102.68 × 90.00`
  - 800×600 → `106.26 × 90.00`
  - 1920×1080 → `121.28 × 90.00`
  (was hard-coded `90 × 90`; suspected cause of head-rotation skew — device
  confirmation still owed).
- **Table default:** `table_near` **0.35 → 0.55 m** in code and shipped
  `aoe2wxr_table.txt` (`aoe2wxr_table.txt` overrides code). Device logs on
  12-18 showed `near=0.55`.
- **Crosshair:** yellow table square half-size `0.022 → 0.011` (4.4 cm → 2.2 cm).
  Full hide + basic laser pointer is explicitly deferred.
- **Virtual cursor (2026-12-19):** `composite.cpp`
  - `HideOsCursorOnce()` hides the OS cursor once for the mod's whole life
    (`ShowCursor(FALSE)` loop on first `CompositeDraw`).
  - Table presentation draws the yellow square crosshair (from pointer hit).
  - FLAT/menu/fullscreen branch draws a small yellow arrow with dark outline
    (`DrawFlatCursor`) at the real OS cursor's client position, mapped through
    the same fit scale and roll rotation as the game frame. This fixes the
    owner's report that the mouse cursor is invisible after the title screen
    when returning to 2D menus/modals. Logs first draw:
    `composite: flat virtual cursor drawn at client (x,y) -> canvas (x,y)`.
- **Gameplay keyboard filter (2026-12-18):** in `msg_hook.cpp`, while
  `AeInGame() != 0`, VK **ENTER, SPACE, X, Y, A, B** are swallowed from
  `PeekMessage/GetMessage` (incl. WM_CHAR) and zeroed in
  `GetKeyState`/`GetAsyncKeyState`/`GetKeyboardState`. Menus/modals unaffected.
  Rate-limited log `key-filter: gameplay ignores vk=0x..`. PC test posts X in
  match and asserts 0x58; AoK device log showed 0x0D.
- **XrAPI shutdown (2026-12-18):** `XrShutdown()` in `client.cpp` called from
  `DLL_PROCESS_DETACH` sends `MODE_VR=0` and deletes handshake files.
- **Selftest path fix:** fallback handshake dir uses `"%c:\\xrtemp"` (was
  `"%cxrtemp"`, which cleanup/lookup used in `Exrtemp` instead of
  `E:\xrtemp`).
- **Roll log fix (2026-12-19):** old line printed `aoe2wxr_roll.txt
  present/absent` based on `rollSign < 0` (wrong for a `1` marker / absent);
  now reports actual marker state/value (`absent`, `= 1 (flipped)`, `= -1`).
- **Launcher (2026-12-18):** remembers/offers the roll A/B through checkbox
  `Table roll: flip sign to +1 (unchecked = default -1)`; reads marker at
  startup; writes/removes `aoe2wxr_roll.txt` in both title folders on Launch
  and Run Tests. Run Tests launches `aoe2wxr_selftest.exe`.
  `aoe2wxr_selftest.exe` is still required — do not remove it.
- **Pointer fixes from 12-17:** `UpdateRayHit` before `UpdatePress` so active
  hand switch uses correct ray on first press; left menu button (XrAPI button
  1) sends `VK_F10`.

---

## 6. Commands that worked (2026-12-19)

```powershell
# Build (from repo root; build stamp time is embedded, verify hash after)
cmd /c build\build.bat
cmd /c tools\selftest\build.bat
cmd /c tools\launcher\build.bat

# Deploy DLL to one exe folder (PC test copy or device staging); prints SHA-256
powershell -NoProfile -ExecutionPolicy Bypass -File build\deploy.ps1 -GameDir "<dir>"
# (The release deploy workflow copied build\out\d3d9.dll to Release\Deployables
#  and Release\Deployables\age2_x1, plus E:\tmp\AOE2 and its age2_x1 folder,
#  and copied selftest/launcher/README to their root slots.)
```

PC test copy workflow:
```powershell
# 1) copy build\out\d3d9.dll to BOTH title slots of the PC test copy
# 2) copy tools\selftest\out\aoe2wxr_selftest.exe to the PC test copy root
# 3) run a matrix (takes several minutes; creates report + logs in OutDir)
powershell -NoProfile -ExecutionPolicy Bypass -File tools\pc_test\run_pc_matrix.ps1 `
  -GameDir "<PC test copy>" -WaitSeconds 90 -OutDir "$env:TEMP\aoe2wxr_pc_matrix_<tag>"

# single scenario
powershell -NoProfile -ExecutionPolicy Bypass -File tools\pc_test\pc_test.ps1 `
  -GameDir "<PC test copy>" -Title x1 -Scenario pointer -WaitSeconds 90 `
  -OutDir "$env:TEMP\aoe2wxr_pc_test_<tag>"

# desktop selftest (run from the PC test copy root; numeric arg = seconds/run)
aoe2wxr_selftest.exe 25
```

`tools\pc_test` uses a synthetic XrApi (`.NET` compiled at runtime): sends
packets on 7872, listens on 7278 (mode) and 7728 (InputAPI), posts real keys
into game windows, restores markers/table config/display mode. PC test copy's
`age2_x1\aoe2wxr_table.txt` currently has `table_near=0.55`; helper default is
also 0.55. Full matrix expects pointer **64/64** both, transform **65/65**,
menu **11/11** both on `9956F247…`.

Device loop: owner copies `E:\tmp\AOE2` contents to the device game folders
(and remembers that stale marker `aoe2wxr_roll.txt=1` may remain in device
folders — uncheck launcher checkbox once or delete it), runs launcher → Run
Tests / Launch, then copies logs into `E:\tmp\AOE2\DeviceTest`. Always read
`selftest_summary.txt` first, then the per-run `selftest_*_<timestamp>.txt`
files, check build stamp line 1 and hash against build output.

---

## 7. Gotchas learned the hard way

- **Per-exe folder deployment:** DLL/log/markers follow the EXE. AoK at root
  uses `aoe2wxr.log`; Conquerors in `age2_x1\` uses `aoe2wxr_x1.log`;
  passive runs suffix `_passive`. Deploy `d3d9.dll` to both folders.
- **Build stamp / hash first:** line 1 of game log is
  `AOEII-WXR d3d9 built <date> <time> ...`; verify sha256 of deployed file
  matches `build\out`. Device times can make stamps look confusing.
- **Log rotation:** game log keeps current and `.prev.log`; selftest saves a
  timestamped copy of every run and overwrites `selftest_summary.txt`.
- **`aoe2wxr_roll.txt` semantics:** absent or any value starting with `-` →
  roll sign −1 (owner-confirmed correct); otherwise `+1`. Launcher checkbox
  writes `"1\r\n"` or deletes the marker in BOTH folders on Launch and Run
  Tests. The old log wording bug is fixed.
- **Saved table config overrides code defaults:** if a device folder has old
  `aoe2wxr_table.txt` with `near=0.35`, update it too (staging has near=0.55
  `E0CD2A9E…`).
- **Selftest marker hygiene:** `ClearStaleTestMarkers` in `clear_markers.h`
  cleans transient markers (now including `noxr`, `nopump`); do not clear
  settings (roll, table, flat, spoof, etc.). `DeleteTransientMarkers` in
  selftest must stay in sync with the selftest's own marker set.
- **FOV line is the runtime's view:** outbound FOV degrees are sent on 7278 as
  `0 0 <MODE_VR> 0 <FOVx> <FOVy>`; `CompositeGetRenderFovDeg` returns actual
  projection extent from live frame aspect. Don't reintroduce fixed 90×90.
- **Monocular only:** never build SBS/AER; no stereo experiments.
- **Sync pixel:** must echo real packet `frameId`; never synthesize it. Reads 0
  until real packets flow.
- **Screenshots can't see AoE2 content** on Windows (`PrintWindow` black);
  owner eyes + log are the instruments. (`pc_shot.ps1` can still capture our
  D3D clears/crosshair.)
- **Archival folders never edit:** `Docs/MetaAI`, `Docs/ClaudeCode`,
  `Docs/OpenCode/TinselAlpha`. The old README section on selftest/probe is
  partially stale; trust current code/STATE_OF_PLAY/HANDOVER.
- **Old notes that are wrong:** EULA auto-accept is implemented
  (`intro_skip.cpp`); `aoe2wxr_launcher` does not replace selftest; the
  earlier theory that WSAStartup/loader lock caused Conquerors' death did not
  hold through the 2026-12-18 logs.
- **One change per deploy**: last batch on 12-18/19 bundled several owner
  requests; try to keep the next change minimal and device-confirm it.
- **Never commit game assets/install path.** Do not put the PC test copy or
  device install root paths into git files.

---

## 8. Source / tool map

| Path | What lives there |
|---|---|
| `src/d3d9_proxy.cpp` | DLL entry, proxy exports, `Direct3DCreate9`/`Hooked_CreateDevice`/`Hooked_Present`/`PresentFrame`, mode state (`AeInGame`), table vs flat selection, outbound FOV/`XrSendModes`, `StartRuntimeOnce`/`StartPumpOnce`/`IdlePresentThread`, `ReadFlags`, `DllMain`, `XrShutdown` call |
| `src/render/composite.cpp/.h` | frame capture/restore, table projection + roll sign, FLAT/menu branch, `HideOsCursorOnce`, `DrawFlatCursor` virtual arrow, crosshair, `CompositeGetRenderFovDeg` |
| `src/render/table.cpp/.h` | table geometry/defaults (`table_near=0.55`), config load/live reload, transform helpers |
| `src/xr/client.cpp/.h` | XrApi 0.5 client: handshake dir/file writes, 7872 listener, pose parse, `XrSendModes` to 7278, `XrInitAsync`, `XrShutdown`, `XrInitAsync` thread |
| `src/input/pointer.cpp/.h` | VR laser/ray pointer: aim, hit pixel, edge margin/clamp, InputAPI vs posted click channels, click/drag/double-click rules, active hand, left menu → F10, cursor warp |
| `src/input/msg_hook.cpp/.h` | IAT hooks on message/keyboard APIs, `KeyTap`/`KeyPulse`, gameplay key filter (ENTER/SPACE/X/Y/A/B), input logging |
| `src/input/cursor_hook.cpp/.h` | `GetCursorPos` IAT hook/instrumentation, game window handle, module log |
| `src/input/intro_skip.cpp/.h` | EULA auto-accept thread, intro movie skip (posted/InputAPI), lazy InputAPI setup, handshake paths |
| `src/log.cpp/.h` | log file beside DLL, build stamp line 1, rotation, `Log`/`LogV` |
| `tools/selftest/wxr_selftest.cpp` | lean selftest + automatic bisect ladder + `CleanupXrSession` + synthetic desktop poses/click script |
| `tools/launcher/wxr_launcher.cpp` | Win32 launcher: Launch, Run Tests, passive/un-modded, roll checkbox, marker cleanup |
| `tools/clear_markers.h` | shared list of transient markers cleared by launcher/selftest |
| `tools/pc_test/` | `xr_synth.cs` synthetic XrApi/runtime capture, `pc_test.ps1` scenarios, `run_pc_matrix.ps1`, README |
| `Release/Deployables/` | built deliverables + README + table configs |
| `E:\tmp\AOE2` | owner staging folder; `DeviceTest\` holds copied device logs |

---

## 9. Immediate next actions

1. **Read the owner's next device test** when it arrives in
   `E:\tmp\AOE2\DeviceTest` (only 2026-12-18 logs exist as of 2026-12-28).
   Start with `selftest_summary.txt`; confirm build stamp/`9956F247…`
   conformance; read the AoK and Conquerors logs.
2. **Conquerors decision** from section 4: did MOD ON boot? If not, which
   ladder row passed? Then adjust the deferred-start logic and rebuild/test
   on PC before staging another device drop.
3. **Owner checks still owed:** virtual yellow arrow in 2D menus/modals after
   returning from table; roll default −1 and whether the FOV fix removes the
   head-rotation distortion (control: `aoe2wxr_flat.txt`); table distance
   0.55 m feel; 2.2 cm crosshair; ENTER/SPACE/X/Y/A/B ignored in match; Run
   Tests returns to a flat launcher; whether 2D flash recurs.
4. **After Milestone 6 closes** (only the owner closes "feels locked"), follow
   `NEXT_STEPS.md` for later work (HUD, billboards Route A/B, in-game table
   menu, mapping, base-game device test). Do not start FutureGames work before
   AoE2 Milestone 6.
5. Keep `Docs/OpenCode/DeepSeek41Flash/{STATE_OF_PLAY,WORKLOG,NEXT_STEPS,DECISIONS}.md`
   updated with every build/hash/device result; update this hand-over note if
   handing over again.
