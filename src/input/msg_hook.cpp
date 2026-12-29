#include "msg_hook.h"

#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "../log.h"
#include "cursor_hook.h"
#include "mouse_probe.h"

namespace wxr {
namespace {

extern "C" int AeInGame();  // 1 = a match is running, 0 = menu/modal

// ---------------------------------------------------------------- function types

typedef BOOL(WINAPI* PFN_PeekMessageA)(LPMSG, HWND, UINT, UINT, UINT);
typedef BOOL(WINAPI* PFN_GetMessageA)(LPMSG, HWND, UINT, UINT);
typedef SHORT(WINAPI* PFN_GetKeyState)(int);
typedef SHORT(WINAPI* PFN_GetAsyncKeyState)(int);
typedef BOOL(WINAPI* PFN_GetKeyboardState)(PBYTE);
typedef BOOL(WINAPI* PFN_SetCursorPos)(int, int);

PFN_PeekMessageA g_realPeek = NULL;
PFN_GetMessageA g_realGet = NULL;
PFN_GetKeyState g_realGetKeyState = NULL;
PFN_GetAsyncKeyState g_realGetAsyncKeyState = NULL;
PFN_GetKeyboardState g_realGetKeyboardState = NULL;
PFN_SetCursorPos g_realSetCursorPos = NULL;
typedef BOOL(WINAPI* PFN_SetForegroundWindow)(HWND);
PFN_SetForegroundWindow g_realSetForeground = NULL;

void* g_slotPeek = NULL;
void* g_slotGet = NULL;

long g_mouseMsgs = 0;
long g_keyMsgs = 0;
long g_keyPolls = 0;
bool g_loggedRects = false;

// ---------------------------------------------------------------- held keys
//
// InputAPI keyboard does NOT reach this game: measured with K,9 (ESC) and K,36
// (Enter), both ignored, while the runtime's own key injection works. What the
// game does read is its key array through GetKeyboardState - "keyboard-state:
// held 1B" in an earlier log came from that call - so writing that array is the
// authoritative way to press a key.
//
// The table is consulted by all three state APIs. A game that mixes them would
// otherwise see a key down on one and up on another in the same frame.
struct Pulse {
  int vk;
  DWORD until;  // wall clock, not a counter - see PulseHeld
};
Pulse g_pulses[8] = {0};

// Continuously held keys (thumbstick map scroll), set/cleared by the caller.
// Separate from the timed pulses because these have no expiry: the stick's
// own state is the clock, and the caller guarantees release.
volatile LONG g_hold[256] = {0};
DWORD g_holdLastPost[256] = {0};  // last WM_KEYDOWN post for auto-repeat

// True while vk is being held (by a timed pulse or by KeyHold).
//
// The pulse hold expires by CLOCK, not by calls. It was a countdown consumed by
// GetKeyboardState at first, which is a trap: a game that reads keys through
// GetAsyncKeyState alone would never consume it and the key would be held for
// the rest of the session. Time is the only thing all three APIs agree on.
bool PulseHeld(int vk) {
  const int k = vk & 0xFF;
  if (k >= 0 && k < 256 && g_hold[k] != 0) return true;
  const DWORD now = GetTickCount();
  for (int i = 0; i < 8; ++i)
    if (g_pulses[i].vk == k && (LONG)(g_pulses[i].until - now) > 0) return true;
  return false;
}

// ---------------------------------------------------------------- gameplay key filter
//
// Owner, 2026-12-18: during gameplay ignore ENTER, SPACE, X, Y, A, B so the
// controller's XrAPI face buttons can be used without triggering the game's
// normal keyboard behaviour for those keys. Menus still receive them (so
// typing/navigation works outside a match). Filter both the state APIs and the
// message queue: the game may read keys through either path.
bool IsGameplayBlockedVk(int vk) {
  switch (vk & 0xFF) {
    case VK_RETURN:
    case VK_SPACE:
    case 'X': case 'Y': case 'A': case 'B':
      return true;
    default:
      return false;
  }
}

int BlockedCharToVk(WPARAM ch) {
  switch (ch & 0xFFFF) {
    case '\r': case '\n': return VK_RETURN;
    case ' ': return VK_SPACE;
    case 'x': case 'X': return 'X';
    case 'y': case 'Y': return 'Y';
    case 'a': case 'A': return 'A';
    case 'b': case 'B': return 'B';
    default: return 0;
  }
}

void NoteFilteredKey(int vk) {
  static DWORD lastLog = 0;
  const DWORD now = GetTickCount();
  if (now - lastLog > 500) {
    lastLog = now;
    Log("key-filter: gameplay ignores vk=0x%02X", vk & 0xFF);
  }
}

bool GameplayKeyBlocked(int vk) {
  return IsGameplayBlockedVk(vk) && AeInGame() != 0;
}

bool MsgIsBlocked(MSG* m) {
  if (!m) return false;
  switch (m->message) {
    case WM_KEYDOWN:
    case WM_KEYUP:
    case WM_SYSKEYDOWN:
    case WM_SYSKEYUP:
      if (GameplayKeyBlocked((int)m->wParam)) {
        NoteFilteredKey((int)m->wParam);
        return true;
      }
      return false;
    case WM_CHAR:
    case WM_SYSCHAR: {
      const int vk = BlockedCharToVk(m->wParam);
      if (vk != 0 && GameplayKeyBlocked(vk)) {
        NoteFilteredKey(vk);
        return true;
      }
      return false;
    }
    default:
      return false;
  }
}

// ---------------------------------------------------------------- logging

const char* MouseName(UINT id) {
  switch (id) {
    case WM_MOUSEMOVE:     return "move";
    case WM_LBUTTONDOWN:   return "L-down";
    case WM_LBUTTONUP:     return "L-up";
    case WM_RBUTTONDOWN:   return "R-down";
    case WM_RBUTTONUP:     return "R-up";
    case WM_MBUTTONDOWN:   return "M-down";
    case WM_MBUTTONUP:     return "M-up";
    case WM_LBUTTONDBLCLK: return "L-dbl";
    case WM_RBUTTONDBLCLK: return "R-dbl";
    default:               return NULL;
  }
}

const char* KeyName(UINT id) {
  switch (id) {
    case WM_KEYDOWN:    return "key-down";
    case WM_KEYUP:      return "key-up";
    case WM_CHAR:       return "char";
    case WM_SYSKEYDOWN: return "syskey-down";
    case WM_SYSKEYUP:   return "syskey-up";
    case WM_SYSCHAR:    return "syschar";
    default:            return NULL;
  }
}

// The window rect is the other half of any coordinate conversion, so record it
// once rather than assuming a borderless fullscreen window at (0,0).
void LogRectsOnce(HWND hwnd) {
  if (g_loggedRects || !hwnd) return;
  g_loggedRects = true;

  RECT c, w;
  ZeroMemory(&c, sizeof(c));
  ZeroMemory(&w, sizeof(w));
  const bool okC = GetClientRect(hwnd, &c) != 0;
  const bool okW = GetWindowRect(hwnd, &w) != 0;
  POINT origin = {0, 0};
  ClientToScreen(hwnd, &origin);

  Log("rects: client=%dx%d (ok=%d) window=(%ld,%ld)-(%ld,%ld) (ok=%d) "
      "clientOrigin=(%ld,%ld) screen=%dx%d",
      c.right - c.left, c.bottom - c.top, okC ? 1 : 0, w.left, w.top, w.right,
      w.bottom, okW ? 1 : 0, origin.x, origin.y, GetSystemMetrics(SM_CXSCREEN),
      GetSystemMetrics(SM_CYSCREEN));
}

void NoteMsg(const MSG* m, const char* via) {
  if (!m) return;

  const char* mouse = MouseName(m->message);
  const char* key = KeyName(m->message);
  if (!mouse && !key) return;

  LogRectsOnce(m->hwnd);

  if (mouse) {
    const long n = InterlockedIncrement(&g_mouseMsgs);
    // Clicks are rare and always interesting; moves are not.
    const bool click = m->message != WM_MOUSEMOVE;
    if (click || Verbose() || n <= 10)
      Log("msg(%s): %s pt=(%d,%d) n=%ld", via, mouse,
          (int)(short)LOWORD(m->lParam), (int)(short)HIWORD(m->lParam), n);
    return;
  }

  const long n = InterlockedIncrement(&g_keyMsgs);
  // A key the player presses must be visible without turning verbose on - it
  // is how the button table gets built. Modifier state is included because
  // Shift-queueing matters for every order.
  const bool down = (m->message == WM_KEYDOWN || m->message == WM_SYSKEYDOWN);
  if (down || Verbose() || n <= 10) {
    const int sc = (int)((m->lParam >> 16) & 0xFF);
    Log("msg(%s): %s vk=0x%02X (%u) scan=0x%02X repeat=%d", via, key,
        (unsigned)m->wParam, (unsigned)m->wParam, sc,
        (int)(m->lParam & 0xFFFF));
  }
}

// One line per key the game polls while it is down, rate-limited per key so a
// held key does not flood the log. This is "the keys the player sent, as the
// game sees them", which is the only form that matters for input design.
DWORD g_lastKeyLog[256] = {0};

void NotePoll(const char* api, int vk, SHORT state) {
  if (!state) return;
  const long n = InterlockedIncrement(&g_keyPolls);
  if (n <= 20 || !Verbose()) {
    // fall through to the rate-limited line below
  }
  const DWORD now = GetTickCount();
  const unsigned idx = (unsigned)vk & 0xFF;
  if (now - g_lastKeyLog[idx] < 500) return;
  g_lastKeyLog[idx] = now;
  Log("poll(%s): vk=0x%02X (%u) state=0x%04X", api, (unsigned)vk & 0xFF,
      (unsigned)vk & 0xFF, (unsigned short)state);
}

// ---------------------------------------------------------------- hooks

BOOL WINAPI Hooked_PeekMessageA(LPMSG msg, HWND wnd, UINT min, UINT max,
                                UINT remove) {
  if (!g_realPeek) return FALSE;
  for (;;) {
    const BOOL got = g_realPeek(msg, wnd, min, max, remove);
    if (!got) return got;
    if (!MsgIsBlocked(msg)) {
      NoteMsg(msg, "peek");
      return got;
    }
    // Blocked gameplay key: consume it and fetch the next message when the
    // caller asked to remove. PM_NOREMOVE gets FALSE rather than exposing it;
    // the game's pump always uses PM_REMOVE.
    if ((remove & PM_REMOVE) == 0) return FALSE;
  }
}

BOOL WINAPI Hooked_GetMessageA(LPMSG msg, HWND wnd, UINT min, UINT max) {
  if (!g_realGet) return (BOOL)-1;
  for (;;) {
    const BOOL got = g_realGet(msg, wnd, min, max);
    if (got == -1 || got == 0) return got;
    if (!MsgIsBlocked(msg)) {
      NoteMsg(msg, "get");
      return got;
    }
  }
}

SHORT WINAPI Hooked_GetKeyState(int vk) {
  const SHORT r = g_realGetKeyState ? g_realGetKeyState(vk) : 0;
  if (GameplayKeyBlocked(vk)) {
    if (r & 0x8000) NoteFilteredKey(vk);
    return 0;
  }
  NotePoll("GetKeyState", vk, r);
  if (PulseHeld(vk)) return (SHORT)(r | 0x8000);
  return r;
}

SHORT WINAPI Hooked_GetAsyncKeyState(int vk) {
  const SHORT r = g_realGetAsyncKeyState ? g_realGetAsyncKeyState(vk) : 0;
  if (GameplayKeyBlocked(vk)) {
    if (r & 0x8000) NoteFilteredKey(vk);
    return 0;
  }
  NotePoll("GetAsyncKeyState", vk, r);
  if (PulseHeld(vk)) return (SHORT)(r | 0x8000);
  return r;
}

BOOL WINAPI Hooked_GetKeyboardState(PBYTE out) {
  const BOOL r = g_realGetKeyboardState ? g_realGetKeyboardState(out) : FALSE;
  // Overlay any keys we are holding. Done after the real call, so ours wins,
  // and we report success even if the real call failed: on WinlatorXR the game
  // window is frequently not the foreground window, GetKeyboardState returns
  // FALSE, and the game would otherwise read an empty array.
  bool injected = false;
  if (out) {
    if (AeInGame() != 0) {
      static const int kBlockedKeys[] = {VK_RETURN, VK_SPACE, 'X',
                                         'Y',       'A',        'B'};
      for (int i = 0; i < (int)(sizeof(kBlockedKeys) / sizeof(int)); ++i) {
        const int k = kBlockedKeys[i] & 0xFF;
        if (out[k] & 0x80) NoteFilteredKey(k);
        out[k] = 0;
      }
    }
    // Continuously held keys (stick-scroll arrows) plus timed pulses. The
    // held table is indexed by VK directly, so all 256 are overlaid; pulses
    // are sparse and live in their own slot table.
    for (int k = 1; k < 256; ++k) {
      if (g_hold[k] != 0) {
        out[k] = 0x80;
        injected = true;
      }
    }
    for (int i = 0; i < 8; ++i) {
      if (PulseHeld(g_pulses[i].vk)) {
        out[g_pulses[i].vk & 0xFF] = 0x80;
        injected = true;
      }
    }
    MouseProbeOnKeyboardState(out);
  }
  if ((r || injected) && out && Verbose()) {
    // Only the keys a game of this era actually binds, so the line stays
    // readable. Bit 0x80 = held.
    static const int kInteresting[] = {VK_SHIFT, VK_CONTROL, VK_MENU, VK_ESCAPE,
                                       VK_RETURN, VK_SPACE, VK_LEFT, VK_RIGHT,
                                       VK_UP, VK_DOWN, VK_F1, VK_F10};
    char buf[256] = {0};
    int n = 0;
    for (int i = 0; i < (int)(sizeof(kInteresting) / sizeof(int)); ++i) {
      const int k = kInteresting[i];
      if (out[k] & 0x80) {
        char one[16];
        _snprintf_s(one, sizeof(one), _TRUNCATE, " %02X", k);
        strncat_s(buf, sizeof(buf), one, _TRUNCATE);
        ++n;
      }
    }
    if (n) Log("keyboard-state: held%s", buf);
  }
  return (r || injected) ? TRUE : FALSE;
}

// ------------------------------------------------- display mode and focus
//
// The game asks Windows for 800x600 / 640x480 and leaves the desktop there, even
// with a windowed D3D9 device. On a multi-monitor desktop that reflows every
// window - the owner's Quest virtual display moves, the IDE loses focus, and a
// test run costs them their workspace.
//
// We are a d3d9 proxy presenting into a WINDOW, so the desktop mode is not ours
// to change. Swallow the request and report success: the game believes it
// switched, Dd7to9 keeps its windowed device, and nothing on the desktop moves.
volatile LONG g_displayChanges = 0;

LONG WINAPI Hooked_ChangeDisplaySettingsA(DEVMODEA* dm, DWORD flags) {
  (void)flags;
  if (InterlockedIncrement(&g_displayChanges) == 1) {
    Log("display: ChangeDisplaySettingsA(%lux%lu) swallowed - the desktop "
        "stays put (we present into a window)",
        dm ? (unsigned long)dm->dmPelsWidth : 0ul,
        dm ? (unsigned long)dm->dmPelsHeight : 0ul);
  }
  return DISP_CHANGE_SUCCESSFUL;
}

LONG WINAPI Hooked_ChangeDisplaySettingsW(DEVMODEW* dm, DWORD flags) {
  (void)flags;
  if (InterlockedIncrement(&g_displayChanges) == 1) {
    Log("display: ChangeDisplaySettingsW(%lux%lu) swallowed - the desktop "
        "stays put",
        dm ? (unsigned long)dm->dmPelsWidth : 0ul,
        dm ? (unsigned long)dm->dmPelsHeight : 0ul);
  }
  return DISP_CHANGE_SUCCESSFUL;
}

// SetForegroundWindow, declined on request. A desktop test run should not take
// focus from whatever the owner is working in; the mod posts its input, and the
// pointer is warped, so the game does not need focus to be driven.
bool g_nofocus = false;

BOOL WINAPI Hooked_SetForegroundWindow(HWND w) {
  if (g_nofocus) {
    static bool told = false;
    if (!told) {
      told = true;
      Log("focus: SetForegroundWindow declined (aoe2wxr_nofocus.txt) - the "
          "desktop keeps focus");
    }
    return TRUE;
  }
  return g_realSetForeground ? g_realSetForeground(w) : FALSE;
}

BOOL WINAPI Hooked_SetCursorPos(int x, int y) {
  const BOOL r = g_realSetCursorPos ? g_realSetCursorPos(x, y) : FALSE;
  if (Verbose()) Log("game: SetCursorPos(%d,%d) -> %d", x, y, r);
  return r;
}

// ---------------------------------------------------------------- patch table

struct PatchTarget {
  const char* name;
  void* replacement;
  void** real;
  void** slot;
};

int PatchUser32() {
  BYTE* base = (BYTE*)GetModuleHandleA(NULL);
  if (!base) return 0;

  IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
  IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;

  const IMAGE_DATA_DIRECTORY& dir =
      nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  if (!dir.VirtualAddress) return 0;

  PatchTarget targets[10] = {
      {"PeekMessageA", (void*)&Hooked_PeekMessageA, (void**)&g_realPeek,
       &g_slotPeek},
      {"GetMessageA", (void*)&Hooked_GetMessageA, (void**)&g_realGet,
       &g_slotGet},
      {"GetKeyState", (void*)&Hooked_GetKeyState, (void**)&g_realGetKeyState,
       NULL},
      {"GetAsyncKeyState", (void*)&Hooked_GetAsyncKeyState,
       (void**)&g_realGetAsyncKeyState, NULL},
      {"GetKeyboardState", (void*)&Hooked_GetKeyboardState,
       (void**)&g_realGetKeyboardState, NULL},
      {"SetCursorPos", (void*)&Hooked_SetCursorPos, (void**)&g_realSetCursorPos,
       NULL},
      {"ChangeDisplaySettingsA", (void*)&Hooked_ChangeDisplaySettingsA, NULL,
       NULL},
      {"ChangeDisplaySettingsW", (void*)&Hooked_ChangeDisplaySettingsW, NULL,
       NULL},
      {"SetForegroundWindow", (void*)&Hooked_SetForegroundWindow,
       (void**)&g_realSetForeground, NULL},
  };
  int patched = 0;

  IMAGE_IMPORT_DESCRIPTOR* imp =
      (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress);

  for (; imp->Name; ++imp) {
    const char* dll = (const char*)(base + imp->Name);
    if (_stricmp(dll, "USER32.dll") != 0) continue;
    if (!imp->OriginalFirstThunk) continue;

    IMAGE_THUNK_DATA* oft =
        (IMAGE_THUNK_DATA*)(base + imp->OriginalFirstThunk);
    IMAGE_THUNK_DATA* ft = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);

    for (; oft->u1.Function; ++oft, ++ft) {
      if (oft->u1.Function & IMAGE_ORDINAL_FLAG) continue;
      IMAGE_IMPORT_BY_NAME* nm =
          (IMAGE_IMPORT_BY_NAME*)(base + oft->u1.AddressOfData);
      const char* fn = (const char*)nm->Name;
      if (!fn || !fn[0]) continue;

      for (int i = 0; i < 10; ++i) {
        // The table may be shorter than the loop bound; a NULL name here is
        // what wedged DllMain when three entries were added (strcmp on NULL).
        if (!targets[i].name) continue;
        if (strcmp(fn, targets[i].name) != 0) continue;

        if ((void*)ft->u1.Function == targets[i].replacement) {
          if (targets[i].slot) *targets[i].slot = &ft->u1.Function;
          ++patched;
          break;
        }

        DWORD old = 0;
        if (!VirtualProtect(&ft->u1.Function, sizeof(void*), PAGE_READWRITE,
                            &old)) {
          Log("msg: VirtualProtect failed for %s err=%lu", fn, GetLastError());
          break;
        }
        *targets[i].real = (void*)ft->u1.Function;
        ft->u1.Function = (ULONG_PTR)targets[i].replacement;
        VirtualProtect(&ft->u1.Function, sizeof(void*), old, &old);
        if (targets[i].slot) *targets[i].slot = &ft->u1.Function;
        ++patched;
        break;
      }
    }
  }
  return patched;
}

}  // namespace

