# Worklog — Tinsel Alpha

Append-only. One entry per build, decision or reading pass: what changed,
what it cost, what is still unproven. Record the sha256 of any built
`d3d9.dll` — the freshness guard proves *which* binary deployed, not that
it is this session's.

For the evidence trail before 2026-12-07, see
`Docs/OpenCode/DeepSeek41Flash/WORKLOG.md` (archival, entries
2026-11-20 → 2026-11-30) and its `DECISIONS.md` / `CORRECTIONS.md`.
For the relay tool's history, its `NEXT_STEPS_TOOLING.MD`.

---

## 2026-12-07 — Intake: read everything, wrote this folder, changed no code

**Context.** Owner welcomed this session "OpenCode Tinsel Alpha", asked
for DeepSeek's work first, then the `general_wxr` docs, then notes in
`Docs/OpenCode/TinselAlpha`; clarified mid-pass that `Docs/ClaudeCode/`
is likewise archival-only (joining `Docs/MetaAI/` and
`Docs/OpenCode/DeepSeek41Flash/`).

**Read.** DeepSeek: all 11 files. `general_wxr`: 10 files in full +
`XRAPI_UPGRADE`/`PROJECT_PLAN` framing. ClaudeCode: all 5 files.
`FutureGames/README.md`. Tree: `src/` (13 TUs, ~4,600 lines), `build/`,
`tools/` (launcher, self-test, input probe, relay), `Release/Deployables`,
`git log` to `f407623` (2026-12-05). Spot-checked code against the
archival claims (table defaults, `MODE_VR` switching, edge margin,
grip/radial absence, button indices, `bool=-1` fix).

**Wrote.** This folder: `README.md` (authority order), `STATE_OF_PLAY.md`
(corrected milestone table + desktop/device stack split),
`DIVERGENCES.md` (T1–T10), `WORKLOG.md` (this entry), `NEXT_STEPS.md`.

**Key findings of the pass** (detail in `DIVERGENCES.md`):

- DeepSeek's *evidence* is trustworthy and his *status pages* are stale
  in specific, correctable ways (T1, T5–T7). His C16–C22 are the current
  device truth and are adopted here, not re-derived.
- The device stack (Dd7to9, exclusive fullscreen, 1280×1024 ceiling) is
  not the cnc-ddraw stack root `CLAUDE.md` pins (T2). Logged, not acted
  on — amending root `CLAUDE.md` is the owner's call.
- Three `PC_INPUT.md`-forbidden channels ship in this mod, each measured
  on this game's pump (T3). Recorded as scoped exceptions.
- Owner-specified interactions (radials, hands, grip table-move) are
  requirements, not code (T6).

**Unproven / owed.** Everything device-side since 2026-11-30's ten-config
run: `age2_x1` active-mode survival post-C19, the 2D-flash cause,
Checkpoint 6 comfort. The relay (`VD2XrAPI05_PreAlpha`, per
`DEVELOPMENT_ADVICE.MD`) is now the cheap way to narrow all three before
a deploy — but none of them can be *closed* on the relay.

**Cost.** One reading pass. No builds run, no code touched, no deploy.
Next session should start from `NEXT_STEPS.md`, not from scratch.

---

## 2026-12-07 (later) — Relay canonical location pinned by the owner

**Owner:** the release build of VD2XrAPI05 is always at
`D:\Daven Bigelow\Documents\GitHub\VD2XrAPI05\Release\VD2XrAPI05.exe`.

**Verified.** External Release exe: 621,568 bytes, 2026-12-05 14:40,
sha256 `B9EBEA61101BED2BFD37B7ECBA06F1761831827E1A69AA3C755F305C4CEC11C1`,
beside `openxr_loader.dll`, `run.cmd`, `README.txt`,
`VD2XrAPI05-AlphaV0.5.zip` and the owner's `VD2XrAPI05.layout`.
In-repo `tools/VD2XrAPI05_PreAlpha\Release\VD2XrAPI05.exe` is older:
606,720 bytes, 2026-12-02, sha256 `463999D03D5C3412…592419`.
External repo HEAD `a61b229` (2026-12-05, merge of `main` from
github.com/bigelod/VD2XrAPI05); only an untracked `.code-workspace`.

