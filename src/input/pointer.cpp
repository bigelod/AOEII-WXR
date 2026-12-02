#include "pointer.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>  // atoi, for the edge margin file
#include <math.h>

#include "../log.h"
#include "../render/table.h"
#include "../xr/client.h"
#include "cursor_hook.h"
#include "msg_hook.h"

// Defined in d3d9_proxy.cpp: is the GAME presenting right now? False at a menu
// (the menu stops presenting) and true in a match.
extern "C" int AeGameIdle();

namespace wxr {
namespace {

PointerHit g_hit = {false, -1, {0, 0, 0}, 0.0f, 0.0f, 0, 0};

// Last pixel the ray actually struck. At a menu the player often looks level,
// the ray sails over the table and g_hit.px/py stay 0 - a click would then be
// posted at the top-left corner. Carrying the last real hit means a click lands
// where the pointer last was, which is what the player saw.
int g_lastPx = -1;
int g_lastPy = -1;
unsigned g_w = 0;
unsigned g_h = 0;
bool g_loggedInjection = false;

// --------------------------------------------------------------- edge margin
//
// The game scrolls the map when the pointer reaches the window border, and a
// drag that starts inside the view can never leave it: the scroll moves the
// WORLD, not the pointer, so a drag box (or a building placement) stops growing
// at one screen. On the table there is no reason to reach the last few pixels -
// the game's own edge scrolling is useless in VR - so the pointer, and every
// click that follows it, is held that far inside.
//
// 8 px, from the owner's "maybe 5 around all sides": a value AT the boundary can
// still be inside the trigger zone, and 8 of 1920 is 0.4% of the width, which
// no one can see. aoe2wxr_edgemargin.txt overrides it with one integer
// (0 disables, 64 is the ceiling).
int EdgeMargin() {
  static int margin = -1;
  if (margin >= 0) return margin;
  margin = 8;
  char p[MAX_PATH];
  _snprintf_s(p, sizeof(p), _TRUNCATE, "%s\\aoe2wxr_edgemargin.txt",
              ModuleDir());
  HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    char b[16] = {0};
    DWORD got = 0;
    ReadFile(h, b, sizeof(b) - 1, &got, NULL);
    CloseHandle(h);
    const int v = atoi(b);
    margin = (v < 0) ? 0 : (v > 64 ? 64 : v);
  }
  Log("pointer: edge margin %d px - the pointer cannot reach the border, so "
      "the game cannot edge-scroll",
      margin);
  return margin;
}

// Hold a game pixel inside the frame by the edge margin. One place, so the
// crosshair, the warped cursor and every posted click agree.
void ClampToFrame(int& px, int& py) {
  const int m = EdgeMargin();
  const int maxX = (int)g_w - 1;
  const int maxY = (int)g_h - 1;
  const int loX = (m * 2 < maxX) ? m : 0;
  const int loY = (m * 2 < maxY) ? m : 0;
  const int hiX = maxX - loX;
  const int hiY = maxY - loY;
  if (px < loX) px = loX;
  if (px > hiX) px = hiX;
  if (py < loY) py = loY;
  if (py > hiY) py = hiY;
}

void RotateByQuat(const float q[4], float x, float y, float z, float out[3]) {
  const float ux = q[0], uy = q[1], uz = q[2], w = q[3];
  const float cx = uy * z - uz * y;
  const float cy = uz * x - ux * z;
  const float cz = ux * y - uy * x;
  const float ccx = uy * cz - uz * cy;
  const float ccy = uz * cx - ux * cz;
  const float ccz = ux * cy - uy * cx;
  out[0] = x + 2.0f * (w * cx + ccx);
  out[1] = y + 2.0f * (w * cy + ccy);
  out[2] = z + 2.0f * (w * cz + ccz);
}

bool Pressed(const XrState& st, int i) {
  return i >= 0 && i < st.buttonCount && st.buttons[i] == 'T';
}

// InputAPI click, verified on device 2026-11-29: the message form is
// comma-separated true/false, NOT the T/F run the documentation shows -
// XrVersion05 parses each field with Boolean.parseBoolean, which is false for
// "T". With the T/F form the runtime sets every button to false and the click
// silently does nothing.
//
// One socket reused; the runtime injects at the current pointer, so this must
// be paired with the warp above, position first.
// InputAPI key message. X11 keycodes are physical positions (XKeycode.cs),
// not ASCII: H is 43, not 72.
void SendKey(int x11) {
  static SOCKET sock = INVALID_SOCKET;
  static bool wsa = false;
  if (!wsa) {
    wsa = true;
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  }
  if (sock == INVALID_SOCKET) return;

  char msg[16];
  _snprintf_s(msg, sizeof(msg), _TRUNCATE, "K,%d", x11);

  sockaddr_in to;
  ZeroMemory(&to, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_port = htons(7728);
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  const bool ok = sendto(sock, msg, (int)strlen(msg), 0, (sockaddr*)&to,
                         sizeof(to)) != SOCKET_ERROR;
  Log("inputapi: key %d %s", x11, ok ? "sent" : "FAILED");
}

// Menus ignore InputAPI button injection: measured 2026-11-30, 46 clicks sent
// at the title screen and ZERO button messages reached the game's pump, while
// the same injection commands units in a match. What the title screen does
// answer is a posted message - it is how our intro skip works there.
//
// The game's own client area is the coordinate space, which is exactly what
// g_hit.px/py already are (pointer maps to the frame texture, 800x600, and in
// fullscreen client == that space).
void PostClickAt(int px, int py, bool right) {
  const HWND w = CursorHookGameWindow();
  if (!w) {
    Log("pointer: no game window - click dropped");
    return;
  }
  const LPARAM at = MAKELPARAM(px, py);
  PostMessageA(w, WM_MOUSEMOVE, 0, at);
  PostMessageA(w, right ? WM_RBUTTONDOWN : WM_LBUTTONDOWN,
               right ? MK_RBUTTON : MK_LBUTTON, at);
  // A frame or two between down and up: the menu samples state per frame, and
  // a pair that arrives inside one frame can read as no click at all.
  Sleep(30);
  PostMessageA(w, right ? WM_RBUTTONUP : WM_LBUTTONUP, 0, at);
  Log("pointer: %s click POSTED to the game window at (%d,%d)",
      right ? "RIGHT" : "LEFT", px, py);
}

void SendClick(bool right) {
  // Where to click: the live hit if there is one, else the last real one.
  int px = g_hit.valid ? g_hit.px : g_lastPx;
  int py = g_hit.valid ? g_hit.py : g_lastPy;
  if (px < 0 || py < 0) {
    Log("pointer: click with no hit and no history - dropped");
    return;
  }
  if (g_w && g_h) ClampToFrame(px, py);  // never on the border: no edge scroll

  // Menu (game not presenting): post the message. Match (presenting): InputAPI,
  // which is proven there.
  if (AeGameIdle()) {
    PostClickAt(px, py, right);
    return;
  }

  static SOCKET sock = INVALID_SOCKET;
  static bool wsa = false;
  if (!wsa) {
    wsa = true;
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  }
  if (sock == INVALID_SOCKET) return;

  const char* msg = right ? "M,false,true,false,false,false"
                          : "M,true,false,false,false,false";

  sockaddr_in to;
  ZeroMemory(&to, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_port = htons(7728);
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  const bool ok = sendto(sock, msg, (int)strlen(msg), 0, (sockaddr*)&to,
                         sizeof(to)) != SOCKET_ERROR;
  Log("inputapi: %s click %s", right ? "RIGHT" : "LEFT",
      ok ? "sent" : "FAILED");
}

// Drive the game cursor to our point.
//
// 2026-11-29, measured on device: SetCursorPos warps work inside the container
// **whenever WinlatorXR's own mouse control is off**, and in MODE_VR = 1 the
// runtime suppresses its mouse. So this is not the PC-only path it was written
// as - the write wins in VR mode, which is the mode this mod runs in.
//
// SetCursorPos, not SendInput: it is the call the "warp 4 corners" button
// proved on device. ClipCursor is cleared first because the game sets its own
// clip rect and would silently swallow warps near the edges.
void DriveGameCursor(int px, int py) {
  const HWND wnd = CursorHookGameWindow();
  if (!wnd) return;
  POINT p = {px, py};
  if (!ClientToScreen(wnd, &p)) return;

  ClipCursor(NULL);
  SetCursorPos(p.x, p.y);

  if (!g_loggedInjection) {
    g_loggedInjection = true;
    Log("pointer: warping the cursor via SetCursorPos (game pixel %d,%d)",
        px, py);
  }
}

// ------------------------------------------------------- keep it off the edge
//
// Blocking the scroll in our own maths is not enough: the pointer can be moved
// by somebody else too - the runtime's own mouse in non-VR mode, Virtual
// Desktop's laser, and the game's own re-centring. All of them go through the
// OS cursor, so the OS is the one place that can bind them: ClipCursor refuses
// to place the cursor outside the rect, whoever asks.
//
// The game sets its own clip rect (that is why DriveGameCursor clears it before
// warping), so ours has to be re-applied; every 500 ms is enough because a
// lost clip only matters for the instant before the next present. The clip is
// only held while the game is the foreground window, so it can never trap the
// mouse on the desktop.
void MaintainCursorClip() {
  static DWORD last = 0;
  const DWORD now = GetTickCount();
  if (last && now - last < 500) return;
  last = now;

  const HWND wnd = CursorHookGameWindow();
  if (!wnd) return;
  if (GetForegroundWindow() != wnd) {
    ClipCursor(NULL);
    return;
  }
  RECT c;
  if (!GetClientRect(wnd, &c)) return;
  POINT tl = {c.left, c.top};
  POINT br = {c.right, c.bottom};
  if (!ClientToScreen(wnd, &tl) || !ClientToScreen(wnd, &br)) return;

  const int m = EdgeMargin();
  RECT clip = {tl.x + m, tl.y + m, br.x - m, br.y - m};
  if (clip.right - clip.left < 8 || clip.bottom - clip.top < 8) return;
  if (!ClipCursor(&clip)) {
    static bool told = false;
    if (!told) {
      told = true;
      Log("pointer: ClipCursor refused - the OS window keeps its own clip, so "
          "only our own warps are held off the edge");
    }
  }
}

}  // namespace

void PointerSetFrameSize(unsigned w, unsigned h) {
  g_w = w;
  g_h = h;
}

const PointerHit& Pointer() { return g_hit; }

void PointerUpdate() {
  // Before the pose check, deliberately: the clip has to hold even when no
  // runtime is speaking (a PC session driven by the desktop mouse), which is
  // exactly the case where somebody else is moving the cursor.
  MaintainCursorClip();

  const XrState& st = XrGetState();
  if (!st.valid) return;

  // One owner at a time: a held trigger or grip holds it. Right wins if both
  // are down, which is arbitrary but stable - and a stable owner is worth more
  // than a perfectly fair one.
  static int active = 1;
  const bool rDown = Pressed(st, 18) || Pressed(st, 12);  // right trigger, grip
  const bool lDown = Pressed(st, 7) || Pressed(st, 0);    // left trigger, grip
  if (rDown)
    active = 1;
  else if (lDown)
    active = 0;

  // Trigger, first pass: click wherever the pointer currently is. Position is
  // warped above, so the pair is "warps, then clicks" - the runtime injects at
  // the current pointer, not at any position we send.
  //
  // The owner's full mapping (right click with a unit selected, left click on
  // UI or with nothing selected) needs game state we do not read yet, so this
  // deliberately does the simple, provable thing first.
  static bool prevTrigger = false;
  const bool trigger = Pressed(st, 18) || Pressed(st, 7);  // R or L trigger
  if (trigger && !prevTrigger) {
    DriveGameCursor(g_hit.px, g_hit.py);  // position first, then click
    SendClick(false);                     // left click
  }
  prevTrigger = trigger;

  // Grip, first pass: right click. The table-move and radial gestures will
  // claim grip later, which is why this is deliberately its own edge rather
  // than being folded into the trigger's.
  static bool prevGrip = false;
  const bool grip = Pressed(st, 12) || Pressed(st, 0);  // R or L grip
  if (grip && !prevGrip) {
    DriveGameCursor(g_hit.px, g_hit.py);
    SendClick(true);                      // right click
  }
  prevGrip = grip;

  // Right stick click -> idle villager (tap) or Town Center (hold).
  //
  // Owner's call, 2026-11-30: finding an idle villager is the more frequent
  // action, so the SHORT press is "." (VK_OEM_PERIOD) and holding the button
  // sends H. Both go out as real key messages (the channel proven to reach this
  // game) plus a state pulse, because InputAPI keyboard does not reach it.
  const int kVkIdle = VK_OEM_PERIOD;  // "." cycles idle villagers
  static bool stickDown = false;
  static bool stickConsumed = false;
  static DWORD stickDownAt = 0;
  const bool stickClick = Pressed(st, 13);

  if (stickClick && !stickDown) {
    stickDown = true;
    stickConsumed = false;
    stickDownAt = GetTickCount();
  } else if (!stickClick && stickDown) {
    stickDown = false;
    if (!stickConsumed) {
      KeyTap(kVkIdle);
      KeyPulse(kVkIdle, 12);
      Log("input: right stick tap -> idle villager");
    }
  }

  // Held past the threshold: it is H, and the release must not also send the
  // idle-villager key. 400 ms is long enough not to trigger on a careless tap.
  if (stickDown && !stickConsumed && (GetTickCount() - stickDownAt) >= 400) {
    KeyTap('H');
    KeyPulse('H', 12);
    stickConsumed = true;
    Log("input: right stick hold -> H (Town Center)");
  }

  const XrPose& hand = active ? st.right : st.left;
  const TableGeom& t = Table();

  float dir[3];
  RotateByQuat(hand.q, 0, 0, -1, dir);  // OpenXR forward
  dir[2] = -dir[2];                     // left-handed, as everywhere else

  const float origin[3] = {hand.p[0], hand.p[1] + t.eyeHeight, -hand.p[2]};

  if (fabsf(dir[1]) < 1e-5f) return;  // parallel to the table

  const float dist = (t.tableY - origin[1]) / dir[1];

  static bool loggedRay = false;
  if (!loggedRay) {
    loggedRay = true;
    LogV("pointer: ray hand=%d q=(%.3f,%.3f,%.3f,%.3f) p=(%.2f,%.2f,%.2f) "
        "origin=(%.2f,%.2f,%.2f) dir=(%.3f,%.3f,%.3f) dist=%.3f",
        active, hand.q[0], hand.q[1], hand.q[2], hand.q[3], hand.p[0],
        hand.p[1], hand.p[2], origin[0], origin[1], origin[2], dir[0], dir[1],
        dir[2], dist);
  }

  if (dist <= 0.0f) return;  // table is behind the hand

  const float hx = origin[0] + dir[0] * dist;
  const float hz = origin[2] + dir[2] * dist;

  const float halfW = t.tableW * 0.5f;
  const float z0 = t.tableNear;
  const float z1 = t.tableNear + t.tableD;

  // Off the table: keep the last good point rather than snapping to an edge.
  if (hx < -halfW || hx > halfW || hz < z0 || hz > z1) return;

  const float u = (hx + halfW) / t.tableW;
  const float v = 1.0f - (hz - z0) / t.tableD;  // v=0 is the far edge

  g_hit.valid = true;
  g_hit.hand = active;
  g_hit.world[0] = hx;
  g_hit.world[1] = t.tableY;
  g_hit.world[2] = hz;
  g_hit.u = u;
  g_hit.v = v;

  if (g_w && g_h) {
    g_hit.px = (int)(u * (float)g_w);
    g_hit.py = (int)(v * (float)g_h);
    ClampToFrame(g_hit.px, g_hit.py);
    g_lastPx = g_hit.px;  // remembered for clicks fired when the ray misses
    g_lastPy = g_hit.py;
    // Rate-limited at verbose: a sweep of the controller should trace a path
    // across the table, and one-shot logging cannot show a path.
    if (Verbose()) {
      static DWORD lastHitLog = 0;
      const DWORD nowHit = GetTickCount();
      if (nowHit - lastHitLog > 250) {
        lastHitLog = nowHit;
        Log("pointer: hit hand=%d pixel=(%d,%d) world=(%.2f,%.2f,%.2f)", active,
            g_hit.px, g_hit.py, g_hit.world[0], g_hit.world[1], g_hit.world[2]);
      }
    }
    DriveGameCursor(g_hit.px, g_hit.py);
  }
}

}  // namespace wxr