void KeyPulse(int vk, int polls) {
  if (polls <= 0) polls = 1;

  // The hold is a duration, so it expires even if the game only reads keys
  // through GetAsyncKeyState. ~16 ms per "poll" is one frame at 60 Hz; a
  // minimum keeps a 1-poll pulse visible to a game that samples slowly.
  DWORD holdMs = (DWORD)polls * 16;
  if (holdMs < 40) holdMs = 40;
  const DWORD until = GetTickCount() + holdMs;
  const int k = vk & 0xFF;

  // Re-pulsing a key already held just extends the hold; otherwise take the
  // first free slot. Logged because a pulse that never shows up in the log is
  // a pulse that was never asked for, which is a different bug from one that
  // the game ignores.
  auto expired = [](const Pulse& p) {
    return (LONG)(p.until - GetTickCount()) <= 0;
  };
  for (int i = 0; i < 8; ++i) {
    if (!expired(g_pulses[i]) && g_pulses[i].vk == k) {
      g_pulses[i].until = until;
      Log("key-state: re-pulsing vk=0x%02X for %lu ms", k, (unsigned long)holdMs);
      return;
    }
  }
  for (int i = 0; i < 8; ++i) {
    if (expired(g_pulses[i])) {
      g_pulses[i].vk = k;
      g_pulses[i].until = until;
      Log("key-state: pulsing vk=0x%02X for %lu ms", k, (unsigned long)holdMs);
      return;
    }
  }
  Log("key-state: no free pulse slot for vk=0x%02X - dropped", k);
}

