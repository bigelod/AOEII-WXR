#include "msg_hook.h"

#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "../log.h"
#include "mouse_probe.h"

namespace wxr {
namespace {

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

void* g_slotPeek = NULL;
void* g_slotGet = NULL;

long g_mouseMsgs = 0;
long g_keyMsgs = 0;
long g_keyPolls = 0;
bool g_loggedRects = false;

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
  const BOOL got = g_realPeek(msg, wnd, min, max, remove);
  if (got) NoteMsg(msg, "peek");
  return got;
}

BOOL WINAPI Hooked_GetMessageA(LPMSG msg, HWND wnd, UINT min, UINT max) {
  if (!g_realGet) return (BOOL)-1;
  const BOOL got = g_realGet(msg, wnd, min, max);
  if (got == TRUE) NoteMsg(msg, "get");
  return got;
}

SHORT WINAPI Hooked_GetKeyState(int vk) {
  const SHORT r = g_realGetKeyState ? g_realGetKeyState(vk) : 0;
  NotePoll("GetKeyState", vk, r);
  return r;
}

SHORT WINAPI Hooked_GetAsyncKeyState(int vk) {
  const SHORT r = g_realGetAsyncKeyState ? g_realGetAsyncKeyState(vk) : 0;
  NotePoll("GetAsyncKeyState", vk, r);
  return r;
}

struct Pulse {
  int vk;
  int left;
};
Pulse g_pulses[8] = {0};

BOOL WINAPI Hooked_GetKeyboardState(PBYTE out) {
  const BOOL r = g_realGetKeyboardState ? g_realGetKeyboardState(out) : FALSE;
  // Overlay any keys we are holding. Done after the real call, so ours wins,
  // and we report success even if the real call failed: on WinlatorXR the game
  // window is frequently not the foreground window, GetKeyboardState returns
  // FALSE, and the game would otherwise read an empty array.
  if (out) {
    for (int i = 0; i < 8; ++i) {
      if (g_pulses[i].left > 0) {
        out[g_pulses[i].vk & 0xFF] = 0x80;
        --g_pulses[i].left;
      }
    }
    MouseProbeOnKeyboardState(out);
  }
  if (r && out && Verbose()) {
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
  return r;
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

  PatchTarget targets[6] = {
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

      for (int i = 0; i < 6; ++i) {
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

bool MsgHookInstall() {
  if (g_slotPeek || g_slotGet) return true;

  const int n = PatchUser32();
  Log("msg: input IAT hooks=%d peek=%d get=%d keystate=%d async=%d "
      "kbstate=%d setpos=%d",
      n, g_realPeek ? 1 : 0, g_realGet ? 1 : 0, g_realGetKeyState ? 1 : 0,
      g_realGetAsyncKeyState ? 1 : 0, g_realGetKeyboardState ? 1 : 0,
      g_realSetCursorPos ? 1 : 0);
  return n > 0;
}

}  // namespace wxr
