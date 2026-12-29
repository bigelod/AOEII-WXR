// AOEII-WXR - launcher.
//
// One exe in the install root that chooses between Age of Kings and The
// Conquerors and starts the chosen one from its own directory.
//
// Ordinary Win32 controls on purpose: buttons and text, the same shape as the
// owner's other launchers (XOPS-WXR/launcher-xr, Shogo-VR-WXR/launcher-xr).
// The launcher runs BEFORE the game, in a normal window, where the runtime's
// own mouse works - so a laser pointer on a button is easy, and hand-drawn
// keyboard menus buy nothing.
//
// What it does beyond choosing:
//   - refuses to start a second copy (two copies cannot share the display, and
//     the second one fails with a DirectDraw error that blames the video card);
//   - launches with the exe's own folder as the working directory, because a
//     DLL is loaded from beside the exe;
//   - logs everything to aoe2wxr_launcher.log, flushed per line, since the
//     sandbox is killed rather than shut down. Message boxes are reserved for
//     update problems only, per the owner.

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <tlhelp32.h>

#include "../clear_markers.h"

namespace {

#define IDC_TITLE_AOK 1001
#define IDC_TITLE_X1 1002
#define IDC_QUIT 1003
#define IDC_UNMODDED 1004
#define IDC_VERBOSE 1005
#define IDC_STATEBLOCK 1006
#define IDC_SPOOF 1007
#define IDC_RUNTESTS 1008
#define IDC_ROLLMIRROR 1009
#define IDC_STATUS 1100
#define kSelftestTimer 1

char g_root[MAX_PATH] = {0};
HANDLE g_testProcess = NULL;  // self-test process while Run Tests is active
HWND g_status = NULL;
HWND g_unmoddedBox = NULL;
HWND g_verboseBox = NULL;
HWND g_stateBlockBox = NULL;
HWND g_spoofBox = NULL;
HWND g_rollMirrorBox = NULL;

struct Target {
  const char* label;
  const char* relPath;
  bool present;
};

Target g_targets[2] = {
    {"Age of Empires II  -  Age of Kings", "empires2.exe", false},
    {"Age of Empires II  -  The Conquerors", "age2_x1\\age2_x1.exe", false},
};

bool FileExists(const char* path) {
  return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

// ---------------------------------------------------------------- logging

void Log(const char* fmt, ...) {
  char body[512];
  va_list ap;
  va_start(ap, fmt);
  _vsnprintf_s(body, sizeof(body), _TRUNCATE, fmt, ap);
  va_end(ap);

  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_launcher.log",
              g_root);

  SYSTEMTIME st;
  GetLocalTime(&st);
  char line[640];
  _snprintf_s(line, sizeof(line), _TRUNCATE, "[%02d:%02d:%02d] %s\r\n",
              st.wHour, st.wMinute, st.wSecond, body);

  HANDLE h = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL,
                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    DWORD n = 0;
    WriteFile(h, line, (DWORD)strlen(line), &n, NULL);
    FlushFileBuffers(h);
    CloseHandle(h);
  }
}

void LogReset() {
  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_launcher.log",
              g_root);
  HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) return;
  SYSTEMTIME st;
  GetLocalTime(&st);
  char hdr[256];
  _snprintf_s(hdr, sizeof(hdr), _TRUNCATE,
              "=== AOEII-WXR launcher %04d-%02d-%02d %02d:%02d:%02d ===\r\n",
              st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
  DWORD n = 0;
  WriteFile(h, hdr, (DWORD)strlen(hdr), &n, NULL);
  FlushFileBuffers(h);
  CloseHandle(h);
}

void SetStatus(const char* text) {
  if (g_status) SetWindowTextA(g_status, text);
}

// ---------------------------------------------------------------- detection

void ResolveRoot() {
  GetModuleFileNameA(NULL, g_root, MAX_PATH);
  char* slash = strrchr(g_root, '\\');
  if (slash) *slash = 0;
}

