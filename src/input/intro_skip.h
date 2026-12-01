// AOEII-WXR - skip the startup movies.
//
// Why it exists: AoE2 1.0c plays AVIs from Avi\ at startup and there is no
// config file or command-line switch for them. The codec (Indeo IV50) is
// absent, so the player sits on a black frame or exits. Removing the folder is
// worse than useless: measured, the game creates its device, presents one frame
// and then blocks forever on the missing movie, black.
//
// HOW THE MOVIE IS ACTUALLY DISMISSED (measured 2026-11-30 on the desktop):
//
//   The movie runs in its own window (class AVIWnd32) owned by the
//   Video-for-Windows player and is pumped by GetMessageA. While it is up the
//   game calls GetKeyboardState ZERO times - so writing the keyboard state
//   array does nothing, which is why a KeyPulse does not skip the intro.
//
//   What works is a MESSAGE: PostMessage(WM_KEYDOWN, VK_RETURN) plus a click,
//   sent to that window. It needs no focus and no input transport, so it works
//   in the container as well as on the desktop, and it works in passive mode.
//
// The InputAPI left click is kept ONLY as a fallback, and only when the intro is
// still up after six seconds: on the headset it is the one transport already
// proven, and it costs a couple of menu clicks if the posted message turns out
// not to arrive.
//
// Deliberately driven by its own clock, not by Present: while the movie plays
// there are no frames at all, so anything hung off Present can never run. That
// is the same trap the EULA dialog had.

#pragma once

namespace wxr {

// Decide the transport, write the InputAPI handshake files if this is a
// headset, and start the EULA dismisser. Called from DllMain; does no sends.
//
// passive: no InputAPI client at all (no version file, no outbound packets).
// The posted-message skip still runs - otherwise passive mode cannot reach a
// menu, because the licence dialog appears before any device exists.
void IntroSkipInit(bool passive);

// Report the GAME's own mode (the size it asked DirectDraw for), from the
// CreateDevice/Reset hooks. The startup movie is 640x480 and the menu is
// 800x600, so this is how the skip knows when to stop poking - the canvas
// override does not change these numbers, and a timer cannot know.
void IntroSkipNoteMode(unsigned w, unsigned h);

// Called from Present. Arms the skip, 2 s after the first presented frame, so
// the window exists and the movie has started. Also driven from a thread.
void IntroSkipTick();

// Best effort: remove input_version. DLL_PROCESS_DETACH may not run on device
// (BUG_FIXES #19), so nothing depends on this.
void IntroSkipShutdown();

}  // namespace wxr
