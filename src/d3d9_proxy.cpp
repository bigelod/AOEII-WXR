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
#include <mmsystem.h>   // timeBeginPeriod: 1 ms sleeps for the 72 Hz pump
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "log.h"
#include "input/cursor_hook.h"
#include "input/intro_skip.h"
#include "input/msg_hook.h"
#include "probe_window.h"
#include "click_script.h"
#include "xr/client.h"
#include "render/composite.h"
#include "input/pointer.h"

namespace {

HMODULE g_self = NULL;
HMODULE g_real = NULL;
void* g_mainBase = NULL;  // recorded in DllMain for the crash filter

// Last-chance diagnostics: a crashing game on device gives a log ending
// mid-line, which says nothing about WHERE it died. Log the exception code,
// address and its offset from the game EXE and from this DLL (whichever is
// meaningful), plus the first two parameters (for an access violation:
// 0=read/write, 1=the faulting address). No loader calls inside the handler:
// the crash could have happened while a lock was held. Returns
// EXCEPTION_CONTINUE_SEARCH so the process dies exactly as before.
LONG WINAPI CrashExceptionFilter(EXCEPTION_POINTERS* ep) {
  const EXCEPTION_RECORD* er = ep ? ep->ExceptionRecord : NULL;
  const void* addr = er ? er->ExceptionAddress : NULL;
  char line[512];
  _snprintf_s(
      line, sizeof(line), _TRUNCATE,
      "[crash] unhandled code=0x%08lx addr=%p tid=%lu "
      "main=%p rva_main=0x%08lx self=%p rva_self=0x%08lx "
      "info0=%lu info1=%p\r\n",
      er ? (unsigned long)er->ExceptionCode : 0ul, addr, GetCurrentThreadId(),
      g_mainBase,
      (unsigned long)((const BYTE*)addr - (const BYTE*)g_mainBase),
      (void*)g_self,
      (unsigned long)((const BYTE*)addr - (const BYTE*)g_self),
      (er && er->NumberParameters > 0)
          ? (unsigned long)er->ExceptionInformation[0]
          : 0ul,
      (er && er->NumberParameters > 1)
          ? (void*)(ULONG_PTR)er->ExceptionInformation[1]
          : NULL);
  wxr::LogCrash(line);
  return EXCEPTION_CONTINUE_SEARCH;
}

// --- vtable indices. Stable across the whole life of D3D9; counted from the
// three IUnknown slots. Recorded here so nobody re-derives them, the way
// BUG_FIXES #2 records the DirectDraw ones.
const int kIDirect3D9_CreateDevice = 16;
const int kIDirect3DDevice9_Reset = 16;
const int kIDirect3DDevice9_Present = 17;
const int kIDirect3DDevice9_StretchRect = 34;  // measured against d3d9.h order
// Census slots (Spike S2, D3D9-level): counted from d3d9.h declaration order
// (Win10 SDK 10.0.26100, IDirect3DDevice9), anchored on the proven indices
// above - Reset=16, Present=17, StretchRect=34 all line up with the count.
const int kIDirect3DDevice9_UpdateSurface = 30;
const int kIDirect3DDevice9_UpdateTexture = 31;
const int kIDirect3DDevice9_BeginScene = 41;
const int kIDirect3DDevice9_EndScene = 42;
const int kIDirect3DDevice9_SetTexture = 65;
const int kIDirect3DDevice9_DrawPrimitive = 81;
const int kIDirect3DDevice9_DrawIndexedPrimitive = 82;
const int kIDirect3DDevice9_DrawPrimitiveUP = 83;
const int kIDirect3DDevice9_DrawIndexedPrimitiveUP = 84;
const int kIDirect3DSwapChain9_Present = 3;   // QI, AddRef, Release, Present
const int kIDirect3DDevice9Ex_ResetEx = 132;  // after the D3D9 method set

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
typedef HRESULT(STDMETHODCALLTYPE* PFN_StretchRect)(IDirect3DDevice9*,
                                                    IDirect3DSurface9*,
                                                    const RECT*,
                                                    IDirect3DSurface9*,
                                                    const RECT*, D3DTEXTUREFILTERTYPE);

PFN_CreateDevice g_realCreateDevice = NULL;
PFN_Present g_realPresent = NULL;
PFN_Reset g_realReset = NULL;
PFN_StretchRect g_realStretch = NULL;

// --- census (Spike S2 at the D3D9 layer; see the hooks near Hooked_StretchRect)
typedef HRESULT(STDMETHODCALLTYPE* PFN_UpdateSurface)(IDirect3DDevice9*,
                                                     IDirect3DSurface9*,
                                                     const RECT*,
                                                     IDirect3DSurface9*,
                                                     const POINT*);
typedef HRESULT(STDMETHODCALLTYPE* PFN_UpdateTexture)(IDirect3DDevice9*,
                                                     IDirect3DBaseTexture9*,
                                                     IDirect3DBaseTexture9*);
typedef HRESULT(STDMETHODCALLTYPE* PFN_BeginScene)(IDirect3DDevice9*);
typedef HRESULT(STDMETHODCALLTYPE* PFN_SetTexture)(IDirect3DDevice9*, DWORD,
                                                   IDirect3DBaseTexture9*);
typedef HRESULT(STDMETHODCALLTYPE* PFN_DrawPrimitive)(IDirect3DDevice9*,
                                                     D3DPRIMITIVETYPE, UINT, UINT);
typedef HRESULT(STDMETHODCALLTYPE* PFN_DrawIndexedPrimitive)(
    IDirect3DDevice9*, D3DPRIMITIVETYPE, INT, UINT, UINT, UINT, UINT);
typedef HRESULT(STDMETHODCALLTYPE* PFN_DrawPrimitiveUP)(IDirect3DDevice9*,
                                                       D3DPRIMITIVETYPE, UINT,
                                                       const void*, UINT);
typedef HRESULT(STDMETHODCALLTYPE* PFN_DrawIndexedPrimitiveUP)(
    IDirect3DDevice9*, D3DPRIMITIVETYPE, UINT, UINT, UINT, const void*,
    D3DFORMAT, const void*, UINT);

PFN_UpdateSurface g_realUpdateSurface = NULL;
PFN_UpdateTexture g_realUpdateTexture = NULL;
PFN_BeginScene g_realBeginScene = NULL;
PFN_BeginScene g_realEndScene = NULL;
PFN_SetTexture g_realSetTexture = NULL;
PFN_DrawPrimitive g_realDrawPrimitive = NULL;
PFN_DrawIndexedPrimitive g_realDrawIndexedPrimitive = NULL;
PFN_DrawPrimitiveUP g_realDrawPrimitiveUP = NULL;
PFN_DrawIndexedPrimitiveUP g_realDrawIndexedPrimitiveUP = NULL;

struct CensusCounts {
  long draws, drawsIdx, drawsUP, drawsIdxUP, prims;
  long updSurf, updWhole, updSpriteRect, updMedRect, updLargeRect;
  long updTex, stretch, setTex, beginScene, endScene;
};
CensusCounts g_censusCounts = {};
typedef HRESULT(STDMETHODCALLTYPE* PFN_SwapPresent)(IDirect3DSwapChain9*,
                                                    const RECT*, const RECT*,
                                                    HWND, const RGNDATA*,
                                                    DWORD);
PFN_SwapPresent g_realSwapPresent = NULL;
long g_swapPresents = 0;

// Does Dd7to9 present through an ADDITIONAL swap chain rather than the device?
// If it does, those frames never pass through Hooked_Present - which is exactly
// what a "the table flashes back to 2D" report looks like. This hook exists to
// answer that with a count before anything is built on the assumption.
HRESULT STDMETHODCALLTYPE Hooked_SwapPresent(IDirect3DSwapChain9* self,
                                             const RECT* src, const RECT* dst,
                                             HWND wnd, const RGNDATA* dirty,
                                             DWORD flags) {
  const long n = InterlockedIncrement(&g_swapPresents);
  if (n == 1)
    wxr::Log("swapchain: Present reached - Dd7to9 presents through a swap "
             "chain, so those frames bypass the device hook");
  else if ((n % 600) == 0)
    wxr::Log("swapchain: %ld presents", n);
  if (!g_realSwapPresent) return D3DERR_INVALIDCALL;
  return g_realSwapPresent(self, src, dst, wnd, dirty, flags);
}

bool PatchSlot(void* iface, int index, void* replacement, void** original);

// Hook the swap chain object itself (slot 3 of IDirect3DSwapChain9).
void HookSwapChain(IDirect3DSwapChain9* chain) {
  if (!chain) return;
  void** vtbl = *(void***)chain;
  if (vtbl[kIDirect3DSwapChain9_Present] == (void*)&Hooked_SwapPresent) return;
  if (PatchSlot(chain, kIDirect3DSwapChain9_Present, (void*)&Hooked_SwapPresent,
                (void**)&g_realSwapPresent)) {
    wxr::Log("swapchain: hooked Present=%d", g_realSwapPresent ? 1 : 0);
  }
}

// What the WRAPPER does with our bigger backbuffer, observed rather than
// configured.
//
// We no longer trust dxwrapper.ini for anything: measured 2026-11-30, the same
// build of Dd7to9 both stretched the game to the canvas and blitted it 1:1 in
// the corner, depending on settings we cannot control on device (and must not
// assume). So watch the device: if the wrapper scales the game surface into the
// backbuffer we will see it, and the capture follows the fact.
volatile LONG g_wrapperScales = -1;  // -1 unknown, 0 1:1, 1 stretched
long g_stretchLogged = 0;
bool g_inOurStretch = false;

bool g_census = false;      // aoe2wxr_census.txt: S2 census hooks (see below)
bool g_censusMute = false;  // true while WE draw (PresentFrame): our own
                            // composite draws must not enter the census

bool g_passive = false;  // logging only: no hooks, no VR, no drawing
bool g_nohooks = false;  // active, but WITHOUT the input hooks
bool g_nodraw = false;   // active, but WITHOUT our drawing
bool g_noxr = false;     // diagnostic marker: skip the XrApi client (pump only)
bool g_nopump = false;   // diagnostic marker: skip the idle pump (XrApi only)
bool g_probe = true;  // S3: draw a visible rectangle. See ReadFlags().
long g_presents = 0;

// ---------------------------------------------------------------- canvas
//
// The game's DirectDraw mode is what it is - 640x480 for the movies, 800x600
// for the menu, whatever the player chose in a match - and Dd7to9 performs the
// mode switches that startup depends on. Enlarging the D3D9 DEVICE underneath
// is invisible to both: the game keeps its surface, its mode list and its
// switches, Dd7to9 keeps blitting 1:1 at the top-left, and we present a bigger
// frame with the game's smaller one on the table.
//
// This is deliberately NOT DdrawOverride: doing it at the wrapper level
// suppresses the mode switches and the game never leaves the movies
// (CORRECTIONS C16, measured).
int g_canvasW = 0;
int g_canvasH = 0;
bool g_windowed = true;  // from the game's own present parameters
int g_srcW = 0;  // what the game asked for, per CreateDevice/Reset
int g_srcH = 0;

// ---------------------------------------------------------------- idle pump
//
// MEASURED 2026-11-30: at the main menu the game stops calling Present within a
// couple of seconds and then presents NOTHING - not on mouse movement, not on
// hover. Our table, our pointer and the sync pixel all live inside Present, so
// a menu is a frozen photograph and head tracking has nothing to redraw. That
// is the "stuck table" the owner reported, and it is a 1999 DirectDraw menu
// behaving normally.
//
// So: when the game has been silent for a moment, present the frame ourselves.
// Opt-in while it is proven (aoe2wxr_freerun.txt), because it means a second
// thread touching the device.
bool g_freerun = false;
IDirect3DDevice9* g_dev = NULL;  // an AddRef is held while we use it
DWORD g_lastGamePresentMs = 0;   // last present the GAME made (never ours)
DWORD g_firstGamePresentMs = 0;  // startup gate for the idle pump
long g_idlePresents = 0;
int g_pumpFailures = 0;
CRITICAL_SECTION g_presentLock;
volatile LONG g_lockInit = 0;

// ------------------------------------------------------------ our swap chain
//
// The game's device is left exactly as the game asked for it. Our presentation
// goes through an ADDITIONAL swap chain on the SAME window, drawn after the
// game's own present, so it covers the whole client and the runtime (which
// captures the target window in VR mode) sees our canvas rather than the game's
// 800x600 corner.
//
// Measured before this: Dd7to9 presents only the game's rectangle of whatever
// device it is given, so enlarging the device was useless - the extra pixels
// never reached the window (CORRECTIONS C17).
IDirect3DSwapChain9* g_chain = NULL;
IDirect3DSurface9* g_chainBack = NULL;
UINT g_chainW = 0;
UINT g_chainH = 0;
bool g_chainFailed = false;

void ReleaseCanvasChain() {
  if (g_chainBack) {
    g_chainBack->Release();
    g_chainBack = NULL;
  }
  if (g_chain) {
    g_chain->Release();
    g_chain = NULL;
  }
  g_chainW = g_chainH = 0;
}

bool CreateCanvasChain(IDirect3DDevice9* dev, HWND wnd) {
  if (!dev || g_canvasW <= 0 || g_canvasH <= 0 || !wnd) return false;
  if (g_chain) return true;
  if (g_chainFailed) return false;

  D3DPRESENT_PARAMETERS pp;
  ZeroMemory(&pp, sizeof(pp));
  pp.Windowed = TRUE;
  pp.hDeviceWindow = wnd;
  pp.BackBufferWidth = (UINT)g_canvasW;
  pp.BackBufferHeight = (UINT)g_canvasH;
  pp.BackBufferFormat = D3DFMT_X8R8G8B8;
  pp.BackBufferCount = 1;
  pp.MultiSampleType = D3DMULTISAMPLE_NONE;
  pp.MultiSampleQuality = 0;
  pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
  pp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;

  const HRESULT hr = dev->CreateAdditionalSwapChain(&pp, &g_chain);
  if (FAILED(hr) || !g_chain) {
    g_chain = NULL;
    g_chainFailed = true;
    wxr::Log("canvas: CreateAdditionalSwapChain %dx%d FAILED hr=0x%08lx - "
             "staying on the game's swap chain",
             g_canvasW, g_canvasH, (unsigned long)hr);
    return false;
  }
  if (FAILED(g_chain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &g_chainBack)) ||
      !g_chainBack) {
    wxr::Log("canvas: our swap chain has no backbuffer");
    ReleaseCanvasChain();
    g_chainFailed = true;
    return false;
  }
  g_chainW = (UINT)g_canvasW;
  g_chainH = (UINT)g_canvasH;
  wxr::Log("canvas: own swap chain %ux%u on the game window - this is what the "
           "runtime should capture",
           g_chainW, g_chainH);
  return true;
}

