#include "intro_skip.h"

// winsock2 before windows.h. WIN32_LEAN_AND_MEAN (set in build.bat) keeps
// windows.h from pulling winsock.h in behind us.
#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>
#include <stdio.h>
#include <string.h>

#include "../log.h"
#include "cursor_hook.h"
#include "msg_hook.h"

namespace wxr {
namespace {

enum Transport {
  kNone = 0,
  kInputApi,   // headset: XrApi 0.5 InputAPI
  kPcDebug     // desktop: synthetic key, debug only
};

enum State {
  kIdle = 0,
  kWaitWindow,   // armed, waiting for the first presented frame
  kWaitDelay,    // window is up, waiting for the movie to start
  kKeyUp,
  kDone
};

Transport g_transport = kNone;
State g_state = kIdle;
DWORD g_t0 = 0;
bool g_wsa = false;
bool g_warnedForeground = false;

char g_handshakeDir[MAX_PATH] = {0};
char g_versionPath[MAX_PATH] = {0};
char g_inputVersionPath[MAX_PATH] = {0};
char g_noSkipPath[MAX_PATH] = {0};

// The delay after the first presented frame. The window exists by then, and
// 2 s is past the black pre-roll so the ESC lands on the movie rather than
// nowhere. One press is enough - confirmed by the owner on the desktop.
const DWORD kDelayMs = 2000;
const DWORD kHoldMs = 120;
const DWORD kGiveUpMs = 15000;

// A synthetic keystroke goes to the FOREGROUND window, not to the game. If a
// human alt-tabbed to their editor, an unguarded ESC types into it - which is
// not a hypothetical, it happened while this was being written. So the debug
// path only ever fires when this process owns the foreground window.
bool GameIsForeground() {
  HWND fg = GetForegroundWindow();
  if (!fg) return false;

  // Compare against the game's OWN render window when we know it. A modal
  // dialog - the EULA, an error box - belongs to the same process, so a
  // process-id test passes for it, and an ESC delivered to the EULA dialog
  // means DECLINE. That is exactly what happened on 2026-11-29: the skip
  // cancelled the licence dialog, the game then failed to initialise and
  // reported "Could not initialize graphics system ... DirectDraw". A guard
  // that cannot tell the game from its own dialog is not a guard.
  const HWND game = CursorHookGameWindow();
  if (game) return fg == game;

  DWORD pid = 0;
  GetWindowThreadProcessId(fg, &pid);
  return pid == GetCurrentProcessId();
}

void WriteFileText(const char* path, const char* text) {
  HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) return;
  DWORD written = 0;
  WriteFile(h, text, (DWORD)strlen(text), &written, NULL);
  CloseHandle(h);
}

// Handshake dir with a desktop fallback: Z:\tmp\xr on a headset, otherwise
// <drive of our module>:\xrtemp - derived, never hardcoded, because a desktop
// test box may have no D: at all.
void BuildHandshakePaths(HMODULE self) {
  const bool haveZ = GetFileAttributesA("Z:\\") != INVALID_FILE_ATTRIBUTES;

  if (haveZ) {
    strcpy_s(g_handshakeDir, sizeof(g_handshakeDir), "Z:\\tmp\\xr");
  } else {
    char module[MAX_PATH] = {0};
    GetModuleFileNameA(self, module, MAX_PATH);
    // "E:\games\age2_x1\d3d9.dll" -> "E:\xrtemp"
    char drive[4] = {'C', ':', '\\', 0};
    if (module[0] && module[1] == ':') {
      drive[0] = module[0];
      drive[1] = ':';
    }
    _snprintf_s(g_handshakeDir, sizeof(g_handshakeDir), _TRUNCATE, "%sxrtemp",
                drive);
  }

  CreateDirectoryA(g_handshakeDir, NULL);

  _snprintf_s(g_versionPath, sizeof(g_versionPath), _TRUNCATE, "%s\\version",
              g_handshakeDir);
  _snprintf_s(g_inputVersionPath, sizeof(g_inputVersionPath), _TRUNCATE,
              "%s\\input_version", g_handshakeDir);
  _snprintf_s(g_noSkipPath, sizeof(g_noSkipPath), _TRUNCATE,
              "%s\\aoe2wxr_noskip.txt", ModuleDir());
}

// 0.5 is the project's chosen version (CLAUDE.md); the InputAPI listener is
// what 0.5 adds over 0.4, so asking for it costs nothing and is required here.
void WriteHandshake() {
  WriteFileText(g_versionPath, "0.5\r\n");
  WriteFileText(g_inputVersionPath, "0.1");
}

void SendInputApiEscape() {
  if (!g_wsa) return;

  SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s == INVALID_SOCKET) {
    Log("skip: socket() failed err=%d - ESC not sent", WSAGetLastError());
    return;
  }

