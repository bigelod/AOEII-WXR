#include "composite.h"

#include <windows.h>
#include <stdio.h>
#include <math.h>
#include <string>

#include "../log.h"
#include "../xr/client.h"
#include "../input/cursor_hook.h"
#include "../input/msg_hook.h"
#include "../input/pointer.h"
#include "table.h"

// Defined in d3d9_proxy.cpp: tells the StretchRect hook to ignore our own copy.
extern "C" void AeSetOurStretch(int on);
extern "C" int AeInGame();  // 1 = a match is running, 0 = menu
extern "C" int AeSummaryActive();  // 1 = end-of-game overlay / score screen

namespace wxr {
namespace {

IDirect3DTexture9* g_tex = NULL;
IDirect3DSurface9* g_texSurf = NULL;
UINT g_w = 0;
UINT g_h = 0;

// The size of the GAME's frame inside the backbuffer. Normally the backbuffer
// is the game's size, so these match. When our canvas override is active the
// backbuffer is larger and the wrapper either scales the game to fill it or
// blits it 1:1 at the top-left - observed at runtime, never assumed.
UINT g_srcW = 0;
UINT g_srcH = 0;
INT g_wrapperScales = -1;  // set by the StretchRect hook; -1 until observed

// The canvas: the real size of the backbuffer we draw into. With a canvas
// override it is bigger than the game's frame, and the fullscreen fallback
// must fill IT, not the texture.
UINT g_bbW = 0;
UINT g_bbH = 0;

// Position + rhw + one texture stage. Screen-space, so no matrices and no
// viewport maths: the vertices ARE the pixels.
struct Vtx {
  float x, y, z, rhw;
  float u, v;
};
const DWORD kFvf = D3DFVF_XYZRHW | D3DFVF_TEX1;

struct Vtx3 {
  float x, y, z;
  float u, v;
};
const DWORD kFvf3 = D3DFVF_XYZ | D3DFVF_TEX1;

struct VtxC {
  float x, y, z;
  DWORD color;
};
const DWORD kFvfC = D3DFVF_XYZ | D3DFVF_DIFFUSE;

// Screen-space coloured vertex for the flat-mode virtual cursor.
struct Vtx2C {
  float x, y, z, rhw;
  DWORD color;
};
const DWORD kFvf2C = D3DFVF_XYZRHW | D3DFVF_DIFFUSE;

// The mod draws its own pointer in both presentations (crosshair on the
// table, arrow cursor in flat/menu frames). Hide the OS cursor once we own
// the presentation; otherwise the real cursor shows over menus at startup and
// is lost after the table hid it (owner report 2026-12-19).
void HideOsCursorOnce() {
  static bool hidden = false;
  if (hidden) return;
  hidden = true;
  int guard = 0;
  while (ShowCursor(FALSE) >= 0 && guard++ < 32) {
  }
  Log("pointer: OS cursor hidden (the mod draws its own in both modes)");
}

// A small yellow arrow with a dark outline at (tipx,tipy) in canvas pixels.
// The canvas is rotated by (c,s) in flat/roll-compensated mode; the cursor
// rotates with it so it still sits at the same game pixel.
void DrawFlatCursor(IDirect3DDevice9* dev, float tipx, float tipy, float c,
                    float s) {
  static const float kArrow[7][2] = {
      {0.0f, 0.0f},   {0.0f, 17.0f},  {4.4f, 12.9f}, {7.2f, 19.2f},
      {10.0f, 17.9f}, {7.2f, 11.7f},  {11.8f, 11.7f}};
  const DWORD kOutline = D3DCOLOR_XRGB(0, 0, 0);
  const DWORD kFill = D3DCOLOR_XRGB(255, 224, 0);

  Vtx2C vs[7];
  for (int i = 0; i < 7; ++i) {
    const float ox = kArrow[i][0];
    const float oy = kArrow[i][1];
    vs[i].x = tipx + ox * c - oy * s;
    vs[i].y = tipy + ox * s + oy * c;
    vs[i].z = 0.0f;
    vs[i].rhw = 1.0f;
    vs[i].color = kOutline;
  }
  dev->SetTexture(0, NULL);
  dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
  dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
  dev->SetFVF(kFvf2C);
  dev->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 5, vs, sizeof(Vtx2C));

  for (int i = 0; i < 7; ++i) {
    const float ox = 1.5f + kArrow[i][0] * 0.66f;
    const float oy = 2.2f + kArrow[i][1] * 0.72f;
    vs[i].x = tipx + ox * c - oy * s;
    vs[i].y = tipy + ox * s + oy * c;
    vs[i].color = kFill;
  }
  dev->DrawPrimitiveUP(D3DPT_TRIANGLEFAN, 5, vs, sizeof(Vtx2C));
}

// The room lives in table.h/table.cpp: metres, loaded from aoe2wxr_table.txt.

// Rotate a vector by a quaternion (x,y,z,w). File scope so the flat path can
// use it without the table branch's lambda.
void QuatRotate(const float q[4], float x, float y, float z, float out[3]) {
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

void ReleaseTex() {
  if (g_texSurf) {
    g_texSurf->Release();
    g_texSurf = NULL;
  }
  if (g_tex) {
    g_tex->Release();
    g_tex = NULL;
  }
  g_w = g_h = 0;
}

}  // namespace

// See d3d9_proxy.cpp: restore the game frame over the backbuffer after present.
bool CompositeRestoreFrame(IDirect3DDevice9* dev) {
  if (!dev || !g_texSurf || !g_bbW) return false;
  IDirect3DSurface9* bb = NULL;
  if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb)
    return false;
  RECT dst = {0, 0, (LONG)g_w, (LONG)g_h};
  AeSetOurStretch(1);
  const HRESULT hr =
      dev->StretchRect(g_texSurf, NULL, bb, &dst, D3DTEXF_NONE);
  AeSetOurStretch(0);
  bb->Release();
  static bool told = false;
  if (FAILED(hr) && !told) {
    told = true;
    Log("composite: restore-after-present failed hr=0x%08lx - a partial game "
        "redraw can put our table in the next capture",
        (unsigned long)hr);
  }
  return SUCCEEDED(hr);
}

extern "C" bool g_texSurfRestore(IDirect3DDevice9* dev) {
  return CompositeRestoreFrame(dev);
}

void CompositeRelease() { ReleaseTex(); }

void CompositeSetSource(UINT w, UINT h) {
  g_srcW = w;
  g_srcH = h;
  Log("composite: source size set to %ux%u", w, h);
}

// Whether the wrapper stretched the game into the backbuffer. Learned from the
// device, not from a config file.
void CompositeSetWrapperScales(int scales) {
  if (g_wrapperScales == scales) return;
  g_wrapperScales = scales;
  if (scales != 0) {
    Log("composite: capture whole canvas (wrapper scales the frame)");
  }
}

// What the table projection in CompositeDraw actually covers. The vertical
// field is table.fovY; CompositeDraw's xScale is f/aspect, so the horizontal
// half-angle tangent is tan(fovY/2) * aspect. Sending 90x90 while rendering
// 102.68x90 at 5:4 tells the runtime the wrong angular extent and shows up as
// distortion when the head rotates (C7: send what you actually render with).
void CompositeGetRenderFovDeg(float* fovXDeg, float* fovYDeg) {
  const float fovy = Table().fovY;
  float aspect = 4.0f / 3.0f;
  if (g_h > 0 && g_w > 0) {
    aspect = (float)g_w / (float)g_h;
  } else if (g_srcW && g_srcH) {
    aspect = (float)g_srcW / (float)g_srcH;
  }
  const float halfY = fovy * 3.14159265f / 360.0f;
  const float fovx =
      2.0f * atanf(tanf(halfY) * aspect) * 180.0f / 3.14159265f;
  if (fovXDeg) *fovXDeg = fovx;
  if (fovYDeg) *fovYDeg = fovy;
}

