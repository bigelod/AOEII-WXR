// AOEII-WXR - the canvas probe.
//
// One question: does WinlatorXR's VR renderer show a window that is OURS rather
// than the game's?
//
// Why our window could work at all, from the runtime's own source
// (WinlatorXR-private, GLRenderer.renderWindows):
//
//   singleWindow = forceFullscreen;
//   if (fullscreen && !renderableWindows.isEmpty()) { ... singleWindow = true; }
//   if (singleWindow) { window = renderableWindows.get(size() - 1); ... }
//
// i.e. in VR it draws ONE window - the LAST one collected, which walks the
// window tree in order. A window created after the game's is therefore the one
// on the headset, whatever its class or owner.
//
// If that is true, a 1400x1400 window of ours can present a 1400x1400 canvas
// while the game keeps its own smaller surface - the thing Dd7to9's own override
// could not deliver.
//
// This probe is deliberately a plain GDI window painted solid magenta: it tests
// the SELECTION, with nothing else in the way. If the headset goes magenta, the
// route is open and the next step is to present the composite there. If it
// shows the game, the renderer is choosing by some other rule and the idea is
// closed.

#include "probe_window.h"

#include <windows.h>

#include "log.h"
#include "monitor.h"

namespace wxr {
namespace {

HWND g_probe = NULL;

LRESULT CALLBACK ProbeProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
  switch (msg) {
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT r;
      GetClientRect(h, &r);
      HBRUSH b = CreateSolidBrush(RGB(255, 0, 255));  // magenta, unmistakable
      FillRect(dc, &r, b);
      DeleteObject(b);
      EndPaint(h, &ps);
      return 0;
    }
    case WM_ERASEBKGND:
      return 1;
    case WM_TIMER:
      // Re-raise: the game re-asserts its own window on mode changes, which
      // puts it back on top of us. Four times a second keeps us last.
      SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
      InvalidateRect(h, NULL, FALSE);  // keep it painted as modes change
      return 0;
    default:
      return DefWindowProcA(h, msg, wp, lp);
  }
}

DWORD WINAPI ProbeThread(LPVOID) {
  // Created AFTER the game's window, not before it. WinlatorXR's renderer takes
  // the LAST window it collects, and a window created first is always behind a
  // window created later - which is exactly "the magenta window lost priority
  // to AoE2 itself".
  Sleep(2500);

  WNDCLASSA wc;
  ZeroMemory(&wc, sizeof(wc));
  wc.lpfnWndProc = ProbeProc;
  wc.hInstance = GetModuleHandleA(NULL);
  wc.lpszClassName = "AOE2WXRPROBE";
  wc.hbrBackground = (HBRUSH)GetStockObject(NULL_BRUSH);
  if (!RegisterClassA(&wc)) {
    Log("probe: RegisterClass failed err=%lu", GetLastError());
    return 0;
  }

  // The REAL monitor, not whatever is primary right now. (0,0) is the wrong
  // answer once Virtual Desktop makes the headset display primary.
  const MonitorPick m = PickMonitor();
  const int w = m.w;
  const int h = m.h;

  // WS_POPUP, no caption, no activation: it must not take focus from the game,
  // which needs it for its own input.
  g_probe = CreateWindowExA(WS_EX_TOPMOST | WS_EX_NOACTIVATE, "AOE2WXRPROBE",
                            "AOEII-WXR canvas probe", WS_POPUP | WS_VISIBLE, m.x,
                            m.y, w, h, NULL, NULL, GetModuleHandleA(NULL), NULL);
  if (!g_probe) {
    Log("probe: CreateWindow failed err=%lu", GetLastError());
    return 0;
  }
  SetWindowPos(g_probe, HWND_TOPMOST, m.x, m.y, w, h,
               SWP_SHOWWINDOW | SWP_NOACTIVATE);
  SetTimer(g_probe, 1, 250, NULL);  // re-raise + repaint
  UpdateWindow(g_probe);
  Log("probe: window %dx%d at (%d,%d) on %s created (%p) - if the headset "
      "shows MAGENTA, the renderer takes OUR window and a bigger canvas is "
      "possible",
      w, h, m.x, m.y, m.label, (void*)g_probe);

  // A window with no message loop never gets WM_PAINT, so it would be a blank
  // rectangle in the capture - indistinguishable from "the renderer ignored
  // us". Pump messages for the life of the process.
  MSG msg;
  while (GetMessageA(&msg, NULL, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
  return 0;
}

}  // namespace

void ProbeWindowStart() {
  HANDLE t = CreateThread(NULL, 0, ProbeThread, NULL, 0, NULL);
  if (t) CloseHandle(t);
}

}  // namespace wxr
