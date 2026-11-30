#include "pointer.h"

#include <windows.h>
#include <math.h>

#include "../log.h"
#include "../render/table.h"
#include "../xr/client.h"
#include "cursor_hook.h"

namespace wxr {
namespace {

PointerHit g_hit = {false, -1, {0, 0, 0}, 0.0f, 0.0f, 0, 0};
unsigned g_w = 0;
unsigned g_h = 0;
bool g_loggedInjection = false;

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

}  // namespace

void PointerSetFrameSize(unsigned w, unsigned h) {
  g_w = w;
  g_h = h;
}

const PointerHit& Pointer() { return g_hit; }

void PointerUpdate() {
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
    if (g_hit.px < 0) g_hit.px = 0;
    if (g_hit.py < 0) g_hit.py = 0;
    if (g_hit.px >= (int)g_w) g_hit.px = (int)g_w - 1;
    if (g_hit.py >= (int)g_h) g_hit.py = (int)g_h - 1;
    DriveGameCursor(g_hit.px, g_hit.py);
  }
}

}  // namespace wxr