bool CompositeCreate(IDirect3DDevice9* dev) {
  if (!dev) return false;

  // Learn the real size from the backbuffer, never from the present parameters:
  // cnc-ddraw passes 0x0 and lets D3D9 infer it (CURRENT_STATUS, measured).
  IDirect3DSurface9* bb = NULL;
  if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) {
    Log("composite: no backbuffer - cannot size the frame texture");
    return false;
  }
  D3DSURFACE_DESC d;
  ZeroMemory(&d, sizeof(d));
  const HRESULT hr = bb->GetDesc(&d);
  bb->Release();
  if (FAILED(hr)) {
    Log("composite: backbuffer desc failed hr=0x%08lx", (unsigned long)hr);
    return false;
  }

  // The texture is the GAME's frame, not the whole canvas.
  //
  // Measured: with a canvas override and the launcher's ini, Dd7to9 blits the
  // game 1:1 at the top-left of the bigger backbuffer; the canvas's remaining
  // area keeps whatever we drew last. So we capture exactly the game's rect and
  // scale it ourselves - to fill the canvas (no head pose) or to cover the table
  // (with one).
  //
  // CustomDisplayWidth/Height in dxwrapper.ini changes that to a stretch; the
  // launcher no longer writes it, and the log says which ini was read.
  // Whole canvas ONLY if we have seen the wrapper scale the frame into it.
  // Measured 2026-11-30: it does not - it blits 1:1 at the top-left and leaves
  // the rest of our canvas alone - so the frame is the game's rect and any
  // enlarging is ours to do.
  const bool wholeCanvas = (g_wrapperScales == 1);
  UINT tw = (wholeCanvas || !g_srcW) ? d.Width : g_srcW;
  UINT th = (wholeCanvas || !g_srcH) ? d.Height : g_srcH;
  if (tw > d.Width) tw = d.Width;
  if (th > d.Height) th = d.Height;
  g_bbW = d.Width;
  g_bbH = d.Height;
  LogV("composite: texture %ux%u from a %ux%u backbuffer (source %ux%u)", tw, th,
       d.Width, d.Height, g_srcW, g_srcH);

  if (g_tex && g_w == tw && g_h == th) return true;  // still valid
  ReleaseTex();

  // Render-target usage and DEFAULT pool: it must be a valid StretchRect
  // destination, and it must be recreated on reset rather than managed.
  HRESULT hr2 = dev->CreateTexture(tw, th, 1,
                                   D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8,
                                   D3DPOOL_DEFAULT, &g_tex, NULL);
  if (FAILED(hr2) || !g_tex) {
    Log("composite: CreateTexture %ux%u failed hr=0x%08lx", tw, th,
        (unsigned long)hr2);
    g_tex = NULL;
    return false;
  }

  if (FAILED(g_tex->GetSurfaceLevel(0, &g_texSurf)) || !g_texSurf) {
    Log("composite: GetSurfaceLevel failed");
    ReleaseTex();
    return false;
  }

  g_w = tw;
  g_h = th;
  // The pointer thinks in the GAME's coordinates, not the canvas: the game's
  // own cursor moves in its 800x600 / 1280x1024 space, whatever we present.
  PointerSetFrameSize(g_srcW ? g_srcW : g_w, g_srcH ? g_srcH : g_h);
  Log("composite: frame texture %ux%u fmt=%d ready", g_w, g_h,
      (int)D3DFMT_X8R8G8B8);
  return true;
}

// Take the game's finished frame off the backbuffer. MUST be called only on a
// frame the GAME has just drawn: the idle pump presents without the game
// drawing anything, and capturing there would copy our own previous output -
// the table - into the frame texture, and then draw it again. Nested tables,
// one per idle frame.
bool CompositeCapture(IDirect3DDevice9* dev) {
  if (!dev || !g_texSurf) return false;

  IDirect3DSurface9* bb = NULL;
  if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb)
    return false;

  // Copy, not lock: the frame may live in VRAM and a lock would stall the
  // pipeline (BUG_FIXES #10 is the same mistake in the inherited code).
  //
  // The wrapper either scaled the frame into the whole canvas or left it 1:1
  // at the top-left; capture the rect that matches what we observed.
  RECT src = {0, 0, (LONG)g_w, (LONG)g_h};
  const RECT* srcp = (g_wrapperScales == 1 && g_srcW) ? NULL : &src;
  // Capture the game''s frame EXCEPT a small corner.
  //
  // The sync pixel we draw last sits at (0,0) of the backbuffer. The game does
  // not always repaint that corner before its next present, so a plain copy
  // pulled the red pixel into the frame texture - and then the table showed a
  // red dot in its top-left as well as the one on the canvas. Two 1:1 copies
  // skip the corner; the skipped 16x16 keeps last frame''s content, which is
  // invisible.
  HRESULT cp;
  AeSetOurStretch(1);
  if (srcp == NULL) {
    cp = dev->StretchRect(bb, NULL, g_texSurf, NULL, D3DTEXF_NONE);
  } else {
    const LONG cx = (g_w > 16) ? 16 : (LONG)g_w;
    const LONG cy = (g_h > 16) ? 16 : (LONG)g_h;
    RECT right = {cx, 0, (LONG)g_w, (LONG)g_h};
    cp = dev->StretchRect(bb, &right, g_texSurf, &right, D3DTEXF_NONE);
    if (SUCCEEDED(cp) && cx > 0 && cy > 0) {
      RECT left = {0, cy, cx, (LONG)g_h};
      cp = dev->StretchRect(bb, &left, g_texSurf, &left, D3DTEXF_NONE);
    }
  }
  AeSetOurStretch(0);
  bb->Release();
  if (FAILED(cp)) {
    static bool warned = false;
    if (!warned) {
      warned = true;
      Log("composite: StretchRect failed hr=0x%08lx - leaving the frame alone",
          (unsigned long)cp);
    }
    return false;
  }
  return true;
}

// The border ring just outside the table rectangle: visible when the ray is in
// the border band or a border grip is currently moving/scaling the table.
void DrawTableBorder(IDirect3DDevice9* dev, const TableGeom& t) {
  const bool grabbing = PointerTableGrabActive();
  const DWORD colour = grabbing ? D3DCOLOR_ARGB(130, 255, 238, 90)
                                : D3DCOLOR_ARGB(80, 255, 210, 40);
  const float hx = TableHalfW(t);
  const float hd = TableHalfD(t);
  const float bw = kTableBorderWidth;
  const float ox = hx + bw;
  const float od = hd + bw;

  dev->SetTexture(0, NULL);
  dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
  dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
  dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
  dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
  dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
  dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
  dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
  dev->SetFVF(kFvfC);

  auto strip = [&](float x0, float z0, float x1, float z1) {
    float w0[2], w1[2], w2[2], w3[2];
    TableToWorld(t, x0, z0, w0[0], w0[1]);
    TableToWorld(t, x1, z0, w1[0], w1[1]);
    TableToWorld(t, x0, z1, w2[0], w2[1]);
    TableToWorld(t, x1, z1, w3[0], w3[1]);
    const VtxC v[4] = {
        {w0[0], t.tableY, w0[1], colour},
        {w1[0], t.tableY, w1[1], colour},
        {w2[0], t.tableY, w2[1], colour},
        {w3[0], t.tableY, w3[1], colour},
    };
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(VtxC));
  };
  strip(-ox, -od, ox, -hd);   // near band
  strip(-ox, hd, ox, od);     // far band
  strip(-ox, -hd, -hx, hd);   // left band
  strip(hx, -hd, ox, hd);     // right band

  dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
  dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
}

