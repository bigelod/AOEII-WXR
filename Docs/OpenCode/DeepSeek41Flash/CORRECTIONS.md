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

> **Status 2026-12-17 — historical register, kept for citation.** This file was
> written 2026-11-20 → 2026-12-02 and is not the current state. Current truth
> is `STATE_OF_PLAY.md`; TinselAlpha's `DIVERGENCES.md` T1–T10 has the full
> status mapping. Summary: still live C4, C5, C7, C10, C12, C13, C14, C15,
> C16–C18, C19, C20, C21, C22; resolved/superseded C2a (state hook, not
> `keybd_event`; match detection now resolution + sustained presents), C2b
> (read channel ruled unnecessary — T4), C2c (moot while menus pass
> `MODE_VR=0`), C11 (intro skip now posted messages to `AVIWnd32`, C12). No C9
> exists in the original numbering; it is not renumbered.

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

## C12. The startup movie is a MESSAGE problem, not a keyboard-state problem

Measured 2026-11-30 on the desktop, and it overrides the "send ESC" reasoning in
C11:

- The movie runs in its **own window** (`class AVIWnd32`, 320x240), created by
  the Video-for-Windows player, and the **game window is not the movie**.
- While the movie is up, the game calls **`GetKeyboardState` zero times**. Its
  AVI window pumps `GetMessageA` continuously.
- Therefore: writing the keyboard-state array (`KeyPulse`) **cannot** skip the
  intro, and neither can a key sent through InputAPI (measured: `K,9` and `K,36`
  both ignored). The runtime's *own* Enter works because it injects into the
  **message queue**.
- What works in-process, with no focus and no input transport, is
  `PostMessage(WM_KEYDOWN, VK_RETURN)` + a click to that window. Verified on
  both titles: the intro clears in ~2 pokes, before the click fallback fires,
  and it clears in **passive mode too**.

So `intro_skip.cpp` posts messages. The InputAPI click survives only as a
fallback for a headset where posted messages turn out not to land, and only
after six seconds.

Two corollaries worth keeping:

- Anything driven by `Present` cannot skip the movies: during the movie there
  are **no frames**. The skip runs on its own thread.
- `GetKeyboardState` remains the right channel for **hotkeys** - the game does
  read it once a game is running (`keyboard-state: held 1B`), just not while the
  movie owns the screen.

## C13. "Passive" is not "no hooks": the variable it removes is the input hooks

The self-test's control run showed `CreateDevice hook=1`, `Present` hooked and a
frame texture created even with `aoe2wxr_passive.txt`. That is unavoidable and
correct: we *are* `d3d9.dll`, so the device we hand the game is the one we
wrapped. What passive actually removes is:

- the three **input** IAT installs (cursor, message, cursor-position),
- the XrApi client (no `xr: listening` line, no MODE_VR packet),
- `PointerUpdate` and `CompositeDraw`.

So the report checks those three, not "hooks installed". A summary line claiming
"0 hooks" in passive was the harness measuring the wrong thing - it was counting
the D3D9 `CreateDevice hook=1` line, which is present in every mode.

## C14. `static bool useStateBlock = -1;` silently forced the state block ON

`-1` truncated to `true`, so `if (useStateBlock < 0)` never ran, the marker file
was never read, and every frame took a `D3DSBT_ALL` snapshot - the exact cost
that was measured to starve the intro under Box64. Fixed to `static int`.

Anyone reading a log where the intro crawls on device should check for
`composite: per-frame state block ON` when no `aoe2wxr_stateblock.txt` exists.
## C15. The game's menu stops presenting, so anything drawn in `Present` freezes

Measured 2026-11-30: after the main menu settles, `Present` is not called again
- not on mouse movement, not on hover. The counters stop at ~180 frames and stay
there for the rest of the session.

Consequences:

- The table, the pointer, the crosshair and the sync pixel are all inside
  `Present`, so at a menu they are a single frozen frame. The owner's "stuck
  table" is this, not a camera bug.
- A head-pose yaw test with the idle pump OFF shows exactly one `camera:` line;
  with the pump ON it shows one per second and `fwd` tracks the quaternion.

The idle pump (`aoe2wxr_freerun.txt`, set by the launcher) presents in the
game's silence: 120 ms after the last game present, ~70 Hz, under the same
critical section as `Hooked_Present` and `Hooked_Reset`. The game's own presents
are untouched and still counted separately.

Do not "fix" this by presenting every frame unconditionally: that fights the
game's own present during play. The 120 ms gap is the whole design.
## C16. `DdrawCustomWidth/Height` does nothing here; `DdrawOverride*` gives a bigger canvas but does NOT scale the game

Measured 2026-11-30 on the desktop with DxWrapper 1.7.8400.25, base game, the
game configured at 800x600:

| `dxwrapper.ini` | `CreateDevice` | Result |
|---|---|---|
| `[d3d9] CustomDisplay=1280x1024` (what the launcher used to write) | 800x600 | ignored entirely |
| `[Dd7to9] DdrawCustomWidth/Height=1400x1400` | 800x600 | ignored entirely |
| `[Dd7to9] DdrawOverrideWidth/Height=1400x1400` | 1400x1400 | device is the right size, game **draws 1:1 in the top-left corner** and never leaves the startup movies |
| `[Dd7to9] DdrawOverrideWidth/Height=1400x1050` | 1400x1050 | same: the movie renders 640x480 in the corner of the bigger backbuffer |
| `[Dd7to9] DdrawOverrideWidth/Height=1280x1024` | 1280x1024 | same, no mode switch, no menu |
| `[Dd7to9] DdrawUseNativeResolution=1` | 1920x1080 | same |

What follows, and it is the important part:

- **The keys we documented as "the way to force a resolution" were wrong.**
  `CustomDisplayWidth/Height` under `[d3d9]` had no effect at all in every test.
- **`DdrawOverride*` does not scale the game.** It enlarges the D3D9 device; the
  game keeps drawing at its own mode into the top-left. A screenshot at
  1400x1050 shows the Microsoft logo at 640x480 in the corner of a black
  1400x1050 frame.
- **No `Reset:` line appears at all** with an override, i.e. the game never
  performs the 640x480 -> 800x600 mode switch that its startup depends on. It
  sits on the movies forever (45 s measured). Substituting short, valid AVIs
  does not help; the mode switch itself is what fails.
- Therefore a 1400x1400 canvas cannot be obtained through the wrapper's
  configuration. It would require **our own swap chain** presenting at
  1400x1400 with the game's frame scaled into it - a different presentation
  architecture, not a setting.
## C17. A bigger backbuffer cannot reach the display: Dd7to9 owns the present

Decisive test, 2026-11-30. With our `CreateDevice`/`Reset` hooks forcing a
1920x1080 backbuffer for an 800x600 game (`aoe2wxr_canvas.txt`), and the composite
clearing the whole canvas pure red and drawing nothing:

- the red region on screen measured **exactly 800x600** (x=0..792, y=0..592 with
  8-pixel sampling), i.e. the game's own mode, not the backbuffer we created;
- `GetBackBuffer` reported 1920x1080, the window client was 1920x1080, the
  viewport was set to 1920x1080, the scissor test was off, and `Present` was
  called with NULL src/dst.

So the swap chain we enlarged is real, our drawing lands in it, and then
**Dd7to9 presents only the game's rectangle of it**. Nothing we draw outside the
game's own mode survives to the window, whatever we set in `dxwrapper.ini`.

Two traps that cost hours on the way to that answer, both worth remembering:

- **The viewport was still 800x600**, so our quad was clipped to it while we
  blamed the wrapper. The composite now sets and restores the viewport and
  scissor explicitly.
- **PrintWindow captures are misleading** while the game holds the display at
  800x600; measure inside the process (`sizes:` line) rather than from a
  screenshot.

Consequence: a 1400x1400 canvas requires a **swap chain of our own** - a second
window in the same process with its own D3D9 device, presenting the composited
frame, while the game's window is hidden. That is one extra Present and one
texture copy per frame, no second process and no IPC. Whether WinlatorXR
captures such a window is the open question, and it is a one-run experiment.
## C18. On the device it is ALWAYS exclusive fullscreen - assume that, not a window

Every device log says `CreateDevice: ... windowed=0`, in every run, whatever
`dxwrapper.ini` contains (the container does not honour our file). That is the
normal state of the hardware, not a failure.

What follows:

- **There is no client rect to win on device.** The window-size corrections
  (`ResizeGameWindow`, `KeepWindowAtCanvasSize`) are now skipped when the device
  is fullscreen; they only matter on the desktop, where the game really is
  windowed.
- **The display mode is the output.** In fullscreen, Present flips the whole
  backbuffer to the display; the capture follows the mode the presenter sets.
  So the 1400x1400 question is "what display mode does Dd7to9 set", not "how big
  is the window".
- **The additional-swap-chain canvas is therefore moot on device.** It exists,
  it creates and presents without error (10 of 10 on the desktop), but with no
  window to fill it cannot change what is captured.

Measured consequence: Dd7to9 sets the mode from the game's own request - the
game's maximum is 1280x1024 - so 1280x1024 is the quality ceiling on device.
Nothing in our layer can raise it, because the layer below owns the mode.

The self test now REPORTS `windowed / fullscreen` instead of failing on it, and
prints `FULLSCREEN (expected on device)`. A device run must not be red for being
in the state the device is always in.
## C19. `WSAStartup` in `DllMain` kills `age2_x1` before it makes a device

Device run, 2026-11-30, ten configurations. The bisect is exact:

| Configuration | `age2_x1` result |
|---|---|
| MOD OFF (passive) | reaches `CreateDevice: 800x600`, plays the movie, menu |
| MOD ON + nohooks | dies at ~2.0 s, `Present frames total: 0`, no `Direct3DCreate9` |
| MOD ON (active) | same, ~2.0 s |

Passive differs from the other two in exactly one early action: it starts **no
InputAPI client**. Active and nohooks both call `WSAStartup` and write the
handshake files from `IntroSkipInit`, which runs inside `DllMain` - under the
loader lock. `WSAStartup` is not loader-safe, and Wine's loader does not forgive
it the way Windows often does.

Fix: the socket setup and the handshake write now happen at the top of the skip
thread, off the loader lock. Nothing else about the InputAPI path changed.

This also retires the earlier "two wrappers" theory for the device: the owner
never copied `dxwrapper-1.7` there, and passive proves the game itself is fine
on that container.
## C20. Menus do not answer InputAPI clicks; they answer posted messages

Device run, 2026-11-30. The owner pulled the trigger repeatedly at the title
screen and nothing happened, while the cursor warped perfectly.

The log settles it:

```
inputapi: LEFT click sent          46 times
msg(...): L-down                   3, all from the intro skip at 3.2-4.8 s
```

Forty-six clicks left the mod and **zero** button messages reached the game's
message pump. The same injection commands units in a match, so it is the MENU
that ignores it, not the transport.

Fix: the pointer now chooses the channel by whether the game is presenting.
`AeGameIdle()` is true when the last *game* present is older than 250 ms - the
menu case - and then the click is a posted `WM_LBUTTONDOWN`/`WM_LBUTTONUP` at
the game pixel, the same mechanism that dismisses the startup movies. In a match
it stays on InputAPI, which is proven there. Verified on the desktop:
`pointer: LEFT click POSTED ... (0,0)` followed by `msg(peek): L-down`.
## C21. Independent confirmation: posted messages are how input reaches these games

`D:\Daven Bigelow\Documents\GitHub\WXRKeyboard` (the owner's on-screen keyboard for
WinlatorXR) states its approach plainly: it inserts input "from the Android side
... rather than within Wine via SendKeys (which may not work with many games and
apps)" - and its implementation `PostMessage`s `WM_KEYDOWN`/`WM_KEYUP` to
`GetForegroundWindow()`.

That is the same conclusion we reached the hard way with AoE2 (InputAPI keys
ignored, posted messages accepted), and it is now the rule for this port:

- keys -> posted `WM_KEYDOWN`/`WM_KEYUP` (`KeyTap`) plus a state pulse;
- menu clicks -> posted `WM_LBUTTONDOWN`/`UP`;
- movie skip -> posted `WM_KEYDOWN VK_RETURN` + click;
- InputAPI stays for mouse BUTTONS in a match, where it is proven.

Reference peers are checked before inventing a channel.
## C22. The runtime's own source: what VR actually captures, and why keys failed

Read from `WinlatorXR-private` (`GLRenderer.java`, `XrRenderer.java`,
`XrVersion05.java`) on 2026-11-30.

**1. VR draws ONE window - the last one collected.** `GLRenderer.renderWindows`:

```java
boolean singleWindow = forceFullscreen;
if (fullscreen && !renderableWindows.isEmpty()) { ... singleWindow = true; }
if (singleWindow) { RenderableWindow window = renderableWindows.get(size()-1); ... }
```

`collectRenderableWindows` walks the window tree depth-first and appends, so the
last entry is the last window created/topmost in the tree. The XrRenderer comment
next to it says it plainly: *"VR and immersive draw the game window alone"*, and
*"in VR the screen is stretched over the whole view"*.

Consequence: a window of OURS, created after the game's, is a candidate for what
the headset shows. That is the only remaining route to a 1400x1400 canvas, and
`src/probe_window.cpp` tests it with a magenta window behind
`aoe2wxr_probe.txt`.

**2. `K,<codes>` sets X11 keys on the FOCUSED window.** `XrVersion05` does
`keyboard.setKeyPress(id, 0); Thread.sleep(50); keyboard.setKeyRelease(id)` on
the XServer. If the game's window is not the X input focus, those keys go
elsewhere - which is exactly what we measured (`K,9`, `K,36` ignored) while
posted Win32 messages worked, because posts do not care about focus.

**3. `M,<left>,<right>,<middle>,<scrollUp>,<scrollDown>` sets X11 pointer
buttons** on the server. Those reach whichever window is under the pointer, which
is why warping worked and why clicks are fine under the cursor but not when the
menu expects focus.

**4. Shortcut options matter.** `forceFullscreen` (shortcut extra) sets
`forceFullscreenWMClass = shortcut.wmClass`, and `fitWindow` scales a lone
window up to the screen. Both are the runtime's job, not ours - worth using
rather than reimplementing.