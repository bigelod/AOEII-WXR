# Divergences — `T1…`

Every place the archival docs, `general_wxr/` and the code disagree, or a
DeepSeek `C…` item's status has changed since he wrote it. Numbered `T` to
avoid colliding with DeepSeek `C1–C22`, his `O1–O6`, and ClaudeCode
`BUG_FIXES` 1–19 (all frozen; never renumbered).

**Resolution rule:** owner's current word > `general_wxr/` (live) > code/logs
> archival. A measured, game-specific exception to a general rule is
recorded here with its evidence; it does not amend `general_wxr/`.

---

## T1. DeepSeek's `STATE_OF_PLAY.md` §3 (and §1) describe a build that no longer exists

Written 2026-11-20, §3 describes a ~500-line proxy that logs, counts
`Present`, and paints a magenta square. True then. The tree at intake is
~4,600 lines in `src/` alone: XrApi client, composite/table renderer,
pointer, idle pump, canvas experiment, monitor/click-script/probe-window.
His §2 milestone table *was* updated later (Stages 4–6 "built") but §3
never was — the two halves of the same page describe different builds.

**Use:** `STATE_OF_PLAY.md` in this folder §3 for what the code does.
DeepSeek's `WORKLOG.md` entries remain the evidence trail for *why*.

## T2. Root `CLAUDE.md`'s pinned stack vs the device's actual stack

Root `CLAUDE.md` (hard constraints) pins **cnc-ddraw 7.1.0.0,
`renderer=direct3d9`, `nonexclusive=true`** as a declared prerequisite,
and DXVK 1.10.3 as `d3d9_real.dll` **[owner]**. Measured on device
2026-11-30 (C16–C18): the container runs **Dd7to9 under exclusive
fullscreen** (`windowed=0` always), the game folder's wrapper config is
not honoured, neither `CustomDisplay*` nor `DdrawOverride*` can produce
a clean 1400×1400 canvas, and the mode ceiling is the game's own
1280×1024. The cnc-ddraw pin describes the *desktop-proven* stack
correctly; it does not describe what produces pixels on the headset.

**Use:** trust the log line (`CreateDevice: … windowed=`, `ddraw: ini …`,
`xr: system=…`) over any doc, including root `CLAUDE.md`, for "what is
the device doing". Whether root `CLAUDE.md` should be amended is the
owner's call — it is outside the archival `Docs/` folders and I have not
edited it. Desktop testing note: use `d3d9_real_pc.dll` (Microsoft) on
the 2026 desktop; DXVK 1.10.3 there fails swap-chain recreation for
reasons unrelated to the mod.

## T3. `PC_INPUT.md` (general, authoritative) vs AoE2's shipped input channels

`general_wxr/PC_INPUT.md` §2 forbids, in a shipped mod: `SendInput`,
`mouse_event`, `keybd_event`, `PostMessage(WM_KEY*/WM_MOUSE*)`, cursor
warps. The AoE2 mod ships three of those families — posted messages
(keys, menu clicks, movie skip) and `SetCursorPos` warps — because each
was *measured* on this game: InputAPI keys ignored (`K,9`/`K,36`), menu
InputAPI clicks 46-sent/0-arrived (C20), movie window pumps `GetMessageA`
and never calls `GetKeyboardState` (C12), warp works in-container when
the runtime mouse is off (owner, device). Peer corroboration:
`WXRKeyboard` posts `WM_KEYDOWN` for the same reason (C21).

**Use:** the shipped channels stand for AoE2; the general rule stands for
every other port and for *new* AoE2 input where an in-process consumer is
reachable (the `GetKeyboardState` hook already is one). Any new synthetic
channel needs a device log proving the in-process route cannot work —
"worked on desktop" is, per `PC_INPUT.md` itself, no evidence.

## T4. Pointer read channel: C2b's settled route was falsified; owner's ruling replaced it

