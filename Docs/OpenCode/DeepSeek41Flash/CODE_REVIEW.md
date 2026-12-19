# Code review — `src/` as it stands, 2026-11-20

Numbered `O1…` (OpenCode), deliberately distinct from the archival
`BUG_FIXES.md` 1–19 so a citation is never ambiguous. **None of these is a
reported failure** — the code has run on hardware and done what it was built to
do. They are things that will cost a deploy if left, and things that are
correct and should not be "tidied" later.

**Status: O1–O5 are implemented in the 2026-11-20 build** (`WORKLOG.md`);
awaiting the owner's verification on device. O6 is a decision to take at
Stage 6, not a fix.

> **Status 2026-12-17 — historical review.** This reviews the ~500-line
> 2026-11-20 probe, not today's ~6,100-line `src/` (13 translation units; see
> `STATE_OF_PLAY.md` §3 for the current shape and reviewed behaviours). O1–O5
> fixes are in; O1's slot-identity check survives in `d3d9_proxy.cpp`. Read the
> rest as the first-session record, not as open defects.

Files, as reviewed (before the O1–O5 changes): `src/d3d9_proxy.cpp`,
`src/log.cpp`, `src/log.h`, `src/d3d9.def`, `build/build.bat`,
`build/deploy.ps1`. The fixed versions are in the 2026-11-20 build
(`WORKLOG.md`).

---

## Latent defects

### O1. The "already patched" guard is a `static bool`, and that is the wrong question

`Hooked_CreateDevice` patches the returned device's vtable once and then never
again:

```cpp
static bool patched = false;
if (!patched) { patched = true; PatchSlot(*out, ...); }
```

**It works today, and I want to be precise about why**, so this is not read as a
bigger defect than it is: D3D9 interface vtables are normally **static per
interface type**, so patching the first device's `Present` slot patches it for
every device created afterwards, and `g_realPresent` — recorded once — is the
same function pointer for all of them. The guard is harmless *because* of that,
not because it is right.

It is still the wrong predicate. A `static bool` answers "have I patched
*anything*", while the code needs "is *this* vtable entry already mine", and the
two coincide only while every device shares one vtable. Some D3D wrappers
generate per-instance vtables; if the shipped stack ever acquires one (a
different `d3d9_real.dll`, a future stage creating its own device), the second
device is silently unhooked — and the symptom is our overlay vanishing after a
resize, which reads as a rendering bug and is not one.

**Fix:** test the slot itself.

```cpp
void** vtbl = *(void***)*out;
if (vtbl[kIDirect3DDevice9_Present] != (void*)&Hooked_Present) { PatchSlot(...); }
```

Idempotent on a shared vtable, correct on a per-instance one, and it makes the
static bool unnecessary. Same treatment for the `IDirect3D9` patch in
`Direct3DCreate9`. Two lines, and it converts an assumption about
implementation detail into a check of the fact.

### O2. `LogShutdown` deletes the critical section while other threads may still log

```cpp
g_ready = false;          // outside the lock
DeleteCriticalSection(&g_lock);
```

`BUG_FIXES #19` already establishes that on device `DLL_PROCESS_DETACH` is a
courtesy, not a shutdown path. But when it *does* run, Wine may still have the
game's own threads alive, and any one of them reaching `Log()` in that window
uses a deleted `CRITICAL_SECTION`. That is a crash **at exit**, so it will look
like "the game crashes on quit sometimes" and be attributed to the game.

**Fix:** take the lock, set `g_ready = false` and close the file inside it, then
release; do not `DeleteCriticalSection` at all — one leaked 40-byte object at
process exit is free, and the process is ending anyway.

### O3. The log is `CREATE_ALWAYS`, so a crash log is destroyed by the next launch

One file, truncated on every load. That is right for cleanliness and wrong for
debugging: the run that crashed — the one worth having — is overwritten by the
relaunch the owner does before pulling the file.

**Fix:** at `LogInit`, if `aoe2wxr.log` exists, move it to `aoe2wxr.prev.log`
(overwrite that), then open fresh. One line of code, one rename, no size logic.
It keeps "one log per run" while making the previous run recoverable — which is
the case that actually costs a deploy.

### O4. `Hooked_Reset` has no release/recreate seam, and Stage 6 will need one

`Reset` currently logs and forwards. That is correct for a probe made of
`Clear` calls and will be wrong for the first thing we allocate in
`D3DPOOL_DEFAULT`.

