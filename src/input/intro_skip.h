// AOEII-WXR - skip the startup movies, once, when the game window is up.
//
// Why it exists: AoE2 1.0c plays four AVIs from Avi\ at startup (AGE2.AVI is
// 40 MB on its own) and there is no config file or command-line switch for
// them - Avi.txt is a marker containing its own name. Removing the folder is
// worse than useless: measured, the game creates its device, presents one
// frame and then blocks forever on the missing movie, black.
//
// So the skip is a single ESC, sent once the window is drawing. Two transports,
// and which one is used is decided by whether this is a headset - not by a
// setting a player could get wrong:
//
//   Z:\ exists      -> XrApi 0.5 InputAPI, K,9, to 127.0.0.1:7728. This is the
//                      shipped path. It is the runtime's own supported input
//                      channel, and it is what Docs/general_wxr/PC_INPUT.md
//                      3.3 prescribes for discrete keys.
//   Z:\ absent      -> PC DEBUG ONLY: a synthetic ESC via keybd_event. Cannot
//                      run on a headset, because a headset always has Z:\, so
//                      the rule "impossible to enter from a headset-only
//                      session" holds by construction rather than by a flag.
//
// X11 KEY_ESC is 9 (WINLATORXR_DESC.md, InputAPI). The 50 ms press-and-release
// is the runtime's, not ours, which is exactly right for a one-shot key.

#pragma once

namespace wxr {

// Decide the transport and write the InputAPI handshake files if this is a
// headset. Called from DllMain; does no sends.
void IntroSkipInit();

// Called from Present. Fires once, ~2 s after the first presented frame, so the
// window exists and the movie has started.
void IntroSkipTick();

// Best effort: remove input_version. DLL_PROCESS_DETACH may not run on device
// (BUG_FIXES #19), so nothing depends on this.
void IntroSkipShutdown();

}  // namespace wxr