void EnsurePresentLock() {
  if (InterlockedCompareExchange(&g_lockInit, 1, 0) == 0)
    InitializeCriticalSection(&g_presentLock);
}
void ApplyCanvasSize(D3DPRESENT_PARAMETERS* pp, const char* when) {
  if (!pp) return;
  g_srcW = (int)pp->BackBufferWidth;
  g_srcH = (int)pp->BackBufferHeight;
  g_windowed = pp->Windowed != FALSE;
  if (!g_windowed) {
    static bool told = false;
    if (!told) {
      told = true;
      wxr::Log("canvas: the game is EXCLUSIVE FULLSCREEN (%dx%d) - the display "
               "mode is the output; no window size to set",
               g_srcW, g_srcH);
    }
  }
  // Tell the intro skip what mode the game itself is in: the movie is 640x480
  // and the menu 800x600, whatever the canvas happens to be.
  wxr::IntroSkipNoteMode((unsigned)g_srcW, (unsigned)g_srcH);

  // The device is NOT enlarged. The game and Dd7to9 keep the size they asked
  // for, and our canvas lives in a swap chain of our own on the same window.
  // Enlarging the device was measured to be useless (Dd7to9 presents only the
  // game's rect) and it risked the game's startup for nothing.
  if (g_canvasW > 0 && g_canvasH > 0) {
    wxr::Log("canvas: %s - game device stays %dx%d, our chain is %dx%d", when,
             g_srcW, g_srcH, g_canvasW, g_canvasH);
  }
}