  sockaddr_in to;
  ZeroMemory(&to, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_port = htons(7728);
  inet_pton(AF_INET, "127.0.0.1", &to.sin_addr);

  // X11 KEY_ESC = 9. InputAPI presses and releases together with its own
  // 50 ms hold; we send the message once and let it do that.
  const char msg[] = "M,true,false,false,false,false";
  // Enter works better than a click on the cutscene, so send BOTH: Enter
  // first (K,36 is X11 Return), then the click that is already proven.
  const char enterMsg[] = "K,36";
  sendto(s, enterMsg, (int)strlen(enterMsg), 0, (sockaddr*)&to,
         sizeof(to));

  const int sent = sendto(s, msg, (int)strlen(msg), 0, (sockaddr*)&to,
                          sizeof(to));
  closesocket(s);

  if (sent == SOCKET_ERROR)
    Log("skip: InputAPI send failed err=%d", WSAGetLastError());
  else
    Log("skip: InputAPI left click sent to 127.0.0.1:7728 (clicks skip cutscenes; K,9 does not)");
}

DWORD WINAPI EscapeUpThread(LPVOID) {
  Sleep(kHoldMs);
  INPUT in;
  ZeroMemory(&in, sizeof(in));
  in.type = INPUT_KEYBOARD;
  in.ki.wVk = VK_ESCAPE;
  in.ki.wScan = (WORD)MapVirtualKeyA(VK_ESCAPE, MAPVK_VK_TO_VSC);
  in.ki.dwFlags = KEYEVENTF_KEYUP;
  SendInput(1, &in, sizeof(INPUT));
  Log("skip: PC DEBUG synthetic ESC up");
  return 0;
}

// The intro plays in a 640x480 window while the desktop is larger, so a click
// at the current cursor position may land outside it and do nothing. Warp to
// the centre of the game's own client area first, every time.
void WarpToGameCentre() {
  const HWND w = CursorHookGameWindow();
  if (!w) return;
  RECT r;
  if (!GetClientRect(w, &r)) return;
  POINT p = {(r.right - r.left) / 2, (r.bottom - r.top) / 2};
  if (!ClientToScreen(w, &p)) return;
  ClipCursor(NULL);
  SetCursorPos(p.x, p.y);
}

DWORD WINAPI InputApiSkipThread(LPVOID) {
  // Three presses, 700 ms apart. The intro panel tolerates repeats and this
  // survives the first one landing in a dead moment - which is what a single
  // press did on device.
  // Enter through the game's own key array - InputAPI keyboard does not
  // reach this game, but it reads GetKeyboardState, which we own.
  for (int i = 0; i < 3; ++i) {
    // Key delivery through GetKeyboardState is not wired yet: KeyPulse lives
    // inside msg_hook's anonymous namespace and does not link. Until it is
    // exported properly, the skip stays on InputAPI (which does not reach the
    // game) plus a click.
    WarpToGameCentre();
    Sleep(80);
    SendInputApiEscape();
    Sleep(700);
  }

  // input_version STAYS while MODE_VR = 1 (owner's rule, 2026-11-29): an
  // InputAPI client is present for as long as we are in VR. It is removed only
  // when we switch to MODE_VR = 0 for menus, where the runtime's own mouse and
  // keys must work normally again.
  Log("skip: InputAPI clicks sent 3x (input_version kept while MODE_VR=1)");
  return 0;
}

void FireDown() {
  if (g_transport == kInputApi) {
    HANDLE t = CreateThread(NULL, 0, InputApiSkipThread, NULL, 0, NULL);
    if (t) CloseHandle(t);
    g_state = kDone;
    return;
  }

  // PC debug only. The game reads its keys through GetAsyncKeyState
  // (Stage A), so the key must be held across at least one of its polls.
  //
  // The release runs on its own short-lived thread, NOT on the next Present:
  // measured, Present can tick 2.5 s apart while the startup movie owns the
  // screen through an overlay, so a Present-driven release held ESC down for
  // two and a half seconds - long enough for the game to see several presses.
  //
  // SendInput rather than keybd_event: identical for a plain window, but the
  // scan code is populated, so it is also visible to a DirectInput device -
  // which this game may well be using, since it carries DirectInputCreateEx
  // and dinput.dll and loads them dynamically.
  INPUT in;
  ZeroMemory(&in, sizeof(in));
  in.type = INPUT_KEYBOARD;
  in.ki.wVk = VK_ESCAPE;
  in.ki.wScan = (WORD)MapVirtualKeyA(VK_ESCAPE, MAPVK_VK_TO_VSC);
  in.ki.dwFlags = 0;
  SendInput(1, &in, sizeof(INPUT));

  HANDLE t = CreateThread(NULL, 0, EscapeUpThread, NULL, 0, NULL);
  if (t) CloseHandle(t);
  g_state = kDone;
  Log("skip: PC DEBUG synthetic ESC down (no Z:\\ - not a headset)");
}

}  // namespace

DWORD WINAPI EulaThread(LPVOID);

