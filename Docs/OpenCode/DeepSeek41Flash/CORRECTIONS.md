# Corrections and doc drift

Numbered `C1…` so later notes can cite them without ambiguity. This numbering
is **separate** from `Docs/ClaudeCode/BUG_FIXES.md` items 1–19, which are
archival and must not be renumbered; where something here supersedes one of
those, it says so.

**These are records, not change requests.** The owner has frozen
`Docs/MetaAI/` and `Docs/ClaudeCode/` (`STANDING_ORDERS.md`), so nothing here
asks for an edit to them. Where an item says "use X", it means this folder says
X and later sessions should believe it.

**Standing resolution:** `Docs/general_wxr/` wins every disagreement, because it
is shared and refreshed from other projects. C2 is the worked example and is
**adopted**, not merely noted.

Nothing here changes the project's design. Every item is either a document
that has fallen behind the code, or two documents that disagree and need one
of them chosen.

---

## C1. The milestone tick-lists are stale; `CURRENT_STATUS` is right

`Docs/ClaudeCode/PROJECT_PLAN.md` still has **Milestone 2** and **Spike S3**
unticked, and `PROJECT_OVERVIEW.md` still describes Stage 2's source tree as
"Missing, due at Stage 2". Both are done, on hardware. `CURRENT_STATUS.md` says
so correctly and even records the device log line for line.

**Use** `STATE_OF_PLAY.md` here, or `CURRENT_STATUS.md`'s table, as the live
status. Treat the two tick-lists in `PROJECT_PLAN.md` as historical.

## C2. `PC_INPUT.md` is newer than every ClaudeCode document and overrides two of its input decisions

**Adopted 2026-11-20.** `Docs/general_wxr/PC_INPUT.md` is dated **2026-11-07**,
the last ClaudeCode document is **2026-11-02**, and the owner has since made
`general_wxr` authoritative over the frozen docs (`STANDING_ORDERS.md`). So the
guidance below is current truth, not a preference. It says in its own words what
several ports learned the hard way, and two of its rules contradict the frozen
AoE2 plan:

### C2a. Map scrolling: `keybd_event` is out, a state hook is in

`Docs/ClaudeCode/PROJECT_PLAN.md` Stage 7 says the thumbstick-to-arrow-keys
path "**must be in-process `keybd_event`**, not InputAPI", on the grounds that
InputAPI cannot hold a key down.

That argument was correct about InputAPI and wrong about the alternative.
`PC_INPUT.md` §2 forbids `keybd_event` in a shipped XrAPI mod outright: it goes
to the *foreground* window, which on WinlatorXR is frequently not the game, and
the same code can work on a desktop and fail on the headset.

**The correct route is better than either:** Stage A measured that the game
reads keys through `GetKeyState`, `GetAsyncKeyState` and `GetKeyboardState`
**[measured]**. So hook those **in the game's own import table** and return a
held arrow-key state. That is `PC_INPUT.md` §3.2 exactly, it is
focus-independent, and the "held, not a 50 ms pulse" problem disappears because
we own the state for as long as we say so.

Consequence worth knowing: because we supply state rather than events, the
stuck-key discipline is still mandatory (release on deadzone, menu, focus loss,
shutdown) — but now the failure is ours to guarantee rather than the OS's to
drop.

### C2b. The pointer: one route is acceptable, not four

Stage 7 ranked four routes and said the S1 spike might find any of them
working. Under `PC_INPUT.md` §2 and §3.2 there is **one** acceptable release
route and it is the one already ranked first:

- **IAT-hook `GetCursorPos` in the game's import table** and return the point
  derived from the ray. In-process, focus-independent, uses the array the game
  already reads.
- `SetCursorPos` and `SendInput`/`mouse_event` are **debug-only** now. They are
  not fallbacks for the shipped path.

So S1 shrinks from "find out which of four works" to "confirm the one that will
be used works", which is a materially cheaper spike and a materially lower
risk. `CURRENT_STATUS.md` still calls S1 the remaining critical-path unknown;
it remains the unknown, but it is no longer a fork in the design.