// The swap chain is larger than the window, so Present would scale the frame to
// the client area. Match them instead: the device pixels are the window pixels.
void ResizeGameWindow(HWND w) {
  if (!w || g_canvasW <= 0 || g_canvasH <= 0) return;

  // Borderless, exactly as the Halo CE reference does it (Game.cpp:171-181):
  // the client area must be the swap chain, or Present scales into a smaller
  // client and the runtime captures a smaller frame than we drew.
  static bool logged = false;
  const LONG oldStyle = GetWindowLongA(w, GWL_STYLE);
  const LONG newStyle =
      oldStyle & ~(WS_CAPTION | WS_THICKFRAME | WS_BORDER | WS_DLGFRAME);
  if (newStyle != oldStyle) {
    SetWindowLongA(w, GWL_STYLE, newStyle);
    SetWindowPos(w, HWND_TOP, 0, 0, g_canvasW, g_canvasH,
                 SWP_FRAMECHANGED | SWP_NOACTIVATE);
  } else {
    SetWindowPos(w, NULL, 0, 0, g_canvasW, g_canvasH,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  }

  if (!logged) {
    logged = true;
    RECT c;
    GetClientRect(w, &c);
    wxr::Log("canvas: window client is now %ldx%ld (wanted %dx%d)",
             c.right - c.left, c.bottom - c.top, g_canvasW, g_canvasH);
  }
}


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

// One frame of our presentation: outbound pose data, pointer, table, sync
// pixel, then the real Present. Shared by the game's own Present and by the
// idle pump so the two can never drift apart.
// The game and Dd7to9 both resize the window on a mode change, after our Reset
// hook has already put the canvas size back. Without this, the client returns to
// 800x600 and Present scales our 1920x1080 frame down to it - the exact loss of
// resolution the canvas exists to avoid. Checked twice a second, not per frame.
void KeepWindowAtCanvasSize() {
  if (g_canvasW <= 0 || g_canvasH <= 0) return;
  // Fullscreen has no client rect to win: the display mode IS the output. The
  // device says windowed=0 on every run, so on hardware this is the normal case
  // and the resize would be pointless churn.
  if (!g_windowed) return;
  // Twice a second. Measured: Dd7to9 re-pins the window to the game's mode on
  // every present, so NO rate wins this race - not 500 ms, not every frame. The
  // correction stays because a wrapper build that does not fight would then
  // just work, but nothing here depends on it winning.
  static DWORD last = 0;
  const DWORD now = GetTickCount();
  if (now - last < 500) return;
  last = now;

  const HWND w = wxr::CursorHookGameWindow();
  if (!w) return;
  RECT c;
  if (!GetClientRect(w, &c)) return;
  if ((int)(c.right - c.left) == g_canvasW &&
      (int)(c.bottom - c.top) == g_canvasH)
    return;
  ResizeGameWindow(w);
}

extern "C" bool g_texSurfRestore(IDirect3DDevice9* dev);  // composite.cpp

// ------------------------------------------------------- menu / gameplay
//
// Menus and every modal are presented FLAT (MODE_VR = 0); a live match is the
// 3D table (MODE_VR = 1).
//
// Two facts, both measured (owner, 2026-12-01), decide the state:
//
//   1. RESOLUTION. Title menu 800x600, startup movie 640x480, a match
//      1920x1080. A loading screen keeps the MATCH resolution.
//   2. WHETHER THE GAME IS PRESENTING. Menus, F10's main menu, Alt+D
//      diplomacy, the F3 pause screen and loading all stop the game's flip
//      loop entirely - "modals stop presenting", confirmed on hardware and PC.
//
// So: large resolution AND currently presenting means the world is on the
// table. Anything else is flat. Idleness is the modal test - it needs no key
// tracking, and it catches F10, Alt+D and pause with one rule.
//
// Hysteresis, because a single missed present must not flash the view: entering
// needs 80 ms of continuous presenting, leaving needs 40 ms after 150 ms of
// quiet (so a pause/menu flips flat in ~190 ms instead of ~1 s). The idle pump
// presents while the game is quiet but deliberately does not count as a game
// present, so quiet can be measured at all.
bool g_inGame = false;
long g_fpsSamplePresents = 0;
DWORD g_fpsSampleAt = 0;
float g_fps = 0.0f;
DWORD g_enterArmedAt = 0;
DWORD g_leaveArmedAt = 0;
DWORD g_presentSince = 0;  // sustained-presenting timer (the 800-wide match case)
DWORD g_rateWindowStart = 0;
long g_rateWindowBase = 0;
float g_recentFps = 0.0f;  // presents in the last ~200 ms, short-window entry gate
bool g_summaryMode = false;

// End-of-game screens. The victory/defeat "Game over" overlay keeps
// presenting at match resolution (1280x1024) forever, and the score summary
// after Quit Current Game follows it, so presentation alone calls both a live
// match. The game sets a flag when the match ends and clears it once a new
// active game screen takes over:
//   age2_x1.exe 1.0c: exe module base + 0x2B4E24 (absolute 0x6B4E24)
//     0 in active play / pause / placement, 1 on the Game over overlay and on
//     the score summary (verified 2026-12-31 with frame dumps in two processes:
//     cheat "i r winner" -> Game over; Menu -> Quit Current Game -> Yes ->
//     Achievements/Score screen).
//   empires2.exe 2.0a (Age of Kings): the UI/screen object at module base +
//     0x2633D4 (absolute 0x6633D4) holds the screen state at UI + 0x1DC:
//     4 = active match (also placement), 5 = Game over overlay, 0 = menu /
//     Achievements score screen. Verified 2026-12-31 with frame dumps:
//     active 4 -> cheat "i r winner" -> 5 -> auto score screen 0 -> Play Again
//     back to 4. (0x6633E0 is only a 1-second pulse timer, not the state.)
// A test/debug marker `aoe2wxr_summary.txt` with an integer overrides this
// (0 = off, >0 = summary) so pc_test can exercise the flat transition without
// ending a real match. Checked at most every 250 ms; the real flag is a single
// memory read per tick.
bool SummaryFlagActive() {
  static DWORD lastMarkerPoll = 0;
  static int markerVal = 0;
  const DWORD now = GetTickCount();
  if (now - lastMarkerPoll >= 250) {
    lastMarkerPoll = now;
    char m[MAX_PATH];
    _snprintf_s(m, sizeof(m), _TRUNCATE, "%s\\aoe2wxr_summary.txt",
                wxr::ModuleDir());
    HANDLE h = CreateFileA(m, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    int v = 0;
    if (h != INVALID_HANDLE_VALUE) {
      char b[32] = {0};
      DWORD got = 0;
      ReadFile(h, b, sizeof(b) - 1, &got, NULL);
      CloseHandle(h);
      v = atoi(b);
      if (v < 0) v = 0;
    }
    if (v != markerVal) {
      markerVal = v;
      wxr::Log("summary: aoe2wxr_summary.txt override active=%d (test marker)",
               v > 0 ? 1 : 0);
    }
  }
  if (markerVal > 0) return true;

  // Known executables only; do not read a random field at the wrong offset on
  // another title.
  char mod[MAX_PATH] = {0};
  if (GetModuleFileNameA(NULL, mod, MAX_PATH) <= 0) return false;
  CharLowerA(mod);
  HMODULE exe = GetModuleHandleA(NULL);
  if (!exe) return false;
  if (strstr(mod, "age2_x1")) {
    const volatile unsigned long* flag =
        (const volatile unsigned long*)((unsigned char*)exe + 0x2B4E24u);
    return *flag != 0;
  }
  if (strstr(mod, "empires2")) {
    const uint32_t ui =
        *(const volatile uint32_t*)((unsigned char*)exe + 0x2633D4u);
    if (ui < 0x10000u || ui >= 0x7FFF0000u) return false;
    MEMORY_BASIC_INFORMATION mbi = {};
    if (!VirtualQuery((const void*)(uintptr_t)ui, &mbi, sizeof(mbi)))
      return false;
    if (mbi.State != MEM_COMMIT ||
        (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) {
      return false;
    }
    const uintptr_t end =
        (uintptr_t)mbi.BaseAddress + (uintptr_t)mbi.RegionSize;
    if (end < (uintptr_t)ui + 0x1E0u) return false;
    const uint32_t state =
        *(const volatile uint32_t*)((uintptr_t)ui + 0x1DCu);
    return state == 5u || state == 0u;
  }
  return false;
}

void UpdatePresentationState() {
  const DWORD now = GetTickCount();
  bool sampled = false;
  if (!g_fpsSampleAt) {
    g_fpsSampleAt = now;
    g_fpsSamplePresents = g_presents;
  } else {
    const DWORD dt = now - g_fpsSampleAt;
    if (dt >= 500) {
      const long frames = g_presents - g_fpsSamplePresents;
      if (dt > 0) g_fps = (float)frames * 1000.0f / (float)dt;
      g_fpsSampleAt = now;
      g_fpsSamplePresents = g_presents;
      sampled = true;
    }
  }

  // Sniffing line, 1 Hz at verbose: this is the timeline the owner's
  // "I am in a menu now / I am in game now" announcements are matched against.
  // NOTE: fps is only sampled every 500 ms, but the state machine below must
  // run on every present/pump tick, or a pause/resume switch waits up to 500 ms
  // for the sampling branch instead of the quiet/armed thresholds.
  if (wxr::Verbose() && sampled) {
    static DWORD lastState = 0;
    if (now - lastState > 1000) {
      lastState = now;
      wxr::Log("state: fps=%0.0f src=%dx%d inGame=%d presents=%ld idleMs=%lu",
               g_fps, g_srcW, g_srcH, g_inGame ? 1 : 0, g_presents,
               g_lastGamePresentMs ? (unsigned long)(now - g_lastGamePresentMs)
                                   : 0ul);
    }
  }

  // RESOLUTION is the sturdier key, not the frame rate. Measured on the PC:
  // title menu 800x600, title movie 640x480, in-match 1920x1080 - and a
  // LOADING screen stays at the match resolution with 0 fps, which a
  // frame-rate rule reads as "menu" and drops to flat for several seconds.
  // Menu/movie until the game's WINDOW (backbuffer from the present
  // parameters, never the container/screen size - the container is
  // 1280x1024 even while the game window is 800x600) reaches match size:
  // movie 640x480, menu 800x600, match 1280x1024 (device) / 1920x1080
  // (desktop) / 1024x768 if configured so (sustained rule below).
  const bool menuMode = (g_srcW > 0 && g_srcW < 1280);
  const bool summaryMode = SummaryFlagActive();
  g_summaryMode = summaryMode;

  // Short-window present rate. A paused/menu game still presents the odd frame
  // (menu redraw/input) but not continuously; with only a quiet-time test a
  // single frame re-entered TABLE for ~150 ms and flickered. Sampling the
  // presents delivered in ~200 ms separates a live match (~60 fps) from those
  // sparse menu frames. The window advances on pump ticks too, so an idle game
  // decays to 0 without any presents.
  if (!g_rateWindowStart) {
    g_rateWindowStart = now;
    g_rateWindowBase = g_presents;
  } else {
    const DWORD rateDt = now - g_rateWindowStart;
    if (rateDt >= 200) {
      g_recentFps = (float)(g_presents - g_rateWindowBase) * 1000.0f /
                    (float)rateDt;
      g_rateWindowStart = now;
      g_rateWindowBase = g_presents;
    }
  }

  // Presents, not frame rate: "is the game drawing right now" is the modal
  // test. 150 ms is about 9 missed 60 Hz frames: long enough to survive a
  // normal hitch, short enough that a pause/menu switches promptly.
  const unsigned long quietMs =
      g_lastGamePresentMs ? (unsigned long)(now - g_lastGamePresentMs) : 999999ul;
  const bool presenting = quietMs < 150;

  // Sustained presenting at exactly 800 wide: a match configured at
  // 800x600 (empires2 on device, measured 2026-12-08: sync ID stayed 0
  // because TABLE never triggered and MODE_VR stayed 0). The title menu
  // at 800x600 presents NOTHING once settled (measured, both titles), and
  // the movie is 640 wide - so >2 s of continuous presents at >=20 fps at
  // 800 wide cannot be a menu. This is the 800-wide twin of the
  // resolution rule above.
  if (presenting && g_fps >= 20.0f) {
    if (!g_presentSince) g_presentSince = now;
  } else {
    g_presentSince = 0;
  }
  const bool sustainedPresent =
      (g_srcW >= 800 && g_srcW < 1280 && g_presentSince &&
       (now - g_presentSince) > 800);

  if (!g_inGame) {
    // Enter TABLE only on a genuinely live frame stream: at least ~26 fps in
    // the short window (a 60 fps match easily passes; sparse menu frames and a
    // single Present do not), or the sustained 800-wide match rule.
    if ((!menuMode && !summaryMode && presenting && g_recentFps >= 26.0f) ||
        (!summaryMode && sustainedPresent)) {
      if (!g_enterArmedAt) g_enterArmedAt = now;
      if (now - g_enterArmedAt > 80) {
        g_inGame = true;
        g_leaveArmedAt = 0;
        wxr::Log("mode: TABLE (%dx%d, %0.0f fps%s) - MODE_VR=1", g_srcW, g_srcH,
                 g_fps, sustainedPresent && menuMode ? ", sustained presents" : "");
      }
    } else {
      g_enterArmedAt = 0;
    }
  } else {
    if ((menuMode && !sustainedPresent) || summaryMode || !presenting) {
      if (!g_leaveArmedAt) g_leaveArmedAt = now;
      if (now - g_leaveArmedAt > 40) {
        g_inGame = false;
        g_enterArmedAt = 0;
        if (summaryMode)
          wxr::Log("mode: FLAT (%dx%d, end-game summary) - MODE_VR=0", g_srcW,
                   g_srcH);
        else if (menuMode)
          wxr::Log("mode: FLAT (%dx%d menu) - MODE_VR=0", g_srcW, g_srcH);
        else
          wxr::Log("mode: FLAT (%dx%d, no presents for %lu ms - modal/pause) "
                   "- MODE_VR=0",
                   g_srcW, g_srcH, quietMs);
      }
    } else {
      g_leaveArmedAt = 0;
    }
  }
}

extern "C" int AeInGame() { return g_inGame ? 1 : 0; }
extern "C" int AeSummaryActive() { return g_summaryMode ? 1 : 0; }

HRESULT PresentFrame(IDirect3DDevice9* self, const RECT* src, const RECT* dst,
                     HWND wnd, const RGNDATA* dirty, bool fromGame) {
  if (!self) return D3DERR_INVALIDCALL;


  // What the device actually is, versus what we think it is. A canvas that did
  // not take effect shows up here in one line instead of a puzzling screenshot.
  static DWORD lastSizes = 0;
  if (fromGame && wxr::Verbose() && (GetTickCount() - lastSizes) > 2000) {
    lastSizes = GetTickCount();
    IDirect3DSurface9* bb = NULL;
    D3DSURFACE_DESC d;
    ZeroMemory(&d, sizeof(d));
    if (SUCCEEDED(self->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) &&
        bb) {
      bb->GetDesc(&d);
      bb->Release();
    }
    RECT c = {0, 0, 0, 0};
    const HWND gw = wxr::CursorHookGameWindow();
    if (gw) GetClientRect(gw, &c);
    wxr::Log("sizes: backbuffer=%ux%u client=%ldx%ld source=%dx%d", d.Width,
             d.Height, c.right, c.bottom, g_srcW, g_srcH);
  }

  // Outbound every frame: the FOV this build actually projects with - the
  // vertical value from the table config and the horizontal derived from the
  // live frame aspect (C7: sending a constant while the horizontal half-angle
  // differs misdescribes the image and distorts it when the head rotates).
  // Menus are flat (MODE_VR 0), a match is the table (MODE_VR 1).
  UpdatePresentationState();
  float outFovX = 90.0f, outFovY = 90.0f;
  wxr::CompositeGetRenderFovDeg(&outFovX, &outFovY);
  wxr::XrSendModes(outFovX, outFovY, g_inGame);
  {
    static float lastFx = -1.0f, lastFy = -1.0f;
    static int lastSw = -1, lastSh = -1;
    if (lastFx < 0.0f ||
        (outFovX > lastFx + 0.01f || outFovX < lastFx - 0.01f) ||
        (outFovY > lastFy + 0.01f || outFovY < lastFy - 0.01f) ||
        g_srcW != lastSw || g_srcH != lastSh) {
      lastFx = outFovX; lastFy = outFovY; lastSw = g_srcW; lastSh = g_srcH;
      wxr::Log("xr: outbound FOV %.2f x %.2f deg (frame %dx%d inGame=%d)",
               outFovX, outFovY, g_srcW, g_srcH, g_inGame ? 1 : 0);
    }
  }

  // The ray, onto the table, to a pixel. Runs before the draw so the crosshair
  // and the game cursor are one frame old at worst.
  if (!g_passive && !g_nodraw) {
    // Capture what the game drew. On an idle present the backbuffer holds the
    // game's frame only, because every present ends by restoring it (see
    // g_texSurfRestore) - which is what makes capturing on the idle pump safe
    // AND necessary: a MODAL (F10, Alt+D diplomacy, pause) is drawn by the game
    // and never flipped, so it exists only in the backbuffer. Capturing during
    // the quiet is the only way that screen reaches the window at all.
    if (fromGame || !g_inGame) wxr::CompositeCapture(self);
    wxr::PointerUpdate();
  }

  // ------------------------------------------------------- our own swap chain
  //
  // The game''s own present only ever covers the game''s rectangle of the window,
  // so with a canvas we draw the composite into OUR chain and present it after
  // the game''s has gone out. Ours is on top, and it covers the whole client.
  // Lazy: only once the startup mode changes are over. Creating or presenting
  // an additional swap chain across the game's own Reset produced
  // D3DERR_DEVICELOST (0x8876086c) and then a crash, measured - the same lesson
  // as the idle pump: do not touch the device while the game is switching modes.
  if (!g_chain && !g_chainFailed && g_canvasW > 0 && g_firstGamePresentMs &&
      (GetTickCount() - g_firstGamePresentMs) > 10000) {
    CreateCanvasChain(self, wxr::CursorHookGameWindow());
  }

  if (g_chain && g_chainBack && !g_passive && !g_nodraw) {
    IDirect3DSurface9* oldRT = NULL;
    self->GetRenderTarget(0, &oldRT);
    self->SetRenderTarget(0, g_chainBack);

    // NOTE: the non-chain path below draws too. Both must draw, or a run
    // without a canvas silently renders nothing (measured - it was exactly this
    // that made every MOD ON run report "our drawing: none").
    wxr::CompositeDraw(self);

    const wxr::XrState& stc = wxr::XrGetState();
    int sync = (stc.valid && g_inGame) ? stc.frameId : 0;
    if (sync < 0) sync = 0;
    if (sync > 255) sync = 255;
    D3DRECT sq = {0, 0, 10, 10};
    self->Clear(1, &sq, D3DCLEAR_TARGET, D3DCOLOR_XRGB(sync, 0, 0), 1.0f, 0);

    if (oldRT) {
      self->SetRenderTarget(0, oldRT);
      oldRT->Release();
    }

    // The game''s own chain first (Dd7to9 may wait on it), then ours on top.
    if (g_realPresent) g_realPresent(self, NULL, NULL, wnd, dirty);
    const HRESULT cp = g_chain->Present(NULL, NULL, NULL, NULL, 0);
    static bool toldChain = false;
    if (!toldChain) {
      toldChain = true;
      wxr::Log("canvas: presenting our %ux%u chain over the game's (hr=0x%08lx)",
               g_chainW, g_chainH, (unsigned long)cp);
    }
    KeepWindowAtCanvasSize();  // AFTER the present: Dd7to9 resizes the
                               // window during its own present, so doing it
                               // before is immediately undone.
    return cp;
  }

  // No canvas: draw into the game's own backbuffer, as before.
  if (!g_passive && !g_nodraw) {
    if (!wxr::CompositeDraw(self)) {
      // One frame of the raw 2D game is exactly what a "flash back to 2D"
      // looks like. If the draw failed the texture is stale or lost (a device
      // reset through a path we did not see, e.g. ResetEx), so rebuild and try
      // once before giving up - and say so, so a device log names it.
      static long recoveries = 0;
      ++recoveries;
      if (recoveries <= 3 || (recoveries % 100) == 0) {
        wxr::Log("composite: draw failed - rebuilding the frame texture (%ld)",
                 recoveries);
      }
      wxr::CompositeRelease();
      wxr::CompositeSetSource((UINT)g_srcW, (UINT)g_srcH);
      if (wxr::CompositeCreate(self)) wxr::CompositeDraw(self);
    }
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
  // Flat frames (menu, modal) carry NO sync pixel: MODE_VR is 0 there, the
  // runtime is not sampling frames, and a red dot in the corner of a menu is
  // just a red dot. The corner is cleared to black instead, so nothing from the
  // last table frame can survive in a letterbox area.
  const wxr::XrState& st = wxr::XrGetState();
  int sync = (st.valid && g_inGame) ? st.frameId : 0;
  if (sync < 0) sync = 0;
  if (sync > 255) sync = 255;

  D3DRECT sq = {0, 0, 10, 10};
  self->Clear(1, &sq, D3DCLEAR_TARGET, D3DCOLOR_XRGB(sync, 0, 0), 1.0f, 0);

  static long lastLogged = -1;
  if (fromGame && sync != lastLogged) {
    lastLogged = sync;
    wxr::LogV("sync: id=%d (valid=%d)", sync, st.valid ? 1 : 0);
  }

  if (!g_realPresent) return D3DERR_INVALIDCALL;

  // The wrapper presents with a destination rect sized to ITS idea of the
  // output - 800x600 - so only that corner of our canvas would reach the
  // window, and everything we drew outside it is thrown away. With a canvas we
  // present the whole surface and let the client area receive all of it.
  const RECT* psrc = src;
  const RECT* pdst = dst;
  if (g_canvasW > 0 && g_canvasH > 0) {
    psrc = NULL;
    pdst = NULL;
  }
  const HRESULT presentHr = g_realPresent(self, psrc, pdst, wnd, dirty);
  KeepWindowAtCanvasSize();

  // ------------------------------------------------- restore the backbuffer
  //
  // The game is a 1999 DirectDraw title: at a menu it repaints only what CHANGED
  // (a hover highlight, the cursor). Everything it did not touch still holds
  // OUR previous composite, so the next capture copies the table into the frame
  // texture - and the table then shows a picture of itself, drifting oddly as
  // the camera moves. That is the "pointing at the table rotates it" report.
  //
  // So after presenting, put the GAME's frame back into the backbuffer. The
  // presented frame is already on screen; this only prepares a clean source for
  // the next capture. Partial redraws then overwrite a clean game frame instead
  // of our table.
  if (!g_passive && !g_nodraw) g_texSurfRestore(self);
  return presentHr;
}

// 72 Hz: the refresh of a Quest 3 and a Pico 4 Ultra. The pump is the frame
// clock at a menu (the game presents nothing there), so it should match the
// panel rather than drift on Sleep(14). Deadlines, not a fixed sleep: under
// Box64 a Sleep overshoots, and a late frame must not compound.
// 1000/72 = 13.9 ms, which no integer Sleep can hit. Nine periods of 14 ms
// and one of 13 average 13.9 exactly, so the pump is 72 Hz rather than 77.
DWORD PumpPeriod() {
  static int phase = 0;
  return ((phase++ % 10) == 9) ? 13 : 14;
}

DWORD WINAPI IdlePresentThread(LPVOID) {
  wxr::Log("idle: pump thread entered (tid=%lu)", GetCurrentThreadId());
  timeBeginPeriod(1);  // 1 ms timer resolution, or Sleep(1) is a lie
  wxr::Log("idle: pump timer resolution set");
  // ~70 Hz. The point is not frame rate; it is that the table follows the head
  // while the game is doing nothing at all.
  //
  // NOT during startup. Measured: presenting while the game switches from the
  // 800x600 device to the 640x480 movie loses the device (D3DERR_DEVICELOST)
  // and, with the canvas override in place, the game never came back. The pump
  // exists for MENUS, which are past the movies, so it waits 10 s after the
  // first real frame - long after the intro skip has run.
  DWORD next = GetTickCount();
  for (;;) {
    // Wait for the next deadline without spinning a core.
    DWORD now = GetTickCount();
    while ((LONG)(now - next) < 0) {
      Sleep(1);
      now = GetTickCount();
    }
    next += PumpPeriod();
    if ((LONG)(GetTickCount() - next) > 100) next = GetTickCount();  // resync

    if ((!g_freerun && g_canvasW <= 0) || !g_dev || g_passive || g_nodraw)
      continue;
    if (!g_firstGamePresentMs) continue;
    if ((GetTickCount() - g_firstGamePresentMs) < 8000) continue;
    if ((GetTickCount() - g_lastGamePresentMs) < 120) continue;

    EnsurePresentLock();
    EnterCriticalSection(&g_presentLock);
    IDirect3DDevice9* dev = g_dev;
    if (dev && (GetTickCount() - g_lastGamePresentMs) >= 120) {
      // Deliberately does NOT touch g_lastGamePresentMs: that is what tells us
      // the game is still quiet. Updating it here made the pump present once
      // every 120 ms instead of every frame.
      g_censusMute = true;  // pump presents are OUR draws, never the game's
      const HRESULT hr = PresentFrame(dev, NULL, NULL, NULL, NULL, false);
      g_censusMute = false;
      if (FAILED(hr)) {
        // A lost device must not be hammered from a second thread. Back off and
        // try again after the next game present, which proves the device came
        // back; only a device that NEVER recovers turns the pump off. Stopping
        // on the first failure was wrong: the device is routinely reset during
        // the startup movies (measured on age2_x1), and the pump then stayed
        // dead for the whole session - a frozen table again.
        ++g_pumpFailures;
        if (g_pumpFailures <= 3 || (g_pumpFailures % 100) == 0) {
          wxr::Log("idle: Present failed hr=0x%08lx (try %d) - backing off",
                   (unsigned long)hr, g_pumpFailures);
        }
        if (g_pumpFailures > 200) {
          wxr::Log("idle: pump stopping after %d failures", g_pumpFailures);
          g_freerun = false;
        }
        g_lastGamePresentMs = GetTickCount() - 140;  // ~150 ms quiet-state back-off
        LeaveCriticalSection(&g_presentLock);
        continue;
      }
      g_pumpFailures = 0;
      const long n = InterlockedIncrement(&g_idlePresents);
      if (n == 1)
        wxr::Log("idle: first present while the game was idle");
      else if ((n % 60) == 0)
        wxr::LogV("idle: %ld presents while the game was idle", n);
    }
    LeaveCriticalSection(&g_presentLock);
  }
  // Unreachable: the loop is the thread's whole life.
}

// Start the idle pump thread exactly once, from the Direct3DCreate9 export
// (outside the loader lock) - NOT from DllMain. Creating a thread during
// DLL_PROCESS_ATTACH whose first act is timeBeginPeriod (winmm load) is
// the same loader-lock race that killed age2_x1 on device at ~2 s
// (2026-12-08: passive boots, every active config dies pre-device; the
// pump thread is the remaining active-only thread created in attach).
// The pump sleeps until a device exists anyway, so starting it at first
// Direct3DCreate9 costs nothing.
void StartPumpOnce() {
  static volatile LONG started = 0;
  if (InterlockedCompareExchange(&started, 1, 0) != 0) return;
  if (!g_freerun && g_canvasW <= 0) return;
  if (g_passive || g_nodraw) {
    if (g_freerun)
      wxr::Log("idle pump requested but off in this mode (passive/nodraw)");
    return;
  }
  HANDLE pump = CreateThread(NULL, 0, IdlePresentThread, NULL, 0, NULL);
  if (pump) CloseHandle(pump);
  wxr::Log("idle pump ON (%s) - presenting when the game goes quiet "
           "(thread deferred out of DllMain)",
           g_freerun ? "aoe2wxr_freerun.txt" : "canvas implies the pump");
}

// Start the XR client and the idle pump only once the game has reached its
// first real Present. Starting either while the game is still inside
// Direct3DCreate9/CreateDevice is what still killed age2_x1 on device
// (2026-12-18: active builds died at the real Direct3DCreate9 call even with
// XrInitAsync, while passive - which starts neither - booted). The marker
// switches exist only for the self-test's single-variable bisect.
void StartRuntimeOnce() {
  static volatile LONG started = 0;
  if (InterlockedCompareExchange(&started, 1, 0) != 0) return;
  if (g_passive) return;
  if (g_noxr) {
    wxr::Log("runtime: XR client skipped (aoe2wxr_noxr.txt)");
  } else {
    wxr::Log("runtime: XrInitAsync ->");
    wxr::XrInitAsync();
    wxr::Log("runtime: XrInitAsync returned");
  }
  if (g_nopump) {
    wxr::Log("runtime: idle pump skipped (aoe2wxr_nopump.txt)");
  } else {
    wxr::Log("runtime: StartPumpOnce ->");
    StartPumpOnce();
    wxr::Log("runtime: StartPumpOnce returned");
  }
  wxr::Log("runtime: start at first present (xr=%d pump=%d)",
           g_noxr ? 0 : 1, g_nopump ? 0 : 1);
}

void CensusFlush();  // defined below, with the census hooks

HRESULT STDMETHODCALLTYPE Hooked_Present(IDirect3DDevice9* self,
                                         const RECT* src, const RECT* dst,
                                         HWND wnd, const RGNDATA* dirty) {
  EnsurePresentLock();
  EnterCriticalSection(&g_presentLock);

  // Remember the device so the idle pump can present while the game is idle.
  if (self && self != g_dev) {
    if (g_dev) g_dev->Release();
    g_dev = self;
    g_dev->AddRef();
  }
  g_lastGamePresentMs = GetTickCount();
  if (!g_firstGamePresentMs) g_firstGamePresentMs = g_lastGamePresentMs;
  g_pumpFailures = 0;  // a game present proves the device is alive again

  const long n = InterlockedIncrement(&g_presents);
  if (n == 1) {
    wxr::Log("Present: first frame - we are in the device");
    // Deferred startup: safe now that the game owns a live device and has
    // completed its own Direct3DCreate9/CreateDevice (see StartRuntimeOnce).
    StartRuntimeOnce();
    wxr::Log("Present: first frame continuing after runtime start");
  }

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

  // Skip the startup movies. Cheap, and a no-op once it has fired.
  wxr::IntroSkipTick();

  // Census muted inside PresentFrame (our composite draws there); the game
  // submitted this frame before calling Present, so unmute, flush windows.
  g_censusMute = true;
  const HRESULT hr = PresentFrame(self, src, dst, wnd, dirty, true);
  g_censusMute = false;
  if (g_census) {
    static long censusFrames = 0;
    if (++censusFrames >= 60) {
      censusFrames = 0;
      CensusFlush();
    }
  }
  LeaveCriticalSection(&g_presentLock);
  return hr;
}

// ------------------------------------------------------------------- census
//
// Spike S2 at THIS layer: what does the game/cnc-ddraw actually submit to
// D3D9 per frame - per-sprite draws (hundreds of small draws, many texture
// binds, sprite-sized surface updates) or one whole-frame blit? Installed
// ONLY when aoe2wxr_census.txt is present at startup (ReadFlags), so normal
// play never carries these patches. Counts aggregate over 60 game presents
// and flush as one CENSUS line (tools/census_report.ps1 reads them).
// Our own composite (table quad, capture StretchRect) is muted out: the
// census answers what the GAME submits, not what we redraw.
//
// Honest scope: this is the cnc-ddraw->D3D9 boundary, not raw DirectDraw.
// A whole-frame result here kills Route C at the presentation layer; the
// original DD-level census (inside cnc-ddraw's surfaces) would need the
// fallback DD wrapper and is only worth building if this says otherwise.

inline bool CensusOn() { return g_census && !g_censusMute; }

void CensusFlush() {
  static long windowNo = 0;
  ++windowNo;
  CensusCounts c;
  c.draws = InterlockedExchange(&g_censusCounts.draws, 0);
  c.drawsIdx = InterlockedExchange(&g_censusCounts.drawsIdx, 0);
  c.drawsUP = InterlockedExchange(&g_censusCounts.drawsUP, 0);
  c.drawsIdxUP = InterlockedExchange(&g_censusCounts.drawsIdxUP, 0);
  c.prims = InterlockedExchange(&g_censusCounts.prims, 0);
  c.updSurf = InterlockedExchange(&g_censusCounts.updSurf, 0);
  c.updWhole = InterlockedExchange(&g_censusCounts.updWhole, 0);
  c.updSpriteRect = InterlockedExchange(&g_censusCounts.updSpriteRect, 0);
  c.updMedRect = InterlockedExchange(&g_censusCounts.updMedRect, 0);
  c.updLargeRect = InterlockedExchange(&g_censusCounts.updLargeRect, 0);
  c.updTex = InterlockedExchange(&g_censusCounts.updTex, 0);
  c.stretch = InterlockedExchange(&g_censusCounts.stretch, 0);
  c.setTex = InterlockedExchange(&g_censusCounts.setTex, 0);
  c.beginScene = InterlockedExchange(&g_censusCounts.beginScene, 0);
  c.endScene = InterlockedExchange(&g_censusCounts.endScene, 0);
  wxr::Log("CENSUS win=%ld frames=60 draws=%ld drawsIdx=%ld drawsUP=%ld "
           "drawsIdxUP=%ld prims=%ld updSurf=%ld updWhole=%ld updSprite=%ld "
           "updMed=%ld updLarge=%ld updTex=%ld stretch=%ld setTex=%ld "
           "begin=%ld end=%ld",
           windowNo, c.draws, c.drawsIdx, c.drawsUP, c.drawsIdxUP, c.prims,
           c.updSurf, c.updWhole, c.updSpriteRect, c.updMedRect, c.updLargeRect,
           c.updTex, c.stretch, c.setTex, c.beginScene, c.endScene);
}

HRESULT STDMETHODCALLTYPE Hooked_UpdateSurface(IDirect3DDevice9* self,
                                                IDirect3DSurface9* srcSurf,
                                                const RECT* srcRect,
                                                IDirect3DSurface9* dstSurf,
                                                const POINT* dstPoint) {
  if (CensusOn()) {
    InterlockedIncrement(&g_censusCounts.updSurf);
    if (!srcRect) {
      InterlockedIncrement(&g_censusCounts.updWhole);
    } else {
      const long w = srcRect->right - srcRect->left;
      const long h = srcRect->bottom - srcRect->top;
      if (w <= 128 && h <= 128) {
        InterlockedIncrement(&g_censusCounts.updSpriteRect);
      } else if (w >= 640 || h >= 480) {
        InterlockedIncrement(&g_censusCounts.updLargeRect);
      } else {
        InterlockedIncrement(&g_censusCounts.updMedRect);
      }
    }
  }
  if (!g_realUpdateSurface) return D3DERR_INVALIDCALL;
  return g_realUpdateSurface(self, srcSurf, srcRect, dstSurf, dstPoint);
}

HRESULT STDMETHODCALLTYPE Hooked_UpdateTexture(IDirect3DDevice9* self,
                                                IDirect3DBaseTexture9* srcTex,
                                                IDirect3DBaseTexture9* dstTex) {
  if (CensusOn()) InterlockedIncrement(&g_censusCounts.updTex);
  if (!g_realUpdateTexture) return D3DERR_INVALIDCALL;
  return g_realUpdateTexture(self, srcTex, dstTex);
}

HRESULT STDMETHODCALLTYPE Hooked_BeginScene(IDirect3DDevice9* self) {
  if (CensusOn()) InterlockedIncrement(&g_censusCounts.beginScene);
  if (!g_realBeginScene) return D3DERR_INVALIDCALL;
  return g_realBeginScene(self);
}

HRESULT STDMETHODCALLTYPE Hooked_EndScene(IDirect3DDevice9* self) {
  if (CensusOn()) InterlockedIncrement(&g_censusCounts.endScene);
  if (!g_realEndScene) return D3DERR_INVALIDCALL;
  return g_realEndScene(self);
}

HRESULT STDMETHODCALLTYPE Hooked_SetTexture(IDirect3DDevice9* self, DWORD stage,
                                             IDirect3DBaseTexture9* tex) {
  if (CensusOn()) InterlockedIncrement(&g_censusCounts.setTex);
  if (!g_realSetTexture) return D3DERR_INVALIDCALL;
  return g_realSetTexture(self, stage, tex);
}

HRESULT STDMETHODCALLTYPE Hooked_DrawPrimitive(IDirect3DDevice9* self,
                                               D3DPRIMITIVETYPE type,
                                               UINT start, UINT count) {
  if (CensusOn()) {
    InterlockedIncrement(&g_censusCounts.draws);
    InterlockedExchangeAdd(&g_censusCounts.prims, (long)count);
  }
  if (!g_realDrawPrimitive) return D3DERR_INVALIDCALL;
  return g_realDrawPrimitive(self, type, start, count);
}

HRESULT STDMETHODCALLTYPE Hooked_DrawIndexedPrimitive(IDirect3DDevice9* self,
                                                      D3DPRIMITIVETYPE type,
                                                      INT base, UINT minV,
                                                      UINT numV, UINT startIdx,
                                                      UINT primCount) {
  if (CensusOn()) {
    InterlockedIncrement(&g_censusCounts.drawsIdx);
    InterlockedExchangeAdd(&g_censusCounts.prims, (long)primCount);
  }
  if (!g_realDrawIndexedPrimitive) return D3DERR_INVALIDCALL;
  return g_realDrawIndexedPrimitive(self, type, base, minV, numV, startIdx,
                                     primCount);
}

HRESULT STDMETHODCALLTYPE Hooked_DrawPrimitiveUP(IDirect3DDevice9* self,
                                                 D3DPRIMITIVETYPE type,
                                                 UINT primCount,
                                                 const void* data, UINT stride) {
  if (CensusOn()) {
    InterlockedIncrement(&g_censusCounts.drawsUP);
    InterlockedExchangeAdd(&g_censusCounts.prims, (long)primCount);
  }
  if (!g_realDrawPrimitiveUP) return D3DERR_INVALIDCALL;
  return g_realDrawPrimitiveUP(self, type, primCount, data, stride);
}

HRESULT STDMETHODCALLTYPE Hooked_DrawIndexedPrimitiveUP(
    IDirect3DDevice9* self, D3DPRIMITIVETYPE type, UINT minV, UINT numV,
    UINT primCount, const void* indices, D3DFORMAT indexFmt, const void* verts,
    UINT stride) {
  if (CensusOn()) {
    InterlockedIncrement(&g_censusCounts.drawsIdxUP);
    InterlockedExchangeAdd(&g_censusCounts.prims, (long)primCount);
  }
  if (!g_realDrawIndexedPrimitiveUP) return D3DERR_INVALIDCALL;
  return g_realDrawIndexedPrimitiveUP(self, type, minV, numV, primCount,
                                       indices, indexFmt, verts, stride);
}

HRESULT STDMETHODCALLTYPE Hooked_StretchRect(IDirect3DDevice9* self,
                                                   IDirect3DSurface9* srcSurf,
                                                   const RECT* srcRect,
                                                   IDirect3DSurface9* dstSurf,
                                                   const RECT* dstRect,
                                                   D3DTEXTUREFILTERTYPE filter) {
  if (!g_realStretch) return D3DERR_INVALIDCALL;

  if (CensusOn() && !g_inOurStretch)
    InterlockedIncrement(&g_censusCounts.stretch);

  // Our own capture goes through this same pointer; ignore it.
  if (!g_inOurStretch && srcRect && dstRect) {
    const long sw = srcRect->right - srcRect->left;
    const long sh = srcRect->bottom - srcRect->top;
    const long dw = dstRect->right - dstRect->left;
    const long dh = dstRect->bottom - dstRect->top;
    if ((sw != dw || sh != dh) && InterlockedCompareExchange(&g_wrapperScales, 1, -1) == -1) {
      wxr::Log("wrapper: scales the game %ldx%ld -> %ldx%ld (dst at %ld,%ld) - "
               "capture will take the whole canvas",
               sw, sh, dw, dh, dstRect->left, dstRect->top);
    }
    if (g_stretchLogged < 6 && (sw != dw || sh != dh)) {
      ++g_stretchLogged;
      wxr::LogV("wrapper: StretchRect src=%ld,%ld-%ld,%ld dst=%ld,%ld-%ld,%ld",
                srcRect->left, srcRect->top, srcRect->right, srcRect->bottom,
                dstRect->left, dstRect->top, dstRect->right, dstRect->bottom);
    }
  }

  return g_realStretch(self, srcSurf, srcRect, dstSurf, dstRect, filter);
}

HRESULT STDMETHODCALLTYPE Hooked_Reset(IDirect3DDevice9* self,
                                       D3DPRESENT_PARAMETERS* pp) {
  EnsurePresentLock();
  EnterCriticalSection(&g_presentLock);  // never reset while the pump presents
  ApplyCanvasSize(pp, "Reset");
  if (pp) {
    wxr::Log("Reset: %ux%u fmt=%d windowed=%d",
             pp->BackBufferWidth, pp->BackBufferHeight,
             (int)pp->BackBufferFormat, pp->Windowed ? 1 : 0);
  }
  if (!g_realReset) {
    LeaveCriticalSection(&g_presentLock);
    return D3DERR_INVALIDCALL;
  }

  OnDeviceLost();
  const HRESULT hr = g_realReset(self, pp);
  if (FAILED(hr)) {
    // A failed reset leaves the device lost; the game normally reacts by
    // recreating it. Say so, because the next log line would otherwise be an
    // unexplained silence.
    wxr::Log("Reset FAILED hr=0x%08lx - device lost", (unsigned long)hr);
    LeaveCriticalSection(&g_presentLock);
    return hr;
  }
  // A mode change (movie 640x480 -> menu 800x600) is a Reset, and the game
  // may have resized its window to the new mode. Put the canvas back, and tell
  // the composite what the GAME's frame now measures.
  ResizeGameWindow(wxr::CursorHookGameWindow());
  wxr::CompositeSetSource((UINT)g_srcW, (UINT)g_srcH);
  OnDeviceReset(self, "after reset");
  LeaveCriticalSection(&g_presentLock);
  return hr;
}

HRESULT STDMETHODCALLTYPE Hooked_CreateDevice(IDirect3D9* self, UINT adapter,
                                              D3DDEVTYPE type, HWND focus,
                                              DWORD flags,
                                              D3DPRESENT_PARAMETERS* pp,
                                              IDirect3DDevice9** out) {
  ApplyCanvasSize(pp, "CreateDevice");
  if (pp) {
    wxr::Log("CreateDevice: %ux%u fmt=%d windowed=%d hwnd=%p devtype=%d tid=%lu",
             pp->BackBufferWidth, pp->BackBufferHeight,
             (int)pp->BackBufferFormat, pp->Windowed ? 1 : 0,
             (void*)pp->hDeviceWindow, (int)type, GetCurrentThreadId());
  }

  HRESULT hr = g_realCreateDevice
                   ? g_realCreateDevice(self, adapter, type, focus, flags, pp,
                                        out)
                   : D3DERR_INVALIDCALL;
  wxr::Log("CreateDevice: real returned hr=0x%08lx out=%p (tid=%lu)",
           (unsigned long)hr, out ? (void*)*out : NULL, GetCurrentThreadId());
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
  wxr::Log("device hooks: patching vtable (tid=%lu)", GetCurrentThreadId());
  void** vtbl = *(void***)*out;
  if (vtbl[kIDirect3DDevice9_Present] != (void*)&Hooked_Present) {
    const bool p = PatchSlot(*out, kIDirect3DDevice9_Present,
                             (void*)&Hooked_Present, (void**)&g_realPresent);
    const bool r = PatchSlot(*out, kIDirect3DDevice9_Reset,
                             (void*)&Hooked_Reset, (void**)&g_realReset);
    const bool s = PatchSlot(*out, kIDirect3DDevice9_StretchRect,
                             (void*)&Hooked_StretchRect,
                             (void**)&g_realStretch);
    wxr::Log("device hooks: Present=%d Reset=%d StretchRect=%d  probe=%d",
             p ? 1 : 0, r ? 1 : 0, s ? 1 : 0, g_probe ? 1 : 0);
    if (!p) wxr::Log("FATAL: could not hook Present - nothing will be drawn");

    // Census hooks (marker-gated at startup; absent marker = no patches at
    // all, so a normal run's vtable is exactly what it was before S2).
    if (g_census) {
      const bool u1 = PatchSlot(*out, kIDirect3DDevice9_UpdateSurface,
                                (void*)&Hooked_UpdateSurface,
                                (void**)&g_realUpdateSurface);
      const bool u2 = PatchSlot(*out, kIDirect3DDevice9_UpdateTexture,
                                (void*)&Hooked_UpdateTexture,
                                (void**)&g_realUpdateTexture);
      const bool b1 = PatchSlot(*out, kIDirect3DDevice9_BeginScene,
                                (void*)&Hooked_BeginScene,
                                (void**)&g_realBeginScene);
      const bool b2 = PatchSlot(*out, kIDirect3DDevice9_EndScene,
                                (void*)&Hooked_EndScene,
                                (void**)&g_realEndScene);
      const bool t1 = PatchSlot(*out, kIDirect3DDevice9_SetTexture,
                                (void*)&Hooked_SetTexture,
                                (void**)&g_realSetTexture);
      const bool d1 = PatchSlot(*out, kIDirect3DDevice9_DrawPrimitive,
                                (void*)&Hooked_DrawPrimitive,
                                (void**)&g_realDrawPrimitive);
      const bool d2 = PatchSlot(*out, kIDirect3DDevice9_DrawIndexedPrimitive,
                                (void*)&Hooked_DrawIndexedPrimitive,
                                (void**)&g_realDrawIndexedPrimitive);
      const bool d3 = PatchSlot(*out, kIDirect3DDevice9_DrawPrimitiveUP,
                                (void*)&Hooked_DrawPrimitiveUP,
                                (void**)&g_realDrawPrimitiveUP);
      const bool d4 = PatchSlot(*out, kIDirect3DDevice9_DrawIndexedPrimitiveUP,
                                (void*)&Hooked_DrawIndexedPrimitiveUP,
                                (void**)&g_realDrawIndexedPrimitiveUP);
      wxr::Log("census: hooks UpdateSurface=%d UpdateTexture=%d Begin=%d "
               "End=%d SetTexture=%d DrawPrim=%d DrawIdx=%d DrawUP=%d "
               "DrawIdxUP=%d",
               u1 ? 1 : 0, u2 ? 1 : 0, b1 ? 1 : 0, b2 ? 1 : 0, t1 ? 1 : 0,
               d1 ? 1 : 0, d2 ? 1 : 0, d3 ? 1 : 0, d4 ? 1 : 0);
    }
  } else {
    wxr::LogV("device hooks: already installed on this vtable");
  }
  LeaveCriticalSection(&PatchLock());

  // The window must be the size of the swap chain, or Present scales the frame
  // down into a smaller client area and the capture shrinks with it.
  ResizeGameWindow(pp ? (pp->hDeviceWindow ? pp->hDeviceWindow : focus)
                      : focus);

  wxr::CompositeSetSource((UINT)g_srcW, (UINT)g_srcH);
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
  // dxwrapper.ini is what DxWrapper actually reads - it was missing from this
  // list, so the renderer check and the effective-settings line below both
  // silently reported nothing.
  const char* inis[] = {"dxwrapper.ini", "ddraw.ini", "cnc-ddraw.ini"};
  char found[MAX_PATH] = {0};
  char renderer[64] = {0};

  for (int i = 0; i < 3; ++i) {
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
  // Dd7to9 ships as BOTH ddraw.dll and dxwrapper.dll. So a local ddraw.dll is
  // either Dd7to9 (fine, and the desktop test install has exactly this) or a
  // second wrapper (cnc-ddraw - harmful). The companion file is what tells them
  // apart, and without this check every desktop log opened with a warning that
  // was simply wrong.
  char dxw[MAX_PATH];
  _snprintf_s(dxw, sizeof(dxw), _TRUNCATE, "%s\\dxwrapper.dll",
              wxr::ModuleDir());
  const bool haveDxwrapper = GetFileAttributesA(dxw) != INVALID_FILE_ATTRIBUTES;

  // Q1, 2026-11-30: whatever the container does, we cannot control it - so at
  // least say exactly what THIS process sees. If the device log shows our ini
  // with the right keys and the device is still exclusive fullscreen, the
  // wrapper is ignoring its own file and the route is dead, which is worth
  // knowing in one line instead of a session.
  if (found[0]) {
    char ini[MAX_PATH];
    _snprintf_s(ini, sizeof(ini), _TRUNCATE, "%s\\%s", wxr::ModuleDir(), found);
    const int ovW = GetPrivateProfileIntA("Dd7to9", "DdrawOverrideWidth", 0, ini);
    const int ovH =
        GetPrivateProfileIntA("Dd7to9", "DdrawOverrideHeight", 0, ini);
    const int cuW = GetPrivateProfileIntA("Dd7to9", "DdrawCustomWidth", 0, ini);
    const int cuH =
        GetPrivateProfileIntA("Dd7to9", "DdrawCustomHeight", 0, ini);
    const int nat =
        GetPrivateProfileIntA("Dd7to9", "DdrawUseNativeResolution", 0, ini);
    const int fs =
        GetPrivateProfileIntA("d3d9", "FullscreenWindowMode", 0, ini);
    const int cdW =
        GetPrivateProfileIntA("d3d9", "CustomDisplayWidth", 0, ini);
    const int cdH =
        GetPrivateProfileIntA("d3d9", "CustomDisplayHeight", 0, ini);
    wxr::Log("ddraw: ini '%s' we read: Override=%dx%d Custom=%dx%d "
             "UseNative=%d | FullscreenWindowMode=%d CustomDisplay=%dx%d",
             found, ovW, ovH, cuW, cuH, nat, fs, cdW, cdH);
  }

  if (haveDdraw && haveDxwrapper) {
    wxr::Log("ddraw: local ddraw.dll is Dd7to9 (dxwrapper.dll beside it) - the "
             "wrapper we expect");
  } else if (haveDdraw) {
    wxr::Log("ddraw: local ddraw.dll PRESENT (%s) - NOT Dd7to9 (no "
             "dxwrapper.dll); remove it so only one wrapper exists",
             renderer[0] ? renderer : "renderer unset");
  } else {
    wxr::Log("ddraw: no local wrapper - expecting the container's Dd7to9");
  }
}

void ReadFlags() {
  char path[MAX_PATH];

  // Spike S2 census: marker present at startup installs the counting hooks
  // in Hooked_CreateDevice. Read here (DllMain time), never mid-session.
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_census.txt",
              wxr::ModuleDir());
  g_census = GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
  if (g_census)
    wxr::Log("census: ON (aoe2wxr_census.txt) - counting D3D9 submissions, "
             "flushing every 60 presents");

  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_noprobe.txt",
              wxr::ModuleDir());
  if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) g_probe = false;

  // Diagnostic single-variable switches for the age2_x1 startup bisect:
  // noxr leaves only the idle pump, nopump leaves only the XrApi client.
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_noxr.txt",
              wxr::ModuleDir());
  g_noxr = GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_nopump.txt",
              wxr::ModuleDir());
  g_nopump = GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;

  // Idle pump: keep presenting when the game stops (the menu case). Opt-in
  // until it has been proven on a headset. The thread is started from DllMain
  // once the mode is known - passive and nodraw must never run it.
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_freerun.txt",
              wxr::ModuleDir());
  g_freerun = GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;

  // Canvas: "1400x1400" in aoe2wxr_canvas.txt. The device is that size; the
  // game stays at its own mode and its frame is captured from the top-left.
  // OFF unless a marker asks for it.
  //
  // Measured 2026-11-30 with a decisive test: a whole-canvas clear shows up on
  // screen as an exact 800x600 rectangle. Dd7to9 owns the window's presentation
  // and crops anything drawn beyond the game's own mode, so a bigger backbuffer
  // cannot reach the display through the game's swap chain. See CORRECTIONS C17.
  // The setting stays because the mechanism is right; the OUTPUT does not exist
  // until we present through a swap chain of our own.
  g_canvasW = 0;
  g_canvasH = 0;
  const char* source = "off (no aoe2wxr_canvas.txt)";

  // Optional override: "WxH", or "off" to hand the device back to the game.
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_canvas.txt",
              wxr::ModuleDir());
  HANDLE hc = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                          OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (hc != INVALID_HANDLE_VALUE) {
    char buf[64] = {0};
    DWORD got = 0;
    ReadFile(hc, buf, sizeof(buf) - 1, &got, NULL);
    CloseHandle(hc);
    int w = 0, h = 0;
    if (_strnicmp(buf, "off", 3) == 0) {
      g_canvasW = g_canvasH = 0;
      source = "off (aoe2wxr_canvas.txt)";
    } else if (_strnicmp(buf, "display", 7) == 0) {
      g_canvasW = GetSystemMetrics(SM_CXSCREEN);
      g_canvasH = GetSystemMetrics(SM_CYSCREEN);
      source = "display (aoe2wxr_canvas.txt)";
    } else if (sscanf_s(buf, "%dx%d", &w, &h) == 2 && w >= 320 && h >= 240 &&
               w <= 4096 && h <= 4096) {
      g_canvasW = w;
      g_canvasH = h;
      source = "aoe2wxr_canvas.txt";
    } else {
      wxr::Log("canvas: aoe2wxr_canvas.txt is not WxH or off - ignored (\"%s\")",
               buf);
    }
  }

  if (g_canvasW > 0 && g_canvasH > 0) {
    wxr::Log("canvas: %dx%d (%s) - the game keeps its own mode and its frame is "
             "captured from the top-left",
             g_canvasW, g_canvasH, source);
  } else {
    wxr::Log("canvas: off - the device is the game's own size");
  }
}