void IntroSkipInit() {
  HMODULE self = NULL;
  GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                         GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                     (LPCSTR)&IntroSkipInit, &self);

  BuildHandshakePaths(self);

  if (GetFileAttributesA(g_noSkipPath) != INVALID_FILE_ATTRIBUTES) {
    Log("skip: disabled by aoe2wxr_noskip.txt - the startup movies will play");
    g_transport = kNone;
    return;
  }

  if (GetFileAttributesA("Z:\\") != INVALID_FILE_ATTRIBUTES) {
    g_transport = kInputApi;
    WSADATA wsa;
    g_wsa = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    WriteHandshake();
    Log("skip: transport=InputAPI (headset) dir=%s wsa=%d", g_handshakeDir,
        g_wsa ? 1 : 0);
  } else {
    g_transport = kPcDebug;
    Log("skip: transport=PC DEBUG synthetic key (no Z:\\ - desktop only)");
  }

  // Dismiss the licence dialog whatever else happens; it blocks start-up.
  HANDLE eula = CreateThread(NULL, 0, EulaThread, NULL, 0, NULL);
  if (eula) CloseHandle(eula);

  g_state = kWaitWindow;
}

// The EULA dialog, dismissed automatically.
//
// It appears in the container on the first run (and again whenever the profile
// is reset), it is a modal Win32 dialog, and it blocks the game before it draws
// anything. On a headset the player would have to hit a small button with a
// laser, and the log shows the game faulting on that path - so the mod accepts
// it, as the owner asked: the mod already runs in a sandboxed container, and a
// 6-DOF laser on a licence dialog is not a real interaction.
//
// Deliberately narrow: our own process only, a dialog whose TITLE says licence,
// and a button whose TEXT says Accept. Never "Decline", never by position -
// Decline is the default button, and pressing Enter picks it.
HWND g_eulaButton = NULL;

BOOL CALLBACK EulaChildProc(HWND h, LPARAM) {
  char cls[64] = {0};
  GetClassNameA(h, cls, sizeof(cls));
  if (_stricmp(cls, "Button") != 0) return TRUE;

  char text[128] = {0};
  GetWindowTextA(h, text, sizeof(text));
  if (_strnicmp(text, "&Accept", 7) != 0 && _strnicmp(text, "Accept", 6) != 0)
    return TRUE;

  g_eulaButton = h;
  return FALSE;  // stop
}

BOOL CALLBACK EulaWindowProc(HWND h, LPARAM) {
  DWORD pid = 0;
  GetWindowThreadProcessId(h, &pid);
  if (pid != GetCurrentProcessId()) return TRUE;

  char title[160] = {0};
  GetWindowTextA(h, title, sizeof(title));
  if (!strstr(title, "License") && !strstr(title, "Licence")) return TRUE;

  EnumChildWindows(h, EulaChildProc, 0);
  return g_eulaButton == NULL;  // stop once found
}

DWORD WINAPI EulaThread(LPVOID);

void TryAcceptEula() {
  static DWORD last = 0;
  static bool done = false;
  if (done) return;

  const DWORD now = GetTickCount();
  if (last && (now - last) < 500) return;
  last = now;

  g_eulaButton = NULL;
  EnumWindows(EulaWindowProc, 0);

  if (g_eulaButton) {
    SendMessageA(g_eulaButton, BM_CLICK, 0, 0);
    Log("eula: accepted automatically (button '%s')", "Accept");
    done = true;
  }
}

DWORD WINAPI EulaThread(LPVOID) {
  // The licence dialog appears before the game creates a device, so a check
  // driven from Present can never run - no device, no frames, no acceptance.
  // This thread is the fix: independent of the render loop entirely.
  for (int i = 0; i < 240; ++i) {  // ~2 minutes, then give up quietly
    TryAcceptEula();
    Sleep(500);
  }
  return 0;
}

void IntroSkipTick() {
  TryAcceptEula();

  if (g_state == kIdle || g_state == kDone || g_transport == kNone) return;

  const DWORD now = GetTickCount();

  switch (g_state) {
    case kWaitWindow:
      // The first Present means the window exists and is being drawn.
      g_t0 = now;
      g_state = kWaitDelay;
      break;

    case kWaitDelay:
      if ((now - g_t0) >= kDelayMs) {
        if ((now - g_t0) > kGiveUpMs) {
          g_state = kDone;
          Log("skip: gave up after %lu s - the game window never became the "
              "foreground window",
              (unsigned long)(kGiveUpMs / 1000));
        } else if (g_transport == kInputApi) {
          // The runtime injects on the Android side; focus is not ours to
          // care about here.
          FireDown();
        } else if (GameIsForeground()) {
          FireDown();
        } else if (!g_warnedForeground) {
          g_warnedForeground = true;
          Log("skip: foreground window belongs to another process - holding the "
              "synthetic ESC until the game is focused (PC debug path only)");
        }
      }
      break;

    default:
      break;
  }
}

void IntroSkipShutdown() {
  // The runtime starts no InputAPI client once this file is gone, so a stale
  // one would make the next session think a client is still present.
  if (g_transport == kInputApi && g_inputVersionPath[0])
    DeleteFileA(g_inputVersionPath);
  if (g_wsa) {
    WSACleanup();
    g_wsa = false;
  }
}

}  // namespace wxr
