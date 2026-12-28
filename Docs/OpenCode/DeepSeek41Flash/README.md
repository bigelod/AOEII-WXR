# OpenCode / DeepSeek V4.1 Flash — working notes

> **Hand-over status 2026-12-28:** read `HANDOVER.md` first. It records HEAD
> `0dd9713`, the current artefact hashes/staging, the open Conquerors MOD ON
> blocker and new `+noxr`/`+nopump` selftest ladder, the 2026-12-19 flat virtual
> cursor, and the exact immediate next actions. This README's historical
> refresh text below predates it.

**Refreshed 2026-12-17** at the owner's instruction, after reading in order:

1. `Docs/OpenCode/TinselAlpha/` — the previous OpenCode session's work
   (2026-12-07 → 2026-12-08): `README`, `STATE_OF_PLAY`, `DIVERGENCES` T1–T10,
   `NEXT_STEPS`, `WORKLOG` in full. Its evidence is strong; its status pages
   were written before the last night's device-debug fixes and are partially
   stale (details in `WORKLOG.md`, 2026-12-17 entry).
2. `Docs/general_wxr/` — `CLAUDE.md`, `README`, `XRAPI_V0_4_DESC`, `TIPS`,
   `FIRST_STEPS`, `TOOLS`, `VD2XRAPI05`, `DEVELOPMENT_ADVICE`, `PC_INPUT`,
   `WINLATORXR_DESC`, `XRAPI_UPGRADE`, `PROJECT_PLAN` in full.
3. The tree at HEAD `8ebba49` (2026-12-08 00:51, “Further progress on AoE2
   WXR”), working tree clean; built and staged binaries re-hashed and matched.

The earlier entries in this folder (2026-11-20 → 2026-12-02) remain as the
evidence trail for that period. Their *status* pages were stale; the live
status pages are the ones rewritten on 2026-12-17.

## What these notes are

**Read `STATE_OF_PLAY.md` first**, then `NEXT_STEPS.md`. `STANDING_ORDERS.md`
records the rules of this folder and which document wins an argument.
`DECISIONS.md` is the consolidated record of the owner's decisions (newest
ones supersede earlier text). `WORKLOG.md` is the dated, append-only history.
`CORRECTIONS.md` (C1–C22) and `CODE_REVIEW.md` (O1–O6) are the historical
registers from the first session, kept because TinselAlpha's `DIVERGENCES`
cites them; `STATE_OF_PLAY.md` §7 records what is still live.

## Authority order

1. **The owner's current instruction in the conversation.**
2. **`Docs/general_wxr/`** — shared across the owner's ports and live.
   Re-read it when it changes; a measured, game-specific exception is
   recorded in our notes, not used to amend the general rule.
3. **The code in `src/` / `tools/` and the binaries/logs it produces.**
   When a doc and the built artefact disagree, the built artefact settles
   what is actually deployed.
4. **Archival folders** — `Docs/MetaAI/`, `Docs/ClaudeCode/`,
   `Docs/OpenCode/TinselAlpha/`, and the pre-2026-12-03 history in this
   folder. Read for reasoning and evidence, never edited, never assumed
   current.

## Folder map

| File | What it is |
|---|---|
| `README.md` | This page: role of the folder, authority order, truth in one paragraph |
| `STANDING_ORDERS.md` | Binding rules for this folder and how to work |
| **`STATE_OF_PLAY.md`** | **What is true today (2026-12-17), with evidence tags** |
| `NEXT_STEPS.md` | Ordered work from here, with what each result means |
| `DECISIONS.md` | Consolidated owner decisions through 2026-12-08 |
| `WORKLOG.md` | Dated append-only history; 2026-12-17 refresh entry at the end |
| `CORRECTIONS.md` | Historical C1–C22 register; status banner at top |
| `CODE_REVIEW.md` | Historical O1–O6 review (2026-11-20); banner at top |
| `QUESTIONS.md` | Answered questions / current settled points |
| `QUESTIONS_FOR_OWNER.md` | Open owner decisions as of 2026-12-17 |
| `NEXT_STEPS_TOOLING.MD` | Current PC-relay location and usage pointer |

## What is deliberately not here

- The goal, the monocular argument, the sync-pixel rules and the staged design
  plan. Those are settled and correct in `Docs/ClaudeCode/PROJECT_OVERVIEW.md`
  and `PROJECT_PLAN.md` (frozen). This folder is for *current truth*.
- Any game assets or the game's install path. The path is never committed; no
  game binary or asset is in the repository.
- Any claim I could not source. Where I am inferring, the text says so.

## The one-paragraph truth (2026-12-17)

The project is on **Milestone 6 — the tabletop that feels locked**. Stages 2,
S3, 3 (by config on device / borderless desktop), 4 (XrApi 0.5 client), 5
(sync pixel drawn), 6a/6b (tabletop + head-driven camera) and S2 (blit census)
are built; **Age of Kings runs on the Quest 3 and in the PC test copy**, with
the container resized to **1280×1024** on 2026-12-08 so the table fills the
capture. **Age of Kings PASSED the 2026-12-18 device selftest** on
`17E927DF…` (table up, poses, FOV `102.68×90` live, gameplay key filter
observed, near=0.55), and the owner confirmed **default roll `-1` is correct**
(so the staging `aoe2wxr_roll.txt=1` markers were removed). The Conquerors
(`age2_x1`) **still died MOD ON** on that run — at the real
`Direct3DCreate9`, before any `xr:` line — while passive booted, even with
`XrInitAsync` in place. New build `9956F247…` (2026-12-19) moves the **XrApi
client and idle pump start to the first `Present`** (`StartRuntimeOnce`) and
adds a virtual yellow arrow cursor in FLAT/menu frames so 2D UI keeps a
pointer (owner report: OS cursor invisible after returning from the table).
Selftest `A91CE7A5…` adds `+noxr` / `+nopump` bisect rows; launcher
`E652DBF6…` clears those markers; staged with README `323EE92C…`. PC matrix
green on `9956F247…` (64/64 pointer both titles, 65/65 transform, 11/11 menu
both) and desktop selftest 2/2 PASS, **but device verification of these
changes is owed**. Checkpoint 6 ("feels locked") is not closed: the FOV fix
may remove the rotate skew, and the intermittent "flashes back to 2D" report
is instrumented but unexplained. The pointer write side is proven and the
relay-copied press logic (1.5 cm armed click/drag, ground-only drag,
700 ms/32 px double-click reuse, one hand at a time) is in code and verified
synthetically on the PC by `tools\pc_test`; the left menu button maps to F10.
S2 returned
**WHOLE-FRAME at the D3D9 layer**, so billboards must use Route A/B; the
Route B scan has mapped the sprite core and the next target is
`scr_game::draw`'s phases. Owner-specified table menu/grips, trigger
selection semantics, radials, hands and HUD panels are specified in
`DECISIONS.md` and **not built**; EULA auto-accept and left-menu → F10 are
implemented. The PC relay
(`VD2XrAPI05`, external repo Release build) is the default test loop; the
owner still verifies anything “done” on hardware.