DeepSeek C2b (adopting `PC_INPUT.md` §3.2) settled S1 as "IAT-hook
`GetCursorPos`, return the ray point". Measured since: the hook installs
and the game calls it **zero times** on both executables (title screen
and, for `age2_x1`, a full match); `WM_MOUSEMOVE` also zero in-match;
the expansion carries dynamic `DirectInputCreateEx`/`dinput.dll` strings
(C10) yet the module never loads in probes. The mouse read channel is
still unexplained — and the owner ruled it **not needed**: the pointer
only ever writes (warp position; InputAPI/posted buttons) **[owner,
2026-11-29]**. `cursor_hook.cpp` remains as instrumentation/dead weight.

**Use:** do not rebuild Stage 7 on a `GetCursorPos` assumption, and do
not spend sessions hunting the read channel. ClaudeCode `PROJECT_OVERVIEW`
§2c/§4 and `PROJECT_PLAN` Stage 7 predate this measurement — archival.

## T5. DeepSeek `C…` items: still live vs resolved

Still live (believe them): **C4** (pin 7.1.0.0 where cnc-ddraw is used —
subject to T2), **C5** (size from backbuffer desc, never present params),
**C7** (send the FOV actually rendered with; ours is a chosen 90° table
projection, not 104.5-by-default — outbound is `90 90` in code),
**C10** (dynamic DirectInput exists in `age2_x1`; see T4), **C12**
(movie = message problem), **C13** ("passive" ≠ no D3D hooks),
**C14** (`bool=-1` state-block trap — fixed in code, watch for regressions),
**C15** (menu stops presenting → idle pump), **C16–C18** (canvas/fullscreen
ceiling — now the device truth, T2), **C19** (no `WSAStartup` in `DllMain`),
**C20/C21** (menus answer posted messages), **C22** (runtime captures the
last/topmost window; `K,` goes to the focused window — the mechanism
behind C12/C20).

Resolved by later measurement, do not re-litigate: **C2a** scroll route
(state hook, not `keybd_event` — and in the event, map scroll is still
edge-scroll-blocked by margin/clip rather than driven by sticks; stick
scroll spec vs code is T6), **C2b** (T4), **C2c** (runtime mouse in
`MODE_VR=2/-1` fallback — moot while menus use `MODE_VR=0` and the table
owns the pointer), **C11** (intro skip mechanism superseded by C12).

Numbering note: DeepSeek has no C9 (jump C8→C10) — preserved as-is in the
archive; nothing here renumbers him.

## T6. Owner-specified interaction design vs code (DECISIONS.md is a spec, not a status)

`DECISIONS.md` (2026-11-30/12-01) records rich owner specifications:
trigger-by-selection click semantics, grip deselect / two-grip table
manipulation, Y/B paged radials, gauntlet/ghost hands with edge-proximity
grab, one-hand twist = table yaw, stick-click `.`-tap/`H`-hold, both-sticks
VR menu, left-menu = main menu (not ESC), EULA auto-accept. Checked
against code 2026-12-07: **implemented** — stick-click `.`/`H`
(`pointer.cpp:351`), edge margin + scroll block, `TABLE`/`FLAT` mode
switching, eye height 1.50, single-owner pointer. **Not implemented** —
radials, hands, table-move grips (grip is still plain right-click,
`pointer.cpp:321` "first pass"), trigger-by-selection semantics, EULA
auto-accept. Several `QUESTIONS_FOR_OWNER.md` items were answered in
`DECISIONS.md` but their implementing code has not landed.

**Use:** treat `DECISIONS.md` as the requirements record. Before claiming
any item done, grep the code — and before building, re-confirm items
whose spec predates the `MODE_VR`-switching implementation (e.g. grip's
three competing jobs now have the owner's priority rules in WORKLOG;
apply those, not the earliest assignment).

## T7. ClaudeCode tick-lists vs reality (extends DeepSeek C1/C3/C6)

