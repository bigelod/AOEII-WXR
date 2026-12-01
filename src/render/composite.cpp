#include "composite.h"

#include <windows.h>
#include <stdio.h>
#include <math.h>

#include "../log.h"
#include "../xr/client.h"
#include "../input/pointer.h"
#include "table.h"

// Defined in d3d9_proxy.cpp: tells the StretchRect hook to ignore our own copy.
extern "C" void AeSetOurStretch(int on);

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

// The room lives in table.h/table.cpp: metres, loaded from aoe2wxr_table.txt.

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
  AeSetOurStretch(1);
  const HRESULT cp = dev->StretchRect(bb, srcp, g_texSurf, NULL, D3DTEXF_NONE);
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

  if (!st.valid || forceFullscreen) {
    // Fill the CANVAS (the backbuffer), not the texture: with a canvas override
    // the game's frame is smaller than the surface we present.
    const float w = (float)(g_bbW ? g_bbW : g_w);
    const float h = (float)(g_bbH ? g_bbH : g_h);
    const Vtx v[4] = {
        {-0.5f, -0.5f, 0.0f, 1.0f, 0.0f, 0.0f},
        {w - 0.5f, -0.5f, 0.0f, 1.0f, 1.0f, 0.0f},
        {-0.5f, h - 0.5f, 0.0f, 1.0f, 0.0f, 1.0f},
        {w - 0.5f, h - 0.5f, 0.0f, 1.0f, 1.0f, 1.0f},
    };
    dev->SetFVF(kFvf);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vtx));

    static bool loggedFull = false;
    if (!loggedFull) {
      loggedFull = true;
      Log("composite: fullscreen up - no head pose (or forced), frame shown flat");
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
    // aoe2wxr_roll.txt: "1" (default) uses the head's own up vector, "-1"
    // mirrors the roll about the view axis.
    //
    // The runtime does NOT roll the presented image - which is why the Halo and
    // XOPS ports compute SpriteRoll = -rollSign * HeadRoll() and rotate their
    // game sprite by it. We get the same effect through the camera basis, so
    // the only question is the direction, and that can differ per device. This
    // makes it a file flip rather than a rebuild.
    //
    // Mirroring is exact: the roll is the rotation of `up` about `fwd` away
    // from the world-up plane (u0, fwd), so negating it is the reflection of
    // `up` across that plane. `right` is derived from `up x fwd` below, so only
    // `up` needs touching.
    static int rollSign = 1;
    static bool rollSignRead = false;
    if (!rollSignRead) {
      rollSignRead = true;
      char rp[MAX_PATH];
      _snprintf_s(rp, sizeof(rp), _TRUNCATE, "%s\\aoe2wxr_roll.txt",
                  wxr::ModuleDir());
      HANDLE h = CreateFileA(rp, GENERIC_READ, FILE_SHARE_READ, NULL,
                             OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
      if (h != INVALID_HANDLE_VALUE) {
        char b[32] = {0};
        DWORD n = 0;
        ReadFile(h, b, sizeof(b) - 1, &n, NULL);
        CloseHandle(h);
        rollSign = (b[0] == '-') ? -1 : 1;
      }
      Log("camera: roll sign %+d (aoe2wxr_roll.txt %s)", rollSign,
          rollSign < 0 ? "present" : "absent");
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

    // The table in the XZ plane. The image's top (v=0) is at the FAR edge, so
    // the map reads the right way up from the near side - the way a player
    // leaning over a war table expects it.
    const float hx = t.tableW * 0.5f;
    const float z0 = t.tableNear;
    const float z1 = t.tableNear + t.tableD;
    const Vtx3 quad[4] = {
        {-hx, t.tableY, z0, 0.0f, 1.0f},
        {hx, t.tableY, z0, 1.0f, 1.0f},
        {-hx, t.tableY, z1, 0.0f, 0.0f},
        {hx, t.tableY, z1, 1.0f, 0.0f},
    };
    dev->SetFVF(kFvf3);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, quad, sizeof(Vtx3));

    // The pointer: a small yellow square lying ON the table at the ray's hit
    // point. Drawn with Z off, so it sits on top of the map rather than
    // fighting it for depth.
    const PointerHit& ph = Pointer();
    if (ph.valid) {
      const float s = 0.022f;
      const DWORD colour = D3DCOLOR_XRGB(255, 224, 0);
      const VtxC cross[4] = {
          {ph.world[0] - s, t.tableY, ph.world[2] - s, colour},
          {ph.world[0] + s, t.tableY, ph.world[2] - s, colour},
          {ph.world[0] - s, t.tableY, ph.world[2] + s, colour},
          {ph.world[0] + s, t.tableY, ph.world[2] + s, colour},
      };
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

    // The Windows cursor is drawn in SCREEN space and cannot follow a
    // perspective table - which is exactly what the owner saw on the title
    // screen. While the table is the presentation, ours is the only pointer.
    static bool cursorHidden = false;
    if (!cursorHidden) {
      int guard = 0;
      while (ShowCursor(FALSE) >= 0 && guard++ < 32) {
      }
      cursorHidden = true;
      Log("pointer: OS cursor hidden (the table has its own)");
    }

    static bool logged = false;
    if (!logged) {
      logged = true;
      Log("composite: table up - eye=(%.2f,%.2f,%.2f) fwd=(%.2f,%.2f,%.2f) "
          "table=%.2fx%.2f y=%.2f z=%.2f..%.2f fovY=%.0f",
          eye[0], eye[1], eye[2], zx, zy, zz, t.tableW, t.tableD, t.tableY, z0, z1,
          t.fovY);
    }

    // Camera heartbeat. "The table does not follow my head" is a question this
    // answers directly: if q changes and fwd does not, the maths is wrong; if q
    // does not change, the pose is not arriving. Once a second, verbose only.
    static DWORD lastCam = 0;
    const DWORD nowMs = GetTickCount();
    // 1 s at verbose, 5 s otherwise: the device run needs the roll number
    // without anyone remembering to create the verbose marker first.
    const DWORD camEvery = Verbose() ? 1000 : 5000;
    if ((nowMs - lastCam) > camEvery) {
      lastCam = nowMs;

      // Head roll, measured the way the Halo/XOPS ports do it: the angle
      // between the head's up vector and world up, projected perpendicular to
      // the forward axis. This is the number that has to reach the presented
      // image, because the runtime does not roll it (XOPS applies
      // -rollSign * HeadRoll as a 2D rotation of the game's render target).
      // Logged in degrees with its sign so one device run settles both.
      const float fw[3] = {zx, zy, zz};
      float upH[3];
      rot(0, 1, 0, upH);
      float u0[3];
      const float d = fw[1];  // dot(forward, world up)
      u0[0] = -fw[0] * d;
      u0[1] = 1.0f - fw[1] * d;
      u0[2] = -fw[2] * d;
      float rollDeg = 0.0f;
      float n0 = sqrtf(u0[0] * u0[0] + u0[1] * u0[1] + u0[2] * u0[2]);
      float n1 = sqrtf(upH[0] * upH[0] + upH[1] * upH[1] + upH[2] * upH[2]);
      if (n0 > 0.001f && n1 > 0.001f) {
        u0[0] /= n0; u0[1] /= n0; u0[2] /= n0;
        upH[0] /= n1; upH[1] /= n1; upH[2] /= n1;
        const float rux = upH[1] * fw[2] - upH[2] * fw[1];
        const float ruy = upH[2] * fw[0] - upH[0] * fw[2];
        const float ruz = upH[0] * fw[1] - upH[1] * fw[0];
        const float r0x = u0[1] * fw[2] - u0[2] * fw[1];
        const float r0y = u0[2] * fw[0] - u0[0] * fw[2];
        const float r0z = u0[0] * fw[1] - u0[1] * fw[0];
        const float y = rux * u0[0] + ruy * u0[1] + ruz * u0[2];
        const float x = rux * r0x + ruy * r0y + ruz * r0z;
        rollDeg = atan2f(y, x) * 57.29578f;
      }

      Log("camera: q=(%.3f,%.3f,%.3f,%.3f) fwd=(%.3f,%.3f,%.3f) "
          "eye=(%.2f,%.2f,%.2f) roll=%+.1f deg",
          q[0], q[1], q[2], q[3], zx, zy, zz, eye[0], eye[1], eye[2], rollDeg);
    }
  }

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
