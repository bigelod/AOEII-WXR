// AOEII-WXR - where the mouse actually arrives.
//
// Measured 2026-11-29 on the base game: the owner moved the physical mouse and
// clicked "Options", and the GetCursorPos IAT hook - which installed fine -
// was called ZERO times. The base binary imports GetCursorPos but does not use
// it for the menu. What it does import, and what a 1999 DirectDraw game
// normally uses, is the message pump: PeekMessageA / GetMessageA / SetCapture /
// GetCapture / ScreenToClient.
//
// So this hooks the two message-retrieval functions in the game's own import
// table and reports the mouse messages it is actually handed. Two purposes:
//
//   1. now - confirm the channel, which decides the pointer's design;
//   2. later - the same two hooks are where a laser-pointer coordinate gets
//      written into lParam. That is supplying the state the game already reads
//      (Docs/general_wxr/PC_INPUT.md 3.2), not synthesising OS input.
//
// Logging only. Nothing is rewritten yet.

#pragma once

namespace wxr {

// Idempotent; safe from DllMain (no loader calls - the originals are read out
// of the slots being replaced).
bool MsgHookInstall();

// Write keys into the game's own GetKeyboardState buffer. This is how every
// keyboard action is delivered: InputAPI keyboard does NOT reach this game
// (measured with K,9 and K,36 while the runtime's own keys do), but the game
// reads its key array through this API, so writing it is authoritative.
//
// polls = how many GetKeyboardState calls the key stays down for. The game
// polls once per frame, so ~4 is a held key for a few frames, which is what an
// edge-detecting consumer needs to see.
void KeyPulse(int vk, int polls);

// Held key state, no expiry - the thumbstick-to-arrow-keys scroll (owner spec:
// either stick scrolls the map as held arrow keys; stuck-key discipline is the
// caller's job - call with down=false, or ReleaseAllHeldKeys, on deadzone,
// menu, pose loss and shutdown). The three hooked state APIs report it
// alongside pulses. Like a real keyboard, a held key also posts WM_KEYDOWN
// (with auto-repeat from KeyHoldRepeat, called per frame) and WM_KEYUP on
// release to the game window: x1 reads the key-state array, while the base
// game reads arrow keys from its message queue - both must work.
void KeyHold(int vk, bool down);
void KeyHoldRepeat();
void ReleaseAllHeldKeys(const char* why);
// Snapshot of the VK codes currently held by KeyHold. Returns the count copied.
int GetHeldKeys(int* out, int maxCount);

// Post a real key message (WM_KEYDOWN + WM_KEYUP) to the game window.
//
// This is the same mechanism that dismisses the startup movies, which is the
// only key delivery measured to work in this process: no focus, no input
// transport, and the game's own window procedure receives it as a message.
// A game that reads keys through messages rather than the state array (or
// through DirectInput, which neither hook can reach) still sees this.
void KeyTap(int vk);

}  // namespace wxr