`PROJECT_PLAN.md`'s tick-list still shows Stages 2–6 unticked;
`CURRENT_STATUS.md` (2026-11-02) is correct for its date and stale after
it; `PROJECT_OVERVIEW.md`'s "nothing tagged `[measured]` yet" header is
false in its own body. All three are archival now (owner, 2026-12-07) —
no records needed beyond this pointer. The *design* content of
`PROJECT_OVERVIEW`/`PROJECT_PLAN` (mono argument, billboard routes,
pointer arbitration rules a–d, HUD slicing) remains the settled design
reference; its *status* content does not.

One design item to re-examine when reached, not before: `PROJECT_PLAN`
Stage 7 said tilt/pitch conflicts etc. were tuned for a fixed table;
owner's later spec (WORKLOG 2026-11-29) makes the table a movable
transform with launcher-owned default — that supersedes the fixed-geometry
Stage 6/10 text. Code today still has fixed geometry + config file.

## T8. `general_wxr` moved after DeepSeek's notes (2026-12-05)

Commit `f407623` postdates DeepSeek's last entry: haptics corrected to
**amplitude/level, not duration** (`XRAPI_V0_4_DESC.md` §4, verified
against runtime source 2026-12-02); `DEVELOPMENT_ADVICE.MD` added making
the `VD2XrAPI05` relay the default PC test loop; `VD2XRAPI05.md` grown
with sticky-dominance/grip-gating/layer-budget pitfalls. None of this
contradicts DeepSeek — the relay work in `NEXT_STEPS_TOOLING.MD` is its
source — but any new session should read `DEVELOPMENT_ADVICE.MD` before
planning a deploy cycle. Also note the relay now lives at
`tools/VD2XrAPI05_PreAlpha/` (renamed 2026-12-05, `67ebe28`); older docs
saying `tools/VD2XrAPI05` mean that folder.

**Canonical location (owner, 2026-12-07):** the relay now lives in its
own repository, release build always at
`D:\Daven Bigelow\Documents\GitHub\VD2XrAPI05\Release\VD2XrAPI05.exe`.
Verified at intake: that build is 2026-12-05, 621,568 bytes,
sha256 `B9EBEA61…CEC11C1`; the in-repo `VD2XrAPI05_PreAlpha\Release`
copy is 2026-12-02, 606,720 bytes, sha256 `463999D0…592419` — a stale
snapshot, kept in-tree for reference. **Run the external Release exe
(and its `run.cmd`); do not test against the PreAlpha binary expecting
current behaviour**, and do not fix relay bugs in the in-repo copy —
they belong in the VD2XrAPI05 repo. Layout file (`VD2XrAPI05.layout`)
sits beside the external exe; the owner's rig there is not to be deleted
(`DEVELOPMENT_ADVICE.MD` §6).

## T9. Shared-layer intent vs current code shape

`PROJECT_OVERVIEW` §7a / `FutureGames/README` §1–2: all five games share
one integration surface (SWGB = same Genie engine), so AoE2 should be
"shared layer + thin adapter", gated on Milestone 6. The code is
*mostly* separable by folder (`xr/`, `render/`, `input/`, proxy) but
honestly not yet a library: table geometry, click script coordinates,
movie/EULA handling and log strings are AoE2-shaped, and no adapter
boundary has been drawn in code. That is acceptable pre-Milestone-6 —
drawing it now would be designing for the wrong shape — but the
seamlessness DeepSeek sometimes implies ("Stage 3 to 10 is
game-independent") is an intention, not a current property. Record the
AoE2 commit when SWGB work starts, per `FutureGames/README` §5.

## T10. Empty `src/main.cpp` and other tree litter

`src/main.cpp` is a 0-byte file (present since the relay commit — likely
a stray touch). Harmless (not in `build.bat`), noted so nobody "fixes"
the build by adding it. Similarly `tools/**/out/`, `obj/`, `.log` files
exist in-tree; `.gitignore` covers the important cases. Not defects.
