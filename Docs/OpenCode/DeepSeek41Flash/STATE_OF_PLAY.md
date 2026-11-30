# State of play — 2026-11-20

The working sequence was approved by the owner on 2026-11-20
(`NEXT_STEPS.md`); the latest build and what is still unproven are in
`WORKLOG.md`.

One page of what is true, with the evidence. Tags as in the archival docs:
**[owner]** stated or verified by the owner, **[measured]** established from a
binary or from hardware, **[code]** read from this repository,
**[runtime]**/**[spec]** from the shared framework, **[unverified]** my
expectation.

Everything below without a tag is my summary of tagged material.

---

## 1. The stack, as deployed and proven

```
age2_x1.exe
  └── cnc-ddraw 7.1.0.0          renderer=direct3d9, nonexclusive=true
      └── our d3d9.dll           loads, logs, hooks CreateDevice/Present/Reset
          └── d3d9_real.dll      DXVK 1.10.3, 32-bit, renamed
              └── Vulkan -> container display -> WinlatorXR window capture
```

Proven end to end on a Quest 3 **[owner]**, and separately on the Windows
desktop with the same binary **[owner]**. The desktop log and the device log
are identical line for line, which is the single most load-bearing fact in the
project: **Wine, Box86 and the container introduce no difference in this
path.**

Two facts from that run that constrain everything after it:

- **The device is reset routinely** — 5 × `Reset` in 49 seconds, including at
  startup **[measured]**. Any `D3DPOOL_DEFAULT` resource must be released
  before `Reset` and rebuilt after, or the reset fails.
- **`CreateDevice` is called with width and height = 0** **[measured]**, so
  cnc-ddraw lets D3D9 infer the size. The table's texture resolution therefore
  has to come from the backbuffer or swapchain description, not from the
  present parameters.

## 2. Milestone truth table

The archival checklists are out of sync (C1). This is the corrected version;
it matches `Docs/ClaudeCode/CURRENT_STATUS.md` rather than its own tick-list.

| # | Milestone | Real state | Evidence |
|---|---|---|---|
| 0 | Feasibility, intake | **done** | `PROJECT_OVERVIEW` §2 |
| 1 | Game runs in a container | **done** | **[owner]** |
| A | Binary reconnaissance | **done** | **[measured]**, `PROJECT_OVERVIEW` §2a–2e |
| 2 | Code loads, logs, build stamp | **done on device** | **[owner]**; `src/` exists, log line 1 is the stamp |
| S3 | Our pixels reach the window | **closed on device** | **[owner]**; 603 desktop frames, device log identical, probe visible |
| 3 | Borderless, display-filling | **provisionally done by configuration** | `windowed=1` in our own log with `nonexclusive=true` **[measured]**; corner cleanliness on device not separately recorded |
| 4 | XrApi 0.5 client | **built, parsing synthetic packets on the desktop** | `xr: first packet`, buttons log, raw packet |
| 5 | Sync pixel | **drawn** (`RGB(frameId,0,0)`, 10×10, last) | log confirms ids; visual confirmation pending |
| 6 | Tabletop, head tracking locked | **6a and 6b built** — frame → texture → quad in metres, camera from the HMD pose | log confirms `table up` with sane camera values; **visual confirmation pending** |
| S1 | Pointer | **write side proven** on the desktop (mouse square, right/left click commanded a villager); read side deliberately abandoned | `WORKLOG` 2026-11-29 |
| 7 | Laser pointer | not started | — |
| 8 | Floating HUD | not started | — |
| 9 | Input mapping | not started | — |
| S2 | Blit census | not started | — |
| 10 | Depth, comfort, settings | not started | — |
| 11 | Billboards | **gated on S2** | — |

**Milestone 6 is still the project.** Everything built so far is plumbing that
proves the plumbing can exist.

## 3. What the code in `src/` actually does

`d3d9.def` + `d3d9_proxy.cpp` + `log.cpp`/`log.h`, ~500 lines total **[code]**.

- Forwards `Direct3DCreate9`, `Direct3DCreate9Ex` (unhooked, logged) and the
  `D3DPERF_*`/`DebugSetMute` helpers.
- Resolves the real implementation to `d3d9_real.dll` beside itself, checking
  the PE machine type **before** loading and decoding errors 193/126 if the
  load fails. Falls back to the system copy only to log that it will get
  itself back.
- Patches `IDirect3D9::CreateDevice` (index 16), then on the returned device
  `Present` (17) and `Reset` (16).
- `Present` counts frames (a heartbeat every 600 at normal level), and while
  `g_probe` is on, `Clear`s a 96×96 square at (16,16) magenta.
- `Reset` logs the new parameters and nothing else.
- Logger: build stamp on line 1, beside the DLL, `CREATE_ALWAYS`, verbose
  behind `aoe2wxr_verbose.txt`, flushed every line, initialised only from
  `DllMain` and a no-op before that.

It is small, it is honest, and it is the right shape to grow. Specific review
findings — including two latent defects and one piece of design worth keeping —
are in `CODE_REVIEW.md`.

## 4. What is *not* yet answered

Ordered by what would hurt most to discover late.

| Unknown | Why it matters | Cheapest experiment |
|---|---|---|
| Does our `GetCursorPos` hook actually steer AoE2's cursor? | the pointer, and therefore Stage 7 onward, depends on it | S1: IAT-hook it, return a fixed point, look at the screen |
| What does a real Quest 3 packet look like, field by field? | the button table and the pose conventions | Stage 4 + one capture from the owner at Checkpoint 4 |
| Which resolution does the game actually run its table at? | table sharpness, and the HUD slice rects | log the backbuffer desc on the first `Present` |
| Is there a per-sprite blit at all? | the whole billboard approach | S2, one hour of gameplay with logging |
| Does Mono feel right for this genre on device? | the core experience | Checkpoint 6 |

The first two are on the critical path. The last three are gates, not
blockers.

## 5. What the frameworks says is non-negotiable, and still applies

Not repeated in detail here; cite the source instead.

- Sync pixel: exact echo of `HMD_SYNC` as red, green 0, 10×10, top-left, last,
  no filtering, no gamma. `Docs/general_wxr/CLAUDE.md`;
  `XRAPI_V0_4_DESC.md` §5.
- Borderless, display-filling, re-applied every frame. Currently satisfied by
  `nonexclusive=true` — **do not add window code without re-checking that**.
- Normalise every quaternion on ingest; swap handedness once at ingest;
  convert each pose independently; freeze on the last good pose.
- One change per deploy, build stamp checked before interpreting any report,
  nothing is done until the owner has seen it on hardware.
- Nothing important may be deferred to `DLL_PROCESS_DETACH` **[owner, device
  log]** — the observed absence of the detach lines has not yet been separated
  from "the log was copied off a running game", but the rule holds either way.
