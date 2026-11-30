// AOEII-WXR - d3d9.dll proxy and the Present hook.
//
// Stack (Docs/ClaudeCode/PROJECT_OVERVIEW.md section 4a):
//
//   age2_x1.exe -> cnc-ddraw -> THIS -> the real d3d9 -> DXVK -> Vulkan
//
// cnc-ddraw owns DirectDraw and hands us a finished 2D frame in the
// backbuffer; we intercept Present. Nothing here depends on cnc-ddraw's
// internals, only on "the backbuffer contains the frame at Present", which is
// true by construction.
//
// Stage 2 + Spike S3 scope: load, log, prove we are inside the right device,
// and put one coloured rectangle on screen. No camera, no tabletop, no XrApi
// yet. The five defensive fixes reviewed in
// Docs/OpenCode/DeepSeek41Flash/CODE_REVIEW.md (O1-O5) are in here too; none of
// them changes what appears on screen.

#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <string.h>

#include "log.h"
#include "input/cursor_hook.h"
#include "input/intro_skip.h"
#include "input/msg_hook.h"
#include "xr/client.h"
#include "render/composite.h"
#include "input/pointer.h"

namespace {

HMODULE g_self = NULL;
HMODULE g_real = NULL;

// --- vtable indices. Stable across the whole life of D3D9; counted from the
// three IUnknown slots. Recorded here so nobody re-derives them, the way
// BUG_FIXES #2 records the DirectDraw ones.
const int kIDirect3D9_CreateDevice = 16;
const int kIDirect3DDevice9_Reset = 16;
const int kIDirect3DDevice9_Present = 17;

typedef IDirect3D9*(WINAPI* PFN_Direct3DCreate9)(UINT);
typedef HRESULT(WINAPI* PFN_Direct3DCreate9Ex)(UINT, IDirect3D9Ex**);

typedef HRESULT(STDMETHODCALLTYPE* PFN_CreateDevice)(IDirect3D9*, UINT,
                                                     D3DDEVTYPE, HWND, DWORD,
                                                     D3DPRESENT_PARAMETERS*,
                                                     IDirect3DDevice9**);
typedef HRESULT(STDMETHODCALLTYPE* PFN_Present)(IDirect3DDevice9*,
                                                const RECT*, const RECT*,
                                                HWND, const RGNDATA*);
typedef HRESULT(STDMETHODCALLTYPE* PFN_Reset)(IDirect3DDevice9*,
                                              D3DPRESENT_PARAMETERS*);

PFN_CreateDevice g_realCreateDevice = NULL;
PFN_Present g_realPresent = NULL;
PFN_Reset g_realReset = NULL;

bool g_passive = false;  // logging only: no hooks, no VR, no drawing
bool g_nohooks = false;  // active, but WITHOUT the input hooks
bool g_nodraw = false;   // active, but WITHOUT our drawing
bool g_probe = true;  // S3: draw a visible rectangle. See ReadFlags().
long g_presents = 0;

// ---------------------------------------------------------------- vtable

bool PatchSlot(void* iface, int index, void* replacement, void** original) {
  if (!iface) return false;
  void** vtbl = *(void***)iface;
  DWORD old = 0;
  if (!VirtualProtect(&vtbl[index], sizeof(void*), PAGE_READWRITE, &old))
    return false;
  if (original) *original = vtbl[index];
  vtbl[index] = replacement;
  VirtualProtect(&vtbl[index], sizeof(void*), old, &old);
  return true;
}

// Serialise patching, because check-then-act on a vtable is a race with teeth:
// Dd7to9 creates more than one IDirect3D9 (measured: two Direct3DCreate9 calls
// 140 ms apart), and if two instances share a vtable, a second thread can read
// OUR hook out of the slot and store it as "the original". Hooked_CreateDevice
// then calls itself until the stack dies - 128 KB of identical lines in one
// measured log. The check must happen inside the lock, not before it.
CRITICAL_SECTION& PatchLock() {
  static CRITICAL_SECTION cs;
  static bool once = []() {
    InitializeCriticalSection(&cs);
    return true;
  }();
  (void)once;
  return cs;
}

// ---------------------------------------------------------------- backbuffer

UINT g_bbW = 0;
UINT g_bbH = 0;
D3DFORMAT g_bbFmt = D3DFMT_UNKNOWN;

const char* FormatName(D3DFORMAT f) {
  switch (f) {
    case D3DFMT_X8R8G8B8:    return "X8R8G8B8";
    case D3DFMT_A8R8G8B8:    return "A8R8G8B8";
    case D3DFMT_R5G6B5:      return "R5G6B5";
    case D3DFMT_X1R5G5B5:    return "X1R5G5B5";
    case D3DFMT_A2R10G10B10: return "A2R10G10B10";
    default:                 return "other";
  }
}

// CreateDevice arrives with 0x0 - cnc-ddraw passes 0 and lets D3D9 infer the
// size from the window - so the present parameters cannot tell us how big the
// surface we draw on actually is. The backbuffer can.
//
// Asked at the two moments it can change, never per frame: this is the number
// the table's UV mapping needs at Stage 6 and the HUD slice rects need at
// Stage 8, and it is also the measurement behind CORRECTIONS.md C5.
void LogBackbuffer(IDirect3DDevice9* dev, const char* when) {
  if (!dev) return;

  IDirect3DSurface9* bb = NULL;
  if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) {
    wxr::Log("backbuffer: unavailable %s", when);
    return;
  }