void PostHeldKeyMessage(int k, bool down, bool repeat) {
  const HWND w = CursorHookGameWindow();
  if (!w) return;
  const UINT scan = MapVirtualKeyA((UINT)k, MAPVK_VK_TO_VSC);
  LPARAM lp = 1 | ((LPARAM)scan << 16);
  if (down) {
    if (repeat) lp |= (1L << 30);  // previous key state: repeat, like Windows
  } else {
    lp |= (1L << 30) | (1L << 31);  // previous state + transition bits
  }
  PostMessageA(w, down ? WM_KEYDOWN : WM_KEYUP, (WPARAM)k, lp);
}

void KeyHold(int vk, bool down) {
  const int k = vk & 0xFF;
  if (k <= 0) return;
  if ((g_hold[k] != 0) == down) return;
  InterlockedExchange(&g_hold[k], down ? 1 : 0);
  g_holdLastPost[k] = GetTickCount();
  PostHeldKeyMessage(k, down, false);
  Log("key-state: hold vk=0x%02X %s", k, down ? "down" : "up");
}

void KeyHoldRepeat() {
  const DWORD now = GetTickCount();
  for (int k = 1; k < 256; ++k) {
    if (g_hold[k] == 0) continue;
    if (now - g_holdLastPost[k] < 60) continue;  // ~16 Hz auto-repeat
    g_holdLastPost[k] = now;
    PostHeldKeyMessage(k, true, true);
  }
}

