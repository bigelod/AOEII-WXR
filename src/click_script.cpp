// AOEII-WXR - replay a list of clicks into the game window.
//
// Purpose: get from the title screen into a skirmish without a human at the
// mouse, so the 3D table can be tested on real gameplay. The owner supplies the
// coordinates; this posts them.
//
// Posted messages, not InputAPI: measured on this title, the menus ignore
// injected button state but accept WM_LBUTTONDOWN/UP posted to the window. Same
// channel as the intro skip.
//
// File: aoe2wxr_clicks.txt beside the DLL, one click per line:
//
//     # x y delay_after_ms      (client coordinates of the game window)
//     400 300 800
//     220 180 1200
//
// A line starting with "wait" is a pause: "wait 2000".
// Lines starting with # or empty are ignored. The file is read once, at start-up.

#include "click_script.h"

#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "log.h"
#include "input/cursor_hook.h"

namespace wxr {
namespace {

void PostClick(HWND w, int x, int y, const char* why) {
  const LPARAM at = MAKELPARAM(x, y);
  PostMessageA(w, WM_MOUSEMOVE, 0, at);
  PostMessageA(w, WM_LBUTTONDOWN, MK_LBUTTON, at);
  Sleep(30);
  PostMessageA(w, WM_LBUTTONUP, 0, at);
  Log("clicks: posted (%d,%d) %s", x, y, why ? why : "");
}

DWORD WINAPI ClickThread(LPVOID) {
  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_clicks.txt",
              ModuleDir());
  HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) return 0;

  static char buf[8192];
  DWORD got = 0;
  ReadFile(h, buf, sizeof(buf) - 1, &got, NULL);
  CloseHandle(h);
  buf[got] = 0;

  // Let the game reach its title screen: the intro skip finishes around 4-5 s.
  Sleep(7000);

  const HWND w = CursorHookGameWindow();
  if (!w) {
    Log("clicks: no game window - script not run");
    return 0;
  }

  int n = 0;
  char* ctx = NULL;
  for (char* line = strtok_s(buf, "\r\n", &ctx); line;
       line = strtok_s(NULL, "\r\n", &ctx)) {
    while (*line == ' ' || *line == '\t') ++line;
    if (!*line || *line == '#') continue;

    if (strncmp(line, "wait", 4) == 0) {
      const int ms = atoi(line + 4);
      if (ms > 0 && ms < 60000) Sleep(ms);
      continue;
    }

    int x = 0, y = 0, after = 600;
    const int f = sscanf_s(line, "%d %d %d", &x, &y, &after);
    if (f < 2) continue;
    if (x < 0 || y < 0 || x > 4096 || y > 4096) continue;

    char why[32];
    _snprintf_s(why, sizeof(why), _TRUNCATE, "(script step %d)", n + 1);
    PostClick(w, x, y, why);
    ++n;
    Sleep(after > 0 ? after : 600);
  }

  Log("clicks: script finished, %d clicks", n);
  return 0;
}

}  // namespace

void ClickScriptStart() {
  HANDLE t = CreateThread(NULL, 0, ClickThread, NULL, 0, NULL);
  if (t) CloseHandle(t);
}

}  // namespace wxr