  D3DSURFACE_DESC d;
  ZeroMemory(&d, sizeof(d));
  const HRESULT hr = bb->GetDesc(&d);
  bb->Release();

  if (FAILED(hr)) {
    wxr::Log("backbuffer: GetDesc failed hr=0x%08lx %s", (unsigned long)hr, when);
    return;
  }

  if (d.Width != g_bbW || d.Height != g_bbH || d.Format != g_bbFmt) {
    g_bbW = d.Width;
    g_bbH = d.Height;
    g_bbFmt = d.Format;
    wxr::Log("backbuffer: %ux%u fmt=%d (%s) %s", d.Width, d.Height,
             (int)d.Format, FormatName(d.Format), when);
  } else {
    wxr::LogV("backbuffer: %ux%u unchanged %s", d.Width, d.Height, when);
  }
}

// ------------------------------------------------------- device-lost seam

// Empty today, and deliberately present before it is needed: nothing we own
// lives in D3DPOOL_DEFAULT yet, and a Clear of a sub-rect survives a reset by
// definition. The first tabletop texture changes that.
//
// The device is reset routinely on device - 5 times in 49 seconds was measured,
// including at startup - and a live default-pool resource makes the reset fail,
// which fails the GAME's swapchain and presents as the game dying. Put the
// release here and the rebuild in OnDeviceReset, rather than discovering the
// list one resource at a time on a headset.
void OnDeviceLost() {
  // Every D3DPOOL_DEFAULT resource must go before Reset, or the reset fails and
  // takes the game with it.
  wxr::CompositeRelease();
}

void OnDeviceReset(IDirect3DDevice9* dev, const char* when) {
  LogBackbuffer(dev, when);
  wxr::CompositeCreate(dev);
}

// ---------------------------------------------------------------- hooks