void ReleaseAllHeldKeys(const char* why) {
  bool any = false;
  for (int k = 1; k < 256; ++k) {
    if (g_hold[k] == 0) continue;
    InterlockedExchange(&g_hold[k], 0);
    PostHeldKeyMessage(k, false, false);
    any = true;
    Log("key-state: releasing held vk=0x%02X (%s)", k, why ? why : "release");
  }
  if (any) Log("key-state: all held keys released (%s)", why ? why : "release");
}

int GetHeldKeys(int* out, int maxCount) {
  if (!out || maxCount <= 0) return 0;
  int n = 0;
  for (int k = 1; k < 256 && n < maxCount; ++k) {
    if (g_hold[k] != 0) out[n++] = k;
  }
  return n;
}

void KeyTap(int vk) {
  const HWND w = CursorHookGameWindow();
  if (!w) {
    Log("keytap: no game window - vk=0x%02X dropped", vk & 0xFF);
    return;
  }
  const int k = vk & 0xFF;
  const UINT scan = MapVirtualKeyA((UINT)k, MAPVK_VK_TO_VSC);
  const LPARAM down = 1 | ((LPARAM)scan << 16);
  const LPARAM up = down | (1L << 30) | (1L << 31);
  PostMessageA(w, WM_KEYDOWN, (WPARAM)k, down);
  Sleep(30);
  PostMessageA(w, WM_KEYUP, (WPARAM)k, up);
  Log("keytap: posted key vk=0x%02X (scan=0x%02X) to the game window", k, scan);
}

