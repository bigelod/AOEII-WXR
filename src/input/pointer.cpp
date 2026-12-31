#include "pointer.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>  // atoi, for the edge margin file
#include <stdint.h>
#include <math.h>

#include "../log.h"
#include "../render/table.h"
#include "../xr/client.h"
#include "cursor_hook.h"
#include "msg_hook.h"

// Defined in d3d9_proxy.cpp: is the GAME presenting right now? False at a menu
// (the menu stops presenting) and true in a match.
extern "C" int AeGameIdle();
// Defined in d3d9_proxy.cpp: 1 = a match is running, 0 = menu/modal.
extern "C" int AeInGame();

namespace wxr {
namespace {

PointerHit g_hit = {false, kSurfaceNone, -1, {0, 0, 0}, 0.0f, 0.0f, 0, 0};
int g_lastSurface = kSurfaceGround;  // surface of the last real hit
// The ray's GROUND projection (ray ∩ table plane), updated only while that
// point is inside the table. Kept separate from g_hit (the surface hit) so
// a drag can follow the ground even when the ray crosses a sprite: today
// g_hit IS the ground hit, but Stage 11 billboards will split the two.
bool g_groundValid = false;
int g_groundPx = 0, g_groundPy = 0;

// Last pixel the ray actually struck. At a menu the player often looks level,
// the ray sails over the table and g_hit.px/py stay 0 - a click would then be
// posted at the top-left corner. Carrying the last real hit means a click lands
// where the pointer last was, which is what the player saw.
int g_lastPx = -1;
int g_lastPy = -1;
unsigned g_w = 0;
unsigned g_h = 0;
bool g_loggedInjection = false;

// The border ring just outside the 3D table rectangle. Aiming in it shows the
// ring; a fresh grip press there grabs the table instead of right-clicking the
// game. Never in menus/2D modes and never while a game press/drag is in flight.
bool g_borderValid = false;
int g_borderHand = -1;
float g_borderWorld[2] = {0.0f, 0.0f};
char g_lastAction[32] = "none";
char g_stickScroll[32] = "none";
unsigned g_inputApiFailures = 0;

void SetLastAction(const char* text) {
  _snprintf_s(g_lastAction, sizeof(g_lastAction), _TRUNCATE, "%s", text);
}

struct TableGrab {
  bool active = false;
  int hand = -1;        // 1 = right, 0 = left: the first grip / current owner
  bool twoHand = false;
  float startTableX = 0.0f;
  float startTableY = 0.0f;
  float startTableZ = 0.0f;
  float startTableYaw = 0.0f;
  float startTableScale = 1.0f;
  float startHand[3] = {0.0f, 0.0f, 0.0f};  // one-hand translation anchor
  float startMid[3] = {0.0f, 0.0f, 0.0f};   // two-hand midpoint anchor
  float startLineAngle = 0.0f;              // two-hand yaw (XZ line angle)
  float startSep = 0.0f;                    // two-hand scale (3D separation)
};
constexpr float kTableMoveGain = 2.0f;  // hand -> table translation multiplier
TableGrab g_grab;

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

// ----------------------------------------------------------- stick scrolling
//
// Owner spec (Stage 7): either thumbstick scrolls the map as HELD arrow keys -
// both sticks do the same job, no left/right split. Delivered through the same
// in-process key-state hooks as KeyPulse (GetKeyState / GetAsyncKeyState /
// GetKeyboardState); never synthesised OS events (PC_INPUT.md section 3.2).
// Deadzone default 0.20, overridable with aoe2wxr_deadzone.txt (clamped
// 0.05..0.90). Larger-magnitude stick wins when both are deflected - never
// sum them (two hands would fight and cancel). Quantise to the four arrow
// keys, 8-way: diagonals hold two keys at once (boundary at 22.5 degrees).
// Scroll speed is the game's own. Stuck-key discipline: every held arrow is
// released on deadzone, menu/modal (AeInGame()==0), pose loss and shutdown.
float StickDeadzone() {
  static float dz = -1.0f;
  if (dz >= 0.0f) return dz;
  dz = 0.20f;
  bool have = false;
  char p[MAX_PATH];
  _snprintf_s(p, sizeof(p), _TRUNCATE, "%s\\aoe2wxr_deadzone.txt",
              ModuleDir());
  HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    char b[32] = {0};
    DWORD got = 0;
    ReadFile(h, b, sizeof(b) - 1, &got, NULL);
    CloseHandle(h);
    const float v = (float)atof(b);
    if (v >= 0.05f && v <= 0.90f) {
      dz = v;
      have = true;
    }
  }
  Log("stick: deadzone %.2f (%s)", dz,
      have ? "aoe2wxr_deadzone.txt" : "default 0.20");
  return dz;
}

void UpdateStickScroll(const XrState& st) {
  static int heldX = 0, heldY = 0;  // sign of each axis' held arrow key
  auto releaseHeld = [&]() {
    if (heldX != 0) {
      wxr::KeyHold(heldX > 0 ? VK_RIGHT : VK_LEFT, false);
      heldX = 0;
    }
    if (heldY != 0) {
      wxr::KeyHold(heldY > 0 ? VK_UP : VK_DOWN, false);
      heldY = 0;
    }
    _snprintf_s(g_stickScroll, sizeof(g_stickScroll), _TRUNCATE, "none");
  };
  if (!st.valid || AeInGame() == 0) {
    releaseHeld();
    return;
  }

  // Larger magnitude wins; ties (both zero) leave the left selected harmlessly.
  const float lx = st.stickLeft[0], ly = st.stickLeft[1];
  const float rx = st.stickRight[0], ry = st.stickRight[1];
  const float l2 = lx * lx + ly * ly;
  const float r2 = rx * rx + ry * ry;
  float x = lx, y = ly;
  int stick = 0;
  if (r2 > l2) {
    x = rx;
    y = ry;
    stick = 1;
  }
  const float mag = sqrtf(x * x + y * y);
  const float dz = StickDeadzone();

  // Hysteresis: engage at the deadzone, disengage at 80% of it, so a stick
  // resting on the threshold cannot chatter the held keys.
  static bool engaged = false;
  if (!engaged) {
    if (mag >= dz) engaged = true;
  } else if (mag < dz * 0.8f) {
    engaged = false;
  }
  if (!engaged) {
    releaseHeld();
    return;
  }

  // 8-way sectors centred on the four axes; diagonal sectors hold two keys.
  int wantX = 0, wantY = 0;
  const float ax = fabsf(x), ay = fabsf(y);
  const float kDiag = 0.41421356f;  // tan(22.5 deg)
  if (ay <= ax * kDiag) {
    wantX = (x >= 0.0f) ? 1 : -1;
  } else if (ax <= ay * kDiag) {
    wantY = (y >= 0.0f) ? 1 : -1;
  } else {
    wantX = (x >= 0.0f) ? 1 : -1;
    wantY = (y >= 0.0f) ? 1 : -1;
  }

  if (wantX != heldX) {
    if (heldX > 0)
      wxr::KeyHold(VK_RIGHT, false);
    else if (heldX < 0)
      wxr::KeyHold(VK_LEFT, false);
    if (wantX > 0)
      wxr::KeyHold(VK_RIGHT, true);
    else if (wantX < 0)
      wxr::KeyHold(VK_LEFT, true);
    heldX = wantX;
  }
  if (wantY != heldY) {
    if (heldY > 0)
      wxr::KeyHold(VK_UP, false);
    else if (heldY < 0)
      wxr::KeyHold(VK_DOWN, false);
    if (wantY > 0)
      wxr::KeyHold(VK_UP, true);
    else if (wantY < 0)
      wxr::KeyHold(VK_DOWN, true);
    heldY = wantY;
  }

  // One line per direction change (not per frame); releasing logs via the
  // key-state hold-up lines only.
  static int loggedX = 0, loggedY = 0;
  if ((wantX != 0 || wantY != 0) &&
      (wantX != loggedX || wantY != loggedY)) {
    _snprintf_s(g_stickScroll, sizeof(g_stickScroll), _TRUNCATE, "%s%s%s",
                wantY > 0 ? "UP" : (wantY < 0 ? "DOWN" : ""),
                wantX != 0 && wantY != 0 ? "+" : "",
                wantX > 0 ? "RIGHT" : (wantX < 0 ? "LEFT" : ""));
    Log("stick: scroll %s%s%s (stick=%s x=%.2f y=%.2f mag=%.2f)",
        wantY > 0 ? "UP" : (wantY < 0 ? "DOWN" : ""),
        wantX != 0 && wantY != 0 ? "+" : "",
        wantX > 0 ? "RIGHT" : (wantX < 0 ? "LEFT" : ""),
        stick ? "right" : "left", x, y, mag);
  }
  loggedX = wantX;
  loggedY = wantY;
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
  if (!ok) ++g_inputApiFailures;
  Log("inputapi: key %d %s", x11, ok ? "sent" : "FAILED");
}

// Defined below: drive the game cursor to a game pixel.
void DriveGameCursor(int px, int py);

// ------------------------------------------------------------ press states
//
// Copied patterns from VD2XrAPI05 (the PC relay, surveyed 2026-12-07), adapted
// to this game's channels:
//
//  - ARMED press: a press is armed until the pressing hand travels 1.5 cm;
//    below that it commits on release as a click AT THE PRESS PIXEL, so hand
//    jitter cannot move the click. Past that it becomes a drag.
//  - DRAG IS GROUND-ONLY (owner, 2026-12-07): a press on a sprite (Stage 11
//    billboards: trees, rocks, units, buildings...) is click-only, however
//    far the hand moves. A press on the ground that travels past the
//    dead-zone becomes a drag, and the drag then CONTINUES ALONG THE GROUND
//    for as long as the button is held - following the ray's intersection
//    with the table plane even if that ray crosses a sprite on the way -
//    until release. (Clarified by the owner mid-implementation, same day.)
//  - DOUBLE-CLICK: a second press from the same hand within 700 ms and
//    within 32 px of the last click reuses the last click pixel (the relay
//    reuses unconditionally; 32 px is our deviation, so a fast deliberate
//    re-aim at a different target is not hijacked into a double-click on
//    the old one). The game itself still detects the double-click by timing.
//
// Channels, chosen at press time and held for the press's life: menu (game
// not presenting) -> posted WM_LBUTTON/RBUTTON down/up, because menus ignore
// InputAPI injection (measured 2026-11-30, C20); match -> InputAPI M,...,
// buttons latched by the runtime until an all-false message, composed here
// from both buttons' states so one release cannot clear the other button.
// Position is always warped BEFORE the button goes down (Stage 7 rule c).
//
// The previous code sent only the InputAPI down-latch on the press edge and
// never sent a release; a "click" worked because the game sampled the easing
// button state, but a real drag/release cycle was impossible to express.

constexpr float kDragTravelMetres = 0.015f;  // relay: kClickDragMetres
constexpr DWORD kDoubleClickWindowMs = 700;  // relay: kDoubleClickWindowMs
constexpr int kDoubleClickSlopPx = 32;

struct PressState {
  bool held = false;
  bool dragging = false;
  bool refused = false;  // press attempted while the other button was held:
                         // latched off until this button is physically released
  bool posted = false;  // channel chosen at press: true = posted, false = InputAPI
  bool modifier = false;  // A (right hand) / X (left hand) held with the trigger:
                          // this trigger click is a double-click (owner combo)
  bool deselect = false;  // grip in a match: deselect (ESC), no mouse click
  bool allowDrag = false;  // drag-select only for the left SELECT click
  int mouse = 0;           // 0 = left, 1 = right, -1 = no mouse button
  int hand = -1;
  int surface = kSurfaceGround;
  int px = 0, py = 0;  // press pixel, clamped
  float handPos[3] = {0, 0, 0};  // pressing hand position (XrApi metres)
  DWORD downMs = 0;
};

PressState g_press[2];  // [0] trigger (left), [1] grip (right)
DWORD g_lastClickMs = 0;
int g_lastClickHand = -1;
int g_lastClickPx = 0, g_lastClickPy = 0;
bool g_haveLastClick = false;

// --------------------------------------------------- modifier double-click
//
// Owner combo bindings: A + right trigger / X + left trigger produces a
// DOUBLE-CLICK on the target. The modifier belongs to the hand that owns the
// pointer - holding A while the OTHER hand triggers must not double-click.
// A double-click is timing, not a message: the first click is the normal
// physical press/release, and a second synthetic press/release is sent at the
// same pixel after a gap (aoe2wxr_dblgap_ms.txt, default 150 ms, 30..1000).
// Only the InputAPI (match) channel gets the synthetic second click; menus
// use posted messages and do not need double-click.
int DoubleClickGapMs() {
  static int gap = -1;
  if (gap >= 0) return gap;
  gap = 150;
  bool have = false;
  char p[MAX_PATH];
  _snprintf_s(p, sizeof(p), _TRUNCATE, "%s\\aoe2wxr_dblgap_ms.txt",
              ModuleDir());
  HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    char b[32] = {0};
    DWORD got = 0;
    ReadFile(h, b, sizeof(b) - 1, &got, NULL);
    CloseHandle(h);
    const int v = atoi(b);
    if (v >= 30 && v <= 1000) {
      gap = v;
      have = true;
    }
  }
  Log("pointer: synthetic double-click gap %d ms (%s)", gap,
      have ? "aoe2wxr_dblgap_ms.txt" : "default 150");
  return gap;
}