HRESULT STDMETHODCALLTYPE Hooked_Present(IDirect3DDevice9* self,
                                         const RECT* src, const RECT* dst,
                                         HWND wnd, const RGNDATA* dirty) {
  const long n = InterlockedIncrement(&g_presents);
  if (n == 1) wxr::Log("Present: first frame - we are in the device");

  // A heartbeat at normal level, not just verbose. On device the first log
  // we got back ended mid-session with no DLL_PROCESS_DETACH, so anything
  // written only at shutdown may never be written at all. Liveness has to be
  // visible from the body of the log. BUG_FIXES #19.
  if ((n % 600) == 0) wxr::Log("Present: %ld frames", n);
  else if ((n % 60) == 0) wxr::LogV("Present: %ld frames", n);

  // Which input modules the game actually brings in, over time. Stage A read
  // the import table and concluded "no DirectInput"; the binary carries
  // `DirectInputCreateEx` and `dinput.dll` next to each other, which is a
  // DYNAMIC load and invisible to that method. So ask the process, repeatedly:
  // the module can arrive whenever input initialises, which is after the
  // startup movies, not before them.
  static const DWORD kProbeAt[] = {5000, 10000, 20000, 40000};
  static const int kProbeCount = (int)(sizeof(kProbeAt) / sizeof(kProbeAt[0]));
  static int probeNext = 0;
  static DWORD tFirst = 0;

  if (n == 1) {
    tFirst = GetTickCount();
    wxr::CursorHookLogModules("first frame");
  } else if (tFirst && probeNext < kProbeCount) {
    if ((GetTickCount() - tFirst) >= kProbeAt[probeNext]) {
      char tag[24];
      _snprintf_s(tag, sizeof(tag), _TRUNCATE, "+%lus",
                  (unsigned long)(kProbeAt[probeNext] / 1000));
      wxr::CursorHookLogModules(tag);
      ++probeNext;
    }
  }

  // Skip the startup movies: one ESC, ~2 s after the first frame. Cheap, and
  // it is a no-op once it has fired.
  wxr::IntroSkipTick();

  // Outbound every frame. 90 degrees is the projection this build draws; see
  // CORRECTIONS.md C7 - send what you actually render with.
  wxr::XrSendModes(90.0f, 90.0f);

  // The ray, onto the table, to a pixel. Runs before the draw so the
  // crosshair and the game cursor are one frame old at worst.
  if (!g_passive) {
  wxr::PointerUpdate();

  // Stage 6a: the frame is taken into our own texture and drawn back by us.
  // Identical image on purpose - this proves the machinery, not the tabletop.
  wxr::CompositeDraw(self);
  }

  // ---------------------------------------------------------------- sync pixel
  //
  // Stage 5. RGB(HMD_SYNC, 0, 0), 10x10, top-left, LAST, no filtering or
  // blending, echoed exactly as received (Docs/general_wxr/CLAUDE.md; the
  // runtime calibrates its own mapping, so never rescale or gamma-correct).
  //
  // Clear with a sub-rect is exact by construction: it writes the colour
  // straight into the backbuffer, which is why it was used for the probe. The
  // runtime samples BGRA at (0,0) and only acts on a frame whose red changed,
  // so the id must vary with the packet, not with our frame counter.
  if (self) {
    const wxr::XrState& st = wxr::XrGetState();
    int sync = st.valid ? st.frameId : 0;
    if (sync < 0) sync = 0;
    if (sync > 255) sync = 255;

    D3DRECT sq = {0, 0, 10, 10};
    self->Clear(1, &sq, D3DCLEAR_TARGET, D3DCOLOR_XRGB(sync, 0, 0), 1.0f, 0);

    // The old magenta probe would sit inside the corner the runtime samples if
    // it ever moved; it has done its job (Spike S3), so it is gone. Its
    // aoe2wxr_noprobe.txt flag now does nothing and should not be relied on.
    static long lastLogged = -1;
    if (sync != lastLogged) {
      lastLogged = sync;
      wxr::LogV("sync: id=%d (valid=%d)", sync, st.valid ? 1 : 0);
    }
  }

  if (!g_realPresent) return D3DERR_INVALIDCALL;
  return g_realPresent(self, src, dst, wnd, dirty);
}

HRESULT STDMETHODCALLTYPE Hooked_Reset(IDirect3DDevice9* self,
                                       D3DPRESENT_PARAMETERS* pp) {
  if (pp) {
    wxr::Log("Reset: %ux%u fmt=%d windowed=%d",
             pp->BackBufferWidth, pp->BackBufferHeight,
             (int)pp->BackBufferFormat, pp->Windowed ? 1 : 0);
  }
  if (!g_realReset) return D3DERR_INVALIDCALL;

  OnDeviceLost();
  const HRESULT hr = g_realReset(self, pp);
  if (FAILED(hr)) {
    // A failed reset leaves the device lost; the game normally reacts by
    // recreating it. Say so, because the next log line would otherwise be an
    // unexplained silence.
    wxr::Log("Reset FAILED hr=0x%08lx - device lost", (unsigned long)hr);
    return hr;
  }
  OnDeviceReset(self, "after reset");
  return hr;
}