void Detect() {
  char path[MAX_PATH];
  for (int i = 0; i < 2; ++i) {
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\%s", g_root,
                g_targets[i].relPath);
    g_targets[i].present = FileExists(path);
  }
}

bool GameAlreadyRunning(char* whichOut, size_t cap) {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return false;

  PROCESSENTRY32 pe;
  pe.dwSize = sizeof(pe);
  bool found = false;

  if (Process32First(snap, &pe)) {
    do {
      if (_stricmp(pe.szExeFile, "empires2.exe") == 0 ||
          _stricmp(pe.szExeFile, "age2_x1.exe") == 0) {
        found = true;
        if (whichOut && cap) strncpy_s(whichOut, cap, pe.szExeFile, _TRUNCATE);
        break;
      }
    } while (Process32Next(snap, &pe));
  }
  CloseHandle(snap);
  return found;
}

// ---------------------------------------------------------------- launching

// "Launch un-modded": move our files aside so the game runs exactly as the
// container ships it. Two DirectDraw wrappers used to crash age2_x1 in 130 ms,
// and a player needs a way back to a stock game without deleting files by hand
// on a headset.
//
// Symmetric on purpose: an un-modded launch renames the files away, and a
// normal launch renames them back. Nothing is ever destroyed.
void MoveModFiles(const char* dir, bool off) {
  static const char* kFiles[] = {"ddraw.dll", "ddraw.ini"};
  char src[MAX_PATH];
  char dst[MAX_PATH];

  for (int i = 0; i < (int)(sizeof(kFiles) / sizeof(kFiles[0])); ++i) {
    if (off) {
      _snprintf_s(src, sizeof(src), _TRUNCATE, "%s\\%s", dir, kFiles[i]);
      _snprintf_s(dst, sizeof(dst), _TRUNCATE, "%s\\%s.off", dir, kFiles[i]);
      if (FileExists(src) && MoveFileExA(src, dst, MOVEFILE_REPLACE_EXISTING))
        Log("un-modded: %s -> %s.off", kFiles[i], kFiles[i]);
    } else {
      _snprintf_s(src, sizeof(src), _TRUNCATE, "%s\\%s.off", dir, kFiles[i]);
      _snprintf_s(dst, sizeof(dst), _TRUNCATE, "%s\\%s", dir, kFiles[i]);
      if (FileExists(src) && MoveFileExA(src, dst, MOVEFILE_REPLACE_EXISTING))
        Log("re-modded: %s.off -> %s", kFiles[i], kFiles[i]);
    }
  }
}

