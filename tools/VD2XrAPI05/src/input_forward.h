// InputAPI -> Windows SendInput translation.
//
// This is used ONLY by the optional -forward-input path: the relay receives
// XServer keycodes / mouse buttons from a mod on 7728 and, when explicitly
// asked, sends them to Windows. Tracking never goes through this file.
//
// The X keycode numbering follows the XServer/X11 table used by
// XeRxKEYs' XKeycode.cs. Only codes that fit Java's Byte.parseByte range
// (-128..127) can arrive, so the table covers 9..127.

#pragma once

#include <string>
#include <vector>

namespace wxr {

struct KeyMapping {
  int xcode;
  unsigned short vk;
  bool extended;
  const char* name;
};

const KeyMapping* LookupXKey(int xcode);

// "KEY_NONE" when there is no mapping, otherwise the table's name.
const char* XKeyName(int xcode);

// Press every mapped key together, hold 50 ms, release together. Unknown codes
// are skipped and named in the summary. Returns false when nothing was sent.
bool ForwardKeyCodes(const std::vector<int>& codes, std::string& summary);

// Press the true mouse buttons, send any wheel ticks, hold 50 ms, release.
// Returns false when all five values were false or SendInput failed.
bool ForwardMouseButtons(bool left, bool right, bool middle, bool scroll_up,
                         bool scroll_down, std::string& summary);

}  // namespace wxr