**5 × Reset in 49 seconds** was measured on device, including at startup. When
the tabletop texture arrives, a `Reset` with a live default-pool resource fails —
and it fails the *game's* swapchain, so it presents as the game dying.

**Fix now, while there is nothing to forget:** give the proxy an explicit
`OnDeviceLost()` / `OnDeviceReset()` pair, called around the real `Reset` and
empty today. The two or three Stage 6 resources then have one obvious place to
live, instead of being scattered through the renderer and found one at a time on
a headset.

### O5. The backbuffer size is never read

`CreateDevice` logs `0x0` and `Reset` logs the present parameters, which may
also be the window's size rather than the backbuffer's. Nothing in the code
knows how big the surface it is drawing on actually is.

Stage 6 needs it (the table's UV mapping), Stage 8 needs it (the HUD slice
rects), and `CORRECTIONS.md` C5 needs it as a measurement. **Fix:** on the first
`Present` and after every `Reset`, `GetBackBuffer` → `GetDesc`, log width,
height and format **once at normal level and on change** — not every frame.

### O6. The `Present` hook does not save or restore device state

Today it only calls `Clear` with a sub-rect, which cannot disturb anything a
game would notice. At Stage 6 it will set render targets, depth state, texture
stages, samplers, shaders and a viewport — and the game's *next* frame is drawn
by cnc-ddraw into the same device.

This is not a defect in today's code, and it is the single most likely way for
the tabletop to "work but break the game". **Decide the policy at Stage 6 and
write it down**: either a full state block captured and restored, or a
self-contained set of state that restores every distinct thing we touch. The
former is safer; the latter is faster. Do not leave it implicit.

---

## Correct, and worth keeping exactly as it is

Recorded because "improving" these would be a regression.

- **The build stamp on line 1, before anything else.** It is the only thing that
  makes a device report interpretable.
- **`LoadReal` checking the PE machine type before loading, and decoding 193 and
  126.** `BUG_FIXES #17` cost a deploy cycle to learn; the fix is the general
  rule — *when a call can fail for more than one reason, the log must say
  which*.
- **Refusing to recurse when the "real" module is ourselves.** The `g_real ==
  g_self` test is the safety net behind a requirement that is otherwise only
  documented.
- **`/MT` static CRT and `/GS-`.** No redistributable on a headset, and no
  cookie to get wrong in a hand-rolled hook.
- **Undecorated exports via `d3d9.def`.** Without it every export is
  `_Direct3DCreate9@4` and the whole proxy silently does nothing. The comment
  in that file says so; keep it.
- **The freshness guard and the SHA-256 match in `deploy.ps1`**, and its
  refusal to copy a 64-bit `d3d9_real.dll`. `BUG_FIXES #18` was three wasted
  deploys; the script now names both archive layouts.
- **`Direct3DCreate9Ex` being logged but not hooked**, with a comment saying
  what it would mean if the line ever appears. That is an assumption written
  down where it can be falsified by the first log that contradicts it.
- **The frame heartbeat every 600 `Present` calls at normal level.** Direct
  consequence of `BUG_FIXES #19`, and it is what will show whether we survived.

---

## Build and deploy

- `build.bat` drives `cl.exe` directly — no `.vcxproj`, no solution. That is a
  feature at this size, and it also means **there is no `*_1.vcxproj`-style
  duplicate risk**, which is what `Docs/MetaAI/BUG_FIXES.md` item 1 was.
- It hardcodes the VS2022 **Community** path. Fine for the owner's machine;
  worth a comment if anyone else ever builds it.
- **Stage 4 will need `ws2_32.lib` added to the link line**, and the linker
  command in `build.bat` is the only place that needs to change. Nothing else
  about winsock is special here.
- `build/out/d3d9.dll` is currently **newer than every file in `src/`**, so the
  freshness guard will pass and the deployed binary is the one described by
  this review.

## The inherited skeleton — one asset, already extracted

`Docs/MetaAI/Phase1Proj` is a dead `ddraw.dll` proxy: DD7 interfaces the game
provably never asks for (`BUG_FIXES #4`), a truncated palette copy
(`BUG_FIXES #3`), an unfixed logger (`#6`–`#8`) and a `proxy.def` that exports
ten of the wrong names (`#13`).

Its one durable asset is the **shape** — forward exports, own thread, patch a
vtable, log everything, fall back if it fails — and `src/` is already that
shape with better bones. Do not go back to it for code. The one thing it did
*not* contain, and that this project cannot be built without, is any notion of
XrApi, the sync pixel or a window: see `PROJECT_OVERVIEW.md` §7.
