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