// Owner 2026-12-29: the modifier double-click combo works on device but is
// NOT wanted as a launch default ("we don't want to keep that shortcut at
// launch"). Opt in with aoe2wxr_dblclick.txt; absent = A/X + trigger is an
// ordinary trigger click. Checked per trigger press (cheap file attribute
// read) so a marker can be toggled without relaunching - which is also how
// pc_test exercises both states. Logged only when the state changes.
bool ModifierDoubleClickEnabled() {
  char p[MAX_PATH];
  _snprintf_s(p, sizeof(p), _TRUNCATE, "%s\\aoe2wxr_dblclick.txt", ModuleDir());
  const bool on = GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES;
  static int lastLogged = -1;
  if ((int)on != lastLogged) {
    lastLogged = on ? 1 : 0;
    Log("pointer: modifier double-click %s (aoe2wxr_dblclick.txt %s)",
        on ? "ON" : "OFF (default - A/X + trigger is a normal click)",
        on ? "present" : "absent");
  }
  return on;
}

void SendInputApiState(bool l, bool r);
void SendButtonsInputApi();

// True between the down and up of a synthetic double-click's second click;
// keeps the left button latched in composed messages even if another button
// changes state during the ~50 ms hold.
bool g_synthLeftDown = false;

struct PendingDouble {
  bool active = false;
  bool downSent = false;
  DWORD when = 0;
  int px = 0, py = 0;
};
PendingDouble g_dbl;

