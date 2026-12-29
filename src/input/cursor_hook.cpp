#include "cursor_hook.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <tlhelp32.h>

#include "../log.h"

namespace wxr {
namespace {

typedef BOOL(WINAPI* PFN_GetCursorPos)(LPPOINT);

PFN_GetCursorPos g_real = NULL;
void** g_slot = NULL;
HWND g_wnd = NULL;

long g_calls = 0;
long g_spoofed = 0;

bool g_spoof = false;
bool g_havePoint = false;
POINT g_client = {0, 0};
DWORD g_lastPoll = 0;
DWORD g_lastPollValid = 0;

char g_flagPath[MAX_PATH] = {0};

// Read the flag file, at most every 2 s. Cheap enough to call per frame and
// frequent enough that a test needs no relaunch.
void PollFlag() {
  const DWORD now = GetTickCount();
  if (g_lastPollValid && (now - g_lastPoll) < 2000) return;
  g_lastPoll = now;
  g_lastPollValid = 1;

  if (!g_flagPath[0]) return;

  const bool present =
      GetFileAttributesA(g_flagPath) != INVALID_FILE_ATTRIBUTES;
  if (!present) {
    if (g_spoof)
      Log("spoof: OFF (flag file removed) - passing the real cursor through");
    g_spoof = false;
    g_havePoint = false;
    return;
  }

  // An empty file means "centre of the client area", which is the least
  // typing a human can do to run the spike.
  char buf[64];
  ZeroMemory(buf, sizeof(buf));
  HANDLE h = CreateFileA(g_flagPath, GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    DWORD got = 0;
    ReadFile(h, buf, sizeof(buf) - 1, &got, NULL);
    CloseHandle(h);
  }

  long x = 0, y = 0;
  bool have = false;
  char* end = NULL;
  x = strtol(buf, &end, 10);
  if (end && end != buf) {
    y = strtol(end, NULL, 10);
    have = true;
  }

  const bool changed = (!g_spoof || g_havePoint != have ||
                        (have && (g_client.x != x || g_client.y != y)));
  if (changed) {
    if (have)
      Log("spoof: ON client=(%ld,%ld)", x, y);
    else
      Log("spoof: ON centre of client area");
  }

  g_spoof = true;
  g_havePoint = have;
  if (have) {
    g_client.x = x;
    g_client.y = y;
  }
}

BOOL WINAPI Hooked_GetCursorPos(LPPOINT pt) {
  const long n = InterlockedIncrement(&g_calls);
  if (n == 1)
    Log("input: GetCursorPos called - the import is live (first read)");

  PollFlag();

  if (g_spoof) {
    POINT c = g_client;
    if (!g_havePoint) {
      RECT r;
      if (g_wnd && GetClientRect(g_wnd, &r)) {
        c.x = (r.right - r.left) / 2;
        c.y = (r.bottom - r.top) / 2;
      }
    }

    POINT s = c;
    if (g_wnd) ClientToScreen(g_wnd, &s);

    if (pt) {
      pt->x = s.x;
      pt->y = s.y;
    }

    const long m = InterlockedIncrement(&g_spoofed);
    if (m == 1)
      Log("spoof: first spoofed read client=(%ld,%ld) -> screen=(%ld,%ld) "
          "wnd=%p",
          c.x, c.y, s.x, s.y, (void*)g_wnd);
    else if ((m % 600) == 0)
      LogV("spoof: %ld spoofed reads", m);

    return TRUE;
  }

  if (!g_real) {
    if (pt) {
      pt->x = 0;
      pt->y = 0;
    }
    return FALSE;
  }
  return g_real(pt);
}

// Walk the main module's import table looking for USER32!GetCursorPos.
//
// The exe's own call site is the one that matters: an IAT entry is read before
// any later layer gets a vote, which is why this beats patching user32's export
// even though both are in-process. The real pointer is taken from the slot we
// are about to overwrite, so no GetProcAddress and no loader lock is involved.
bool FindAndPatchSlot() {
  BYTE* base = (BYTE*)GetModuleHandleA(NULL);
  if (!base) {
    Log("input: GetModuleHandle(NULL) failed - no cursor hook");
    return false;
  }

  IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)base;
  if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
    Log("input: main module is not a PE (magic=0x%04x) - no cursor hook",
        dos->e_magic);
    return false;
  }

  IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
  if (nt->Signature != IMAGE_NT_SIGNATURE) {
    Log("input: bad PE signature in the main module - no cursor hook");
    return false;
  }

  const IMAGE_DATA_DIRECTORY& dir =
      nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  if (!dir.VirtualAddress) {
    Log("input: main module has no import directory - no cursor hook");
    return false;
  }