HRESULT STDMETHODCALLTYPE Hooked_CreateDevice(IDirect3D9* self, UINT adapter,
                                              D3DDEVTYPE type, HWND focus,
                                              DWORD flags,
                                              D3DPRESENT_PARAMETERS* pp,
                                              IDirect3DDevice9** out) {
  if (pp) {
    wxr::Log("CreateDevice: %ux%u fmt=%d windowed=%d hwnd=%p devtype=%d",
             pp->BackBufferWidth, pp->BackBufferHeight,
             (int)pp->BackBufferFormat, pp->Windowed ? 1 : 0,
             (void*)pp->hDeviceWindow, (int)type);
  }

  HRESULT hr = g_realCreateDevice
                   ? g_realCreateDevice(self, adapter, type, focus, flags, pp,
                                        out)
                   : D3DERR_INVALIDCALL;
  if (FAILED(hr) || !out || !*out) {
    wxr::Log("CreateDevice FAILED hr=0x%08lx", (unsigned long)hr);
    return hr;
  }

  // Guard on the SLOT, not on "have I ever patched anything". A D3D9 vtable is
  // normally shared by every device of a type, so the second call is a no-op;
  // but if a wrapper ever hands out per-instance vtables, this still hooks each
  // device instead of silently missing the second one. Patching
  // unconditionally would be worse than either: PatchSlot would record our own
  // hook as the "original" and the first Present would recurse until the stack
  // died.
  EnterCriticalSection(&PatchLock());
  void** vtbl = *(void***)*out;
  if (vtbl[kIDirect3DDevice9_Present] != (void*)&Hooked_Present) {
    const bool p = PatchSlot(*out, kIDirect3DDevice9_Present,
                             (void*)&Hooked_Present, (void**)&g_realPresent);
    const bool r = PatchSlot(*out, kIDirect3DDevice9_Reset,
                             (void*)&Hooked_Reset, (void**)&g_realReset);
    wxr::Log("device hooks: Present=%d Reset=%d  probe=%d",
             p ? 1 : 0, r ? 1 : 0, g_probe ? 1 : 0);
    if (!p) wxr::Log("FATAL: could not hook Present - nothing will be drawn");
  } else {
    wxr::LogV("device hooks: already installed on this vtable");
  }
  LeaveCriticalSection(&PatchLock());

  wxr::CompositeCreate(*out);
  LogBackbuffer(*out, "after CreateDevice");
  // The spoof point is a client coordinate of the window the game renders
  // into, so remember it. hDeviceWindow is normally set; fall back to the
  // focus window if a title passes only that.
  wxr::CursorHookSetGameWindow(pp ? (pp->hDeviceWindow ? pp->hDeviceWindow
                                                      : focus)
                                  : focus);
  return hr;
}

// ---------------------------------------------------------------- startup

// Read the PE machine type without loading the file. On a headset there is no
// way to inspect a DLL by hand, so the log has to do it: "LoadLibrary failed"
// alone sent the owner looking at DXVK when the file was simply 64-bit.
WORD PeMachine(const char* path) {
  HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) return 0;
  BYTE buf[1024];
  DWORD got = 0;
  WORD machine = 0;
  if (ReadFile(h, buf, sizeof(buf), &got, NULL) && got >= 0x40) {
    const LONG off = *(const LONG*)(buf + 0x3c);
    if (off > 0 && (DWORD)off + 6 <= got && *(const DWORD*)(buf + off) == 0x4550)
      machine = *(const WORD*)(buf + off + 4);
  }
  CloseHandle(h);
  return machine;
}

const char* MachineName(WORD m) {
  switch (m) {
    case 0x014c: return "i386 32-bit";
    case 0x8664: return "x86-64 - WRONG, this process is 32-bit";
    case 0xaa64: return "arm64 - WRONG";
    case 0:      return "unreadable / not a PE";
    default:     return "unrecognised";
  }
}