void ScheduleDoubleClick(int px, int py) {
  g_dbl.active = true;
  g_dbl.downSent = false;
  g_dbl.when = GetTickCount() + (DWORD)DoubleClickGapMs();
  g_dbl.px = px;
  g_dbl.py = py;
  Log("pointer: double-click modifier - synthetic second click queued at "
      "(%d,%d) in %d ms",
      px, py, DoubleClickGapMs());
}

void CancelDoubleClick(const char* why) {
  if (!g_dbl.active) return;
  if (g_dbl.downSent) {
    g_synthLeftDown = false;
    SendButtonsInputApi();
  }
  g_dbl.active = false;
  g_dbl.downSent = false;
  Log("pointer: synthetic double-click cancelled (%s)", why);
}

void ServiceDoubleClick() {
  if (!g_dbl.active) return;
  const DWORD now = GetTickCount();
  if ((LONG)(now - g_dbl.when) < 0) return;
  if (!g_dbl.downSent) {
    if (g_press[0].held || g_press[1].held) {
      if ((LONG)(now - g_dbl.when) > 400) {
        Log("pointer: synthetic double-click dropped - another press is held");
        g_dbl.active = false;
      }
      return;
    }
    if (AeGameIdle() != 0) {
      CancelDoubleClick("game left the match channel");
      return;
    }
    DriveGameCursor(g_dbl.px, g_dbl.py);
    g_synthLeftDown = true;
    SendButtonsInputApi();
    g_dbl.downSent = true;
    g_dbl.when = now + 50;  // hold like the runtime's own click
    Log("pointer: synthetic double-click down at (%d,%d)", g_dbl.px,
        g_dbl.py);
  } else {
    g_synthLeftDown = false;
    SendButtonsInputApi();
    g_dbl.active = false;
    g_dbl.downSent = false;
    Log("pointer: synthetic double-click up at (%d,%d)", g_dbl.px, g_dbl.py);
  }
}

int EffectiveSurface() { return g_hit.valid ? g_hit.surface : g_lastSurface; }

// The pixel a new press would land on: current hit, else last real hit.
bool PressPixel(int& px, int& py) {
  px = g_hit.valid ? g_hit.px : g_lastPx;
  py = g_hit.valid ? g_hit.py : g_lastPy;
  if (px < 0 || py < 0) return false;
  if (g_w && g_h) ClampToFrame(px, py);  // never on the border: no edge scroll
  return true;
}

SOCKET InputApiSocket() {
  static SOCKET sock = INVALID_SOCKET;
  static bool wsa = false;
  if (!wsa) {
    wsa = true;
    WSADATA d;
    WSAStartup(MAKEWORD(2, 2), &d);
    sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  }
  return sock;
}

