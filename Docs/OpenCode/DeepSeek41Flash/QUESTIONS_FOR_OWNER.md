# Questions for the owner — 2026-12-17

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