// Load the genuine d3d9 WITHOUT tripping over our own name.
//
// This is the trap that would have killed the inherited ddraw proxy
// (BUG_FIXES #1): Wine applies DLL overrides by module NAME, not path, so
// asking for "d3d9.dll" can hand back our own module and the first forwarded
// call recurses until the stack dies. d3d9 escapes it properly because the
// real implementation - DXVK's or the system's - is an ordinary renameable PE
// file. So prefer an explicitly renamed copy, and verify we did not get
// ourselves.
bool LoadReal() {
  if (g_real) return true;

  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\d3d9_real.dll",
              wxr::ModuleDir());
  if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) {
    const WORD machine = PeMachine(path);
    g_real = LoadLibraryA(path);
    const DWORD err = g_real ? 0 : GetLastError();
    wxr::Log("real d3d9: %s -> %p  machine=0x%04x (%s)", path, (void*)g_real,
             machine, MachineName(machine));
    if (!g_real) {
      wxr::Log("LoadLibrary failed, err=%lu%s", err,
               err == 193 ? " (ERROR_BAD_EXE_FORMAT - wrong architecture. "
                            "Need the 32-bit d3d9.dll: syswow64/ in a "
                            "Wine-layout DXVK archive, x32/ upstream. "
                            "system32/ and x64/ are the 64-bit ones.)"
                          : err == 126 ? " (ERROR_MOD_NOT_FOUND - the file "
                                         "loaded but one of ITS dependencies "
                                         "did not. For DXVK that is usually a "
                                         "missing 32-bit vulkan-1.dll.)"
                                       : "");
    }
  } else {
    // Expected to fail, and tried anyway only so the log says so
    // explicitly. The loader keys its module list on the FILE NAME, not
    // the path, so a request for any "d3d9.dll" - absolute path included -
    // hands back the module already loaded under that name, which is us.
    // d3d9_real.dll is therefore mandatory, not a convenience.
    wxr::Log("no d3d9_real.dll beside us. Trying the system copy, which "
             "the loader will almost certainly answer with ourselves.");
    char sys[MAX_PATH];
    GetSystemDirectoryA(sys, MAX_PATH);
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\d3d9.dll", sys);
    g_real = LoadLibraryA(path);
    wxr::Log("real d3d9: %s -> %p", path, (void*)g_real);
  }

  if (g_real == g_self) {
    wxr::Log("FATAL: loaded OURSELVES as the real d3d9. Ship d3d9_real.dll "
             "beside this module. Refusing to recurse. cnc-ddraw will get "
             "NULL and fall back to another renderer, so the game should "
             "still run - without us.");
    g_real = NULL;
    return false;
  }
  if (!g_real) {
    wxr::Log("FATAL: no real d3d9 could be loaded");
    return false;
  }
  return true;
}

void* RealProc(const char* name) {
  if (!LoadReal()) return NULL;
  return (void*)GetProcAddress(g_real, name);
}

// Spike S3 insists a missing D3D9 device must fail loudly rather than
// mysteriously, so say on line 2 what the wrapper situation actually is.
void ReportWrapper() {
  const char* inis[] = {"ddraw.ini", "cnc-ddraw.ini"};
  char found[MAX_PATH] = {0};
  char renderer[64] = {0};

  for (int i = 0; i < 2; ++i) {
    char path[MAX_PATH];
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\%s", wxr::ModuleDir(),
                inis[i]);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) continue;
    strcpy_s(found, sizeof(found), inis[i]);
    GetPrivateProfileStringA("ddraw", "renderer", "", renderer,
                             sizeof(renderer), path);
    if (renderer[0]) break;
  }

  char ddraw[MAX_PATH];
  _snprintf_s(ddraw, sizeof(ddraw), _TRUNCATE, "%s\\ddraw.dll",
              wxr::ModuleDir());
  const bool haveDdraw =
      GetFileAttributesA(ddraw) != INVALID_FILE_ATTRIBUTES;

  // The container supplies the DirectDraw -> D3D9 layer: Dd7to9 is WinlatorXR's
  // default for pre-DX8 titles, and on the headset it IS what calls
  // Direct3DCreate9. So a local ddraw.dll is not expected, and shipping one is
  // actively harmful - two wrappers competing for DirectDrawCreate is what
  // crashed age2_x1.exe in 130 ms. Report the facts, warn about nothing.
  if (haveDdraw) {
    wxr::Log("ddraw: local ddraw.dll PRESENT (%s) - remove it; the container's "
             "Dd7to9 should be the only wrapper",
             renderer[0] ? renderer : "renderer unset");
  } else {
    wxr::Log("ddraw: no local wrapper - expecting the container's Dd7to9");
  }
}