// Keep dxwrapper.ini in the game folder, because that is the only ini a game
// can be guaranteed to read and a player can be asked to edit. The block is
// delimited so it can be rewritten without touching anything the player added.
//
// v1.7 detail that matters: the windowing keys live under [d3d9], not in a
// general or [ddraw] section, because Dd7to9 presents through Direct3D 9. A key
// in the wrong section is ignored silently, which looks exactly like "the
// setting does nothing".
void EnsureDxwrapperIni(const char* dir) {
  // Section names are from DxWrapper v1.7.8400.25's own ini, verified:
  //   Dd7to9              lives under [Compatibility]
  //   FullscreenWindowMode lives under [d3d9]
  // A key in the wrong section is ignored silently, which is indistinguishable
  // from "the setting does nothing" - hence the exact names.
  static const char kBlock[] =
      "; Created by the AOEII-WXR launcher. DxWrapper's Dd7to9 converts the\n"
      "; game's DirectDraw output to Direct3D 9, which is the device the mod hooks.\n"
      "[Compatibility]\n"
      "Dd7to9 = 1\n"
      "[d3d9]\n"
      "FullscreenWindowMode = 1\n"
      // CustomDisplayWidth/Height deliberately NOT written. Measured
      // 2026-11-30: with a canvas bigger than the game, their presence makes
      // Dd7to9 STRETCH the game to the canvas instead of blitting it 1:1, and
      // they do nothing at all when the device matches the game. The mod scales
      // the frame itself, so the wrapper must not.
      ;

  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\dxwrapper.ini", dir);

  static char buf[8192];
  buf[0] = 0;
  DWORD got = 0;

  HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    ReadFile(h, buf, sizeof(buf) - 1, &got, NULL);
    CloseHandle(h);
    buf[got] = 0;
  }

  // Already ours: leave it alone. Rewriting an ini whose other keys the player
  // may have tuned is how a helper becomes a liability.
  // We own this file. Recreate it every launch: a stale or hand-edited copy is
  // the classic "the setting does nothing" trap, and merging into one is how
  // duplicate keys appear. Other DxWrapper options simply take their defaults.
  if (got) got = 0;  // force the truncating path below

  h = CreateFileA(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL,
                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                  NULL);
  if (h == INVALID_HANDLE_VALUE) {
    Log("dxwrapper.ini: could not write %s err=%lu", path, GetLastError());
    return;
  }
  DWORD n = 0;
  if (got) {
    const char nl[] = "\r\n";
    WriteFile(h, nl, 2, &n, NULL);
  }
  WriteFile(h, kBlock, (DWORD)strlen(kBlock), &n, NULL);
  FlushFileBuffers(h);
  CloseHandle(h);
  Log("dxwrapper.ini: recreated in %s", dir);
}

// Table roll sign: composite.dll's default is +1 (the camera takes the head's
// own up vector, so the table stays level when the head rolls).
// aoe2wxr_roll.txt whose first byte is '-' gives -1 (mirrors the roll about
// the view axis), anything else gives +1. The launcher's checkbox is the
// on-headset alternative to editing that text file: unchecked removes the
// marker (code default +1), checked writes "-1" in BOTH title folders so Run
// Tests and either title button use the chosen sign.
bool IsRollMirrorSelected() {
  return g_rollMirrorBox &&
         SendMessageA(g_rollMirrorBox, BM_GETCHECK, 0, 0) == BST_CHECKED;
}

bool ExistingRollMirror() {
  char dirs[2][MAX_PATH];
  _snprintf_s(dirs[0], sizeof(dirs[0]), _TRUNCATE, "%s", g_root);
  _snprintf_s(dirs[1], sizeof(dirs[1]), _TRUNCATE, "%s\\age2_x1", g_root);
  for (int i = 0; i < 2; ++i) {
    char path[MAX_PATH];
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_roll.txt", dirs[i]);
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) continue;
    char b[32] = {0};
    DWORD got = 0;
    ReadFile(h, b, sizeof(b) - 1, &got, NULL);
    CloseHandle(h);
    // Same first-byte rule as src/render/composite.cpp: '-' -> -1, else +1.
    return b[0] == '-';
  }
  return false;  // no marker = code default +1
}

void ApplyRollSign(bool mirror) {
  char dirs[2][MAX_PATH];
  _snprintf_s(dirs[0], sizeof(dirs[0]), _TRUNCATE, "%s", g_root);
  _snprintf_s(dirs[1], sizeof(dirs[1]), _TRUNCATE, "%s\\age2_x1", g_root);
  for (int i = 0; i < 2; ++i) {
    char path[MAX_PATH];
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_roll.txt", dirs[i]);
    if (mirror) {
      HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
      if (h != INVALID_HANDLE_VALUE) {
        DWORD n = 0;
        WriteFile(h, "-1\r\n", 4, &n, NULL);
        CloseHandle(h);
        Log("roll: -1 (mirror, aoe2wxr_roll.txt written) in '%s'", dirs[i]);
      } else {
        Log("roll: could not write %s err=%lu", path, GetLastError());
      }
    } else {
      const bool removed = DeleteFileA(path) != FALSE;
      Log("roll: default +1 (marker %s) in '%s'",
          removed ? "removed" : "absent", dirs[i]);
    }
  }
}

