// AOEII-WXR - a deliberate, visible mouse probe for the PC debug build.
//
// Why it exists: over a full minute of real skirmish play the expansion showed
// NO mouse messages, NO GetCursorPos calls and no dinput.dll, while its
// keyboard clearly arrives through GetKeyboardState. So we do not know which
// channel carries the mouse, and guessing has already cost a session.
//
// This settles it by doing something a human can SEE and describe: press ESC in
// a skirmish and the mod walks the cursor in a square -
//
//     down  -> RIGHT CLICK      (does it command / attack something?)
//     right
//     up    -> LEFT CLICK       (does it de-select the villager?)
//     left  -> back to start
//
// If the game's cursor sprite follows, the game reads the OS cursor and
// synthetic motion reaches it. If nothing moves, the game is reading a device
// we have not hooked. Either answer names the next step.
//
// Injection is SendInput/mouse_event, which is DEBUG ONLY (PC_INPUT.md 5) and
// can never run on a headset: this whole module is compiled into the build but
// gated on "no Z:\\" plus the game's own window being foreground.

#pragma once

namespace wxr {

// Called from the GetKeyboardState hook with the filled key array. Detects the
// ESC down-edge and starts one probe. Cheap: one array read per call.
void MouseProbeOnKeyboardState(const unsigned char* keys);

}  // namespace wxr
