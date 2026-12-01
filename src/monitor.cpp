// AOEII-WXR - which monitor is "ours".
//
// The owner works in a Quest 3 virtual display while the game runs on the real
// 1080p one. Windows' idea of "primary" changes under him (Virtual Desktop can
// make the virtual display primary, and the game's own display-mode switches
// reflow the desktop), so (0,0) is not a reliable answer to "the real monitor".
//
// Selection, in order:
//   1. aoe2wxr_monitor.txt beside the DLL:
//        "1920x1080"  -> the monitor whose size is that, or
//        "0", "1", …  -> the Nth monitor in enumeration order, or
//        "primary"    -> whatever Windows says
//   2. otherwise: a 1920x1080 monitor if one exists (the desktop test box), else
//      the primary.
//
// Nothing here runs on a headset: the container has one display.

#include "monitor.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "log.h"

namespace wxr {
namespace {

struct Found {
  int index;
  RECT rect;
  bool primary;
};

Found g_found[8];
int g_count = 0;

BOOL CALLBACK MonProc(HMONITOR h, HDC, LPRECT, LPARAM) {
  if (g_count >= 8) return FALSE;
  MONITORINFO mi;
  ZeroMemory(&mi, sizeof(mi));
  mi.cbSize = sizeof(mi);
  if (!GetMonitorInfoA(h, &mi)) return TRUE;
  g_found[g_count].index = g_count;
  g_found[g_count].rect = mi.rcMonitor;
  g_found[g_count].primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
  ++g_count;
  return TRUE;
}

}  // namespace

MonitorPick PickMonitor() {
  MonitorPick out;
  out.x = 0;
  out.y = 0;
  out.w = GetSystemMetrics(SM_CXSCREEN);
  out.h = GetSystemMetrics(SM_CYSCREEN);
  out.primary = true;
  out.label[0] = 0;

  g_count = 0;
  EnumDisplayMonitors(NULL, NULL, MonProc, 0);
  if (!g_count) return out;

  int choice = -1;
  char want[64] = {0};

  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_monitor.txt",
              ModuleDir());
  HANDLE fh = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (fh != INVALID_HANDLE_VALUE) {
    DWORD n = 0;
    ReadFile(fh, want, sizeof(want) - 1, &n, NULL);
    CloseHandle(fh);
  }

  if (want[0]) {
    int w = 0, h = 0;
    if (sscanf_s(want, "%dx%d", &w, &h) == 2) {
      for (int i = 0; i < g_count; ++i) {
        if ((g_found[i].rect.right - g_found[i].rect.left) == w &&
            (g_found[i].rect.bottom - g_found[i].rect.top) == h) {
          choice = i;
          break;
        }
      }
    } else if (_strnicmp(want, "primary", 7) != 0) {
      const int idx = atoi(want);
      if (idx >= 0 && idx < g_count) choice = idx;
    }
  }

  if (choice < 0 && _strnicmp(want, "primary", 7) != 0) {
    // Default: the real 1080p monitor if there is one.
    for (int i = 0; i < g_count; ++i) {
      if ((g_found[i].rect.right - g_found[i].rect.left) == 1920 &&
          (g_found[i].rect.bottom - g_found[i].rect.top) == 1080) {
        choice = i;
        break;
      }
    }
  }

  if (choice < 0) choice = 0;

  out.x = g_found[choice].rect.left;
  out.y = g_found[choice].rect.top;
  out.w = g_found[choice].rect.right - g_found[choice].rect.left;
  out.h = g_found[choice].rect.bottom - g_found[choice].rect.top;
  out.primary = g_found[choice].primary;
  _snprintf_s(out.label, sizeof(out.label), _TRUNCATE, "monitor %d of %d",
              choice, g_count);
  return out;
}

}  // namespace wxr