bool MsgHookInstall() {
  if (g_slotPeek || g_slotGet) return true;

  // Desktop courtesy: aoe2wxr_nofocus.txt keeps the game from taking focus, so
  // a test run does not steal the owner's editor on another monitor. The mod
  // posts its input and warps the pointer, so the game does not need focus to
  // be driven - but a human playing manually does, which is why it is a file.
  {
    char nf[MAX_PATH];
    _snprintf_s(nf, sizeof(nf), _TRUNCATE, "%s\\aoe2wxr_nofocus.txt",
                ModuleDir());
    g_nofocus = GetFileAttributesA(nf) != INVALID_FILE_ATTRIBUTES;
    if (g_nofocus) Log("focus: nofocus marker present - the game will not take "
                       "focus from the desktop");
  }


  const int n = PatchUser32();
  Log("msg: input IAT hooks=%d peek=%d get=%d keystate=%d async=%d "
      "kbstate=%d setpos=%d",
      n, g_realPeek ? 1 : 0, g_realGet ? 1 : 0, g_realGetKeyState ? 1 : 0,
      g_realGetAsyncKeyState ? 1 : 0, g_realGetKeyboardState ? 1 : 0,
      g_realSetCursorPos ? 1 : 0);
  return n > 0;
}

}  // namespace wxr
