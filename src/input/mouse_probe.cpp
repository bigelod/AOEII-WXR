#include "mouse_probe.h"

#include <windows.h>
#include <stdlib.h>

#include "../log.h"
#include "cursor_hook.h"

namespace wxr {
namespace {

volatile LONG g_busy = 0;
bool g_escDown = false;

// Keep the square small enough to stay on the table and large enough to be
// unmistakable: 120 px on a 1920x1080 client.
const int kLegPixels = 120;
const int kStepPixels = 12;
const DWORD kStepMs = 18;
const DWORD kClickHoldMs = 45;

bool ProbeAllowed() {
  // Debug-only by construction: a headset always has Z:\.
  if (GetFileAttributesA("Z:\\") != INVALID_FILE_ATTRIBUTES) return false;

  // Only when the game's own render window is in front - never a dialog, never
  // another application.
  const HWND game = CursorHookGameWindow();
  const HWND fg = GetForegroundWindow();
  return game && fg == game;
}

void MoveBy(int dx, int dy) {
  const int steps = (dx || dy) ? (max(abs(dx), abs(dy)) / kStepPixels) : 0;
  if (steps <= 0) {
    mouse_event(MOUSEEVENTF_MOVE, dx, dy, 0, 0);
    return;
  }
  const int sx = dx / steps;
  const int sy = dy / steps;
  for (int i = 0; i < steps; ++i) {
    mouse_event(MOUSEEVENTF_MOVE, sx, sy, 0, 0);
    Sleep(kStepMs);
  }
}

void Click(bool right, const char* at) {
  POINT p = {0, 0};
  GetCursorPos(&p);
  if (right) {
    mouse_event(MOUSEEVENTF_RIGHTDOWN, 0, 0, 0, 0);
    Sleep(kClickHoldMs);
    mouse_event(MOUSEEVENTF_RIGHTUP, 0, 0, 0, 0);
  } else {
    mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0);
    Sleep(kClickHoldMs);
    mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0);
  }
  Log("probe: %s click at (%ld,%ld) %s", right ? "RIGHT" : "LEFT", p.x, p.y,
      at);
}

DWORD WINAPI ProbeThread(LPVOID) {
  // Let the ESC key-up happen first so the game is not confused by a held key.
  Sleep(120);

  POINT start = {0, 0};
  GetCursorPos(&start);
  Log("probe: begin at (%ld,%ld), square %d px, RIGHT click at bottom, LEFT "
      "click at top",
      start.x, start.y, kLegPixels);

  Log("probe: leg down");
  MoveBy(0, kLegPixels);      // down
  Click(true, "bottom");

  Log("probe: leg right");
  MoveBy(kLegPixels, 0);      // right
  Log("probe: leg up");
  MoveBy(0, -kLegPixels);     // up
  Click(false, "top");

  Log("probe: leg left");
  MoveBy(-kLegPixels, 0);     // left, closing the square

  POINT end = {0, 0};
  GetCursorPos(&end);
  Log("probe: end at (%ld,%ld) delta=(%ld,%ld)", end.x, end.y, end.x - start.x,
      end.y - start.y);

  InterlockedExchange(&g_busy, 0);
  return 0;
}

}  // namespace

void MouseProbeOnKeyboardState(const unsigned char* keys) {
  if (!keys) return;

  const bool down = (keys[0x59] & 0x80) != 0;
  if (!down) {
    g_escDown = false;
    return;
  }
  if (g_escDown) return;  // still held
  g_escDown = true;

  if (InterlockedCompareExchange(&g_busy, 1, 0) != 0) {
    Log("probe: Y pressed while a probe is running - ignored");
    return;
  }

  if (!ProbeAllowed()) {
    InterlockedExchange(&g_busy, 0);
    Log("probe: Y pressed but the game window is not foreground (or this is "
        "a headset) - probe not run");
    return;
  }

  Log("probe: Y edge - running the mouse square");
  HANDLE t = CreateThread(NULL, 0, ProbeThread, NULL, 0, NULL);
  if (t) {
    CloseHandle(t);
  } else {
    InterlockedExchange(&g_busy, 0);
    Log("probe: CreateThread failed err=%lu", GetLastError());
  }
}

}  // namespace wxr
