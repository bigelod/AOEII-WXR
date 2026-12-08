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
  kInputApi,   // headset: posted messages, plus an InputAPI click fallback
  kPcDebug,    // desktop: posted messages only
  kPostOnly    // passive: posted messages, never an InputAPI client
};

enum State {
  kIdle = 0,
  kWaitWindow,   // armed, waiting for the first presented frame
  kWaitDelay,    // window is up, waiting for the movie to start
  kKeyUp,
  kDone
};

Transport g_transport = kNone;
bool g_passiveMode = false;
unsigned g_gameW = 0;   // the game's own mode, reported by the device hooks
unsigned g_gameH = 0;
State g_state = kIdle;
DWORD g_t0 = 0;
bool g_wsa = false;

char g_handshakeDir[MAX_PATH] = {0};
char g_versionPath[MAX_PATH] = {0};
char g_inputVersionPath[MAX_PATH] = {0};
char g_noSkipPath[MAX_PATH] = {0};

// The delay after the first presented frame. The window exists by then, and
// 2 s is past the black pre-roll so the ESC lands on the movie rather than
// nowhere. One press is enough - confirmed by the owner on the desktop.
const DWORD kDelayMs = 2000;
const DWORD kGiveUpMs = 15000;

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

// Lazy InputAPI client setup. This used to run at SkipWatchThread start,
// but that thread is spawned from a tick poll that can fire DURING
// DLL_PROCESS_ATTACH - and WSAStartup loads ws2_32 under the loader lock.
// Measured on device 2026-12-08: age2_x1 dies cleanly at ~2 s in exactly
// that shape (hooks installed, no Direct3DCreate9, socket-deferred log line
// then silence), while empires2 wins the same race by timing luck. The
// first actual use is the watcher's >=6 s fallback click, by when the
// loader lock is long released - so set up there, on first use.
bool EnsureInputApiClient() {
  if (g_wsa) return true;
  WSADATA wsa;
  g_wsa = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
  if (g_wsa) WriteHandshake();
  Log("skip: InputAPI client ready (wsa=%d) - lazy first-use setup, off the "
      "loader lock",
      g_wsa ? 1 : 0);
  return g_wsa;
}

void SendInputApiEscape() {
  if (!EnsureInputApiClient()) return;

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
    Log("skip: InputAPI left click sent to 127.0.0.1:7728 (fallback only)");
}
// The intro plays in a 640x480 window while the desktop is larger, so a click
// at the current cursor position may land outside it and do nothing. Warp to
// the centre of the game's own client area first, every time.
bool SameProcess(HWND w) {
  DWORD pid = 0;
  GetWindowThreadProcessId(w, &pid);
  return pid == GetCurrentProcessId();
}

// The startup movie is its OWN window (class AVIWnd32, 320x240) drawn by the
// Video-for-Windows player, not by the game's DirectDraw surface. A click aimed
// at the game window's centre can miss it entirely, which is why the skip
// targets the video window when one exists.
struct VideoSearch {
  HWND video;
};

BOOL CALLBACK FindVideoProc(HWND w, LPARAM lp) {
  // Deliberately NOT filtered on IsWindowVisible. Measured 2026-11-30 at
  // 1400x1400: Dd7to9 scales the frame, so the movie is drawn through the game
  // window and AVIWnd32 exists but is HIDDEN - while it is still the window
  // whose message queue aborts playback. A visibility test called that "no
  // intro" and the skip never fired.
  if (!SameProcess(w)) return TRUE;
  char cls[64] = {0};
  GetClassNameA(w, cls, sizeof(cls));
  if (_stricmp(cls, "AVIWnd32") == 0) {
    ((VideoSearch*)lp)->video = w;
    return FALSE;
  }
  return TRUE;
}

void WarpToGameCentre() {
  VideoSearch vs = {NULL};
  EnumWindows(FindVideoProc, (LPARAM)&vs);

  const HWND w = vs.video ? vs.video : CursorHookGameWindow();
  if (!w) return;
  RECT r;
  if (!GetClientRect(w, &r)) return;
  POINT p = {(r.right - r.left) / 2, (r.bottom - r.top) / 2};
  if (!ClientToScreen(w, &p)) return;
  ClipCursor(NULL);
  SetCursorPos(p.x, p.y);
  if (vs.video) Log("skip: warp target is the video window");
}