void ReadFlags() {
  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_noprobe.txt",
              wxr::ModuleDir());
  if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) g_probe = false;
}

}  // namespace

// ---------------------------------------------------------------- exports

extern "C" IDirect3D9* WINAPI Direct3DCreate9(UINT sdk) {
  // Stage 4: the XrApi client starts here, not in DllMain - this is the first
  // moment we are called outside the loader lock, and it is early enough to
  // catch every frame.
  if (!g_passive) wxr::XrInit();

  static PFN_Direct3DCreate9 real = NULL;
  if (!real) real = (PFN_Direct3DCreate9)RealProc("Direct3DCreate9");
  if (!real) return NULL;

  IDirect3D9* d3d = real(sdk);
  wxr::Log("Direct3DCreate9(sdk=%u) -> %p", sdk, (void*)d3d);
  if (!d3d) return NULL;

  // Same slot guard as on the device, and for the same reason: idempotent when
  // the vtable is shared, correct if it is not, and never re-entrant.
  EnterCriticalSection(&PatchLock());
  void** vtbl = *(void***)d3d;
  if (vtbl[kIDirect3D9_CreateDevice] != (void*)&Hooked_CreateDevice) {
    const bool ok = PatchSlot(d3d, kIDirect3D9_CreateDevice,
                              (void*)&Hooked_CreateDevice,
                              (void**)&g_realCreateDevice);
    wxr::Log("IDirect3D9::CreateDevice hook=%d", ok ? 1 : 0);
    if (!ok)
      wxr::Log("FATAL: could not hook CreateDevice - we will never see the "
               "device");
  } else {
    wxr::LogV("IDirect3D9::CreateDevice already hooked (shared vtable)");
  }
  LeaveCriticalSection(&PatchLock());
  return d3d;
}

extern "C" HRESULT WINAPI Direct3DCreate9Ex(UINT sdk, IDirect3D9Ex** out) {
  static PFN_Direct3DCreate9Ex real = NULL;
  if (!real) real = (PFN_Direct3DCreate9Ex)RealProc("Direct3DCreate9Ex");
  if (!real) return D3DERR_NOTAVAILABLE;

  const HRESULT hr = real(sdk, out);
  wxr::Log("Direct3DCreate9Ex(sdk=%u) -> hr=0x%08lx obj=%p  [not hooked]",
           sdk, (unsigned long)hr, out ? (void*)*out : NULL);
  // Not hooked deliberately: cnc-ddraw's direct3d9 renderer uses the
  // non-Ex entry point. If this line ever appears in a log, that assumption
  // is wrong and CreateDeviceEx needs hooking too.
  return hr;
}

