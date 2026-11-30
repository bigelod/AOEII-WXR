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

}  // namespace wxr