### C2c. Do not suppress the runtime's mouse

`PC_INPUT.md` §3.4: the mouse WinlatorXR supplies is a working input path and
blocking it is a regression. This does not change the mono tabletop (we own the
cursor there), but it **does** constrain the Stage 10 non-VR fallback
(`MODE_VR = 2`, `MODE_3D = -1`): in that mode the runtime's gyro mouse is the
pointer, and our ray must not fight it. Arbitrate by "most recent movement
wins", not by unconditional takeover.

## C3. `PROJECT_OVERVIEW.md`'s header claim about tags is stale

Line 15–16 says *"Nothing here is tagged `[measured]` yet, which is itself the
honest summary of the project."* Dozens of later lines in the same document,
and all of `CURRENT_STATUS.md`, are `[measured]`. The sentence was true when
written and is now misleading about the project's maturity — a reader skimming
the introduction would conclude nothing has been measured.

**Use:** `STATE_OF_PLAY.md` §2. Nothing else in that document needs amending.

## C4. cnc-ddraw: "6.x or newer" versus the 7.1.0.0 pin

`Docs/ClaudeCode/DEPLOY.md` names **"cnc-ddraw 6.x or newer"** and its version
check only rejects `1.1.4.x`. The root `CLAUDE.md` (newer, and the binding
constraint) pins **7.1.0.0** and says the prerequisite is a build with a
Direct3D 9 renderer at all.

**Use 7.1.0.0.** It is the build the whole stack was proven with **[owner]**,
and "6.x or newer" admits untested builds into the one dependency that has to
be identical on desktop and device. If a future session wants to move the pin,
that is a deliberate decision with a device run behind it — not a fallback.

## C5. The two-resolution split needs the "size is not in the present parameters" correction

`PROJECT_OVERVIEW.md` §6 says the game's own mode "sets the table's texture
resolution", and its practical advice is to set the game to its highest stock
mode. `CURRENT_STATUS.md` records the measurement that complicates it:
`CreateDevice` arrives with **0 × 0** **[measured]**, so the actual size is
inferred by D3D9 from the window.

This is not a contradiction, but §6 cannot be implemented from the present
parameters alone. **Get the size from the backbuffer/swapchain description**
(`GetBackBuffer` → `GetDesc`, and re-read after every `Reset`), and log it once
— that log line is also the measurement that settles the "what resolution is
the table actually at" row in `STATE_OF_PLAY.md` §4.

## C6. `CURRENT_STATUS.md`'s "next two actions" are both done

Its closing section asks for the source tree, the proxy, the logger with the
renderer on line 2, and the build-and-deploy script with its freshness guard.
All exist **[code]**. Its Spikes S3 and S1 sentence is also now half wrong: S3
is closed.

Nothing to fix in the design — just do not read that section as a to-do list.

## C7. The outbound FOV pair: a real tension, resolved at Stage 6

Two pieces of the framework pull in opposite directions:

- `XRAPI_V0_4_DESC.md` §4: "start both at `104.5`".
- `TIPS.md`: "**Send the FOV you actually rendered with**", and the reason it
  gives is not a scale error — it presents as *drift*, rotations that do not
  return to where they started.

Both are right for their context. `104.5` is the convention for a port that
presents the *game's own* projection. This port presents **our own** projection
of a room containing a table, chosen by us.

**Resolution:** send the FOV in degrees that our projection matrix actually
covers, every frame, and take it from the live frame rather than a constant.
Keep `104.5` only as the starting value while there is no projection to
describe. Make the pair file-loadable, as HWXR does, so it is tunable on device
without a rebuild.

## C8. `Docs/MetaAI/` remains actively misleading if read first

`Docs/MetaAI/README.md` is four lines: "proxy ddraw.dll next to
`empires2.exe`, set `WINEDLLOVERRIDES=ddraw=n,b`". Every clause of that is now
wrong for this project — wrong module, wrong exe, wrong architecture. The
correction lives in `PROJECT_OVERVIEW.md` §7, but a reader who opens the
MetaAI folder first will not know to look there.