**Recorded** in `DIVERGENCES.md` T8 (canonical vs PreAlpha snapshot —
run external, fix relay bugs there, never delete the owner's layout)
and `NEXT_STEPS.md` §1. No code changed.

---

## 2026-12-07 (later still) — Owner decisions + table transform, slice A

**Owner answers** (asked before starting development):

1. **Device run: skip for now — relay first.** The QUICK self-test has
   not been run post-C19; development proceeds via the PC relay
   (`VD2XrAPI05` external Release, T8) and the headset run becomes a
   later acceptance gate, not the next step.
2. **2D flash: not sure** whether it recurred. Treat as unknown; the
   instrumented log lines remain the arbiter when the device run happens.
3. **Next build priority: table transform + menu.**
4. **Canvas: accept the 1280×1024 ceiling for now.** Own-window 1400×1400
   not pursued.

**Changed (slice A of the table transform):**

- `src/render/table.h/.cpp` — transform keys in `aoe2wxr_table.txt`:
  `table_x`, `table_z` (signed centre offsets), `table_yaw` (degrees,
  clamped ±180; + turns the far edge toward +X), `table_scale`
  (0.3..3.0 clamp; ≤0 rejected as nonsense). Defaults are the identity,
  so existing configs behave byte-identically. Shared helpers
  `TableCentre/TableHalfW/TableHalfD/TableToLocal/TableToWorld` (inline,
  header-only) so renderer and pointer cannot drift apart. Fixed the
  stale `eye_height=1.60` header comment (shipped default is 1.50).
- `src/render/composite.cpp` — table quad corners through
  `TableToWorld`; crosshair rotates with the table; `table up` log now
  reports centre/yaw/scale.
- `src/input/pointer.cpp` — ray∩plane unchanged (yaw-only keeps the
  table horizontal); bounds/UVs now in table-local space via
  `TableToLocal`.
- `Release/Deployables/aoe2wxr_table.txt` — new keys documented at
  identity defaults.

**Built.** `build\build.bat` clean at `/W4`. `build\out\d3d9.dll`,
209,408 bytes, sha256
`2AB2310C3310ACC611EF310A0DB7E8BB5C9F9DBB5D928740995AD1C6D63C700E`,
copied to `Release\Deployables\d3d9.dll` and
`Release\Deployables\age2_x1\d3d9.dll` (hashes match). No game install
touched.

**Verified.** Standalone maths harness (temp dir, not committed):
identity corners, yaw+90° hand-worked values, offset+scale, −37°
round-trip — all pass (`TABLE TEST PASS`). The helpers are the only new
maths; D3D behaviour is unchanged at identity transform.

**Unproven.** Everything visual/interactive: that a yawed/scaled/
offset table renders and points correctly *in the headset or relay*
(needs a session: relay + `pc_pose.ps1` or VD2XrAPI05, table_yaw≠0 in
config, eyes on it). Slice B (next): both-sticks-chord VR menu drawn in
our layer (Reset / Save to the same config file; launcher owns the
file between runs), then grip move/rotate/scale gestures. Note the
launcher does not currently write `aoe2wxr_table.txt` at all (grep:
no `table_` in `wxr_launcher.cpp`) — "launcher-owned default" needs
either launcher UI or the shipped file + in-game Save writing it.

---

## 2026-12-07 (later still) — Copied press logic from the relay; ground-only drag rule

**Owner direction.** Copy useful relay code over (survey above), with a
new standing rule, clarified twice in the same conversation:

1. Click-and-drag is possible **only when pointing at the ground** (the
   table in VR). You cannot click-and-drag on the object sprites that
   will stick out in future (trees, rocks, berries, animals, buildings,
   military units, villagers…). A sprite press is click-only.
2. A drag begun on the ground **continues along the ground so long as
   the trigger is held, until released** — ray∩table-plane tracking,
   uninterrupted by sprites crossed on the way.
3. The mouse is **stopped at the borders even during a drag**, so the
   screen does not scroll (the existing 8 px edge margin + cursor clip).

**Changed (`src/input/pointer.{h,cpp}` only — relay blocks 2+3 of the
survey, adapted):**

- `PointerSurface` in `PointerHit` (`kSurfaceGround` today — no
  billboards exist; Stage 11's hit test will set `kSurfaceSprite`), and
  the ground projection (`g_groundPx/Py`) tracked separately from the
  surface hit so drags follow the plane underneath future sprites.
- Press state machines for trigger (left) and grip (right) replacing the
  old edge-only `SendClick`: **armed press** — cursor frozen at the
  press pixel, >1.5 cm hand travel converts to drag (ground presses
  only), release commits a click at the press pixel; **double-click
  reuse** — same hand within 700 ms and 32 px reuses the last click
  pixel (relay reuses unconditionally; the slop bound is our deviation
  so a fast re-aim is not hijacked). Drag warp follows the ground point
  while held; release pixel is the ground point; every press/release/
  drag pixel passes `ClampToFrame` (rule 3).
- Real press/release semantics per channel: match = composed InputAPI
  `M,...` from both buttons' states (all-false = release — the old code
  sent the down-latch and **never sent a release**); menu = posted
  down/up with a 30 ms minimum press. Channel chosen at press, held for
  the press's life; position warped before button-down (Stage 7 rule c).
- Pose-stream loss releases any held button (no stuck drag).

**Built.** `build\build.bat` clean at `/W4`, twice (second build only
because a comment-only `pointer.h` edit tripped the freshness guard —
correct behaviour). Final: `build\out\d3d9.dll`, 212,480 bytes,
sha256 `69C98E6A71F145D2C91D6371C099104786FF375D3054740EB24E178CBC908930`,
copied to both `Release\Deployables` slots (hashes match).

**Unproven.** All of it interactively — needs a relay session (owner in
headset): click vs drag discrimination at 1.5 cm, drag continuing to
the table edge without scrolling, double-click landing, and that the
new release semantics still command units in a match (the old
latch-only path was the proven one; release is new). Sprite behaviour
cannot be tested until Stage 11 billboards exist — the surface enum is
the seam, set to ground everywhere today. Two-hand table grips/menu
(survey block 1) remain slice B proper, after the menu text solution.

**Addendum, same day (owner): one hand clicks at a time.** While any
press is held — armed or mid-drag — the other hand cannot start a click
or a drag. Implemented as a global press lock in `pointer.cpp`: a press
attempt while another button is held is refused and latched off until
that button is physically released (so it cannot spring to life when
the first button lets go), and the owning hand stays locked as the
pointer hand for the press's duration (no ray steal mid-drag). Rebuilt
clean at `/W4`: `d3d9.dll` 212,480 bytes, sha256
`A1E0B8D7E1B96A65C4EECC8A558A1D015C8A194996FC43D21CCA63F1581821C2`
(supersedes `69C98E6A…` above), copied to both Deployables slots.

**Locations supplied by owner (2026-12-07, in session):** Quest-ready
staging `E:\tmp\AOE2` (synced to the census build this day: both
`d3d9.dll` slots hash `6F09588A…`, launcher/self-test/table refreshed,
owner's `Shaders/`+README left alone); PC test copy of the game under
`E:\tmp\Q3Mods\Age of Empires II` — **path used in-session only, not
committed here** per the standing rule; screenshots go to
`C:\Users\DavenBigelow\Pictures\Screenshots\AoE2` (owner; the skirmish
table screenshot of 22:46 is `Screenshot (125).png` there).

---

## 2026-12-07 (later still) — S2 census automated (D3D9 layer)

**Owner:** billboards next; "I think we can automate this process."
Billboards (Stage 11) are gated on Spike S2 (does a per-sprite
interception exist?), so the automation targets S2 end to end:
instrument → scripted run → machine verdict.

**Changed (`src/d3d9_proxy.cpp`, `tools/`):**

- Census hooks, **marker-gated** (`aoe2wxr_census.txt` at startup;
  absent = no patches, normal play untouched): `UpdateSurface` (30,
  rect-bucketed whole/sprite≤128/med/large), `UpdateTexture` (31),
  `BeginScene/EndScene` (41/42), `SetTexture` (65), `DrawPrimitive` /
  `DrawIndexedPrimitive` / `DrawPrimitiveUP` / `DrawIndexedPrimitiveUP`
  (81–84), plus the existing `StretchRect` hook counters. Indices
  counted from Windows SDK `d3d9.h` (10.0.26100) declaration order,
  anchored on the hardware-proven Reset=16/Present=17/StretchRect=34.
  Our own composite draws are muted (`g_censusMute` around
  `PresentFrame` in both the hook and the idle pump). One `CENSUS`
  line per 60 game presents.
- `tools/census_report.ps1` — parses a log, prints per-frame averages
  and a verdict (≥20 draws/frame = per-sprite here; ≤5 draws + ≤3 binds
  = whole-frame here; else inconclusive), plus diagnostics (hooks
  installed? match-sized backbuffer?).
- `tools/census_run.ps1` — hash-checks deployed vs built DLL (refuses
  stale), writes marker (+ optional clicks), launches via WMI, waits,
  force-stops, cleans up in `finally` (marker removed, clicks restored),
  runs the report. `tools/census_clicks.template.txt` — the recorded
  2026-12-01 menu→match coordinates (intent unconfirmed there too).
- `tools/clear_markers.h` — census marker added to the transient list
  (launcher/self-test rebuilds copied to Deployables).

**Scope honesty.** This censuses the **cnc-ddraw→D3D9 boundary**, not
raw DirectDraw `Blt/BltFast` (S2's original definition). A whole-frame
verdict kills Route C at the presentation layer; a raw-DD census would
need the fallback wrapper — only worth building if this says otherwise.

**Run (2026-12-07 evening, owner-supplied PC test copy):** deployed via
`deploy.ps1` (hash match `6F09588A…`), then
`census_run.ps1 -AutoSkirmish -Seconds 210`. Auto-skirmish worked:
clicks at 7–21 s, match backbuffer 1280×1024 at 26.5 s, `mode: TABLE`
at 27.3 s. 147 windows / 8,820 frames: **every window is exactly
1 DrawPrimitiveUP quad (2 prims) per frame** — intro, menu and match
alike; `SetTexture` a constant 4/frame (wrapper stage setup), zero
sprite-rect surface updates (the upload path is texture LockRect, not
UpdateSurface — uncounted and irrelevant to the verdict).
**VERDICT: WHOLE-FRAME at the D3D9 layer; Route C dead here.**
`census_report.ps1` verdict logic fixed accordingly (draws primary,
max-window ≤5; the first run's "inconclusive" was its SetTexture
threshold, since corrected and re-run on the real log). Owner
screenshot of the skirmish on the table saved to the screenshots
folder (`Screenshot (125).png`, 22:46) — table rendering in a match,
top of frame empty black at identity pose, as expected.
Routes A/B are next; first Route B scan below.

**Route B scan, first pass (2026-12-07):** `tools/scan_strings.py`
(pefile+capstone; IDA Free 9.4 on this machine is GUI-only — no batch
binary, no Python plugin — so automation stays capstone, IDA is for
manual inspection). Keyword xrefs over the test-copy exe (addresses are
**this no-CD repack's**, image base 0x400000): `view::draw` pushes at
0x0041B146/0x0041B1BF, `view::draw2` 0x0041B1CC, `view::draw3`
0x0041B219, `view::draw_view` 0x0041B8AC/0x0041B8FF — one function
region ~0x0041B100–0x0041B900. `view::view_function_terrain` push at
0x0041EB95 (then `jmp 0x7E7350`). Call targets inside 0x41A000–0x41C000
include repeated 0x006139E4 (×6 in the draw region), 0x005A2CD0/0x005A2EE0
(paired, ×3), local helper 0x0041B7F0 (called at 0x0041B514). SLP loader
side: `%s%s.slp` format string and `g_wtr.slp` (push id 0x3A9A +
filename at 0x00418B21) — loading, not drawing. Full reports kept
outside the repo (derived disassembly); addresses + counts only here.
Next: IDA manual pass on the view::draw region (owner, checklist in
session 2026-12-07) to name the per-object call and its arguments;
Route A memory-scan automation as the parallel/complementary track.

**Correction (same session): the IDA pass was in `empires2.exe`, not
`age2_x1.exe`.** My earlier claim otherwise was wrong — it rested on
`sub_41B760` coinciding numerically in both binaries (in empires2 that
function is unrelated constructor-like code; the dreamt-of "already in
the right function" was false). Dual-scan (capstone scanner on both
test-copy exes) gives the transfer map — method names identical,
addresses entirely different:

| String | age2_x1 xref | empires2 xref |
|---|---|---|
| `view::draw` | 0x0041B147 | 0x005D5CB4 |
| `view::draw_view` | 0x0041B8AD | 0x005D640D |
| `view::view_function_terrain` | 0x0041EB96 | 0x005D959F |
| `stat_obj::draw_frame_3d_square_back` | 0x004CFC36 | 0x00528BC6 |
| `stat_obj::draw_frame_3d_square_front` | 0x004CFE03 | 0x00528D93 |
| `scr_game::draw` | 0x0052224B | 0x004E201B |

IDA Free 9.4 here has no Python plugin and no batch binary (GUI-only);
automation stays capstone, IDA is manual inspection. **Target for all
hook work remains `age2_x1`** (empires2 findings transfer as names +
call patterns only). Immediate IDA targets in age2_x1: front push
0x004CFE03, back push 0x004CFC36, `scr_game::draw` push 0x0052224B.

**Front-function analysis (same session, empires2 screenshots + dual raw
E8 call-scans).** `stat_obj::draw_frame_3d_square_front` (empires2
`sub_528D40`) structure: profiler enter/exit pair → **sprite-draw core
called ×5** → second profiler pair → `__ftol` → frame-line helper ×2 →
epilogue. It draws the object's 3D-square frame lines (isometric corner
maths: `×24 ÷ tile`, colour bytes from globals) *and* calls the sprite
core with `(this, &x, &y, floats..., ints...)` inside a loop over a word
count at `[obj+0x2A]` (frames?). Argument provenance: screen x/y words
(`[view+0x28]/[view+0x2A]`) added to the function's `arg_4/arg_8`.
age2_x1 front region call sequence matches 1:1 by position/count:
profiler pair `0x5A2780`@0x4CFE09 / `0x5A27C0`@0x4CFE29 → **core ×5 at
`0x5858A0`** (first at 0x4CFE87) → profiler pair `0x5A2810`/`0x5A2700` →
`0x6139E4` (ftol-equivalent) → line helper `0x5A3DF0` ×2.

**Base-game (`empires2.exe`) startup-failure re-check (2026-12-07,
automated diffs).** Owner asked what's next for the base game (parked
since 2026-11-29: "Could not initialize graphics system… DirectDraw" in
every configuration). Cheap diffs first, all negative: version resources
sane (`empires2` FileVer 00.14.22.0712 retail-looking, no `.patch`
section; `age2_x1` 00.07.26.0809 + repack `.pdata`/`.patch`); **import
tables identical DLL sets (13 each)** — empires2 uniquely imports
`WinHelpA`, age2_x1 uniquely a few kernel32 getters + `ClipCursor`;
no missing dependency. Sections standard Genie in both
(`THIS_COD` identical size 0xB979). The quoted error text occurs in
neither exe as ASCII or UTF-16 (`initialize graphics`/`graphics
system`/`DirectDraw` searches empty) — likely a resource/dialog string
or the Nov 29 note paraphrased the dialog. Next remains the planned
debugger session (IDA Local Windows debugger or VS): breakpoint the
DirectDraw calls and capture which call/HRESULT gates the message;
IDA-first step is locating the MessageBox branch via resource strings.
Expansion (`age2_x1`) work is unaffected and continues first.

**Base-game IDA progress (same session, empires2 DB):** graphics init =
`sub_45E5E0` (wrapper) → `DirectDrawCreate` (failure: `[this+0x38]=1`,
return 0) → `sub_45E040` (GDI caps + mode enumeration callback at
`loc_45E100`) → back in wrapper: `SetCooperativeLevel` (slot +0x50;
flags 8 if `byte[this+0x3D]==1` else 0x13), `GetDisplayMode` into a
zeroed 0x6C desc + explicit **bpp==8 check** (`cmp desc+0x54,8` at
`loc_45E6EA`), then `SetDisplayMode(w,h,8)` (slot +0x54). Every failure
funnels to `[this+0x38]=1` + return 0. Debugger shortlist (one run
distinguishes): DirectDrawCreate return, both SetCooperativeLevel
returns, the bpp==8 compare, SetDisplayMode return.

**Locations (owner-supplied 2026-12-07, recorded at owner's request —
test copies under `E:\tmp\Q3Mods\`; the AoE2 install path itself remains
unrecorded per the standing rule):** SWGB GOG root
`E:\tmp\Q3Mods\SWGB` (launcher stubs `swgbg.exe`, `CloneCampaigns.exe`),
expansion folder `E:\tmp\Q3Mods\SWGB\Clone Campaigns`, and the actual
Genie executables in `E:\tmp\Q3Mods\SWGB\Game\` —
`Battlegrounds.exe` (base, 2,805,760 bytes) and
`battlegrounds_x1.exe` (Clone Campaigns, 2,813,952 bytes).
**Same engine throughout:** AoE2 base+expansion and SWGB base+Clone
Campaigns are one Genie codebase. Verified by scanner same day: both
SWGB exes contain the identical 11 `view::draw*` / `scr_game::draw*` /
`stat_obj::draw_frame_3d_square_*` strings with identical xref counts
(2/2/4/2, 4/4, 1/1/2/2/1) as each other and as the AoE2 exes — method
names and call patterns transfer across all four binaries; addresses
must be re-derived per binary (pattern fingerprints: profiler pairs,
projection-helper call clusters, 13-arg `add esp,34h` sprite-core sites).

**Correction same session (empires2 `sub_4824C0` read in IDA): that
function is NOT the sprite draw.** Prototype
`int __stdcall sub_4824C0(int,int,float,float,float,int,int)`, `retn 1Ch`;
body stores word results through its first two pointer args
(`mov [ecx],ax` ×2), computing `ftol((arg8+argC) * word[this+0x8EB4]) +
arg14` and a sibling expression with `word[this+0x8EB2]` — a
**world→screen projection helper** (×5 = square corners/anchor), itself
very useful (object screen position + view scale fields at +0x8EB2/+0x8EB4
on the view object). age2_x1 `0x5858A0` is its positional equivalent by
the pattern above — a projection helper, not the blit. **The sprite
blit is not in this function at all**: the `hrgn/hdc` pushes turned out
to be GDI setup (`SelectClipRgn`/`GetStockObject`/`SelectObject`) feeding
the projection calls, and the function's own drawing is the frame lines
(`sub_4615A0` ×2 in empires2; `0x5A3DF0` ×2 equivalent in age2_x1).
`draw_frame_3d_square_front/back` draws only the square outline.
The sprite blit must be in `scr_game::draw`'s phases (empires2 push
0x004E201B; age2_x1 0x0052224B) — next IDA target, looking for the
per-object loop call. The earlier "you're in sub_41B760 draw_view"

**Sprite-core identification (same session, empires2 IDA + dual scans).**
Chain mapped in empires2: `scr_game::draw` = `sub_4E1FD0` (vtable
`0x62391C`, slot 12; both flag paths dispatch **slot 10** `+0x28`) →
thunk `sub_4A32D0` → `sub_4A0FD0(this,bool)` → `sub_460770` (rect setter:
copies 16-byte rect into view+0x28..0x34) and, conditionally,
`sub_4602A0(view, &struct, byte[this+0xF3])`. Large draw function
`sub_470410` (contains projection cluster A) calls **`sub_4A7AC0`**
×3; total callers in empires2 = 9 (470410×3, 471F00, 4721B0, 4723C0,
488C90, 48FCF0, +1 recursive self-call), every site followed by
`add esp,34h`. Prototype: `__cdecl (int,int,float,float,int,int,int,
int,int,int,char,int)` — 13 args. In age2_x1 the identical fingerprint
(9 call sites, all with `add esp,34h`, incl. recursive site at
0x558E32) identifies **`sub_5589E0`** as the equivalent sprite-draw
core. Remaining IDA confirmation in age2_x1: prototype arg shapes
(floats at +0xC/+0x10, char at +0x30) and the SLP/palette fields inside
the main path. `draw_frame_3d_square_front/back` draw only the square
outline (GDI MoveToEx/LineTo + clip setup); sprite blit is NOT in them.
reading was empires2-local coincidence and is superseded by the
dual-scan map above.

**Built.** `build\build.bat` clean at `/W4`: `d3d9.dll` 215,040 bytes,
sha256 `6F09588A53BB4FCEA53281BAF913A9BFBF7976BF90DB41718E7FC9957C6187FA`,
in both Deployables slots. Launcher + self-test rebuilt (one pre-existing
`/W4` C4189 in selftest, not mine) and copied.

**Verified.** Report parser against two synthetic logs (whole-frame and
per-sprite branches both verdict correctly; first synthetic attempt
omitted a field and the parser correctly found nothing — parser is
stricter than my test data was). **Not run live:** the install path in
the archival docs does not exist on this machine, and the repository
deliberately does not record the current one. To run:
`powershell -ExecutionPolicy Bypass -File tools\census_run.ps1 -GameDir "<install root>" -AutoSkirmish -Seconds 210`
after `build\deploy.ps1 -GameDir "<install root>\age2_x1"`.

---

## 2026-12-07 (later still) — Survey: reusable code in the VD2XrAPI05 repo

**Asked by owner:** any code in
`D:\Daven Bigelow\Documents\GitHub\VD2XrAPI05` useful here? Surveyed the
external repo (canonical; `src/main.cpp` 8,098 lines — newer than the
in-repo PreAlpha snapshot's 7,503). Verdict: **yes, four blocks directly,
under adaptation; the rest is PC-only.** Line refs are to the external
`src/main.cpp` at survey time.

**Directly reusable for slice B / Stage 7 (adapt, don't transplant):**

1. **Two-hand manipulation maths** (`QuatFromHands` ~L594; grab logic
   ~L4264–4390): rigid frame from both controllers, midpoint-delta
   translation, scale only when hands separate along the *start* line
   (alignment >0.9, 5% dead zone, clamp 0.25–4.0), ~0.5° rotation dead
   zone, degenerate-frame (hand line ∥ forward) holds last orientation.
   AoE2 owner spec differs in one deliberate way: **yaw only, no
   pitch/roll tilt** — extract the yaw component, ignore the relay's
   full-`currentQuat` panel rotation. The delta-only pattern (record
   start pose + start hands, apply change) is also exactly the one-grip
   table-move design.
2. **Click-vs-drag + double-click synthesis** (~L3793–3801 constants,
   ~L4074–4221 logic): press armed until hand travels 1.5 cm, commit on
   release *at the press pixel*, second press from same hand within
   700 ms synthesised to a true double-click at the first pixel, cursor
   frozen during the window. Proven constants for AoE2's A/X-modifier
   double-click and for protecting box-selects from jitter.
3. **Sticky dominance** (~L3868–3963): dominant hand owns cursor,
   changes only on explicit action (trigger/A/B/X/Y/scroll), never on
   laser crossing, never mid-drag; a gripping hand's other inputs are
   gated. Corroborates the owner's AoE2 dominance rules with an
   implementation pattern (armed-press freeze, §2 above).
4. **Layout persistence pattern** (`SaveLayout/LoadLayout` ~L3128–3218;
   Reset/Save buttons enabled only when they'd change something):
   absolute poses in a side file, saved default vs live values. The
   design slice B's Save/Reset should copy (our file already exists —
   `aoe2wxr_table.txt`).

**Useful references, not code to copy:**

5. **Hand-flip-Z** (~L5617–5626): 180° local-Z roll applied to the
   *outgoing packet only*. Caution for AoE2 hand drawing: via the relay
   the correction is already applied, so adding it in the mod would
   double-apply in relay sessions (relay has `-no-hand-flip-z`). On
   device (WinlatorXR) the mod would need its own flip for the rendered
   gauntlet only — pointer ray is unaffected (roll about forward axis).
6. **Recenter** (`Recenter` ~L691, `ApplyRecenter` per pose ~L5611):
   yaw + X/Z offset, share-only-origin per pose. AoE2's camera is still
   "identity recentre for now" (`composite.cpp`) — this is the reference
   shape when the recentre binding lands.
7. **Generic ray-vs-quad** (`IntersectPanel` ~L619): pose-based version
   of our table-specific intersection; the shape HUD panels/radials
   need for the one-surface-list/nearest-hit design.

**Not transferable:** OpenXR session, WGC capture, composition layers,
Win32 menu/tray window, shaders, `xrapi.cpp` encoder (test-sender
material only). Notably the relay has **no in-headset text renderer**
(its menu is a captured Win32 window) — slice B's D3D9 menu text still
needs its own solution (GDI→texture bitmap font is the obvious route;
no precedent in either repo yet). `input_forward.cpp` (InputAPI→`SendInput`
on PC) explains relay-mode click behaviour but is not mod code.

---

## 2026-12-07 (evening) — Base game UNPARKED on the test copy: empires2.exe runs, mod included

**Debugger session (owner IDA pass + scripted `tools/bp_trace.cpp`).**
Chain mapped in empires2: `WinMain` (sole MessageBoxA site at
`WinMain+0x7BF`/`0x47885F`; caption string ID 0x7D1, text ID = init
error code in `edi`) → virtual slot 7 → `sub_41D830` (resolution
presets converge at `loc_41D9F4`, calls wrapper, returns 1/0) →
`sub_45E5E0` → `DirectDrawCreate` → `sub_45E040` (mode enumeration)
→ `SetCooperativeLevel` (slot +0x50; flags 8 normal / 0x13 fullscreen
by `byte[this+0x3D]`) → [normal path only: GetDisplayMode + bpp==8
check at `loc_45E6EA`] → `SetDisplayMode(w,h,8)` (slot +0x54) → surface
setup calls. Every failure funnels to `[this+0x38]=<stage>` + return 0.

**Result (both runs, breakpoints at every gate, mod DLL removed then
present):** DirectDrawCreate.ret `eax=0`, ModeEnum `eax=0`,
CoopLevel**Fullscreen** `eax=0` (normal-path BPs never hit — fullscreen
path skips GetDisplayMode/bpp check), SetDisplayMode `eax=0`, slots
14/10/20/2C all `eax=0`, `sub_45EC00` ret `eax=1`. **No MessageBox
breakpoint hit in 90 s / 45 s; game ran to menu and stayed there.**
With mod present: our log stamp `Dec 7 2026 22:42` in `empires2.exe`,
input hooks live, window messages flowing. **The Nov 29 startup
failure was specific to that old install/config, not to `empires2.exe`**
(this test copy: Dd7to9 + Microsoft `d3d9_real`, desktop). Owner
confirmed visually: "works just fine".

**Status:** `empires2.exe` is unparked as far as this test copy is
concerned. Expansion remains primary (Quest-tested stack; empires2 on
device untested). Next for base: self-test QUICK both titles,
skirmish-reach + in-match pointer-channel check (base game mouse
arrives via `WM_MOUSEMOVE` client coords — warp/InputAPI behaviour in
a match unverified on this title), census if wanted (pattern known).
Sprite-core/projection addresses for empires2 already mapped
(`sub_4A7AC0` / `sub_4824C0`).

**Base-game verification (same evening, automated):** self-test QUICK
(`quick auto 45`, fresh build in test root): **3 of 3 PASS** — Age of
Kings MOD ON+6DOF (poses sent, camera lines, roll span 31°, head moved),
probe config, and Conquerors MOD ON+6DOF all pass. Pointer channel on
empires2 at the menu (scripted XrApi packets, hand ray from DeepSeek's
verified example, `aoe2wxr_freerun.txt` for the idle pump): warp drives
the game cursor to the ray pixel (`msg(peek): move pt=(500,297)`),
trigger press → `LEFT down POSTED … surface=GROUND` → game pump sees
`L-down`/`L-up` at the press pixel. Menu posted-message channel works
on base game exactly as on expansion. (Timing lesson recorded: a press
sent during the menu-present gap before the pump's 8 s gate is missed —
`PointerUpdate` only ticks inside `Present`.) In-match InputAPI click
path on base remains device-truth (desktop has no runtime on 7728);
skirmish-reach via clicks template is the next automated check.
**Done same evening:** `census_run.ps1 -ExeRel empires2.exe
-AutoSkirmish -Seconds 150` (runner parameterised) — clicks template
reaches a match on base game too (1920×1080 backbuffer at 24.9s),
534 census windows, verdict WHOLE-FRAME identical to expansion
(1 quad draw/frame). Base-game parity checklist: self-test PASS,
menu pointer POSTED channel PASS, skirmish reach PASS, census PASS.
Remaining base unknowns: in-match InputAPI click path (device/relay
truth — desktop has no 7728 listener) and empires2 on Quest (untested).

**First device test (2026-12-08 00:00, owner; results in
`E:\tmp\AOE2\DeviceTest`):** lean self-test, 30s/title default.
**Age of Kings: PASS on everything except poses** — dll stamp, intro
skip (posted messages, device transport), exclusive-fullscreen device
800×600, drawing, XrApi listening (`system=OCULUS EUREKA 1400x1400`),
input hooks, survived. Poses FAIL is by design: the run stayed in the
menu (runtime-mouse clicks from 6s), where the mod sends `MODE_VR=0`
and the runtime stops the pose stream — zero camera lines is correct.
Self-test fixed same night: device pose check now only gates when
TABLE mode was reached (menu-only = SKIP), rebuilt/staged
(`78A0C42F…`). **The Conquerors: total fail** — stamp line present
(DLL loaded) but no `Direct3DCreate9` ever, process exited early.
No x1 preserved log arrived with the results (only the AoK copy) —
diagnosis pending that log (`aoe2wxr_x1.log` in the device install's
`age2_x1\`); signature matches the pre-C19 "dies before create" shape
but AoK in the same container/build boots fine minutes earlier, so
either an age2_x1-specific init path or a stale/mismatched DLL in the
device `age2_x1\` folder. Owner manual 2D-flash watch: not reported.

**Conquerors device death diagnosed + fixed (2026-12-08).** The x1 log
arrived: same stamp (`22:42:12`, so device DLLs were current), hooks
installed, then clean shutdown at 2.06s with **zero** Direct3DCreate9
calls — the pre-C19 signature. Root cause identified in code: the C19
fix deferred the skip thread's `WSAStartup`, but `SkipWatchThread`
still ran it at thread start, and that thread is spawned by the tick
thread's first poll — which can fire during `DLL_PROCESS_ATTACH`,
i.e. still under the loader lock. `WSAStartup` loads ws2_32 there;
empires2 wins the race by timing, age2_x1 consistently loses and exits
cleanly before ever calling D3D9. Fix: `EnsureInputApiClient()` lazy
setup at first actual use (the watcher's ≥6s fallback click, long after
attach); thread start now does no socket work. Rebuilt
(`d3d9.dll` sha256 `1C35D1EC…F257`), deployed to Deployables, staging
and PC test copy. Desktop smoke: lean self-test 2/2 PASS exit 0 (one
intermediate FAIL was the owner closing Conquerors mid-run — clean
shutdown in log, confirmed by owner; untouched re-run passed).
**Device retest owed:** age2_x1 should now boot in the container like
AoK does; poses check needs a TABLE-mode run (enter skirmish, move
head) to pass rather than SKIP.

**Self-test gains automatic bisect (2026-12-08, owner request: no
manual marker/file handling on headset).** The lean harness now, on
MOD ON failure only, retries by itself — `+nohooks`, then
`+nohooks+noskip`, then passive — one variable per step, and reports
`DIAGNOSIS: <title> boots with <config>` (or boots in none → below-mod
problem). Markers are set/cleared by the harness exclusively; passive
log read path fixed (`_passive` suffix from the mod's own LogInit).
Desktop smoke: normal mode 2/2 PASS exit 0 (bisect path untriggered on
PC; expectations per mode mirror the proven old-harness checks).
Staging self-test updated (`62555437…`). Owner device retest simply:
copy staging, run `aoe2wxr_selftest.exe` with no arguments.

**Retest result (2026-12-08 00:09, new build stamp in log): still
dies.** Watcher now starts/fires (2.131/2.138 — lazy WSAStartup fix
verified working), clean shutdown 2.202s, still zero `Direct3DCreate9`
calls, no EULA-accept log line. So WSAStartup was not (or not only) the
killer. Remaining pre-device suspects, in order: MsgHook/CursorHook
IAT installs (active-only), skip/EULA threads, pump thread (benign on
read: sleeps until a device exists). Bisect on device next, one marker
at a time in the `age2_x1\` folder: `aoe2wxr_nohooks.txt` (hooks off),
then `aoe2wxr_noskip.txt` (skip+EULA threads off), then passive as
control. AoK poses SKIP is expected (menu-only run, MODE_VR=0).

**Auto-bisect device run + XR-mode init fixes (2026-12-08 00:20 run).**
Bisect worked as designed: Conquerors boots ONLY passive (nohooks and
nohooks+noskip both die pre-device) — hooks and skip/EULA threads
exonerated. Remaining active-only suspect: pump thread created in
`DllMain` calling `timeBeginPeriod` (winmm load) under the loader lock.
Fixes landed same night, all following the C19 rule (no thread
creation / DLL loads during attach):
1. **Pump thread deferred** to the `Direct3DCreate9` export
   (`StartPumpOnce()`, outside the lock).
2. **SendFirstFrame** (Interstellar Marines `XRAPI.cs` pattern):
   `XrInit` now sends one 7278 packet immediately at client init to
   awaken WinlatorXR, before the first Present.
3. **TABLE detection at 800×600:** sustained presenting (>20 fps for
   >2 s) at exactly 800 wide now enters TABLE. Root cause of "base game
   never enters XR mode in scenario, sync ID stays 0": the resolution
   rule (`width<=800` = menu) never fired for an 800×600-configured
   match, so `MODE_VR` stayed 0 and no packets ever flowed. Menu at
   800×600 presents nothing (both titles, measured), movie is 640 wide,
   so sustained presents at 800 cannot be a menu.
**No synthetic sync pixel** (owner direction): sync remains real HMD
frame IDs only, 0 until packets flow — with (2)+(3) they flow as soon
as TABLE engages. Desktop smoke: lean self-test 2/2 PASS exit 0, logs
show `first frame sent` + deferred pump lines. New DLL sha256
`AC64DC1D…FEAB8`, staged to `E:\tmp\AOE2` (both slots) + PC test copy.

**Detection threshold per owner (2026-12-08):** menu while the game's
WINDOW (backbuffer size from present params — already the source, not
screen metrics; the container still reports 1280×1024) is <1280 wide;
sustained-presenting fallback generalised to 800–1279 wide (covers
1024×768-configured matches). Built `E2847D54…`, staged both slots +
PC test copy; desktop smoke 2/2 PASS exit 0 (one intermediate AoK
"crash" was an owner close during the run — clean-exit logic in the
self-test now treats a logged `shutdown` as survived).

**PC test copy configured 1280×1024 (owner, 2026-12-08)** to mirror the
device container ("resolution(s) in-game" set to 1280×1024). Verified
same day: lean self-test 2/2 PASS exit 0, both titles reach
`mode: TABLE (1280x1024 …)` via the click script — PC/device parity
for resolution-dependent detection. Staging `E:\tmp\AOE2` current:
d3d9 `E2847D54…`, self-test `BD189E70…` (clicks-write + clean-exit
survived logic, default device wait 60s).
**Device retest owed:** Conquerors boot (pump deferral) and empires2
scenario TABLE/sync (detection+first-frame). Self-test pose PASS now
requires entering a skirmish during the run (TABLE + head movement).

**Conquerors still dies pre-device after pump deferral; XrInit deferred
too (2026-12-08 00:42 device run).** Auto-bisect result: boots ONLY in
passive (nohooks and nohooks+noskip both die at ~2.1s, zero
Direct3DCreate9 calls, clean shutdown). Pump-thread creation in
DllMain exonerated by elimination (deferred, still dies — and the
deferred thread is never reached if the export is never called).
Remaining active-only code before the sdk log line: `XrInit()` inline
in our `Direct3DCreate9` export (WSAStartup/bind/thread on the game's
init thread at the exact death moment; empires2 survives the identical
call). Fix: `XrInitAsync()` — XrInit on its own detached thread from the
export. Rebuilt `CEDDA783…`, staged both slots, desktop smoke 2/2.
AoK on the same run: PASS all (poses SKIP menu-only as designed;
manual play confirmed XR mode + TABLE at 1280×1024 with real packets
from 25.18s). **Roll:** owner reports table rolls with head roll,
direction uncertain; log proves sign −1 (mirror) was active
(`aoe2wxr_roll.txt` present with -1 on device). A/B file staged:
`aoe2wxr_roll.txt` = `1` in both staging slots for comparison —
delete the file to return to code default −1. Owner to report
direction (same-way vs opposite) under each sign.

**Container resized (owner, 2026-12-08):** WinlatorXR container changed
1400×1400 → **1280×1024** on device — exactly the game's own maximum
stock mode, so no stretch mismatch and matches can now run at
1280×1024 (TABLE via the resolution rule; the sustained-800 detection
remains as the fallback for an 800×600-configured match). The
1400×1400 canvas question is closed by configuration, as decided.

**Self-test rewritten lean (owner request, same evening).** The
DeepSeek-era harness (4 bisect configs/title + canvas + probe runs,
A+X listener thread, roll-sign dialog, adaptive bisect re-runs) is
replaced in `tools/selftest/wxr_selftest.cpp` with: one MOD ON run per
installed title, freerun marker on (pump needed for menu presents),
desktop pose sweep, log checks (stamp/intro/device/draw/XrApi/hooks/
poses/survived), marker cleanup at START and END, summary file +
exit code 0/1, no dialogs. Default waits 45s desktop / 30s headset;
optional numeric arg overrides; legacy `quick auto` args accepted and
ignored. Two bugs found by smoke-testing the rewrite: PowerShell `&`
doesn't wait for GUI-subsystem exes (use Start-Process -Wait), and
roll-span gating aliasing vs the 5s camera heartbeat (span 43° vs 15°
on identical sweeps) — pose gate is now fwd-span based, roll reported
only. Smoke result on PC test copy (25s/title): **2 of 2 PASS**, exit
0, no markers left behind. Staging `E:\tmp\AOE2` updated (selftest
sha256 `6C1374B6…`; d3d9 unchanged `6F09588A…`). The stale-marker
magenta incident (probe marker surviving a self-test run into a manual
launch) is the motivating bug for end-of-run cleanup; the old harness
deleted the probe marker only on its own probe path.