void Launch(int index, HWND wnd) {
  if (index < 0 || index > 1 || !g_targets[index].present) return;

  char running[64] = {0};
  if (GameAlreadyRunning(running, sizeof(running))) {
    Log("refusing: %s already running", running);
    SetStatus("A copy is already running. Close it first.");
    return;
  }

  char path[MAX_PATH];
  char dir[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\%s", g_root,
              g_targets[index].relPath);
  strcpy_s(dir, sizeof(dir), path);
  char* slash = strrchr(dir, '\\');
  if (slash) *slash = 0;

  STARTUPINFOA si;
  ZeroMemory(&si, sizeof(si));
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi;
  ZeroMemory(&pi, sizeof(pi));

  const bool unmodded =
      g_unmoddedBox && SendMessageA(g_unmoddedBox, BM_GETCHECK, 0, 0) == BST_CHECKED;
  ApplyRollSign(IsRollMirrorSelected());
  MoveModFiles(dir, unmodded);
  EnsureDxwrapperIni(dir);

  // The game's menu presents NOTHING once it settles - measured: no presents on
  // mouse movement, none on hover - so our table and pointer would be a frozen
  // photograph. The idle pump presents in the game's silence. It is a marker
  // file rather than a setting because the DLL reads it from the game's own
  // folder, and both titles have their own folder.
  {
    char pf[MAX_PATH];
    _snprintf_s(pf, sizeof(pf), _TRUNCATE, "%s\\aoe2wxr_freerun.txt", dir);
    HANDLE h = CreateFileA(pf, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    Log("idle pump: freerun marker set in '%s'", dir);
  }
  // Un-modded = PASSIVE logging, not removal: a crash still leaves a log.
  {
    char pf[MAX_PATH];
    _snprintf_s(pf, sizeof(pf), _TRUNCATE, "%s\\aoe2wxr_passive.txt", dir);
    if (unmodded) {
      HANDLE h = CreateFileA(pf, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
      if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
      Log("un-modded: passive log-only mode ENABLED");
    } else if (DeleteFileA(pf)) {
      Log("re-modded: passive mode disabled");
    }
  }
  Log("launch '%s' from '%s' unmodded=%d", path, dir, unmodded ? 1 : 0);
  const BOOL ok =
      CreateProcessA(path, NULL, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi);
  if (!ok) {
    Log("FAILED to start '%s' err=%lu", path, GetLastError());
    SetStatus("Could not start the game. See aoe2wxr_launcher.log.");
    return;
  }

  Log("launched, pid=%lu", pi.dwProcessId);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  DestroyWindow(wnd);
}

// ------------------------------------------------------- self-test popup
//
// The self-test writes test_finished.txt beside itself as its last act. The
// launcher polls for it once a second (and watches the process handle so a
// crash cannot leave the popup silently pending), reads it, deletes it and
// shows the result in a message box.

void CloseTestProcess() {
  if (g_testProcess) {
    CloseHandle(g_testProcess);
    g_testProcess = NULL;
  }
}

void PollSelfTestFinished(HWND hwnd) {
  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\test_finished.txt", g_root);
  if (FileExists(path)) {
    char text[2048] = {0};
    DWORD got = 0;
    HANDLE h = CreateFileA(path, GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
      ReadFile(h, text, sizeof(text) - 1, &got, NULL);
      CloseHandle(h);
    }
    // The writer closes before the launcher reads; a zero-byte read is the
    // brief window between create and write - wait for the next tick.
    if (got == 0) return;
    DeleteFileA(path);
    CloseTestProcess();
    KillTimer(hwnd, kSelftestTimer);
    Log("selftest: finished signal read (%lu bytes) - popup shown", got);
    SetStatus("Self test finished.");
    MessageBoxA(hwnd, text, "AOEII-WXR Self Test",
                MB_OK | MB_ICONINFORMATION | MB_SETFOREGROUND | MB_TOPMOST);
    return;
  }
  // No file: if the test process is already gone, it ended without reporting.
  if (g_testProcess &&
      WaitForSingleObject(g_testProcess, 0) == WAIT_OBJECT_0) {
    CloseTestProcess();
    KillTimer(hwnd, kSelftestTimer);
    Log("selftest: process ended without test_finished.txt - reporting failure");
    SetStatus("Self test ended without a report.");
    MessageBoxA(hwnd,
                "The self test process ended without writing a report.\r\n"
                "Check aoe2wxr_launcher.log and the game log.",
                "AOEII-WXR Self Test",
                MB_OK | MB_ICONWARNING | MB_SETFOREGROUND | MB_TOPMOST);
  }
}

// ---------------------------------------------------------------- window

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_COMMAND:
      switch (LOWORD(wp)) {
        case IDC_TITLE_AOK: Launch(0, hwnd); return 0;
        case IDC_TITLE_X1: Launch(1, hwnd); return 0;
        case IDC_ROLLMIRROR: {
          if (HIWORD(wp) == BN_CLICKED) {
            Log("roll: launcher choice -> %s",
                IsRollMirrorSelected() ? "-1 (mirror)"
                                       : "+1 (default)");
          }
          return 0;
        }
        case IDC_RUNTESTS: {
          // Runs the separate self-test exe. No dialogs from the test itself;
          // the launcher polls for test_finished.txt and pops the result.
          if (g_testProcess &&
              WaitForSingleObject(g_testProcess, 0) == WAIT_TIMEOUT) {
            Log("selftest: already running - ignoring Run Tests");
            SetStatus("Self test already running...");
            return 0;
          }
          CloseTestProcess();
          ApplyRollSign(IsRollMirrorSelected());
          char exe[MAX_PATH];
          _snprintf_s(exe, sizeof(exe), _TRUNCATE,
                      "%s\\aoe2wxr_selftest.exe", g_root);
          if (!FileExists(exe)) {
            Log("selftest: aoe2wxr_selftest.exe not found beside the launcher");
            SetStatus("Self test exe not found beside the launcher.");
            return 0;
          }
          // A stale signal from an earlier run must never fire for this one.
          char finished[MAX_PATH];
          _snprintf_s(finished, sizeof(finished), _TRUNCATE,
                      "%s\\test_finished.txt", g_root);
          DeleteFileA(finished);
          STARTUPINFOA si;
          ZeroMemory(&si, sizeof(si));
          si.cb = sizeof(si);
          PROCESS_INFORMATION pi;
          ZeroMemory(&pi, sizeof(pi));
          if (CreateProcessA(exe, NULL, NULL, NULL, FALSE, 0, NULL, g_root, &si,
                             &pi)) {
            Log("selftest: launched - polling for test_finished.txt");
            CloseHandle(pi.hThread);
            g_testProcess = pi.hProcess;
            SetTimer(hwnd, kSelftestTimer, 1000, NULL);
            SetStatus("Self test running...");
          } else {
            Log("selftest: failed to start err=%lu", GetLastError());
            SetStatus("Could not start the self test.");
          }
          return 0;
        }
        case IDC_QUIT: DestroyWindow(hwnd); return 0;
        default: return 0;
      }
    case WM_TIMER:
      if (wp == kSelftestTimer) {
        PollSelfTestFinished(hwnd);
        return 0;
      }
      return DefWindowProcA(hwnd, msg, wp, lp);
    case WM_DRAWITEM: {
      const DRAWITEMSTRUCT* d = (const DRAWITEMSTRUCT*)lp;
      if (!d) return 0;
      HBRUSH bg = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));
      FillRect(d->hDC, &d->rcItem, bg);
      DeleteObject(bg);
      SetBkMode(d->hDC, TRANSPARENT);
      // Missing titles are red; present ones follow the normal button colour.
      const bool missing = ((d->itemID == IDC_TITLE_AOK && !g_targets[0].present) ||
                            (d->itemID == IDC_TITLE_X1 && !g_targets[1].present));
      SetTextColor(d->hDC, missing ? RGB(192, 0, 0) : GetSysColor(COLOR_BTNTEXT));
      HGDIOBJ old = SelectObject(d->hDC, (HGDIOBJ)SendMessageA(d->hwndItem,
                                    WM_GETFONT, 0, 0));
      char text[160];
      GetWindowTextA(d->hwndItem, text, sizeof(text));
      DrawTextA(d->hDC, text, -1, (RECT*)&d->rcItem,
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
      SelectObject(d->hDC, old);
      if (d->itemState & ODS_SELECTED) DrawFocusRect(d->hDC, &d->rcItem);
      return TRUE;
    }
    case WM_DESTROY:
      CloseTestProcess();
      PostQuitMessage(0);
      return 0;
    default:
      return DefWindowProcA(hwnd, msg, wp, lp);
  }
}

