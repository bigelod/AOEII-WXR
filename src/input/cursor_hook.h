// AOEII-WXR - the pointer's foundation: an IAT hook on the game's GetCursorPos.
//
// Why this and nothing else: Stage A measured that age2_x1.exe imports
// GetCursorPos from USER32 and imports no DirectInput at all, and
// Docs/general_wxr/PC_INPUT.md 3.2 makes this the one acceptable route - supply
// the state the game already reads, in-process, rather than synthesising OS
// input. SendInput / mouse_event / SetCursorPos are debug-only under that rule
// and are not used here.
//
// Spike S1 scope: no ray, no poses. The point comes from a flag file, so the
// spike answers one question - "does the game's cursor obey this import?" -
// with nothing else in the path.
//
//   aoe2wxr_spoof.txt   absent  -> pass through, but still count the calls
//                       empty   -> centre of the client area
//                       "x y"   -> that point, in CLIENT pixels
//
// The file is re-read at most every 2 s, so a test can be moved without a
// relaunch.

#pragma once

#include <windows.h>

namespace wxr {

// Install the hook. Idempotent, and safe to call from DllMain: it needs no
// loader calls (the real function pointer is read out of the import slot
// itself), only GetModuleHandle and VirtualProtect.
bool CursorHookInstall();

// The window the game renders into, from CreateDevice's present parameters.
// The spoof point is a client coordinate for this window; without it we cannot
// convert, and the hook passes through rather than guessing.
void CursorHookSetGameWindow(HWND wnd);

// Same window, for callers that need to know whether the game or one of its own
// DIALOGS is in front. A modal dialog belongs to the same process, so a
// process check is not enough - see intro_skip.cpp.
HWND CursorHookGameWindow();

// Log the input-related modules actually loaded in this process. Diagnostic
// only. Stage A read the IMPORT TABLE and concluded "no DirectInput"; the binary
// carries the strings `DirectInputCreateEx` and `dinput.dll` next to each other,
// which is a dynamic load and invisible to that method. This answers the
// runtime question: is dinput.dll in the process at all?
void CursorHookLogModules(const char* when);

}  // namespace wxr
