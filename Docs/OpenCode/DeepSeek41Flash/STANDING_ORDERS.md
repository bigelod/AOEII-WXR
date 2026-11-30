# Standing instructions for these notes

Given by the owner on **2026-11-20**, and binding on every session after it.

## 1. The archival docs are frozen — never edit them

`Docs/MetaAI/` and `Docs/ClaudeCode/` are history. They are read for the
reasoning and for the defects already paid for, and they are **not** amended,
corrected or ticked off. If one of them is wrong, the correction goes in this
folder.

So `CORRECTIONS.md` here is a **record of divergence**, not a change request
against those files. Where it says "use X", it means "this folder says X and
you should believe this folder".

## 2. `Docs/general_wxr/` is authoritative and outranks the frozen docs

It is shared across the owner's ports and is refreshed from them, so it is
newer than anything frozen here and will keep being newer. When the two
disagree, **`general_wxr` wins** — `CORRECTIONS.md` C2 is the worked example
(`PC_INPUT.md`, 2026-11-07, overturned two input decisions in the November 2
ClaudeCode plan).

Two consequences:

- **Re-read it when it changes.** A refreshed `PC_INPUT.md` or `TIPS.md` may
  retire something this project is currently doing. Timestamps are the cheapest
  signal: anything in `general_wxr/` newer than the newest entry in
  `WORKLOG.md` deserves a look before starting work.
- **Do not "fix" it here.** If something in `general_wxr/` is wrong, that is a
  finding about the shared framework and belongs reported, not worked around
  locally.

## 3. Target order: expansion now, base game later

**Revised 2026-11-29, after the base game turned out to be broken independently
of the mod** (`WORKLOG.md`, same date). The owner's call: *"If we need to start
from expansion and then work our way back to AoE2 classic, that's a fair
compromise at this stage, proof of concept working matters before we make it
polished."*

So:

- **Develop against `age2_x1\age2_x1.exe`** (The Conquerors). It runs, it is what
  the frozen docs always named, and everything below Stage 11 is
  game-independent anyway.
- **`empires2.exe` (Age of Kings) is parked**, not abandoned. It fails after
  startup with *"Could not initialize graphics system… DirectDraw"* in every
  configuration tried — with and without the mod, with cnc-ddraw and without,
  DXVK or Microsoft D3D9, fresh registry and fresh player files. `age2_x1` works
  in the same install. Diagnose it when someone can attach a debugger, not by
  more deploy cycles.
- Nothing is "done" until it is done on a running game, and the first running
  game is the expansion.

Two facts that come with this target:

- `age2_x1.exe` carries `DirectInputCreateEx` + `dinput.dll` (dynamic load), so
  its pointer channel may differ from the base game's. Check before assuming.
- The base-game finding still stands and is useful: the mouse arrives as
  **window messages with client coordinates**, not `GetCursorPos`.

## 4. Where current truth lives

| Question | Answer |
|---|---|
| What is true today? | `STATE_OF_PLAY.md` |
| What has changed, and when? | `WORKLOG.md` |
| Which document disagrees with which? | `CORRECTIONS.md` |
| Why is the code shaped that way? | `CODE_REVIEW.md` |
| What do I do next? | `NEXT_STEPS.md` |
| What is the goal, and why mono? | `Docs/ClaudeCode/PROJECT_OVERVIEW.md` (frozen, still correct) |
