# Questions for the owner — 2026-12-17

> **2026-12-29 12:34 logs read — `MOD ON + noxr` PASSES; crash is in
> `bind()`.** New staged d3d9 `6D18642D…` (PC matrix 0 failed) logs module
> bases before bind, splits the post-bind log, and delays age2_x1 XR init by
> 3 s as a workaround test — copy staging and run **Launch The Conquerors**
> (normal) or Run Tests to see whether the delay lets MOD ON boot.
>
> **Click report — need the log:** please say whether the click/scroll
> problem was in normal AoK play or during the `MOD ON + noxr` selftest run
> (in noxr the XR client is off, so our laser pointer is intentionally absent
> and WinlatorXR's own mouse is active — the log shows runtime mouse drags at
> 34-54 s that look like someone playing during that run). If it was normal
> play, copy the manual-play `aoe2wxr.log` / `aoe2wxr_x1.log` before another
> selftest overwrites it, and say whether `aoe2wxr_dblclick.txt` exists in the
> device game folders.
>
> **Table grips:** recorded — one grip with the ray off the table grabs/moves
> the table (translate + yaw by hand delta); a second grip after that scales
> larger/smaller. Confirm: should one-grip also move vertically (table_y), or
> horizontal x/z + yaw only? Should two-grip also yaw from the hand line, and
> should the table changes write straight to `aoe2wxr_table.txt` or wait for an
> in-game Save? (Can implement after the click issue is pinned down.)
>
> **2026-12-29 later — TWO ITEMS:**
> 1. **Resume across container relaunches now exists.** Copy the updated
>    selftest (`A943CCCB…`) + README; Run Tests after a crash saves
>    `selftest_resume.txt` and the popup says "Progress saved: relaunch the
>    container and press Run Tests to continue with <mode>". After relaunching
>    the container, Run Tests continues at the next row (one row per boot);
>    delete `selftest_resume.txt` for a fresh run. Staged d3d9 is still
>    `DDDAE9B0…` (finer XrInit logs).
> 2. **Click regression report ("trigger click is moving the map instead of
>    selecting things").** Please copy the manual-play game log (`aoe2wxr.log`
>    for AoK or `aoe2wxr_x1.log` for Conquerors) from that session — line 1
>    build stamp plus the `pointer:` / `stick:` / `key-state:` lines — and say
>    whether a `aoe2wxr_dblclick.txt` file exists in the device game folders.
>    That will show whether the map scroll is a stuck arrow-key hold from
>    stick scroll or something in the click path.
>
> **2026-12-29 10:28 run read:** roll good confirmed; Conquerors MOD ON
> crash pinned to XR init thread between `WSAStartup ok` and `bind ok`.
> Selftest's "expansion doesn't work at all" was the post-crash session
> poisoning (passive stalls in CreateDevice in that session; Launch un-modded
> works fresh) — selftest now skips the ladder on a hard crash and says so.
> New staging: d3d9 `DDDAE9B0…` (finer XrInit call logs), selftest
> `F7DA935A…`. Please copy staging and run Run Tests again from a fresh
> container to see which call (`socket() returned` / `bind() returned`) is
> missing before the crash line.
>
> **2026-12-29 answers recorded** — see `DECISIONS.md` "2026-12-29 — owner
> answers". Still open right now:
>
> 1. **Conquerors device results:** once your test run finishes, please copy
>    `selftest_summary.txt` + logs into `E:\tmp\AOE2\DeviceTest` (the staged
>    build for that was `1EEA0B4C…`; current staging is `1B037AB3…` which
>    differs only by opt-in double-click + README/CLAUDE docs — run the device
>    test on whichever copy is on the device). The `[crash] unhandled ...`
>    line / last log line and the noxr / nopump rows should name where
>    Conquerors MOD ON dies; also whether nohooks/passive still stall at
>    CreateDevice.
> 2. **Radial-sector menu opener details** (for slice B): which radial should
>    carry the table/VR menu entry — left Y or right B — and should it be one
>    sector on the first page or a dedicated sector list? (No need to answer
>    until you want slice B started.)
> 3. **Recentre binding** (still unassigned): which button/chord should set
>    the recentre origin? (WinlatorXR's own recentre may cover it; say if you
>    want an in-mod binding.)
>
> Everything else from the previous panel is answered; the older lists below
> are kept for history.

