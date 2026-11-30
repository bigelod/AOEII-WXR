#include "composite.h"

#include <windows.h>
#include <stdio.h>
#include <math.h>

#include "../log.h"
#include "../xr/client.h"
#include "../input/pointer.h"
#include "table.h"

namespace wxr {
namespace {

IDirect3DTexture9* g_tex = NULL;
IDirect3DSurface9* g_texSurf = NULL;
UINT g_w = 0;
UINT g_h = 0;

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

  if (g_tex && g_w == d.Width && g_h == d.Height) return true;  // still valid
  ReleaseTex();

  // Render-target usage and DEFAULT pool: it must be a valid StretchRect
  // destination, and it must be recreated on reset rather than managed.
  HRESULT hr2 = dev->CreateTexture(d.Width, d.Height, 1,
                                   D3DUSAGE_RENDERTARGET, D3DFMT_X8R8G8B8,
                                   D3DPOOL_DEFAULT, &g_tex, NULL);
  if (FAILED(hr2) || !g_tex) {
    Log("composite: CreateTexture %ux%u failed hr=0x%08lx", d.Width, d.Height,
        (unsigned long)hr2);
    g_tex = NULL;
    return false;
  }

  if (FAILED(g_tex->GetSurfaceLevel(0, &g_texSurf)) || !g_texSurf) {
    Log("composite: GetSurfaceLevel failed");
    ReleaseTex();
    return false;
  }

  g_w = d.Width;
  g_h = d.Height;
  PointerSetFrameSize(g_w, g_h);
  Log("composite: frame texture %ux%u fmt=%d ready", g_w, g_h,
      (int)D3DFMT_X8R8G8B8);
  return true;
}

bool CompositeDraw(IDirect3DDevice9* dev) {
  if (!dev || !g_tex || !g_texSurf) return false;

  IDirect3DSurface9* bb = NULL;
  if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb)
    return false;

  // Copy, not lock: the frame may live in VRAM and a lock would stall the
  // pipeline (BUG_FIXES #10 is the same mistake in the inherited code).
  const HRESULT cp = dev->StretchRect(bb, NULL, g_texSurf, NULL, D3DTEXF_NONE);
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

  // Save EVERYTHING we are about to touch, and put it back afterwards: the
  // game's next frame is drawn into this same device.
  // State block per frame is a full device snapshot, and under Box64 that is
  // emulated x86 calling DXVK for every state slot. Measured cost: the game's
  // frame loop starved badly enough that the intro never advanced in active
  // mode while passive reached the menu in 9 s. So it is OPT-IN now:
  // aoe2wxr_stateblock.txt restores the conservative behaviour.
  static bool useStateBlock = -1;
  if (useStateBlock < 0) {
    char f[MAX_PATH];
    _snprintf_s(f, sizeof(f), _TRUNCATE, "%s\\aoe2wxr_stateblock.txt",
                wxr::ModuleDir());
    useStateBlock = GetFileAttributesA(f) != INVALID_FILE_ATTRIBUTES ? 1 : 0;
    Log("composite: per-frame state block %s", useStateBlock ? "ON" : "OFF");
  }

  IDirect3DStateBlock9* sb = NULL;
  if (useStateBlock) dev->CreateStateBlock(D3DSBT_ALL, &sb);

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
    const float w = (float)g_w;
    const float h = (float)g_h;
    const Vtx v[4] = {
        {-0.5f, -0.5f, 0.0f, 1.0f, 0.0f, 0.0f},
        {w - 0.5f, -0.5f, 0.0f, 1.0f, 1.0f, 0.0f},
        {-0.5f, h - 0.5f, 0.0f, 1.0f, 0.0f, 1.0f},
        {w - 0.5f, h - 0.5f, 0.0f, 1.0f, 1.0f, 1.0f},
    };
    dev->SetFVF(kFvf);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, v, sizeof(Vtx));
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
    if (Verbose() && (nowMs - lastCam) > 1000) {
      lastCam = nowMs;
      Log("camera: q=(%.3f,%.3f,%.3f,%.3f) fwd=(%.3f,%.3f,%.3f) "
          "eye=(%.2f,%.2f,%.2f)",
          q[0], q[1], q[2], q[3], zx, zy, zz, eye[0], eye[1], eye[2]);
    }
  }

  dev->SetTexture(0, NULL);
  if (sb) {
    sb->Apply();
    sb->Release();
  }
  return true;
}

}  // namespace wxr