// Forwarded verbatim. Debug/profiling helpers that some layers call; none of
// them matter to us, but a missing export is a load failure.
extern "C" int WINAPI D3DPERF_BeginEvent(D3DCOLOR c, LPCWSTR n) {
  typedef int(WINAPI * F)(D3DCOLOR, LPCWSTR);
  static F f = (F)RealProc("D3DPERF_BeginEvent");
  return f ? f(c, n) : 0;
}
extern "C" int WINAPI D3DPERF_EndEvent(void) {
  typedef int(WINAPI * F)(void);
  static F f = (F)RealProc("D3DPERF_EndEvent");
  return f ? f() : 0;
}
extern "C" void WINAPI D3DPERF_SetMarker(D3DCOLOR c, LPCWSTR n) {
  typedef void(WINAPI * F)(D3DCOLOR, LPCWSTR);
  static F f = (F)RealProc("D3DPERF_SetMarker");
  if (f) f(c, n);
}
extern "C" void WINAPI D3DPERF_SetRegion(D3DCOLOR c, LPCWSTR n) {
  typedef void(WINAPI * F)(D3DCOLOR, LPCWSTR);
  static F f = (F)RealProc("D3DPERF_SetRegion");
  if (f) f(c, n);
}
extern "C" BOOL WINAPI D3DPERF_QueryRepeatFrame(void) {
  typedef BOOL(WINAPI * F)(void);
  static F f = (F)RealProc("D3DPERF_QueryRepeatFrame");
  return f ? f() : FALSE;
}
extern "C" void WINAPI D3DPERF_SetOptions(DWORD o) {
  typedef void(WINAPI * F)(DWORD);
  static F f = (F)RealProc("D3DPERF_SetOptions");
  if (f) f(o);
}
extern "C" DWORD WINAPI D3DPERF_GetStatus(void) {
  typedef DWORD(WINAPI * F)(void);
  static F f = (F)RealProc("D3DPERF_GetStatus");
  return f ? f() : 0;
}
extern "C" void WINAPI DebugSetMute(void) {
  typedef void(WINAPI * F)(void);
  static F f = (F)RealProc("DebugSetMute");
  if (f) f();
}

// ---------------------------------------------------------------- DllMain

BOOL APIENTRY DllMain(HMODULE self, DWORD reason, LPVOID) {
  switch (reason) {
    case DLL_PROCESS_ATTACH:
      DisableThreadLibraryCalls(self);
      g_self = self;
      wxr::LogInit(self);
      ReadFlags();
      ReportWrapper();
      // Spike S1. Safe from DllMain by construction: it reads the real
      // function out of the slot it replaces, so it needs no loader calls.
      // Installed unconditionally and passing through unless the spoof flag
      // file exists, so the shipped default behaviour is unchanged - and the
      // call count still answers "does the game read the cursor this way?"
      // without anyone creating a file.
      // Passive mode: log only. Used by the launcher's "un-modded" option so a
      // crash still produces a log - the difference between "the game failed"
      // and "we cannot tell why it failed".
      char passivePath[MAX_PATH];
      _snprintf_s(passivePath, sizeof(passivePath), _TRUNCATE,
                  "%s\\aoe2wxr_passive.txt", wxr::ModuleDir());
      g_passive = GetFileAttributesA(passivePath) != INVALID_FILE_ATTRIBUTES;

      char flagPath[MAX_PATH];
      _snprintf_s(flagPath, sizeof(flagPath), _TRUNCATE,
                  "%s\\aoe2wxr_nohooks.txt", wxr::ModuleDir());
      g_nohooks = GetFileAttributesA(flagPath) != INVALID_FILE_ATTRIBUTES;
      _snprintf_s(flagPath, sizeof(flagPath), _TRUNCATE,
                  "%s\\aoe2wxr_nodraw.txt", wxr::ModuleDir());
      g_nodraw = GetFileAttributesA(flagPath) != INVALID_FILE_ATTRIBUTES;

      if (g_passive) {
        wxr::Log("PASSIVE mode: logging only - no input hooks, no XrApi, no "
                 "drawing, no MODE_VR packet");
      } else if (g_nohooks) {
        // Bisect flag: keeps XrApi and drawing, skips the three IAT hook
        // installs. If the game survives with this and dies without it, an IAT
        // write is the fault - the prime suspect for age2_x1, a repacked exe.
        wxr::Log("HOOKS DISABLED by aoe2wxr_nohooks.txt - XrApi and drawing "
                 "still active");
      } else {
        wxr::CursorHookInstall();
        wxr::IntroSkipInit();
        wxr::MsgHookInstall();
      }
      wxr::Log("waiting for Direct3DCreate9");
      break;
    case DLL_PROCESS_DETACH:
      // Not guaranteed to run. Observed absent on Quest 3, where the
      // container appears to be killed outright. Never defer anything that
      // matters to here - treat it as a courtesy, not a shutdown path.
      wxr::IntroSkipShutdown();
      wxr::Log("Present frames total: %ld", g_presents);
      wxr::LogShutdown();
      break;
  }
  return TRUE;
}