// The movie is played by the Video-for-Windows player in its own window, and
// that player reads its MESSAGE QUEUE, not the keyboard-state array. Measured
// 2026-11-30: while the movie is up the game calls GetKeyboardState zero times,
// while the AVI window pumps GetMessageA continuously - and the runtime's own
// Enter (which injects into the queue) clears the intro, whereas a keyboard-state
// pulse does not. So the skip posts messages.
bool VideoWindowPresent() {
  VideoSearch vs = {NULL};
  EnumWindows(FindVideoProc, (LPARAM)&vs);
  return vs.video != NULL;
}

// Post Return and a left click to the movie window (or the game window when the
// player has not created its own). Nothing here needs focus: these are our own
// process's windows, and a posted message is delivered whether or not the
// window is foreground - which is exactly what the headset needs, where the
// container's focus rules are not ours to control.
void PokeWindow(HWND w) {
  if (!w) return;
  RECT r;
  GetClientRect(w, &r);
  const LPARAM at = MAKELPARAM((r.right - r.left) / 2, (r.bottom - r.top) / 2);
  PostMessageA(w, WM_KEYDOWN, VK_RETURN, 0x001C0001);
  PostMessageA(w, WM_KEYUP, VK_RETURN, (LPARAM)0xC01C0001);
  PostMessageA(w, WM_LBUTTONDOWN, MK_LBUTTON, at);
  PostMessageA(w, WM_LBUTTONUP, 0, at);
}

// Post to BOTH the movie player and the game window. Which one owns the
// playback depends on how the frame is being presented: at 800x600 the movie
// has its own visible window, at 1400x1400 it is drawn through the game window.
// Return at the title screen does nothing (that menu is mouse-driven), so the
// duplicate is harmless.
bool PokeIntroWindow() {
  VideoSearch vs = {NULL};
  EnumWindows(FindVideoProc, (LPARAM)&vs);
  const HWND game = CursorHookGameWindow();
  PokeWindow(vs.video);
  if (game != vs.video) PokeWindow(game);
  return vs.video != NULL || game != NULL;
}

int GameClientWidth() {
  const HWND w = CursorHookGameWindow();
  if (!w) return 0;
  RECT r;
  if (!GetClientRect(w, &r)) return 0;
  return r.right - r.left;
}

// One watcher for both platforms, driven by its own clock.
//
// The movie player reads its MESSAGE QUEUE, not the keyboard-state array:
// measured 2026-11-30, the game calls GetKeyboardState ZERO times while a movie
// is up, its AVI window pumps GetMessageA continuously, and posting Return is
// what clears it (verified on the desktop). So posted messages first.
//
// If this environment ignores posted messages too, the InputAPI click is the
// fallback - it is the one transport proven on the headset. That costs a menu
// click at worst, and only when the intro is still up six seconds in.
DWORD WINAPI SkipWatchThread(LPVOID) {
  // No socket setup here any more: this thread can start while DllMain is
  // still under the loader lock (spawned by the tick thread's first poll),
  // and WSAStartup there is what killed age2_x1 on device at ~2 s (see
  // EnsureInputApiClient, which sets up lazily at first use instead).

  // Poke on a SCHEDULE, not on a window class or a resolution.
  //
  // Measured on the desktop in both layouts:
  //   800x600  - the movie has its own visible AVIWnd32 window;
  //   1400x1400 - Dd7to9 scales the frame, the movie is drawn through the game
  //               window and AVIWnd32 exists but is HIDDEN.
  // A visibility or size test therefore reports "no intro" in the second case
  // and the skip never fires. A bounded schedule covers both, and Return at the
  // title screen does nothing at all (that menu is mouse-driven), so the worst
  // case is a few harmless keys.
  const DWORD t0 = GetTickCount();
  int pokes = 0, clicks = 0;
  DWORD lastClick = 0;
  bool sawMovie = false;

  while (GetTickCount() - t0 < 12000) {
    // The movie is 640x480 and the menu is 800x600 (measured, both titles).
    // Note the shape of startup: CreateDevice arrives at the MENU size, and the
    // 640x480 movie only follows on a Reset - so "poke until the mode is the
    // menu size" would stop before the movie ever started.
    const bool movieMode = (g_gameW == 640 && g_gameH == 480);
    if (movieMode) sawMovie = true;

    // Once the movie has been seen and the game has moved off it, there is
    // nothing left to skip and every further click lands on menu items.
    if (sawMovie && !movieMode) {
      Log("skip: game moved on to %ux%u - stopping after %d posted messages",
          g_gameW, g_gameH, pokes);
      return 0;
    }

    // Poke in the movie, and also when the movie player owns a window (some
    // layouts keep the game at 800x600 while the AVI window plays).
    if (movieMode || VideoWindowPresent()) {
      PokeIntroWindow();
      ++pokes;
    }

    const DWORD now = GetTickCount();
    // InputAPI click fallback, only where an InputAPI client exists (never in
    // passive), and only if the messages have not done the job by 6 s.
    if (g_transport == kInputApi && (now - t0) >= 6000 &&
        now - lastClick >= 1500 && clicks < 6) {
      WarpToGameCentre();
      Sleep(100);
      SendInputApiEscape();  // InputAPI left click
      lastClick = now;
      ++clicks;
    }
    Sleep(500);
  }

  Log("skip: finished poking (%d posted messages, %d InputAPI clicks) - if the "
      "title screen is up and the movies are not, this is the normal case",
      pokes, clicks);
  return 0;
}