// ------------------------------------------------------------- 3D hands/laser
bool ButtonDown(const XrState& st, int index) {
  return index >= 0 && index < st.buttonCount && st.buttons[index] == 'T';
}

void DrawHandBox(IDirect3DDevice9* dev, const float origin[3],
                 const float basis[3][3], const float eye[3],
                 const float center[3], const float half[3], DWORD topColor,
                 DWORD sideColor, DWORD accentColor) {
  auto worldPoint = [&](float x, float y, float z, float out[3]) {
    out[0] = origin[0] + basis[0][0] * x + basis[1][0] * y + basis[2][0] * z;
    out[1] = origin[1] + basis[0][1] * x + basis[1][1] * y + basis[2][1] * z;
    out[2] = origin[2] + basis[0][2] * x + basis[1][2] * y + basis[2][2] * z;
  };
  auto drawFace = [&](int axis, float sign, DWORD colour) {
    // Outward normal in world space = sign * basis[axis].
    float faceCentre[3];
    float c[3] = {center[0], center[1], center[2]};
    c[axis] += sign * half[axis];
    worldPoint(c[0], c[1], c[2], faceCentre);
    float toEye[3] = {eye[0] - faceCentre[0], eye[1] - faceCentre[1],
                      eye[2] - faceCentre[2]};
    const float facing = sign * (basis[axis][0] * toEye[0] +
                                 basis[axis][1] * toEye[1] +
                                 basis[axis][2] * toEye[2]);
    if (facing <= 0.0f) return;  // back face of the convex box
    const int a1 = (axis + 1) % 3;
    const int a2 = (axis + 2) % 3;
    VtxC v[4];
    const float s1[2] = {-1.0f, 1.0f};
    const float s2[2] = {-1.0f, 1.0f};
    const float u[4] = {s1[0], s1[1], s1[0], s1[1]};
    const float w[4] = {s2[0], s2[0], s2[1], s2[1]};
    for (int i = 0; i < 4; ++i) {
      float p[3] = {c[0], c[1], c[2]};
      p[a1] += u[i] * half[a1];
      p[a2] += w[i] * half[a2];
      worldPoint(p[0], p[1], p[2], &v[i].x);
      v[i].color = colour;
    }
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(VtxC));
  };
  for (int axis = 0; axis < 3; ++axis) {
    const DWORD colour =
        (axis == 1 && half[1] > 0.015f) ? topColor
        : (axis == 2)                  ? accentColor
                                       : sideColor;
    drawFace(axis, +1.0f, colour);
    drawFace(axis, -1.0f, sideColor);
  }
}

void DrawHandAndLaser(IDirect3DDevice9* dev, const XrPose& hp,
                      const TableGeom& t, const float eye[3], bool isLeft,
                      bool gripping) {
  float origin[3] = {hp.p[0], hp.p[1] + t.eyeHeight, -hp.p[2]};
  float basis[3][3] = {};
  QuatRotate(hp.q, 1, 0, 0, basis[0]);
  QuatRotate(hp.q, 0, 1, 0, basis[1]);
  QuatRotate(hp.q, 0, 0, -1, basis[2]);
  for (int i = 0; i < 3; ++i) {
    basis[i][2] = -basis[i][2];
    const float l = sqrtf(basis[i][0] * basis[i][0] +
                          basis[i][1] * basis[i][1] +
                          basis[i][2] * basis[i][2]);
    if (l > 1e-5f) {
      basis[i][0] /= l;
      basis[i][1] /= l;
      basis[i][2] /= l;
    }
  }
  const DWORD accent =
      isLeft ? D3DCOLOR_XRGB(255, 92, 72) : D3DCOLOR_XRGB(88, 168, 255);
  const DWORD glow = isLeft ? D3DCOLOR_ARGB(70, 255, 92, 72)
                            : D3DCOLOR_ARGB(70, 88, 168, 255);
  const DWORD core = isLeft ? D3DCOLOR_ARGB(235, 255, 190, 170)
                            : D3DCOLOR_ARGB(235, 190, 225, 255);
  const DWORD bodyHi = D3DCOLOR_XRGB(92, 102, 120);
  const DWORD bodyLo = D3DCOLOR_XRGB(36, 41, 52);
  const DWORD accentDark =
      isLeft ? D3DCOLOR_XRGB(150, 52, 42) : D3DCOLOR_XRGB(42, 92, 165);

  // Laser beam to the table plane (or out into the room). Gripping hands show
  // no beam, matching the "holding something" read.
  if (!gripping) {
    float dir[3] = {basis[2][0], basis[2][1], basis[2][2]};
    float end[3];
    bool hitTable = false;
    if (fabsf(dir[1]) > 1e-4f) {
      const float tt = (t.tableY - origin[1]) / dir[1];
      if (tt > 0.0f && tt < 4.0f) {
        const float hx = origin[0] + dir[0] * tt;
        const float hz = origin[2] + dir[2] * tt;
        float lx = 0.0f, lz = 0.0f;
        TableToLocal(t, hx, hz, lx, lz);
        if (fabsf(lx) <= TableHalfW(t) + kTableBorderWidth &&
            fabsf(lz) <= TableHalfD(t) + kTableBorderWidth) {
          end[0] = hx;
          end[1] = t.tableY;
          end[2] = hz;
          hitTable = true;
        }
      }
    }
    if (!hitTable) {
      end[0] = origin[0] + dir[0] * 1.8f;
      end[1] = origin[1] + dir[1] * 1.8f;
      end[2] = origin[2] + dir[2] * 1.8f;
    }
    const float sx = end[0] - origin[0];
    const float sy = end[1] - origin[1];
    const float sz = end[2] - origin[2];
    const float len = sqrtf(sx * sx + sy * sy + sz * sz);
    if (len > 1e-4f) {
      const float dx = sx / len, dy = sy / len, dz = sz / len;
      const float mx = (origin[0] + end[0]) * 0.5f;
      const float my = (origin[1] + end[1]) * 0.5f;
      const float mz = (origin[2] + end[2]) * 0.5f;
      // Camera-facing side vector for a tapered ribbon.
      float vx = eye[0] - mx, vy = eye[1] - my, vz = eye[2] - mz;
      const float vl = sqrtf(vx * vx + vy * vy + vz * vz);
      if (vl > 1e-4f) {
        vx /= vl;
        vy /= vl;
        vz /= vl;
      }
      float sdx = dy * vz - dz * vy;
      float sdy = dz * vx - dx * vz;
      float sdz = dx * vy - dy * vx;
      float sl = sqrtf(sdx * sdx + sdy * sdy + sdz * sdz);
      if (sl < 1e-4f) {
        sdx = 1.0f;
        sdy = 0.0f;
        sdz = 0.0f;
        sl = 1.0f;
      }
      sdx /= sl;
      sdy /= sl;
      sdz /= sl;
      auto ribbon = [&](float w0, float w1, DWORD color) {
        VtxC v[4];
        v[0].x = origin[0] - sdx * w0;
        v[0].y = origin[1] - sdy * w0;
        v[0].z = origin[2] - sdz * w0;
        v[0].color = color;
        v[1].x = origin[0] + sdx * w0;
        v[1].y = origin[1] + sdy * w0;
        v[1].z = origin[2] + sdz * w0;
        v[1].color = color;
        v[2].x = end[0] - sdx * w1;
        v[2].y = end[1] - sdy * w1;
        v[2].z = end[2] - sdz * w1;
        v[2].color = color;
        v[3].x = end[0] + sdx * w1;
        v[3].y = end[1] + sdy * w1;
        v[3].z = end[2] + sdz * w1;
        v[3].color = color;
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(VtxC));
      };
      ribbon(0.007f, 0.0025f, glow);
      ribbon(0.0022f, 0.0009f, core);
      // Glow dot at the aim point.
      if (hitTable) {
        float ux = -sdx, uy = -sdy, uz = -sdz;  // perpendicular in eye plane
        float upx = dy * sdz - dz * sdy;
        float upy = dz * sdx - dx * sdz;
        float upz = dx * sdy - dy * sdx;
        const float ul = sqrtf(upx * upx + upy * upy + upz * upz);
        if (ul > 1e-4f) {
          upx /= ul;
          upy /= ul;
          upz /= ul;
        }
        auto dot = [&](float r, DWORD color) {
          VtxC v[4];
          const float px[4] = {end[0] - sdx * r, end[0] + sdx * r,
                               end[0] - sdx * r, end[0] + sdx * r};
          const float py[4] = {end[1] - upy * r, end[1] - upy * r,
                               end[1] + upy * r, end[1] + upy * r};
          const float pz[4] = {end[2] - sdz * r, end[2] - sdz * r,
                               end[2] + upz * r, end[2] + upz * r};
          for (int i = 0; i < 4; ++i) {
            v[i].x = px[i];
            v[i].y = py[i];
            v[i].z = pz[i];
            v[i].color = color;
          }
          dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(VtxC));
        };
        dot(0.021f, glow);
        dot(0.008f, core);
      }
    }
  }

  // Stylised gauntlet/controller: wrist cuff, palm body, pointer nub, thumb.
  // Size stays at the original model scale: the oversized PCVR look was the
  // relay's old 800x600 WGC frame pool clipping the 1280x1024 match frame
  // (~1.6-1.7x zoom), fixed in VD2XrAPI05 capture.cpp.
  const float cuffC[3] = {0.0f, 0.0f, -0.072f};
  const float cuffH[3] = {0.034f, 0.022f, 0.022f};
  DrawHandBox(dev, origin, basis, eye, cuffC, cuffH, accent, accentDark, accent);
  const float palmC[3] = {0.0f, 0.0f, 0.0f};
  const float palmH[3] = {0.028f, 0.018f, 0.046f};
  DrawHandBox(dev, origin, basis, eye, palmC, palmH, bodyHi, bodyLo, bodyHi);
  const float tipC[3] = {0.0f, 0.0f, 0.065f};
  const float tipH[3] = {0.013f, 0.010f, 0.020f};
  DrawHandBox(dev, origin, basis, eye, tipC, tipH, core, accent, accent);
  const float thumbC[3] = {isLeft ? 0.030f : -0.030f, -0.008f, 0.012f};
  const float thumbH[3] = {0.011f, 0.009f, 0.024f};
  DrawHandBox(dev, origin, basis, eye, thumbC, thumbH, bodyHi, bodyLo,
              accentDark);
}

