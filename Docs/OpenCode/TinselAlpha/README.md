# OpenCode / Tinsel Alpha — working notes

**Started 2026-12-07**, at the owner's invitation, after reading in order:

1. `Docs/OpenCode/DeepSeek41Flash/` — all eleven files (`README`, `STATE_OF_PLAY`,
   `STANDING_ORDERS`, `WORKLOG`, `DECISIONS`, `CORRECTIONS` C1–C22,
   `CODE_REVIEW` O1–O6, `NEXT_STEPS`, `NEXT_STEPS_TOOLING`, `QUESTIONS`,
   `QUESTIONS_FOR_OWNER`). This was the previous OpenCode session
   (2026-11-20 → 2026-12-02) and it did the hardening build, the input
   investigations, Stages 4–6, the idle pump, the canvas experiments and the
   `VD2XrAPI05` relay work. Its evidence is excellent; its status pages aged.
2. `Docs/general_wxr/` — `CLAUDE.md`, `README`, `FIRST_STEPS`, `TIPS`,
   `WINLATORXR_DESC`, `XRAPI_V0_4_DESC`, `PC_INPUT`, `TOOLS`,
   `DEVELOPMENT_ADVICE`, `VD2XRAPI05` in full; `XRAPI_UPGRADE` and
   `PROJECT_PLAN` (template) read for their frame — both say, in their own
   words, "only once a port works" / "fill in with the owner", and this port
   works partially, so they are reference, not a to-do list.
3. `Docs/ClaudeCode/` — `PROJECT_OVERVIEW`, `CURRENT_STATUS`, `PROJECT_PLAN`,
   `BUG_FIXES`, `DEPLOY` (read before the owner's clarification below).
4. `Docs/FutureGames/README.md`, and the actual tree: `src/`, `build/`,
   `tools/`, `Release/Deployables`, and `git log` at HEAD `f407623`
   (2026-12-05, "Updated general_wxr docs").

## Standing orders for this folder

**Archival (frozen, never edit, will not be kept up to date):**
`Docs/MetaAI/`, `Docs/ClaudeCode/`, `Docs/OpenCode/DeepSeek41Flash/`
— the last added by the owner on 2026-12-07, joining the other two.
They are read for reasoning and for defects already paid for. If one is
wrong, the correction goes here.

**Live authority, in order:**

1. The owner's current instruction in the conversation.
2. `Docs/general_wxr/` — shared across the owner's ports, refreshed from
   them (last touched 2026-12-05, after DeepSeek's notes end). Newer beats
   older. Re-read it when it changes; anything in it newer than the newest
   `WORKLOG.md` entry here deserves a look before starting work.
3. The code in `src/` / `tools/` and the logs it produces.
4. The archival folders.

One refinement, learned from DeepSeek's C12/C20/C21: a general rule in
`general_wxr` can be *narrowed for this game* by measured device evidence
(this game's message pump is not XOPS's). That is recorded as a `T…`
divergence below, with the measurement — never applied silently, and it
does not repeal the general rule for other ports.

## What is in this folder

- **`STATE_OF_PLAY.md`** — what is true today, tagged. Start here.
- **`DIVERGENCES.md`** — `T1…`: every place the archival docs, `general_wxr`
  and the code disagree, and which DeepSeek `C…` items are still live,
  resolved, or superseded. Numbered `T` so citations never collide with
  DeepSeek's `C1–C22`, his `O1–O6`, or ClaudeCode's `BUG_FIXES` 1–19.
- **`WORKLOG.md`** — append-only, dated: what changed, what it cost, what
  is still unproven. Hashes of built DLLs go here.
- **`NEXT_STEPS.md`** — the ordered work from here, and the decisions that
  belong to the owner.

## What is deliberately not here

- The goal, the monocular argument, the sync-pixel rules and the staged
  plan. Settled, still correct as *design*, and restating them here would
  create a second copy to drift — the exact failure DeepSeek warned about.
  Read `Docs/ClaudeCode/PROJECT_OVERVIEW.md` and `PROJECT_PLAN.md` for
  design; read `STATE_OF_PLAY.md` here for current truth.
- Anything derived from the game binary beyond the measurements already
  recorded in the archival docs, and **no install path** — that stays out
  of the repository, as it has at every stage so far.
- Any claim I could not source. Where I am inferring, the text says so.

## The one-paragraph truth

The stack runs Stage 2 → S3 proven on a Quest 3; Stages 4 (XrApi 0.5
client) and 5 (sync pixel) are built; Stage 6 (tabletop with head
tracking) is built and was visually confirmed on the desktop, with real
head-pose data reaching the camera on device — but Checkpoint 6
("feels locked", owner on device) is **not closed**, and a
"table flashes back to 2D" report is instrumented but unexplained.
Stage 7's pointer first cut exists (ray → table → pixel, warp + InputAPI
in a match, posted messages in menus). Radials, hands, HUD panels and
billboards are specified in detail by the owner and **not built**. The
next device run in DeepSeek's plan (one MOD ON run per title, after the
`WSAStartup`-in-`DllMain` fix) is still the gating experiment.