const char* TransportName() {
  switch (g_transport) {
    case kInputApi:  return "posted messages + InputAPI click fallback";
    case kPostOnly:  return "posted messages only (passive)";
    case kPcDebug:   return "posted messages (desktop)";
    default:         return "disabled";
  }
}

void FireDown() {
  // One watcher on both platforms. Only the embedded fallback differs, and it
  // is baked into the watcher (InputAPI click), so there is nothing to choose
  // here any more.
  HANDLE t = CreateThread(NULL, 0, SkipWatchThread, NULL, 0, NULL);
  if (t) CloseHandle(t);
  g_state = kDone;
  Log("skip: watcher started (transport=%s)", TransportName());
}

}  // namespace

DWORD WINAPI EulaThread(LPVOID);

// Present cannot drive the skip: while the movie plays there are NO frames at
// all - the AVI window is painted by the Video-for-Windows player, not by the
// D3D9 device - so a Present-driven skip can never fire. Same trap as the EULA
// dialog: the handler depended on the thing it was supposed to unblock. This
// polls instead, which is why it works.
DWORD WINAPI SkipTickThread(LPVOID) {
  for (int i = 0; i < 600; ++i) {  // ~2 minutes, then stop asking
    IntroSkipTick();
    Sleep(200);
  }
  return 0;
}

void IntroSkipInit(bool passive) {
  g_passiveMode = passive;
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

  if (g_passiveMode) {
    // Passive: no InputAPI client, no version file, no outbound packets. The
    // posted-message skip still runs - the licence dialog appears before any
    // device exists, so without it passive mode cannot even reach a menu.
    g_transport = kPostOnly;
    Log("skip: transport=posted messages only (passive)");
  } else if (GetFileAttributesA("Z:\\") != INVALID_FILE_ATTRIBUTES) {
    g_transport = kInputApi;
    // WSAStartup is DEFERRED to the skip thread on purpose. Called here it runs
    // under the loader lock, and measured on hardware 2026-11-30: age2_x1 dies
    // at ~2 s, before Direct3DCreate9, in every mode that starts an InputAPI
    // client - while passive, which starts none, reaches CreateDevice happily.
    // A nohooks run (drawing on, input hooks off) died too, which isolates it
    // to this and nothing else.
    Log("skip: transport=InputAPI fallback + posted messages (headset) dir=%s "
        "(socket setup deferred until the skip thread runs)",
        g_handshakeDir);
  } else {
    g_transport = kPcDebug;
    Log("skip: transport=posted messages (no Z:\\ - desktop)");
  }

  // Dismiss the licence dialog whatever else happens; it blocks start-up.
  HANDLE eula = CreateThread(NULL, 0, EulaThread, NULL, 0, NULL);
  if (eula) CloseHandle(eula);

  g_state = kWaitWindow;

  // Drive the skip from its own clock, not from Present (see SkipTickThread).
  HANDLE tick = CreateThread(NULL, 0, SkipTickThread, NULL, 0, NULL);
  if (tick) CloseHandle(tick);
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

void IntroSkipNoteMode(unsigned w, unsigned h) {
  g_gameW = w;
  g_gameH = h;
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
          Log("skip: gave up after %lu s - no key ever reached the game",
              (unsigned long)(kGiveUpMs / 1000));
        } else {
          // One press fires the whole attempt asynchronously, so this state
          // moves straight to done.
          FireDown();
          g_state = kDone;
          Log("skip: watcher firing (%s)", TransportName());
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
