# OpenCode / DeepSeek V4.1 Flash — working notes

**Written 2026-11-20**, at the start of this session, after reading in order:

1. `Docs/general_wxr/` — all of it except `XRAPI_UPGRADE.md` beyond its headings
   (that file is explicitly "only once a port works", and this one has not
   reached Milestone 6 yet).
2. `Docs/ClaudeCode/` — `PROJECT_OVERVIEW`, `CURRENT_STATUS`, `PROJECT_PLAN`,
   `BUG_FIXES`, `DEPLOY`, all read in full.
3. `Docs/MetaAI/` — all five documents, plus the `Phase1Proj` skeleton's shape.
   That set is history: `Docs/ClaudeCode/PROJECT_OVERVIEW.md` section 7 already
   corrects it, and I found nothing in it worth re-adopting.
4. `Docs/FutureGames/README.md` (the family-level document only — the four
   per-game folders are deliberately gated on Milestone 6 and are not needed to
   work on AoE2).
5. The actual tree: `src/`, `build/`, and `git log`.

## What these notes are

**Read `STANDING_ORDERS.md` first.** It records the owner's rules as of
2026-11-20: the archival folders are frozen and never edited, and
`Docs/general_wxr/` is authoritative over them because it is refreshed from
other projects.

The owner's instruction is that `Docs/ClaudeCode/` and `Docs/MetaAI/` are
**archival**: they will not be maintained. So this folder is where current
truth goes from now on. It is deliberately **not** a rewrite of those
documents — the goal and the decisions are settled and still correct, and
restating them would create two copies to drift apart.

These notes are:

- **`STANDING_ORDERS.md`** — the rules of this folder, and which document wins
  an argument.
- **`STATE_OF_PLAY.md`** — what is actually true today, and the evidence for
  each line. Read this first if you want one page.
- **`WORKLOG.md`** — dated, append-only: what changed and what it cost.
- **`CORRECTIONS.md`** — every place the archival docs disagree with each
  other or with the code, numbered `C1…` so later notes can cite them. The
  most valuable file here: `Docs/general_wxr/PC_INPUT.md` (2026-11-07) is
  **newer than every ClaudeCode document** and contradicts two of its input
  decisions.
- **`CODE_REVIEW.md`** — my read of `src/`, including latent defects I would
  fix before they cost a deploy, and the list of things that are correct and
  should not be "tidied" later.
- **`NEXT_STEPS.md`** — the ordered work from here, with the reasoning and one
  decision that belongs to the owner.

## What is not here

- The goal, the presentation-mode argument, the sync-pixel rules, the pointer
  arbitration rules, the billboard routes. All settled and all still correct in
  `Docs/ClaudeCode/PROJECT_OVERVIEW.md` and `PROJECT_PLAN.md`. Those two are
  the reference documents for *design* even though they are frozen.
- Anything derived from the game binary or its assets. The install path is
  deliberately not recorded in this repository, and none of the game's files
  are in it.
- Any claim I could not source. Where I am inferring rather than reporting, the
  text says so.

## The one-paragraph truth

Stage 2 and Spike S3 are **closed on a Quest 3**. `age2_x1.exe` → cnc-ddraw
7.1.0.0 (`renderer=direct3d9`, `nonexclusive=true`) → our `d3d9.dll` → DXVK
1.10.3 → Vulkan runs on the device, and the device log matches the desktop log
line for line. There is no XrApi client, no sync pixel, no tabletop and no
pointer yet — the current DLL logs, counts `Present` calls, survives device
resets, and paints one magenta square. The next real work is Stage 4, the
XrApi 0.5 client, and the remaining critical-path unknown is Spike S1, the
pointer — which `PC_INPUT.md` has just made *easier* by narrowing it to a
single acceptable route.