// Debug marker aoe2wxr_keytest.txt: pulse H every 3 s, ten times, and log each.
//
// This exists to answer one question with evidence: does the game READ the key
// array we write? At verbose the hook prints `keyboard-state: held 48` when the
// game polls while our pulse is live, and that is the channel every hotkey will
// use. It is also safe: H is "go to Town Center", the same key the right stick
// click sends, and it does nothing at a menu.
DWORD WINAPI KeyTestThread(LPVOID) {
  for (int i = 0; i < 10; ++i) {
    Sleep(3000);
    wxr::KeyPulse('H', 12);
    wxr::KeyTap('H');
  }
  wxr::Log("keytest: done (10 pulses and 10 posted keys, H)");
  return 0;
}

}  // namespace

// C entry points for the composite TU. Defined OUTSIDE the anonymous namespace
// so they have external linkage.
extern "C" void AeSetOurStretch(int on) { g_inOurStretch = (on != 0); }

// Menus stop presenting; a match presents continuously. The pointer uses this
// to choose between a posted message (menus answer those) and InputAPI (proven
// in a match).


extern "C" int AeGameIdle() {
  if (!g_lastGamePresentMs) return 1;
  return (GetTickCount() - g_lastGamePresentMs) > 150;
}

extern "C" int AeWrapperScales() {
  return InterlockedCompareExchange(&g_wrapperScales, -1, -1);
}