HFONT MakeFont(int px, bool bold) {
  return CreateFontA(px, 0, 0, 0, bold ? FW_SEMIBOLD : FW_NORMAL, FALSE, FALSE,
                     FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS,
                     CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                     "Segoe UI");
}

}  // namespace

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int) {
  ResolveRoot();
  LogReset();
  Detect();
  Log("root=%s aok=%d x1=%d", g_root, g_targets[0].present ? 1 : 0,
      g_targets[1].present ? 1 : 0);

  // A crashed self test - or a diagnostic someone left running - can leave
  // markers that silently change this launch: nohooks makes MOD ON lie, nodraw
  // reports "we drew nothing", freerun moves the frame clock. Clear them for
  // BOTH title folders before anything starts, and log what was removed.
  {
    const char* dirs[2] = {g_root, NULL};
    char x1[MAX_PATH];
    _snprintf_s(x1, sizeof(x1), _TRUNCATE, "%s\\age2_x1", g_root);
    dirs[1] = x1;
    for (int i = 0; i < 2; ++i) {
      char names[512];
      char settings[512];
      const int n = aoe2wxr::ClearStaleTestMarkers(dirs[i], names, sizeof(names));
      aoe2wxr::DescribeSettings(dirs[i], settings, sizeof(settings));
      if (n > 0)
        Log("markers: cleared %d stale test marker(s) in '%s': %s", n, dirs[i],
            names);
      else
        Log("markers: none left over in '%s'", dirs[i]);
      if (settings[0]) Log("markers: settings in force in '%s': %s", dirs[i], settings);
    }
  }

  if (!g_targets[0].present && !g_targets[1].present) {
    // Stay open: a missing install is something to SHOW, not something to
    // exit on. Both buttons say NOT FOUND in red, and Quit still works.
    Log("no titles found beside the launcher - showing both as NOT FOUND");
  }

  WNDCLASSA wc;
  ZeroMemory(&wc, sizeof(wc));
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursor(NULL, IDC_ARROW);
  wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
  wc.lpszClassName = "AOEIIWXRLauncher";
  RegisterClassA(&wc);

  RECT r = {0, 0, 560, 396};
  AdjustWindowRect(&r, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU |
                            WS_MINIMIZEBOX,
                    FALSE);
  HWND hwnd = CreateWindowExA(
      0, "AOEIIWXRLauncher", "AOEII-WXR launcher",
      WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT,
      CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, inst,
      NULL);
  if (!hwnd) return 1;

  const HFONT font = MakeFont(19, false);
  const HFONT fontBold = MakeFont(19, true);

  HWND title = CreateWindowA("STATIC", "Choose a title to launch",
                             WS_CHILD | WS_VISIBLE, 20, 16, 500, 24, hwnd,
                             NULL, inst, NULL);
  SendMessageA(title, WM_SETFONT, (WPARAM)fontBold, TRUE);

  HWND bAok = CreateWindowA(
      "BUTTON", g_targets[0].label,
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 20, 56, 500, 44,
      hwnd, (HMENU)IDC_TITLE_AOK, inst, NULL);
  SendMessageA(bAok, WM_SETFONT, (WPARAM)font, TRUE);
  if (!g_targets[0].present) {
    EnableWindow(bAok, FALSE);
    SetWindowTextA(bAok, "Age of Empires II  -  Age of Kings   (NOT FOUND)");
  }

  HWND bX1 = CreateWindowA(
      "BUTTON", g_targets[1].label,
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 20, 108, 500, 44,
      hwnd, (HMENU)IDC_TITLE_X1, inst, NULL);
  SendMessageA(bX1, WM_SETFONT, (WPARAM)font, TRUE);
  if (!g_targets[1].present) {
    EnableWindow(bX1, FALSE);
    SetWindowTextA(bX1, "Age of Empires II  -  The Conquerors   (NOT FOUND)");
  }

  g_unmoddedBox = CreateWindowA(
      "BUTTON", "Launch un-modded (no mod, stock game)",
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 20, 168, 500, 28,
      hwnd, (HMENU)IDC_UNMODDED, inst, NULL);
  SendMessageA(g_unmoddedBox, WM_SETFONT, (WPARAM)font, TRUE);

  g_rollMirrorBox = CreateWindowA(
      "BUTTON", "Table roll: mirror to -1  (unchecked = default +1)",
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX, 20, 202, 500, 28,
      hwnd, (HMENU)IDC_ROLLMIRROR, inst, NULL);
  SendMessageA(g_rollMirrorBox, WM_SETFONT, (WPARAM)font, TRUE);
  if (ExistingRollMirror()) SendMessageA(g_rollMirrorBox, BM_SETCHECK, BST_CHECKED, 0);
  Log("roll: launcher checkbox initial=%s (existing marker %s)",
      IsRollMirrorSelected() ? "-1" : "+1",
      IsRollMirrorSelected() ? "present as -1" : "absent or +1");

  HWND runTests = CreateWindowA(
      "BUTTON", "Run Tests",
      WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 160, 244, 180, 34,
      hwnd, (HMENU)IDC_RUNTESTS, inst, NULL);
  SendMessageA(runTests, WM_SETFONT, (WPARAM)font, TRUE);

  HWND quit = CreateWindowA("BUTTON", "Quit",
                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                            20, 244, 120, 34, hwnd, (HMENU)IDC_QUIT, inst,
                            NULL);
  SendMessageA(quit, WM_SETFONT, (WPARAM)font, TRUE);

  char statusText[160];
  if (!g_targets[0].present || !g_targets[1].present)
    _snprintf_s(statusText, sizeof(statusText), _TRUNCATE,
                "Not installed: %s", !g_targets[0].present
                                         ? "Age of Kings"
                                         : "The Conquerors");
  else
    strcpy_s(statusText, sizeof(statusText),
             "Both titles found. Log: aoe2wxr_launcher.log");

  g_status = CreateWindowA("STATIC", statusText, WS_CHILD | WS_VISIBLE, 20, 292,
                           500, 44, hwnd, (HMENU)IDC_STATUS, inst, NULL);
  SendMessageA(g_status, WM_SETFONT, (WPARAM)font, TRUE);

  SetFocus(bAok);
  ShowWindow(hwnd, SW_SHOW);
  UpdateWindow(hwnd);

  // One title only: no choice to make, so launch it and be done.
  if (g_targets[0].present != g_targets[1].present) {
    Launch(g_targets[0].present ? 0 : 1, hwnd);
  }

  MSG msg;
  while (GetMessageA(&msg, NULL, 0, 0) > 0) {
    if (IsDialogMessageA(hwnd, &msg)) continue;  // Tab / Enter between buttons
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
  return 0;
}