> **2026-12-29 latest status:** staged d3d9 `1B037AB3…` (modifier double-click
> now **opt-in** via `aoe2wxr_dblclick.txt`, off by default), README
> `03EC2ED0…`, selftest `41957AAA…` (writes `test_finished.txt`; launcher pops
> result), launcher `9E9A2FFF…`. PC matrix 0 failed of 5 — pointer x1/aok
> 94/94, menu 11/11, transform 95/95.

Open items only; older questions (2026-11-29/30) are answered in
`DECISIONS.md` / `QUESTIONS.md`. Ask when each item is actually needed, not
all at once.

## Needed for the next device/relay cycle

1. **Roll sign + distortion.** Default `-1` is confirmed correct (owner,
   2026-12-19) — staging markers removed. New build `9956F247…` (after
   `17E927DF…`'s true outbound FOV) is ready to check whether the table still
   distorts when you rotate your view; if distortion is gone, the roll question
   is settled. If it remains, preserve `xr: outbound FOV …` and try the
   `aoe2wxr_flat.txt` control.
2. **Device test of `9956F247…` + selftest `A91CE7A5…`:** (a) Conquerors boot
   MOD ON — the XR client and idle pump now start at the first `Present`, and
   the selftest ladder adds +noxr / +nopump rows if it still dies; (b) 2D
   menus/modals now draw a virtual yellow arrow cursor at the OS cursor
   position — confirm it is visible/tracks after returning from the table;
   (c) Run Tests returns to flat launcher, table near 0.55, 2.2 cm crosshair,
   and gameplay ENTER/SPACE/X/Y/A/B ignored. Note: if the device folders still
   have `aoe2wxr_roll.txt = 1`, uncheck the launcher checkbox once to remove it.
2. **2D flash.** Did the table flash back to flat on the latest device run
   (AoK or Conquerors)? If yes, the instrumented log lines (`swapchain:
   Present`, `composite: draw failed`, stale-frame rebuild) are the arbiter —
   please preserve that log.
3. **Checkpoint 6 comfort judgement** (once roll/flash settled): table still
   when head still, no swim on quick turns, lean right way/right amount,
   horizon level, readable.

## Needed before building the next features

4. ~~Active-hand switch first press~~ — fixed 2026-12-17 (`UpdateRayHit`
   before `UpdatePress`); helper asserts first-press left-hand aim and passes.
5. **In-game table/VR menu opener.** Both-sticks click was recorded 2026-11-30;
   is that still the opener, or a radial sector / other chord? (Y/B are radials,
   left menu = main menu, grip/trigger are pointer/table.)
6. **Grip deselect rule** — release-without-movement, or radial sector? Grip
   priority is recorded as radial-open > moving panel > deselect; confirm.
7. **Table default ownership** — should the launcher UI write
   `aoe2wxr_table.txt`, or is the shipped file + in-game Save enough? (Launcher
   currently does not write it at all.)
8. **EULA auto-accept** — implemented (`intro_skip.cpp`); only confirm whether
   other modal dialogs should also auto-dismiss (EULA-ESC trap noted: synthetic
   key gated on process id presses Decline — do not use keys for dialogs).

## For later / policy

9. **Root `CLAUDE.md` stack pin vs measured device reality.** Root CLAUDE.md
   pins cnc-ddraw 7.1.0.0 + `direct3d9` + `nonexclusive=true`, which matches
   desktop tests; measured device is Dd7to9 exclusive fullscreen 1280×1024.
   Amend root `CLAUDE.md` or leave as the desktop-pin statement?
10. **Base game (`empires2.exe`) on Quest** — when should it be tested on
    device relative to Conquerors boot/roll work? (Desktop parity is done;
    in-match InputAPI click path on base is still desktop-unverified because
    no real 7728 runtime is on the desktop; synthetic wire capture now passes.)
11. **Double-click gap** — leave 700 ms as a shipped default or expose as a
    setting once measured on device?
12. **SWGB/future titles** — still gated on AoE2 Milestone 6; confirm when you
    want the shared-layer/adapter boundary drawn.