  IMAGE_IMPORT_DESCRIPTOR* imp =
      (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress);

  for (; imp->Name; ++imp) {
    const char* dll = (const char*)(base + imp->Name);
    if (_stricmp(dll, "USER32.dll") != 0) continue;

    IMAGE_THUNK_DATA* oft =
        imp->OriginalFirstThunk
            ? (IMAGE_THUNK_DATA*)(base + imp->OriginalFirstThunk)
            : NULL;
    IMAGE_THUNK_DATA* ft = (IMAGE_THUNK_DATA*)(base + imp->FirstThunk);

    // Without the name table the import is by ordinal and cannot be matched.
    // Say so rather than silently doing nothing.
    if (!oft) {
      Log("input: USER32 imported by ordinal only - GetCursorPos cannot be "
          "identified by name");
      continue;
    }

    for (; oft->u1.Function; ++oft, ++ft) {
      if (oft->u1.Function & IMAGE_ORDINAL_FLAG) continue;
      IMAGE_IMPORT_BY_NAME* nm =
          (IMAGE_IMPORT_BY_NAME*)(base + oft->u1.AddressOfData);
      if (!nm->Name[0]) continue;
      if (strcmp((const char*)nm->Name, "GetCursorPos") != 0) continue;

      if ((void*)ft->u1.Function == (void*)&Hooked_GetCursorPos) {
        g_slot = (void**)&ft->u1.Function;
        return true;  // already ours
      }

      DWORD old = 0;
      if (!VirtualProtect(&ft->u1.Function, sizeof(void*), PAGE_READWRITE,
                          &old)) {
        Log("input: VirtualProtect on the IAT failed err=%lu - no cursor hook",
            GetLastError());
        return false;
      }
      g_real = (PFN_GetCursorPos)ft->u1.Function;
      ft->u1.Function = (ULONG_PTR)&Hooked_GetCursorPos;
      VirtualProtect(&ft->u1.Function, sizeof(void*), old, &old);

      g_slot = (void**)&ft->u1.Function;
      return true;
    }
  }

  Log("input: GetCursorPos is NOT in the main module's import table - it must "
      "be resolved dynamically, and this hook can never fire. That changes the "
      "pointer design (Spike S1).");
  return false;
}

}  // namespace

bool CursorHookInstall() {
  if (g_slot) return true;

  _snprintf_s(g_flagPath, sizeof(g_flagPath), _TRUNCATE,
              "%s\\aoe2wxr_spoof.txt", ModuleDir());

  const bool ok = FindAndPatchSlot();
  if (ok)
    Log("input: GetCursorPos IAT hook=1 real=%p slot=%p flag=%s",
        (void*)g_real, (void*)g_slot, g_flagPath);
  else
    Log("input: GetCursorPos IAT hook=0 - the pointer design is not confirmed");

  return ok;
}

void CursorHookSetGameWindow(HWND wnd) {
  if (!wnd || wnd == g_wnd) return;
  g_wnd = wnd;
  Log("input: game window=%p (spoof points are CLIENT coordinates of this "
      "window)",
      (void*)wnd);
}

HWND CursorHookGameWindow() { return g_wnd; }

void CursorHookLogModules(const char* when) {
  // Only the modules that could own the mouse or the movies. A full list is
  // noise; the question is narrow.
  Log("modules: snapshot begin (%s)", when);
  static const char* kInteresting[] = {"dinput", "ddraw", "d3d9",
                                       "quartz", "avifil32", "dsound",
                                       "dplayx", "winmm", NULL};

  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,
                                         GetCurrentProcessId());
  if (snap == INVALID_HANDLE_VALUE) {
    Log("modules(%s): snapshot failed err=%lu", when, GetLastError());
    return;
  }

  MODULEENTRY32 me;
  me.dwSize = sizeof(me);
  char found[512] = {0};
  int n = 0;

  if (Module32First(snap, &me)) {
    do {
      char lower[MAX_MODULE_NAME32 + 1];
      strncpy_s(lower, sizeof(lower), (const char*)me.szModule, _TRUNCATE);
      CharLowerA(lower);

      for (int i = 0; kInteresting[i]; ++i) {
        if (!strstr(lower, kInteresting[i])) continue;
        if (n) strncat_s(found, sizeof(found), " ", _TRUNCATE);
        strncat_s(found, sizeof(found), (const char*)me.szModule, _TRUNCATE);
        ++n;
        break;
      }
    } while (n < 12 && Module32Next(snap, &me));
  }
  CloseHandle(snap);

  Log("modules(%s): %s", when, n ? found : "none of interest");
}

}  // namespace wxr