// ---------------------------------------------------------------- exports

extern "C" IDirect3D9* WINAPI Direct3DCreate9(UINT sdk) {
  // The XR client and the idle pump are NOT started here. Both are deferred to
  // StartRuntimeOnce() at the first Present: age2_x1 on device dies inside the
  // real Direct3DCreate9 when either of our threads is alive at this point
  // (2026-12-18 bisect: every active mode died, passive booted; XrInitAsync
  // alone did not fix it). By the first Present the game owns a live device.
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
      g_mainBase = (void*)GetModuleHandleA(NULL);
      wxr::LogInit(self);
      SetUnhandledExceptionFilter(CrashExceptionFilter);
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
        wxr::MsgHookInstall();
      }

      // Both of these are independent of the input hooks, and both are needed
      // for the game to reach a menu at all: the licence dialog (before any
      // device exists) and the startup movies (no completed frames while they
      // play). Gating them behind the hook branch is what made "MOD OFF" runs
      // stall at "waiting for Direct3DCreate9".
      wxr::IntroSkipInit(g_passive);

      // The idle pump thread is NOT created here any more: creating threads
      // (whose first act loads winmm via timeBeginPeriod) during
      // DLL_PROCESS_ATTACH is the loader-lock race that killed age2_x1 on
      // device at ~2 s (2026-12-08). StartPumpOnce() runs from the
      // Direct3DCreate9 export instead - outside the lock, still early
      // enough (the pump waits for a device + 8 s gate regardless).

      // Canvas probe: does the VR renderer show OUR window? One marker, one
      // magenta window, one glance in the headset. See probe_window.cpp.
      if (!g_passive) {
        char pb[MAX_PATH];
        _snprintf_s(pb, sizeof(pb), _TRUNCATE, "%s\\aoe2wxr_probe.txt",
                    wxr::ModuleDir());
        if (GetFileAttributesA(pb) != INVALID_FILE_ATTRIBUTES) {
          wxr::Log("probe: aoe2wxr_probe.txt found - creating our own window");
          wxr::ProbeWindowStart();
        }
      }

      // Click script: menu navigation from a coordinate list (desktop only).
      {
        char cs[MAX_PATH];
        _snprintf_s(cs, sizeof(cs), _TRUNCATE, "%s\\aoe2wxr_clicks.txt",
                    wxr::ModuleDir());
        if (GetFileAttributesA(cs) != INVALID_FILE_ATTRIBUTES) {
          wxr::Log("clicks: aoe2wxr_clicks.txt found - replaying after start-up");
          wxr::ClickScriptStart();
        }
      }

      // Keyboard delivery probe: a marker file, ten pulses of H, logged.
      {
        char kt[MAX_PATH];
        _snprintf_s(kt, sizeof(kt), _TRUNCATE, "%s\\aoe2wxr_keytest.txt",
                    wxr::ModuleDir());
        if (GetFileAttributesA(kt) != INVALID_FILE_ATTRIBUTES) {
          wxr::Log("keytest: marker found - pulsing H every 3 s (ten times)");
          HANDLE t = CreateThread(NULL, 0, KeyTestThread, NULL, 0, NULL);
          if (t) CloseHandle(t);
        }
      }
      wxr::Log("waiting for Direct3DCreate9");
      break;
    case DLL_PROCESS_DETACH:
      // Not guaranteed to run. Observed absent on Quest 3, where the
      // container appears to be killed outright. Never defer anything that
      // matters to here - treat it as a courtesy, not a shutdown path.
      wxr::ReleaseAllHeldKeys("shutdown");
      wxr::XrShutdown();
      wxr::IntroSkipShutdown();
      wxr::Log("Present frames total: %ld", g_presents);
      wxr::LogShutdown();
      break;
  }
  return TRUE;
}