// One composed InputAPI message from both buttons' live states. Called after
// every change of an InputAPI-channel button; the all-false form is the
// release the runtime expects (buttons latch until it arrives).
void SendInputApiState(bool l, bool r) {
  const SOCKET sock = InputApiSocket();
  if (sock == INVALID_SOCKET) return;
  char msg[64];
  _snprintf_s(msg, sizeof(msg), _TRUNCATE, "M,%s,%s,false,false,false",
              l ? "true" : "false", r ? "true" : "false");
  sockaddr_in to;
  ZeroMemory(&to, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_port = htons(7728);
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  const bool ok = sendto(sock, msg, (int)strlen(msg), 0, (sockaddr*)&to,
                         sizeof(to)) != SOCKET_ERROR;
  if (!ok) ++g_inputApiFailures;
  Log("inputapi: buttons L=%d R=%d %s", l ? 1 : 0, r ? 1 : 0,
      ok ? "sent" : "FAILED");
}

void SendButtonsInputApi() {
  bool l = g_synthLeftDown;
  bool r = false;
  for (int i = 0; i < 2; ++i) {
    const PressState& b = g_press[i];
    if (!b.held || b.posted) continue;
    if (b.mouse == 0) l = true;
    else if (b.mouse == 1) r = true;
  }
  SendInputApiState(l, r);
}

// Posted-message button edge, for menus (see the channel note above). The
// game's client area is the coordinate space, which is exactly what the
// press pixels already are (800x600 at the menu; fullscreen client matches).
void PostButtonAt(bool right, bool down, int px, int py) {
  const HWND w = CursorHookGameWindow();
  if (!w) {
    Log("pointer: no game window - button %s dropped", down ? "down" : "up");
    return;
  }
  const LPARAM at = MAKELPARAM(px, py);
  PostMessageA(w, WM_MOUSEMOVE, 0, at);
  if (down) {
    PostMessageA(w, right ? WM_RBUTTONDOWN : WM_LBUTTONDOWN,
                 right ? MK_RBUTTON : MK_LBUTTON, at);
  } else {
    PostMessageA(w, right ? WM_RBUTTONUP : WM_LBUTTONUP, 0, at);
  }
  Log("pointer: %s %s POSTED at (%d,%d)", right ? "RIGHT" : "LEFT",
      down ? "down" : "up", px, py);
}

void ButtonDownSend(int which) {
  PressState& b = g_press[which];
  if (b.mouse < 0) return;  // deselect action has no mouse button
  if (b.posted) {
    PostButtonAt(b.mouse == 1, true, b.px, b.py);
  } else {
    SendButtonsInputApi();  // b.held is already true: message carries it
  }
}

void ButtonUpSend(int which, int ux, int uy) {
  PressState& b = g_press[which];
  if (b.mouse < 0) return;
  if (b.posted) {
    // A posted pair inside one frame can read as no click at the menu's
    // per-frame sampling; hold the down state for at least 30 ms (the old
    // PostClickAt slept a flat 30 ms between down and up).
    const DWORD heldMs = GetTickCount() - b.downMs;
    if (heldMs < 30) Sleep(30 - heldMs);
    PostButtonAt(b.mouse == 1, false, ux, uy);
  } else {
    SendButtonsInputApi();  // b.held is already false: message is the release
  }
}

// ------------------------------------------------------- game selection state
//
// Neither Age of Empires II executable is a source tree we can link against;
// these offsets were found by memory-diffing snapshots with 0, 1 and 2+
// units selected and verified across game restarts.
// Age of Empires II: The Conquerors 1.0c (age2_x1.exe), probed 2026-12-29:
//   exe module base + 0x3A5FEC -> Player* of the local (human) player
//   Player + 0x268            -> selectedUnitsCount (uint32)
//   Player + 0x1C0            -> lastSelectedUnit
//   Player + 0x1C4            -> selectedUnits[] pointers
//   Unit + 0x36               -> isSelected (uint16)
// Age of Kings 2.0a (empires2.exe), probed 2026-12-31:
//   exe module base + 0x33D160 -> Player* of the local (human) player
//   Player + 0x1218            -> selectedUnitsCount (uint8; verified 0, 1, 2, 3)
//   Player + 0x1214            -> lastSelectedUnit
//   Player + 0x17C4            -> any-selection flag (0/1)
// A test/debug marker `aoe2wxr_selection.txt` with an integer overrides the
// count (0 = unselected, >0 = selected) so pc_test can exercise both mappings
// without a real skirmish.
enum GameExeKind {
  kGameExeNone = 0,
  kGameExeAoC = 1,  // age2_x1.exe
  kGameExeAoK = 2,  // empires2.exe
};

int GetGameExeKind() {
  static int kind = -1;
  if (kind < 0) {
    kind = kGameExeNone;
    char mod[MAX_PATH] = {0};
    if (GetModuleFileNameA(NULL, mod, MAX_PATH) > 0) {
      CharLowerA(mod);
      if (strstr(mod, "age2_x1"))
        kind = kGameExeAoC;
      else if (strstr(mod, "empires2"))
        kind = kGameExeAoK;
    }
  }
  return kind;
}

int GameSelectionCount(const char** source = nullptr) {
  if (source) *source = "game";
  char marker[MAX_PATH];
  _snprintf_s(marker, sizeof(marker), _TRUNCATE, "%s\\aoe2wxr_selection.txt",
              ModuleDir());
  HANDLE h = CreateFileA(marker, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    char b[32] = {0};
    DWORD got = 0;
    ReadFile(h, b, sizeof(b) - 1, &got, NULL);
    CloseHandle(h);
    const int v = atoi(b);
    if (v >= 0) {
      if (source) *source = "marker";
      static int lastLogged = -1;
      if (v != lastLogged) {
        lastLogged = v;
        Log("selection: aoe2wxr_selection.txt override count=%d (test marker)",
            v);
      }
      return v > 60 ? 60 : v;
    }
  }
  // Offsets were probed for age2_x1.exe (Conquerors 1.0c) and empires2.exe
  // (Age of Kings 2.0a). Any other executable returns -1 so the press mapping
  // keeps the old safe first-pass behaviour instead of reading a random
  // struct at the wrong offset.
  const int kind = GetGameExeKind();
  uintptr_t slotOffset = 0;
  uint32_t countOffset = 0;
  uint32_t countSize = 4;
  if (kind == kGameExeAoC) {
    slotOffset = 0x3A5FECu;
    countOffset = 0x268u;
    countSize = 4;
  } else if (kind == kGameExeAoK) {
    slotOffset = 0x33D160u;
    countOffset = 0x1218u;
    countSize = 1;  // low byte; following bytes hold unrelated characters
  } else {
    static bool loggedUnmapped = false;
    if (!loggedUnmapped) {
      loggedUnmapped = true;
      Log("selection: game exe is not age2_x1/empires2 - selection-state "
          "mapping disabled for this title (keeping trigger=left, grip=right)");
    }
    if (source) *source = "unmapped";
    return -1;
  }
  HMODULE exe = GetModuleHandleA(NULL);
  if (!exe) return 0;
  const uintptr_t slotAddr = (uintptr_t)exe + slotOffset;  // Player* global
  const uint32_t player = *(const volatile uint32_t*)slotAddr;
  if (player < 0x10000u || player >= 0x7FFF0000u) return 0;
  MEMORY_BASIC_INFORMATION mbi = {};
  if (!VirtualQuery((const void*)(uintptr_t)player, &mbi, sizeof(mbi))) return 0;
  if (mbi.State != MEM_COMMIT ||
      (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
    return 0;
  }
  const uintptr_t end =
      (uintptr_t)mbi.BaseAddress + (uintptr_t)mbi.RegionSize;
  if (end < (uintptr_t)player + (uintptr_t)countOffset + countSize) return 0;
  const uint32_t count =
      countSize == 1
          ? (uint32_t)*(const volatile unsigned char*)((uintptr_t)player +
                                                       countOffset)
          : *(const volatile uint32_t*)((uintptr_t)player + countOffset);
  return count <= 60u ? (int)count : 0;
}

// ------------------------------------------------------- building placement
//
// While a building ghost is being placed the game's UI/cursor state holds a
// mode id. Snapshots taken with a villager selected in the normal state and
// while placing a house, logging camp and mining camp (2026-12-31, verified in
// two separate game sessions) found:
//   Conquerors 1.0c (age2_x1.exe):
//     exe module base + 0x3912A0 -> UI/mouse object* (absolute 0x7912A0)
//     UI + 0x1E4                 -> 7 while placing, 0 otherwise
//   Age of Kings 2.0a (empires2.exe), probed 2026-12-31:
//     exe module base + 0x2633D4 -> UI/mouse object*
//     UI + 0x1E0                 -> 7 while placing, 0 otherwise
// Other cursor modes exist (command G gave 113 in both titles), so the check
// is the exact placement id 7, not merely non-zero. The World object also
// holds a placement-preview struct with a 1/0 flag, but its offset inside a
// heap pool shifted between sessions; this UI field did not.
// A test/debug marker `aoe2wxr_placement.txt` with an integer overrides this
// (0 = not placing, >0 = placing) so pc_test can exercise the trigger mapping
// without a real skirmish.
bool GamePlacementActive(const char** source = nullptr) {
  if (source) *source = "game";
  char marker[MAX_PATH];
  _snprintf_s(marker, sizeof(marker), _TRUNCATE, "%s\\aoe2wxr_placement.txt",
              ModuleDir());
  HANDLE h = CreateFileA(marker, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    char b[32] = {0};
    DWORD got = 0;
    ReadFile(h, b, sizeof(b) - 1, &got, NULL);
    CloseHandle(h);
    const int v = atoi(b);
    if (source) *source = "marker";
    static int lastLogged = -1;
    if (v != lastLogged) {
      lastLogged = v;
      Log("placement: aoe2wxr_placement.txt override active=%d (test marker)",
          v > 0 ? 1 : 0);
    }
    return v > 0;
  }
  const int kind = GetGameExeKind();
  uintptr_t slotOffset = 0;
  uint32_t fieldOffset = 0;
  if (kind == kGameExeAoC) {
    slotOffset = 0x3912A0u;
    fieldOffset = 0x1E4u;
  } else if (kind == kGameExeAoK) {
    slotOffset = 0x2633D4u;
    fieldOffset = 0x1E0u;
  } else {
    if (source) *source = "unmapped";
    return false;
  }
  HMODULE exe = GetModuleHandleA(NULL);
  if (!exe) return false;
  const uintptr_t slotAddr = (uintptr_t)exe + slotOffset;  // UI/mouse object*
  const uint32_t ui = *(const volatile uint32_t*)slotAddr;
  if (ui < 0x10000u || ui >= 0x7FFF0000u) return false;
  MEMORY_BASIC_INFORMATION mbi = {};
  if (!VirtualQuery((const void*)(uintptr_t)ui, &mbi, sizeof(mbi))) return false;
  if (mbi.State != MEM_COMMIT ||
      (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
    return false;
  }
  const uintptr_t end =
      (uintptr_t)mbi.BaseAddress + (uintptr_t)mbi.RegionSize;
  if (end < (uintptr_t)ui + (uintptr_t)fieldOffset + 4u) return false;
  return *(const volatile uint32_t*)((uintptr_t)ui + fieldOffset) == 7u;
}

// AoE2's 2D HUD panels: the resource bar across the top (~25 px at 1024 high),
// the command/minimap panel across the bottom (starts ~850 px at 1024), and
// when the in-game menu/modal is open its panel in the middle. A trigger over
// a HUD panel must always be a LEFT click (UI button), even when units are
// selected and the game map would otherwise use the trigger as GO/right-click.
bool PointerUiPanelAt(int px, int py) {
  if (!g_w || !g_h || px < 0 || py < 0) return false;
  const float fy = (float)py / (float)g_h;
  if (fy <= 0.026f) return true;  // top resource bar (25 px at 1024)
  if (fy >= 0.830f) return true;  // bottom command/minimap panel (850 px at 1024)
  // The centred in-game menu/modal only exists while the match is paused or
  // not presenting; in live play the middle of the screen is the map (GO).
  if (AeInGame() == 0 || AeGameIdle() != 0) return true;
  return false;
}

const char* PressLabel(const PressState& b) {
  if (b.deselect) return "GRIP";
  return b.mouse == 1 ? "RIGHT" : "LEFT";
}

const char* SurfaceName(int s) {
  return s == kSurfaceSprite ? "SPRITE" : (s == kSurfaceGround ? "GROUND" : "NONE");
}

// One button's press machine for this frame. `now` is pressed-level from the
// packet; `hand` is the owning hand (computed by PointerUpdate).
void UpdatePress(int which, bool now, const XrState& st, int hand) {
  PressState& b = g_press[which];
  const DWORD tick = GetTickCount();

  if (now && !b.held && b.refused) return;  // latched refusal (see below)

  if (!now) b.refused = false;  // physical release re-arms this button

  if (now && !b.held) {
    // ONE HAND CLICKS AT A TIME (owner, 2026-12-07): while any press is held
    // - armed or mid-drag - no other press may start, from either hand or
    // either button. The attempt latches refused until this button is
    // physically released, so letting go of the first button cannot turn a
    // still-held second trigger into a surprise click a frame later.
    if (g_press[0].held || g_press[1].held) {
      b.refused = true;
      Log("pointer: %s press ignored - the other button already held (one click at a time)",
          which == 0 ? "TRIGGER" : "GRIP");
      return;
    }
    b.posted = (AeGameIdle() != 0);
    b.deselect = false;
    b.allowDrag = false;
    int sel = 0;
    bool uiLeft = false;
    bool placing = false;
    bool gripHudRight = false;
    bool gripPlacementRight = false;
    if (b.posted) {
      // Menus keep their existing mouse channel: trigger left, grip right.
      b.mouse = which;
      b.allowDrag = true;
    } else if (which == 0) {
      // In-game TRIGGER: select (left) until a unit is selected, then GO
      // (right-click), EXCEPT over a 2D HUD panel (top/bottom bar, or a
      // middle menu) where the trigger is always a left click for UI buttons,
      // and EXCEPT while placing a building (the ghost must be placed with a
      // left click even though the villager is still selected).
      // Only the left SELECT click can drag-select; GO never right-drags.
      // sel < 0 means this exe's state is not mapped yet -> old first pass.
      sel = GameSelectionCount();
      int probePx = 0, probePy = 0;
      const bool overUi =
          PressPixel(probePx, probePy) && PointerUiPanelAt(probePx, probePy);
      if (overUi) {
        b.mouse = 0;
        b.allowDrag = false;
        uiLeft = true;
      } else if (GamePlacementActive()) {
        b.mouse = 0;
        b.allowDrag = false;  // placement click, never a drag-select
        placing = true;
      } else {
        b.mouse = (sel > 0) ? 1 : 0;
        b.allowDrag = (b.mouse == 0);
      }
    } else {
      // In-game GRIP: normally deselect via posted ESC on release, only if
      // something is selected (so an empty grip never opens the game menu).
      // Exceptions: over a HUD panel or while placing a building ghost it is
      // a right-click (HUD fallback / placement cancel).
      sel = GameSelectionCount();
      if (sel < 0) {
        // Unmapped exe: keep the old grip=right-click first pass.
        b.mouse = 1;
        b.allowDrag = true;
      } else {
        // Over a HUD panel, GRIP is a right-click fallback rather than ESC:
        // the trigger there is forced to a left UI click, so if that HUD
        // assumption is ever wrong GRIP still gives the game its GO/right
        // click and the match stays playable.
        int probePx = 0, probePy = 0;
        const bool overUi =
            PressPixel(probePx, probePy) && PointerUiPanelAt(probePx, probePy);
        if (overUi) {
          b.mouse = 1;
          b.allowDrag = false;
          gripHudRight = true;
        } else if (GamePlacementActive()) {
          // While a building ghost is active, right-click is the game's
          // normal cancel gesture and keeps the villager selected; ESC would
          // cancel and also clear the selection.
          b.mouse = 1;
          b.allowDrag = false;
          gripPlacementRight = true;
        } else {
          b.deselect = true;
          b.mouse = -1;
        }
      }
    }
    if (b.deselect) SetLastAction("DESELECT_ARMED");
    else if (b.posted) SetLastAction(b.mouse == 1 ? "MENU_RIGHT" : "MENU_LEFT");
    else if (which == 0)
      SetLastAction(b.mouse == 1 ? "GO"
                                : (uiLeft ? "UI_LEFT" : (placing ? "PLACE" : "SELECT")));
    else SetLastAction(gripHudRight ? "HUD_RIGHT"
                                    : (gripPlacementRight ? "PLACE_CANCEL" : "RIGHT"));
    int px = 0, py = 0;
    if (!b.deselect) {
      if (!PressPixel(px, py)) {
        Log("pointer: %s press with no hit and no history - dropped",
            PressLabel(b));
        return;
      }
    } else {
      px = g_hit.valid ? g_hit.px : g_lastPx;
      py = g_hit.valid ? g_hit.py : g_lastPy;
      if (px < 0) px = 0;
      if (py < 0) py = 0;
    }
    b.hand = hand;
    b.surface = EffectiveSurface();
    bool dbl = false;
    // Double-click pixel reuse only for a left click (SELECT); never snap a
    // right-button GO click back to an earlier selection pixel.
    if (!b.deselect && b.mouse == 0 && g_haveLastClick &&
        hand == g_lastClickHand &&
        tick - g_lastClickMs <= kDoubleClickWindowMs &&
        abs(px - g_lastClickPx) <= kDoubleClickSlopPx &&
        abs(py - g_lastClickPy) <= kDoubleClickSlopPx) {
      px = g_lastClickPx;
      py = g_lastClickPy;
      dbl = true;
    }
    if (!b.deselect) DriveGameCursor(px, py);  // position BEFORE button (Stage 7 rule c)
    b.px = px;
    b.py = py;
    const XrPose& hp = (hand == 0) ? st.left : st.right;
    b.handPos[0] = hp.p[0];
    b.handPos[1] = hp.p[1];
    b.handPos[2] = hp.p[2];
    // Owner combo: A (right hand) + right trigger, X (left hand) + left
    // trigger -> double-click. Opt-in only (aoe2wxr_dblclick.txt; owner
    // 2026-12-29 does not want it as a launch default). The modifier belongs
    // to the hand that owns the pointer; a posted (menu) click never
    // synthesises a double-click.
    b.modifier = (which == 0) && !b.posted && b.mouse == 0 &&
                 (hand == 1 ? Pressed(st, 10) : Pressed(st, 8)) &&
                 ModifierDoubleClickEnabled();
    b.held = true;
    b.dragging = false;
    b.downMs = tick;
    if (!b.deselect) ButtonDownSend(which);
    if (b.deselect) {
      Log("pointer: GRIP deselect armed (selection=%d, pixel=(%d,%d))", sel,
          px, py);
    } else {
      Log("pointer: %s down surface=%s pixel=(%d,%d) via %s%s%s%s%s",
          PressLabel(b), SurfaceName(b.surface), px, py,
          b.posted ? "POSTED" : "INPUTAPI",
          dbl ? " (double-click window)" : "",
          b.modifier ? " (double-click modifier)" : "",
          (!b.posted && which == 0)
              ? (b.mouse == 1
                     ? " (trigger GO)"
                     : (uiLeft ? " (trigger UI left)"
                               : (placing ? " (trigger PLACE left)"
                                          : " (trigger SELECT)")))
              : "",
          (!b.posted && which == 1 && gripHudRight)
              ? " (grip HUD right)"
              : ((!b.posted && which == 1 && gripPlacementRight)
                     ? " (grip placement right)"
                     : ""));
    }
    return;
  }

  if (now && b.held) {
    if (!b.dragging && b.allowDrag) {
      const XrPose& hp = (b.hand == 0) ? st.left : st.right;
      const float dx = hp.p[0] - b.handPos[0];
      const float dy = hp.p[1] - b.handPos[1];
      const float dz = hp.p[2] - b.handPos[2];
      const float travel = sqrtf(dx * dx + dy * dy + dz * dz);
      // GROUND-ONLY DRAG START: the press must have been on the ground. A
      // sprite press can never become a drag. Once dragging, the drag
      // follows the ground projection until release (see the warp choice
      // at the end of PointerUpdate) - the current surface does not gate it.
      if (travel > kDragTravelMetres && b.surface == kSurfaceGround) {
        b.dragging = true;
        Log("pointer: %s drag started (hand travelled %.1f cm on GROUND)",
            PressLabel(b), travel * 100.0f);
      }
    }
    return;
  }

  if (!now && b.held) {
    if (b.deselect) {
      b.held = false;
      b.dragging = false;
      const int sel = GameSelectionCount();
      if (sel > 0) {
        SetLastAction("DESELECT");
        Log("pointer: GRIP deselect -> ESC (selection=%d)", sel);
        KeyTap(VK_ESCAPE);
        KeyPulse(VK_ESCAPE, 12);
      } else {
        SetLastAction("DESELECT_IGNORED");
        Log("pointer: GRIP deselect ignored - nothing selected");
      }
      return;
    }
    int ux = b.px, uy = b.py;
    // A drag releases at the current GROUND point (updated every frame in
    // PointerUpdate, g_groundPx/Py), wherever the ray is pointing now.
    if (b.dragging && g_groundValid) {
      ux = g_groundPx;
      uy = g_groundPy;
      if (g_w && g_h) ClampToFrame(ux, uy);
    }
    DriveGameCursor(ux, uy);  // release where the game should see it
    const bool wasDragging = b.dragging;
    b.held = false;
    ButtonUpSend(which, ux, uy);
    b.dragging = false;
    if (!wasDragging) {
      if (b.mouse == 0) {
        g_lastClickMs = tick;
        g_lastClickHand = b.hand;
        g_lastClickPx = b.px;
        g_lastClickPy = b.py;
        g_haveLastClick = true;
      }
      Log("pointer: %s click released at press pixel (%d,%d) surface=%s",
          PressLabel(b), b.px, b.py, SurfaceName(b.surface));
      if (!b.posted && which == 0 && b.mouse == 0) {
        Log("pointer: selection after click = %d", GameSelectionCount());
      }
      if (b.modifier && !b.posted) ScheduleDoubleClick(b.px, b.py);
    } else {
      Log("pointer: %s drag released at (%d,%d)", PressLabel(b), ux, uy);
    }
  }
}

// Release anything still held (pose stream lost). A stuck latched button
// would drag the game's selection forever; releasing is always safe.
void ReleaseAllPresses(const char* why) {
  for (int i = 0; i < 2; ++i) {
    PressState& b = g_press[i];
    if (!b.held) continue;
    Log("pointer: releasing held %s button (%s)", PressLabel(b), why);
    b.held = false;
    ButtonUpSend(i, b.px, b.py);
    b.dragging = false;
  }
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

bool Table3DActive() {
  if (AeInGame() == 0) return false;
  char p[MAX_PATH];
  _snprintf_s(p, sizeof(p), _TRUNCATE, "%s\\aoe2wxr_flat.txt", ModuleDir());
  if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) return false;
  _snprintf_s(p, sizeof(p), _TRUNCATE, "%s\\aoe2wxr_fullscreen.txt",
              ModuleDir());
  if (GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES) return false;
  return true;
}

void HandRoomPos(const XrPose& h, const TableGeom& t, float out[3]) {
  out[0] = h.p[0];
  out[1] = h.p[1] + t.eyeHeight;
  out[2] = -h.p[2];
}

// Angle of the left-to-right hand line in the room XZ plane (two-hand yaw).
float HandLineAngle(const XrState& st, const TableGeom& t) {
  float l[3], r[3];
  HandRoomPos(st.left, t, l);
  HandRoomPos(st.right, t, r);
  return atan2f(r[2] - l[2], r[0] - l[0]);
}

void EndTableGrab(const char* why) {
  if (!g_grab.active) return;
  const TableGeom& t = Table();
  Log("table: grab ended (%s) x=%.3f y=%.3f z=%.3f yaw=%.1f scale=%.2f",
      why, t.tableX, t.tableY, t.tableZ, t.tableYaw, t.tableScale);
  g_grab.active = false;
  g_grab.twoHand = false;
  g_grab.hand = -1;
}

void RebaseTableGrab(const XrState& st) {
  const TableGeom& t = Table();
  g_grab.startTableX = t.tableX;
  g_grab.startTableY = t.tableY;
  g_grab.startTableZ = t.tableZ;
  g_grab.startTableYaw = t.tableYaw;
  g_grab.startTableScale = t.tableScale;
  const XrPose& hp = g_grab.hand == 0 ? st.left : st.right;
  HandRoomPos(hp, t, g_grab.startHand);
}

// Border-grip table manipulation. Returns true when the table grab owns the
// grips this frame (so they must not be sent to the game as right clicks).
bool UpdateTableGrab(const XrState& st, bool gripL, bool gripR, bool newL,
                     bool newR) {
  const TableGeom& t0 = Table();
  if (!g_grab.active) {
    if (!g_borderValid || !(newL || newR)) return false;
    if (!Table3DActive() || !st.valid) return false;
    // One click at a time: a game click/drag already in flight keeps the grips.
    if (g_press[0].held || g_press[1].held) return false;
    const int hand = newL ? 0 : 1;
    const XrPose& hp = hand == 0 ? st.left : st.right;
    g_grab.active = true;
    g_grab.hand = hand;
    g_grab.twoHand = false;
    g_grab.startTableX = t0.tableX;
    g_grab.startTableY = t0.tableY;
    g_grab.startTableZ = t0.tableZ;
    g_grab.startTableYaw = t0.tableYaw;
    g_grab.startTableScale = t0.tableScale;
    HandRoomPos(hp, t0, g_grab.startHand);
    Log("table: grab started with %s grip (table x=%.3f y=%.3f z=%.3f "
        "yaw=%.1f scale=%.2f)",
        hand == 0 ? "left" : "right", t0.tableX, t0.tableY, t0.tableZ,
        t0.tableYaw, t0.tableScale);
    return true;
  }

  if (!Table3DActive() || !st.valid) {
    EndTableGrab("left 3D table mode");
    return false;
  }
  if (!gripL && !gripR) {
    EndTableGrab("grips released");
    return false;
  }

  // If the owning hand lets go while the other is still held, continue the
  // one-hand drag from where the table and remaining hand are now.
  const bool ownerDown = g_grab.hand == 0 ? gripL : gripR;
  if (!ownerDown) {
    g_grab.hand = g_grab.hand == 0 ? 1 : 0;
    g_grab.twoHand = false;
    RebaseTableGrab(st);
  }

  if (gripL && gripR && !g_grab.twoHand) {
    float l[3], r[3];
    HandRoomPos(st.left, t0, l);
    HandRoomPos(st.right, t0, r);
    const float dx = r[0] - l[0], dy = r[1] - l[1], dz = r[2] - l[2];
    g_grab.startSep = sqrtf(dx * dx + dy * dy + dz * dz);
    if (g_grab.startSep < 0.05f) g_grab.startSep = 0.05f;
    g_grab.startTableX = t0.tableX;
    g_grab.startTableY = t0.tableY;
    g_grab.startTableZ = t0.tableZ;
    g_grab.startTableYaw = t0.tableYaw;
    g_grab.startTableScale = t0.tableScale;
    g_grab.startMid[0] = (l[0] + r[0]) * 0.5f;
    g_grab.startMid[1] = (l[1] + r[1]) * 0.5f;
    g_grab.startMid[2] = (l[2] + r[2]) * 0.5f;
    g_grab.startLineAngle = atan2f(dz, dx);
    g_grab.twoHand = true;
    Log("table: two-hand grab started - scaling from %.2f, yaw %.1f "
        "(hands %.1f cm apart)",
        t0.tableScale, t0.tableYaw, g_grab.startSep * 100.0f);
  } else if (!(gripL && gripR) && g_grab.twoHand) {
    g_grab.twoHand = false;
    RebaseTableGrab(st);
    Log("table: two-hand grab ended - single-hand %s grab continues at "
        "yaw %.1f scale %.2f",
        g_grab.hand == 0 ? "left" : "right", Table().tableYaw,
        Table().tableScale);
  }

  if (g_grab.twoHand) {
    float l[3], r[3];
    HandRoomPos(st.left, t0, l);
    HandRoomPos(st.right, t0, r);
    const float dx = r[0] - l[0], dy = r[1] - l[1], dz = r[2] - l[2];
    const float sep = sqrtf(dx * dx + dy * dy + dz * dz);
    const float newScale =
        g_grab.startTableScale * (sep / g_grab.startSep);
    // Yaw from the left-to-right hand line rotating in the horizontal plane;
    // one hand alone never rotates the table (translation only).
    float dangle = atan2f(dz, dx) - g_grab.startLineAngle;
    while (dangle > 3.14159265f) dangle -= 6.28318531f;
    while (dangle < -3.14159265f) dangle += 6.28318531f;
    const float newYaw = g_grab.startTableYaw - dangle * 57.29578f;
    const float mx = (l[0] + r[0]) * 0.5f - g_grab.startMid[0];
    const float my = (l[1] + r[1]) * 0.5f - g_grab.startMid[1];
    const float mz = (l[2] + r[2]) * 0.5f - g_grab.startMid[2];
    TableSetTransform(g_grab.startTableX + mx * kTableMoveGain,
                      g_grab.startTableY + my * kTableMoveGain,
                      g_grab.startTableZ + mz * kTableMoveGain, newYaw,
                      newScale);
  } else {
    const XrPose& hp = g_grab.hand == 0 ? st.left : st.right;
    float cur[3];
    HandRoomPos(hp, t0, cur);
    const float dx = cur[0] - g_grab.startHand[0];
    const float dy = cur[1] - g_grab.startHand[1];
    const float dz = cur[2] - g_grab.startHand[2];
    // One hand translates only (6DOF, amplified); rotation and scale both
    // need the second grip.
    TableSetTransform(g_grab.startTableX + dx * kTableMoveGain,
                      g_grab.startTableY + dy * kTableMoveGain,
                      g_grab.startTableZ + dz * kTableMoveGain,
                      g_grab.startTableYaw, g_grab.startTableScale);
  }
  return true;
}

// Recompute the ray/hit for `active` from THIS frame's state. Runs before the
// press machines so a press on the frame that switches the active hand lands
// on the new hand's fresh hit, not the previous active hand's stale pixel.
// Returns without touching the hit when the ray misses the table (the last
// good point is kept), and never returns out of PointerUpdate, so button
// releases and stick clicks still process when the ray misses.
void UpdateRayHit(int active, const XrState& st) {
  g_borderValid = false;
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

  // Through the table transform (table.h): the plane is still y=tableY
  // (yaw only, never tilt), so the intersection above is unchanged; only the
  // bounds test and UVs happen in table-local space - the frame the composite
  // draws the quad in. One conversion, shared with the renderer, so the
  // crosshair cannot drift from the surface it points at.
  const float halfW = TableHalfW(t);
  const float halfD = TableHalfD(t);
  float lx = 0.0f, lz = 0.0f;
  TableToLocal(t, hx, hz, lx, lz);

  // Off the table: keep the last good point rather than snapping to an edge.
  // Just outside the rectangle is the border ring: visible only in 3D table
  // mode, and hidden while a game press/drag is in flight. (Floating UI panels
  // above the table, when added, will hit before this plane.)
  if (lx < -halfW || lx > halfW || lz < -halfD || lz > halfD) {
    const float bw = kTableBorderWidth;
    if (Table3DActive() && !g_press[0].held && !g_press[1].held &&
        fabsf(lx) <= halfW + bw && fabsf(lz) <= halfD + bw) {
      g_borderValid = true;
      g_borderHand = active;
      g_borderWorld[0] = hx;
      g_borderWorld[1] = hz;
    }
    return;
  }

  const float u = (lx + halfW) / (2.0f * halfW);
  const float v = 0.5f - lz / (2.0f * halfD);  // v=0 is the far edge

  g_hit.valid = true;
  g_hit.surface = kSurfaceGround;  // no billboards yet: the only hit is ground
  g_lastSurface = kSurfaceGround;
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
    // The ground projection: today identical to the hit above. Stage 11
    // will set g_hit from the billboard while this keeps following the
    // table plane underneath it - which is what drags track. It inherits
    // the ClampToFrame above: a drag is held inside the edge margin just
    // like a click (owner, 2026-12-07), so dragging to the table's edge
    // can never reach the game's edge-scroll zone; MaintainCursorClip
    // binds every other mover of the OS cursor the same way.
    g_groundValid = true;
    g_groundPx = g_hit.px;
    g_groundPy = g_hit.py;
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

    // Where the OS cursor goes this frame:
    //  - a button held and DRAGGING: the ground point, for as long as the
    //    button is held (owner, 2026-12-07) - sprites crossed on the way do
    //    not interrupt it, because this follows the table plane, not the
    //    surface hit;
    //  - a button held and still ARMED (click-or-drag not yet decided, or a
    //    sprite press that can never drag): frozen at the press pixel, so
    //    jitter cannot move the click;
    //  - just after a click, inside the double-click window: frozen at the
    //    click pixel, for the same reason;
    //  - otherwise: the live hit, as before.
    int wx2 = g_hit.px, wy2 = g_hit.py;
    const PressState* heldState = NULL;
    if (g_press[0].dragging || g_press[1].dragging) {
      heldState = &g_press[g_press[0].dragging ? 0 : 1];
      wx2 = g_groundPx;
      wy2 = g_groundPy;
    } else if (g_press[0].held || g_press[1].held) {
      heldState = &g_press[g_press[0].held ? 0 : 1];
      wx2 = heldState->px;
      wy2 = heldState->py;
    } else if (g_haveLastClick &&
               GetTickCount() - g_lastClickMs < kDoubleClickWindowMs) {
      wx2 = g_lastClickPx;
      wy2 = g_lastClickPy;
    }
    DriveGameCursor(wx2, wy2);
  }
}

}  // namespace

void PointerSetFrameSize(unsigned w, unsigned h) {
  g_w = w;
  g_h = h;
}

const PointerHit& Pointer() { return g_hit; }

bool PointerBorderVisible() { return g_grab.active || g_borderValid; }
bool PointerTableGrabActive() { return g_grab.active; }

void PointerGetStatus(PointerStatus* out) {
  if (!out) return;
  *out = PointerStatus();
  out->hitValid = g_hit.valid;
  out->surface = g_hit.surface;
  out->hand = g_hit.hand;
  out->px = g_hit.px;
  out->py = g_hit.py;
  out->u = g_hit.u;
  out->v = g_hit.v;
  out->world[0] = g_hit.world[0];
  out->world[1] = g_hit.world[1];
  out->world[2] = g_hit.world[2];
  out->borderVisible = PointerBorderVisible();
  out->uiPanel = g_hit.valid && PointerUiPanelAt(g_hit.px, g_hit.py);
  out->grabActive = g_grab.active;
  out->grabTwoHand = g_grab.twoHand;
  out->grabHand = g_grab.hand;
  const char* selSource = "game";
  out->selectionCount = GameSelectionCount(&selSource);
  out->selectionSource = selSource;
  const char* placeSource = "game";
  out->placementActive = GamePlacementActive(&placeSource);
  out->placementSource = placeSource;
  out->lastAction = g_lastAction;
  out->stickScroll = g_stickScroll;
  out->inputApiFailures = g_inputApiFailures;
}

void PointerUpdate() {
  // Before the pose check, deliberately: the clip has to hold even when no
  // runtime is speaking (a PC session driven by the desktop mouse), which is
  // exactly the case where somebody else is moving the cursor.
  MaintainCursorClip();

  // Snapshot, not a reference: the receive thread overwrites g_state
  // asynchronously, and a mid-frame change between choosing the active hand
  // and seeing the trigger go down made a right-trigger press use the stale
  // left hand (caught by the pc_test double-click check, 2026-12-29).
  const XrState st = XrGetState();
  static bool prevGripL = false;
  static bool prevGripR = false;
  if (!st.valid) {
    g_borderValid = false;
    if (g_grab.active) EndTableGrab("pose stream lost");
    prevGripL = prevGripR = false;
    UpdateStickScroll(st);  // releases any held arrow keys
    if (g_dbl.active) CancelDoubleClick("pose stream lost");
    ReleaseAllPresses("pose stream lost");
    return;
  }
  if (g_grab.active && !Table3DActive()) EndTableGrab("left 3D table mode");

  // Either thumbstick scrolls the map as held arrow keys (only in a match;
  // menus/modals release the keys). KeyHoldRepeat posts the message-queue
  // auto-repeat for a key that is still held (base game reads arrows there).
  UpdateStickScroll(st);
  KeyHoldRepeat();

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

  // While a press is held, its hand owns the pointer outright: the other
  // hand cannot steal the ray mid-press (its presses are refused in
  // UpdatePress), and the drag keeps following the OWNING hand's ray
  // intersection with the ground until release.
  for (int i = 0; i < 2; ++i) {
    if (g_press[i].held) {
      active = g_press[i].hand;
      break;
    }
  }

  // Ray/hit for the active hand BEFORE the press machines: on the frame a
  // trigger switches the active hand, a press must use the new hand's fresh
  // hit, not the previous active hand's last pixel.
  UpdateRayHit(active, st);

  // Border-grip table manipulation: a fresh grip press while the border ring
  // is showing grabs/moves/yaws the table (both grips scale) instead of being
  // sent to the game as a right click.
  const bool gripL = Pressed(st, 0);
  const bool gripR = Pressed(st, 12);
  const bool newGripL = gripL && !prevGripL;
  const bool newGripR = gripR && !prevGripR;
  const bool grabOwnsGrips =
      UpdateTableGrab(st, gripL, gripR, newGripL, newGripR);
  prevGripL = gripL;
  prevGripR = gripR;

  // Trigger (left) and grip (right) through the press machines above:
  // armed press -> click at the press pixel, or drag if the hand travels
  // far enough ON THE GROUND; sprite presses click only. Mapping is still
  // the simple first pass (trigger=left, grip=right) - the owner's
  // selection-dependent mapping needs game state we do not read yet.
  // While the table grab owns the grips, neither grip nor trigger goes to
  // the game (a click at the last table pixel mid-grab would be accidental).
  UpdatePress(0, !grabOwnsGrips && (Pressed(st, 18) || Pressed(st, 7)), st,
              active);
  UpdatePress(1, !grabOwnsGrips && (gripR || gripL), st, active);

  // A modifier double-click's second synthetic click (after its gap).
  ServiceDoubleClick();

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

  // Left menu button (index 1) -> in-game main menu. Owner decision 2026-11-30:
  // remapped to the main menu instead of ESC. F10 opens/closes AoE2's main menu
  // (measured on the PC 2026-12-01); send on the press edge through the same
  // posted-key + state-pulse path as the stick hotkeys.
  static bool menuDown = false;
  const bool menuBtn = Pressed(st, 1);
  if (menuBtn && !menuDown) {
    menuDown = true;
    KeyTap(VK_F10);
    KeyPulse(VK_F10, 12);
    Log("input: left menu button -> F10 (main menu)");
  } else if (!menuBtn) {
    menuDown = false;
  }
}

}  // namespace wxr