The folder is archival by instruction, so **no edit is proposed**; this note is
the forward pointer. `CODE_REVIEW.md` also records that the skeleton's one
genuinely reusable asset was already extracted.

## C10. The game uses **DirectInput**, loaded dynamically — Stage A's "no DirectInput" is an import-table fact, not a fact about the game

`Docs/ClaudeCode/PROJECT_OVERVIEW.md` §2c says the mouse is read through plain
Win32 `GetCursorPos`, "no DirectInput at all", and calls that the biggest
de-risk of the project. **That conclusion is too strong**, and the owner
challenged it on 2026-11-29, correctly.

Stage A read the **import table**. In `age2_x1.exe`:

```
0x281084  'DirectInputCreateEx'
0x281098  'dinput.dll'
```

Two adjacent strings = `LoadLibraryA("dinput.dll")` + `GetProcAddress(
"DirectInputCreateEx")`. That is DirectInput 5-era, loaded **at runtime**, and
it is invisible to an import-table scan. `empires2.exe` has neither string, so
this is specific to The Conquerors executable.

The runtime evidence so far is consistent but incomplete: our IAT hook on
`GetCursorPos` installs fine and the game calls it **zero times** at the title
screen with the physical mouse swept across the window. Module probes at 1 s,
5 s, 10 s and 20 s during the startup movies show **no `dinput.dll`** in the
process; `quartz.dll` (DirectShow) appears when the movie starts. So either
DirectInput arrives when input initialises after the intro, or the mouse is read
some other way (e.g. `WM_MOUSEMOVE`).

**Consequence for the design: S1's premise is unproven and may be false.**
"Return a point from `GetCursorPos`" only works if the game asks for a point.
If it reads a DirectInput mouse it gets *relative deltas* and maintains its own
cursor, and the pointer needs either a delta servo or the game's own cursor
position in memory — a materially different design.

Until this is settled, do not build Stage 7 on the `GetCursorPos` assumption.

## C11. The startup movies are broken through this stack, and cannot be switched off

Measured 2026-11-29:

- The intro plays at 640×480, switches the display mode, and **renders black**
  through cnc-ddraw + DXVK. The owner sees exactly what a screen capture sees:
  black plus our probe. It is not a capture artefact.
- There is **no config or command-line switch** for it. `Avi\Avi.txt` contains
  only the text `Avi.txt`. The binary has no `nointro`/`nostartup` string.
- **Removing the `Avi` folder does not skip the movie, it hangs the game**: the
  device is created, one frame is presented, and then nothing — indefinitely,
  black.

So the movies must be **skipped by sending ESC**, which is what the owner does
manually, and what the mod now does (`src/input/intro_skip.cpp`): once, ~2 s
after the first presented frame, via XrApi 0.5 **InputAPI** (`K,9`) on a
headset and a **PC-debug-only** synthetic key elsewhere.

Two cautions learned the hard way in the same session:

- A synthetic keystroke goes to the **foreground** window. Unguarded, it types
  ESC into whatever the user has in front of them. The debug path now refuses
  unless the foreground window belongs to the game's own process.
- The key-release must not be driven from `Present`. During the movie,
  `Present` ticked 2.5 s apart and the ESC was held down that long — long
  enough for the game to see repeated presses. The release now runs on its own
  short-lived thread (120 ms).

- `Docs/FutureGames/README.md` is titled "three more classic RTS titles" and
  lists **four** games in its table (SWGB, RA2, StarCraft BW, TibSun). Its own
  §3 ranks four. Harmless.
- `XRAPI_V0_4_DESC.md` §2's desktop fallback is `D:\xrtemp`; `WINLATORXR_DESC.md`
  says `<current drive>:/xrtemp`. For our implementation, derive the drive from
  our own module path — that is what `WXRKeyboard` does and it is the only
  version that works on a device where `Z:` exists but the desktop test box has
  no `D:`.