void DrawHandsAndLasers(IDirect3DDevice9* dev, const XrState& st,
                        const TableGeom& t, const float eye[3]) {
  if (!st.valid) return;
  const bool leftGrip = ButtonDown(st, 0);
  const bool rightGrip = ButtonDown(st, 12);
  dev->SetTexture(0, NULL);
  dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
  dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
  dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
  dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
  dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
  dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
  dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
  dev->SetFVF(kFvfC);
  DrawHandAndLaser(dev, st.left, t, eye, true, leftGrip);
  DrawHandAndLaser(dev, st.right, t, eye, false, rightGrip);
  dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
  dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
}

// Optional machine-readable state snapshot for agentic testing. Gated by the
// aoe2wxr_analysis.txt marker (off by default: no per-second file writes for
// normal play). Written atomically once a second.
void WriteStatusIfDue(const XrState& st, const char* mode, bool inGame) {
  const DWORD now = GetTickCount();
  static DWORD last = 0;
  if (last && now - last < 1000) return;
  last = now;
  char marker[MAX_PATH];
  _snprintf_s(marker, sizeof(marker), _TRUNCATE, "%s\\aoe2wxr_analysis.txt",
              wxr::ModuleDir());
  if (GetFileAttributesA(marker) == INVALID_FILE_ATTRIBUTES) return;

  const TableGeom& t = Table();
  PointerStatus ps;
  PointerGetStatus(&ps);
  int held[16] = {0};
  const int heldCount = wxr::GetHeldKeys(held, 16);

  float fwd[3] = {0.0f, 0.0f, -1.0f};
  if (st.valid) QuatRotate(st.hmd.q, 0, 0, -1, fwd);
  const float eye[3] = {st.hmd.p[0], st.hmd.p[1] + t.eyeHeight,
                        -st.hmd.p[2]};
  float ctr[3] = {0.0f, 0.0f, 0.0f};
  TableCentre(t, ctr);

  SYSTEMTIME lt = {};
  GetLocalTime(&lt);
  char timeBuf[64];
  _snprintf_s(timeBuf, sizeof(timeBuf), _TRUNCATE,
              "%04u-%02u-%02uT%02u:%02u:%02u.%03u", lt.wYear, lt.wMonth,
              lt.wDay, lt.wHour, lt.wMinute, lt.wSecond, lt.wMilliseconds);
  FILETIME ft = {};
  GetSystemTimeAsFileTime(&ft);
  const uint64_t fileTime =
      (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
  const uint64_t unixMs = (fileTime - 116444736000000000ULL) / 10000ULL;

  const char* surface = ps.surface == 1 ? "ground"
                        : ps.surface == 2 ? "sprite"
                                           : "none";
  const char* buttons = (st.valid && st.buttons[0]) ? st.buttons : "";
  const long packetAge =
      st.valid && st.lastPacketMs ? static_cast<long>(now - st.lastPacketMs)
                                  : -1L;

  char b[1024];
  std::string s = "{\n";
  _snprintf_s(b, sizeof(b), _TRUNCATE,
              "  \"schema\": 1,\n"
              "  \"build\": \"%s %s\",\n"
              "  \"pid\": %lu,\n"
              "  \"time\": \"%s\",\n"
              "  \"unix_ms\": %llu,\n"
              "  \"mode\": \"%s\",\n"
              "  \"in_game\": %s,\n"
              "  \"summary\": {\"active\": %s},\n"
              "  \"screen\": {\"backbuffer_w\": %u, \"backbuffer_h\": %u, "
              "\"frame_w\": %u, \"frame_h\": %u},\n"
              "  \"table\": {\"x\": %.3f, \"y\": %.3f, \"z\": %.3f, "
              "\"yaw\": %.1f, \"scale\": %.3f, \"centre\": [%.3f, %.3f, %.3f], "
              "\"w\": %.2f, \"d\": %.2f, \"near\": %.2f, \"eye_height\": %.2f, "
              "\"fov_y\": %.1f},\n",
              __DATE__, __TIME__, static_cast<unsigned long>(GetCurrentProcessId()),
              timeBuf, static_cast<unsigned long long>(unixMs), mode,
              inGame ? "true" : "false",
              AeSummaryActive() ? "true" : "false", g_bbW ? g_bbW : g_w,
              g_bbH ? g_bbH : g_h, g_w, g_h, t.tableX, t.tableY, t.tableZ,
              t.tableYaw, t.tableScale, ctr[0], ctr[1], ctr[2], t.tableW,
              t.tableD, t.tableNear, t.eyeHeight, t.fovY);
  s += b;
  _snprintf_s(b, sizeof(b), _TRUNCATE,
              "  \"camera\": {\"valid\": %s, \"eye\": [%.3f, %.3f, %.3f], "
              "\"fwd\": [%.3f, %.3f, %.3f]},\n"
              "  \"xr\": {\"valid\": %s, \"frame_id\": %d, "
              "\"packet_age_ms\": %ld, \"buttons\": \"%s\", "
              "\"stick_left\": [%.2f, %.2f], \"stick_right\": [%.2f, %.2f], "
              "\"left_pos\": [%.3f, %.3f, %.3f], "
              "\"right_pos\": [%.3f, %.3f, %.3f]},\n"
              "  \"selection\": {\"count\": %d, \"source\": \"%s\"},\n"
              "  \"placement\": {\"active\": %s, \"source\": \"%s\"},\n"
              "  \"pointer\": {\"hit_valid\": %s, \"surface\": \"%s\", "
              "\"hand\": %d, \"pixel\": [%d, %d], \"uv\": [%.3f, %.3f], "
              "\"world\": [%.3f, %.3f, %.3f], \"border_visible\": %s, "
              "\"ui_panel\": %s, \"grab_active\": %s, \"grab_two_hand\": %s, "
              "\"grab_hand\": %d, "
              "\"last_action\": \"%s\", \"stick_scroll\": \"%s\", "
              "\"inputapi_failures\": %u},\n"
              "  \"keys\": {\"held\": [",
              st.valid ? "true" : "false", eye[0], eye[1], eye[2], fwd[0],
              fwd[1], fwd[2], st.valid ? "true" : "false", st.frameId,
              packetAge, buttons, st.stickLeft[0], st.stickLeft[1],
              st.stickRight[0], st.stickRight[1], st.left.p[0], st.left.p[1],
              st.left.p[2], st.right.p[0], st.right.p[1], st.right.p[2],
              ps.selectionCount, ps.selectionSource,
              ps.placementActive ? "true" : "false", ps.placementSource,
              ps.hitValid ? "true" : "false", surface, ps.hand, ps.px, ps.py,
              ps.u, ps.v, ps.world[0], ps.world[1], ps.world[2],
              ps.borderVisible ? "true" : "false",
              ps.uiPanel ? "true" : "false",
              ps.grabActive ? "true" : "false",
              ps.grabTwoHand ? "true" : "false", ps.grabHand, ps.lastAction,
              ps.stickScroll, ps.inputApiFailures);
  s += b;
  for (int i = 0; i < heldCount; ++i) {
    if (i) s += ", ";
    _snprintf_s(b, sizeof(b), _TRUNCATE, "%d", held[i]);
    s += b;
  }
  _snprintf_s(b, sizeof(b), _TRUNCATE, "]}\n}\n");
  s += b;

  const std::string path =
      std::string(wxr::ModuleDir()) + "\\aoe2wxr_status.json";
  const std::string tmp = path + ".tmp";
  FILE* file = nullptr;
  if (fopen_s(&file, tmp.c_str(), "wb") == 0 && file) {
    const bool wrote = fwrite(s.data(), 1, s.size(), file) == s.size();
    fclose(file);
    if (!wrote || !MoveFileExA(tmp.c_str(), path.c_str(),
                               MOVEFILE_REPLACE_EXISTING)) {
      DeleteFileA(tmp.c_str());
      return;
    }
  } else {
    return;
  }
  static bool logged = false;
  if (!logged) {
    logged = true;
    Log("status: aoe2wxr_analysis.txt present - writing aoe2wxr_status.json "
        "once a second");
  }
}

// The camera heartbeat, for BOTH presentations. It used to live inside the 3D
// table branch, which meant a FLAT run logged no camera data at all - and the
// harness rightly failed it for "no camera lines". The heartbeat is a
// diagnostic about the POSE, not about the presentation.
void CameraHeartbeat(const XrState& st) {
  static DWORD last = 0;
  static int calls = 0;
  if (++calls <= 3) LogV("heartbeat: call %d valid=%d", calls, st.valid ? 1 : 0);
  if (!st.valid) return;
  const DWORD now = GetTickCount();
  const DWORD every = Verbose() ? 1000 : 5000;
  if (last && (now - last) < every) return;
  last = now;

  const float* q = st.hmd.q;
  float fwd[3];
  QuatRotate(q, 0, 0, -1, fwd);
  float upH[3];
  QuatRotate(q, 0, 1, 0, upH);

  float u0[3] = {0.0f, 1.0f, 0.0f};
  const float d0 = u0[0] * fwd[0] + u0[1] * fwd[1] + u0[2] * fwd[2];
  u0[0] -= fwd[0] * d0;
  u0[1] -= fwd[1] * d0;
  u0[2] -= fwd[2] * d0;

  float rollDeg = 0.0f;
  const float n0 = sqrtf(u0[0] * u0[0] + u0[1] * u0[1] + u0[2] * u0[2]);
  const float n1 = sqrtf(upH[0] * upH[0] + upH[1] * upH[1] + upH[2] * upH[2]);
  if (n0 > 1e-4f && n1 > 1e-4f) {
    u0[0] /= n0; u0[1] /= n0; u0[2] /= n0;
    upH[0] /= n1; upH[1] /= n1; upH[2] /= n1;
    const float rux = upH[1] * fwd[2] - upH[2] * fwd[1];
    const float ruy = upH[2] * fwd[0] - upH[0] * fwd[2];
    const float ruz = upH[0] * fwd[1] - upH[1] * fwd[0];
    const float r0x = u0[1] * fwd[2] - u0[2] * fwd[1];
    const float r0y = u0[2] * fwd[0] - u0[0] * fwd[2];
    const float r0z = u0[0] * fwd[1] - u0[1] * fwd[0];
    const float y = rux * u0[0] + ruy * u0[1] + ruz * u0[2];
    const float x = rux * r0x + ruy * r0y + ruz * r0z;
    rollDeg = atan2f(y, x) * 57.29578f;
  }

  const float* p = st.hmd.p;
  Log("camera: q=(%.3f,%.3f,%.3f,%.3f) fwd=(%.3f,%.3f,%.3f) "
      "eye=(%.2f,%.2f,%.2f) roll=%+.1f deg",
      q[0], q[1], q[2], q[3], fwd[0], fwd[1], fwd[2], p[0],
      p[1] + Table().eyeHeight, -p[2], rollDeg);
}

bool CompositeDraw(IDirect3DDevice9* dev) {
  if (!dev || !g_tex || !g_texSurf) return false;

  // Save EVERYTHING we are about to touch, and put it back afterwards: the
  // game's next frame is drawn into this same device.
  // State block per frame is a full device snapshot, and under Box64 that is
  // emulated x86 calling DXVK for every state slot. Measured cost: the game's
  // frame loop starved badly enough that the intro never advanced in active
  // mode while passive reached the menu in 9 s. So it is OPT-IN now:
  // aoe2wxr_stateblock.txt restores the conservative behaviour.
  static int useStateBlock = -1;
  if (useStateBlock < 0) {
    char f[MAX_PATH];
    _snprintf_s(f, sizeof(f), _TRUNCATE, "%s\\aoe2wxr_stateblock.txt",
                wxr::ModuleDir());
    useStateBlock = GetFileAttributesA(f) != INVALID_FILE_ATTRIBUTES ? 1 : 0;
    Log("composite: per-frame state block %s", useStateBlock ? "ON" : "OFF");
  }

  IDirect3DStateBlock9* sb = NULL;
  if (useStateBlock) dev->CreateStateBlock(D3DSBT_ALL, &sb);

  // THE VIEWPORT IS NOT OURS. The game (through Dd7to9) leaves it at its own
  // mode - 800x600 - and D3D9 clips every primitive to it. Our canvas is
  // bigger, so without this our quad is silently cut down to the game's size
  // and the rest of the canvas stays black. This cost an hour of confusing
  // screenshots: the "game drawn in the corner" was OUR CLIPPING, not the
  // wrapper's blit.
  D3DVIEWPORT9 savedVp;
  ZeroMemory(&savedVp, sizeof(savedVp));
  const bool haveVp = SUCCEEDED(dev->GetViewport(&savedVp));

  // The scissor test is the other clipper, and Dd7to9 may leave one set for its
  // own blit. Viewport and scissor are both saved and restored here.
  const DWORD savedScissor = [&] {
    DWORD v = FALSE;
    dev->GetRenderState(D3DRS_SCISSORTESTENABLE, &v);
    return v;
  }();
  dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
  D3DVIEWPORT9 vp;
  ZeroMemory(&vp, sizeof(vp));
  vp.Width = g_bbW ? g_bbW : g_w;
  vp.Height = g_bbH ? g_bbH : g_h;
  vp.MaxZ = 1.0f;
  dev->SetViewport(&vp);

  static bool loggedDraw = false;
  if (!loggedDraw) {
    loggedDraw = true;
    D3DVIEWPORT9 got;
    ZeroMemory(&got, sizeof(got));
    dev->GetViewport(&got);
    Log("composite: draw viewport %ux%u at (%u,%u); canvas %ux%u texture %ux%u",
        got.Width, got.Height, got.X, got.Y, g_bbW, g_bbH, g_w, g_h);
  }

  // Diagnostic: fill the canvas with red and draw nothing, to prove what
  // actually reaches the window. aoe2wxr_redtest.txt.
  {
    char flag[MAX_PATH];
    _snprintf_s(flag, sizeof(flag), _TRUNCATE, "%s\\aoe2wxr_redtest.txt",
                wxr::ModuleDir());
    if (GetFileAttributesA(flag) != INVALID_FILE_ATTRIBUTES) {
      dev->Clear(0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(255, 0, 0), 1.0f, 0);
      static bool told = false;
      if (!told) { told = true; Log("redtest: cleared the whole canvas red"); }
      return true;
    }
  }

  dev->Clear(0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 0, 0), 1.0f, 0);
  HideOsCursorOnce();

  dev->SetVertexShader(NULL);
  dev->SetPixelShader(NULL);
  dev->SetFVF(kFvf);

  dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
  dev->SetRenderState(D3DRS_LIGHTING, FALSE);
  dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
  dev->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
  dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
  dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
  dev->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);

  dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
  dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
  dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_DISABLE);
  dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);

  // Point sampling for the pixel copy above; the table draw sets its own.
  dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
  dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
  dev->SetSamplerState(0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
  dev->SetSamplerState(0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
  dev->SetSamplerState(0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

  dev->SetTexture(0, g_tex);

  const XrState& st = XrGetState();

  // No pose yet (desktop without the tester, or the runtime has not spoken):
  // show the frame full screen, which is also the safe fallback. With a pose,
  // put it on the table. A flag file forces full screen, so a wrong table can
  // never leave a player without a usable game.
  const bool forceFullscreen =
      GetFileAttributesA("aoe2wxr_fullscreen.txt") != INVALID_FILE_ATTRIBUTES;

  // ---------------------------------------------------------------- FLAT mode
  //
  // Owner's finding, 2026-11-30: WinlatorXR's MODE_VR treats the captured
  // frame as a 2D quad and applies its own transform to it, so a 3D projection
  // baked into the frame comes out SKEWED when the head rotates - two transforms
  // on one image. The Halo/XOPS ports avoid that entirely: present the game as a
  // flat sprite and apply only a roll.
  //
  // THE TABLE IS THE DEFAULT. The 3D (6DOF monocular) view stays - that is
  // the product. The roll is only a counter-rotation of the finished image, so
  // that the HMD's own transform cannot shear it (XOPS: SpriteRoll).
  //
  // aoe2wxr_flat.txt selects a flat 2D presentation instead: useful only as a
  // control, to prove how much of a skew comes from the runtime's transform
  // rather than from us.
  // Menus and modals are presented FLAT whatever the marker says: the runtime
  // shows them non-VR, and the game does not present them at all, so without
  // our flat draw the window keeps the last flipped frame (a black intro movie,
  // or a frozen match). AeInGame() is 0 in both cases - menu by resolution,
  // modal by the game having stopped presenting - so one test covers both.
  const bool menu = (AeInGame() == 0);
  static int flatMode = -1;
  if (flatMode < 0) {
    char fp[MAX_PATH];
    _snprintf_s(fp, sizeof(fp), _TRUNCATE, "%s\\aoe2wxr_flat.txt",
                wxr::ModuleDir());
    flatMode = GetFileAttributesA(fp) != INVALID_FILE_ATTRIBUTES ? 1 : 0;
    Log("composite: presentation %s (%s)", flatMode ? "FLAT (2D control)"
                                                    : "TABLE (6DOF 3D)",
        flatMode ? "aoe2wxr_flat.txt" : "default");
  }

  if (flatMode || menu || forceFullscreen) {
    const float cw = (float)(g_bbW ? g_bbW : g_w);
    const float chh = (float)(g_bbH ? g_bbH : g_h);

    // The sprite is the game's frame, fitted (no crop) inside the canvas and
    // rolled by -rollSign * head roll, the XOPS formula. In flat mode the
    // runtime's own quad must not be doubly transformed, so there is no
    // projection here at all.
    const float tw = (float)(g_w ? g_w : 1);
    const float th = (float)(g_h ? g_h : 1);
    float sc = cw / tw;
    if (th * sc > chh) sc = chh / th;
    const float dw = tw * sc;
    const float dh = th * sc;
    const float cx = cw * 0.5f;
    const float cy = chh * 0.5f;

    float ra = 0.0f;
    if (flatMode && !menu && st.valid) {
      const float* q = st.hmd.q;
      // Head roll, the same measure the camera heartbeat logs.
      float upH[3];
      QuatRotate(q, 0, 1, 0, upH);
      float fwd[3];
      QuatRotate(q, 0, 0, -1, fwd);
      float u0[3] = {0.0f, 1.0f, 0.0f};
      const float d0 = u0[0] * fwd[0] + u0[1] * fwd[1] + u0[2] * fwd[2];
      u0[0] -= fwd[0] * d0;
      u0[1] -= fwd[1] * d0;
      u0[2] -= fwd[2] * d0;
      const float l0 = sqrtf(u0[0] * u0[0] + u0[1] * u0[1] + u0[2] * u0[2]);
      if (l0 > 1e-6f) {
        u0[0] /= l0; u0[1] /= l0; u0[2] /= l0;
        const float rux = upH[1] * fwd[2] - upH[2] * fwd[1];
        const float ruy = upH[2] * fwd[0] - upH[0] * fwd[2];
        const float ruz = upH[0] * fwd[1] - upH[1] * fwd[0];
        const float r0x = u0[1] * fwd[2] - u0[2] * fwd[1];
        const float r0y = u0[2] * fwd[0] - u0[0] * fwd[2];
        const float r0z = u0[0] * fwd[1] - u0[1] * fwd[0];
        const float y = rux * u0[0] + ruy * u0[1] + ruz * u0[2];
        const float x = rux * r0x + ruy * r0y + ruz * r0z;
        ra = -atan2f(y, x);  // XOPS: SpriteRoll = -rollSign * HeadRoll
      }
    }
    const float c = cosf(ra);
    const float s = sinf(ra);
    const float hw = dw * 0.5f;
    const float hh2 = dh * 0.5f;
    // Corners rotated about the canvas centre; UVs unchanged.
    const float ux[4] = {-1.0f, 1.0f, -1.0f, 1.0f};
    const float uy[4] = {-1.0f, -1.0f, 1.0f, 1.0f};
    const float uu[4] = {0.0f, 1.0f, 0.0f, 1.0f};
    const float vv[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    Vtx v[4];
    for (int i = 0; i < 4; ++i) {
      const float px = ux[i] * hw;
      const float py = uy[i] * hh2;
      v[i].x = cx + px * c - py * s - 0.5f;
      v[i].y = cy + px * s + py * c - 0.5f;
      v[i].z = 0.0f;
      v[i].rhw = 1.0f;
      v[i].u = uu[i];
      v[i].v = vv[i];
    }
    dev->SetFVF(kFvf);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vtx));

    static bool loggedFull = false;
    if (!loggedFull) {
      loggedFull = true;
      Log("composite: %s up - frame %.0fx%.0f in a %.0fx%.0f canvas, roll "
          "compensated",
          flatMode ? "FLAT" : "fullscreen", dw, dh, cw, chh);
    }

    // Virtual cursor for flat/menu frames. The mod hides the OS cursor once
    // it owns the presentation, and the table cannot bring it back when the
    // game returns to 2D menus (owner report 2026-12-19). Draw our own arrow
    // at the real cursor's client position, mapped through the same fit and
    // roll the frame just used, so menus and modals always have a pointer.
    {
      const HWND gw = wxr::CursorHookGameWindow();
      POINT cp;
      RECT cr;
      if (gw && GetCursorPos(&cp) && ScreenToClient(gw, &cp) &&
          GetClientRect(gw, &cr)) {
        const float kw = (float)(cr.right - cr.left);
        const float kh = (float)(cr.bottom - cr.top);
        if (kw > 0.0f && kh > 0.0f && cp.x >= 0 && cp.y >= 0 &&
            (float)cp.x < kw && (float)cp.y < kh) {
          const float u = ((float)cp.x + 0.5f) / kw;
          const float v = ((float)cp.y + 0.5f) / kh;
          const float lx = (u - 0.5f) * dw;
          const float ly = (v - 0.5f) * dh;
          const float tipx = cx + lx * c - ly * s;
          const float tipy = cy + lx * s + ly * c;
          DrawFlatCursor(dev, tipx, tipy, c, s);
          static bool loggedCursor = false;
          if (!loggedCursor) {
            loggedCursor = true;
            Log("composite: flat virtual cursor drawn at client (%ld,%ld) -> "
                "canvas (%.0f,%.0f)",
                (long)cp.x, (long)cp.y, tipx, tipy);
          }
        }
      }
    }
  } else {
    // ------------------------------------------------------------- the table
    //
    // Camera: recentre (identity for now - the recentre binding is Stage 6's
    // remaining item), rotate the canonical axes, flip Z for D3D's left-handed
    // space, add the floor. Exactly the order XRAPI_V0_4_DESC.md section 6
    // prescribes: rotate the axes, then flip the results - never mirror the
    // quaternion itself.
    const TableGeom& t = Table();
    const float* q = st.hmd.q;
    const float* p = st.hmd.p;

    auto rot = [q](float x, float y, float z, float out[3]) {
      const float ux = q[0], uy = q[1], uz = q[2], w = q[3];
      // v' = v + 2w(u x v) + 2u x (u x v)
      const float cx = uy * z - uz * y;
      const float cy = uz * x - ux * z;
      const float cz = ux * y - uy * x;
      const float ccx = uy * cz - uz * cy;
      const float ccy = uz * cx - ux * cz;
      const float ccz = ux * cy - uy * cx;
      out[0] = x + 2.0f * (w * cx + ccx);
      out[1] = y + 2.0f * (w * cy + ccy);
      out[2] = z + 2.0f * (w * cz + ccz);
    };

    float right[3], up[3], fwd[3];
    rot(1, 0, 0, right);
    rot(0, 1, 0, up);
    rot(0, 0, -1, fwd);  // OpenXR forward

    // Left-handed: flip the Z component of every basis vector and position.
    right[2] = -right[2];
    up[2] = -up[2];
    fwd[2] = -fwd[2];

    // ------------------------------------------------------------- roll sign
    //
    // aoe2wxr_roll.txt whose first byte is '-' selects -1 (mirror the roll
    // about the view axis); absent or anything else is the default +1, which
    // takes the head's own up vector straight from the pose.
    //
    // MODE_VR displays the frame verbatim to the headset, so the camera is the
    // VR camera: with the head's own up vector the table stays level in the
    // world when the head rolls. The -1 mirror reflects `up` across the
    // world-up plane and instead makes the table roll WITH the head (owner
    // report 2026-12-29 - disorienting). It stays reachable only as a fallback
    // / A-B via the marker file.
    //
    // Mirroring is exact: the roll is the rotation of `up` about `fwd` away
    // from the world-up plane (u0, fwd), so negating it is the reflection of
    // `up` across that plane. `right` is derived from `up x fwd` below, so only
    // `up` needs touching.
    //
    // History: the default used to be -1 ("XOPS value"). The 2026-12-18 run
    // called correct was actually running +1 from a stale aoe2wxr_roll.txt=1
    // marker while the old log text misreported it as absent; the first run
    // with -1 genuinely active (2026-12-29, no marker) rolled the table with
    // the head. +1 is the default.
    static int rollSign = 1;
    static bool rollSignRead = false;
    if (!rollSignRead) {
      rollSignRead = true;
      char rp[MAX_PATH];
      _snprintf_s(rp, sizeof(rp), _TRUNCATE, "%s\\aoe2wxr_roll.txt",
                  wxr::ModuleDir());
      HANDLE h = CreateFileA(rp, GENERIC_READ, FILE_SHARE_READ, NULL,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
      const bool haveRollFile = h != INVALID_HANDLE_VALUE;
      if (haveRollFile) {
        char b[32] = {0};
        DWORD n = 0;
        ReadFile(h, b, sizeof(b) - 1, &n, NULL);
        CloseHandle(h);
        rollSign = (b[0] == '-') ? -1 : 1;
      }
      Log("camera: roll sign %+d (aoe2wxr_roll.txt %s; default +1 = head pose)",
          rollSign, !haveRollFile
                        ? "absent"
                        : (rollSign > 0 ? "= 1 (default)" : "= -1 (mirrored)"));
    }
    if (rollSign < 0) {
      float u0[3] = {0.0f, 1.0f, 0.0f};  // world up, minus its fwd component
      const float d0 = u0[0] * fwd[0] + u0[1] * fwd[1] + u0[2] * fwd[2];
      u0[0] -= fwd[0] * d0;
      u0[1] -= fwd[1] * d0;
      u0[2] -= fwd[2] * d0;
      const float l0 = sqrtf(u0[0] * u0[0] + u0[1] * u0[1] + u0[2] * u0[2]);
      if (l0 > 1e-6f) {
        u0[0] /= l0;
        u0[1] /= l0;
        u0[2] /= l0;
        float nx = u0[1] * fwd[2] - u0[2] * fwd[1];
        float ny = u0[2] * fwd[0] - u0[0] * fwd[2];
        float nz = u0[0] * fwd[1] - u0[1] * fwd[0];
        const float ln = sqrtf(nx * nx + ny * ny + nz * nz);
        if (ln > 1e-6f) {
          nx /= ln;
          ny /= ln;
          nz /= ln;
          const float dp = up[0] * nx + up[1] * ny + up[2] * nz;
          up[0] -= 2.0f * dp * nx;
          up[1] -= 2.0f * dp * ny;
          up[2] -= 2.0f * dp * nz;
        }
      }
    }

    const float eye[3] = {p[0], p[1] + t.eyeHeight, -p[2]};

    float zx = fwd[0], zy = fwd[1], zz = fwd[2];
    float zl = sqrtf(zx * zx + zy * zy + zz * zz);
    if (zl < 1e-6f) {
      zx = 0;
      zy = 0;
      zz = 1;
      zl = 1;
    }
    zx /= zl;
    zy /= zl;
    zz /= zl;

    float xx = up[1] * zz - up[2] * zy;
    float xy = up[2] * zx - up[0] * zz;
    float xz = up[0] * zy - up[1] * zx;
    const float xl = sqrtf(xx * xx + xy * xy + xz * xz);
    if (xl < 1e-6f) {
      xx = 1;
      xy = 0;
      xz = 0;
    } else {
      xx /= xl;
      xy /= xl;
      xz /= xl;
    }
    const float yx = zy * xz - zz * xy;
    const float yy = zz * xx - zx * xz;
    const float yz = zx * xy - zy * xx;

    D3DMATRIX view;
    view._11 = xx;
    view._12 = yx;
    view._13 = zx;
    view._14 = 0;
    view._21 = xy;
    view._22 = yy;
    view._23 = zy;
    view._24 = 0;
    view._31 = xz;
    view._32 = yz;
    view._33 = zz;
    view._34 = 0;
    view._41 = -(xx * eye[0] + xy * eye[1] + xz * eye[2]);
    view._42 = -(yx * eye[0] + yy * eye[1] + yz * eye[2]);
    view._43 = -(zx * eye[0] + zy * eye[1] + zz * eye[2]);
    view._44 = 1;

    const float aspect = (g_h > 0) ? ((float)g_w / (float)g_h) : (4.0f / 3.0f);
    const float fovY = t.fovY * 3.14159265f / 180.0f;
    const float f = 1.0f / tanf(fovY * 0.5f);
    const float zn = 0.05f;
    const float zf = 100.0f;

    D3DMATRIX proj;
    ZeroMemory(&proj, sizeof(proj));
    proj._11 = f / aspect;
    proj._22 = f;
    proj._33 = zf / (zf - zn);
    proj._34 = 1.0f;
    proj._43 = -(zn * zf) / (zf - zn);

    D3DMATRIX world;
    ZeroMemory(&world, sizeof(world));
    world._11 = 1;
    world._22 = 1;
    world._33 = 1;
    world._44 = 1;

    dev->SetTransform(D3DTS_WORLD, &world);
    dev->SetTransform(D3DTS_VIEW, &view);
    dev->SetTransform(D3DTS_PROJECTION, &proj);

    dev->SetSamplerState(0, D3DSAMP_MINFILTER, D3DTEXF_LINEAR);
    dev->SetSamplerState(0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR);

    // The table in the XZ plane, through its transform (centre offset, yaw,
    // scale - table.h). The image's top (v=0) is at the FAR local edge, so
    // the map reads the right way up from the near side - the way a player
    // leaning over a war table expects it. Local near edge is lz=-hd.
    const float hx = TableHalfW(t);
    const float hd = TableHalfD(t);
    float qw[4][2];
    TableToWorld(t, -hx, -hd, qw[0][0], qw[0][1]);  // near-left
    TableToWorld(t, hx, -hd, qw[1][0], qw[1][1]);   // near-right
    TableToWorld(t, -hx, hd, qw[2][0], qw[2][1]);   // far-left
    TableToWorld(t, hx, hd, qw[3][0], qw[3][1]);    // far-right
    const Vtx3 quad[4] = {
        {qw[0][0], t.tableY, qw[0][1], 0.0f, 1.0f},
        {qw[1][0], t.tableY, qw[1][1], 1.0f, 1.0f},
        {qw[2][0], t.tableY, qw[2][1], 0.0f, 0.0f},
        {qw[3][0], t.tableY, qw[3][1], 1.0f, 0.0f},
    };
    dev->SetFVF(kFvf3);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Vtx3));

    if (PointerBorderVisible()) DrawTableBorder(dev, t);
    DrawHandsAndLasers(dev, st, t, eye);

    // The pointer: a small yellow square lying ON the table at the ray's hit
    // point. Drawn with Z off, so it sits on top of the map rather than
    // fighting it for depth.
    const PointerHit& ph = Pointer();
    if (ph.valid) {
      // 2.2 cm square (was 4.4 cm, owner: "a bit too big"). The yellow square
      // stays until the basic active-hand laser pointer replaces it.
      const float s = 0.011f;
      const DWORD colour = D3DCOLOR_XRGB(255, 224, 0);
      // The crosshair rotates WITH the table (same forward rotation as
      // TableToWorld, about the hit point): an axis-aligned square on a
      // yawed table reads as a diamond against the map's edges.
      const float ya = t.tableYaw * 0.0174532925f;
      const float yc = cosf(ya), ys = sinf(ya);
      const float lo[4][2] = {{-s, -s}, {s, -s}, {-s, s}, {s, s}};
      VtxC cross[4];
      for (int i = 0; i < 4; ++i) {
        cross[i].x = ph.world[0] + lo[i][0] * yc + lo[i][1] * ys;
        cross[i].y = t.tableY;
        cross[i].z = ph.world[2] - lo[i][0] * ys + lo[i][1] * yc;
        cross[i].color = colour;
      }
      dev->SetTexture(0, NULL);
      dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
      dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
      dev->SetFVF(kFvfC);
      dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, cross, sizeof(VtxC));

      static bool loggedHit = false;
      if (!loggedHit) {
        loggedHit = true;
        Log("pointer: hit hand=%d uv=(%.3f,%.3f) pixel=(%d,%d) world=(%.2f,%.2f,%.2f)",
            ph.hand, ph.u, ph.v, ph.px, ph.py, ph.world[0], ph.world[1],
            ph.world[2]);
      }
    }

    // The OS cursor was already hidden on the first composite draw
    // (HideOsCursorOnce): below the table the crosshair is the pointer.

    static bool logged = false;
    if (!logged) {
      logged = true;
      float ctr[3];
      TableCentre(t, ctr);
      Log("composite: table up - eye=(%.2f,%.2f,%.2f) fwd=(%.2f,%.2f,%.2f) "
          "table=%.2fx%.2f centre=(%.2f,%.2f,%.2f) yaw=%.1f scale=%.2f "
          "fovY=%.0f",
          eye[0], eye[1], eye[2], zx, zy, zz, t.tableW * t.tableScale,
          t.tableD * t.tableScale, ctr[0], ctr[1], ctr[2], t.tableYaw,
          t.tableScale, t.fovY);
    }

  }

  {
    const char* presMode = forceFullscreen
                               ? "fullscreen"
                               : (menu ? "menu" : (flatMode ? "flat" : "table"));
    WriteStatusIfDue(st, presMode, AeInGame() != 0);
  }
  CameraHeartbeat(st);  // both presentations report the pose

  dev->SetTexture(0, NULL);
  dev->SetRenderState(D3DRS_SCISSORTESTENABLE, savedScissor);
  if (haveVp) dev->SetViewport(&savedVp);
  if (sb) {
    sb->Apply();
    sb->Release();
  }
  return true;
}

}  // namespace wxr
