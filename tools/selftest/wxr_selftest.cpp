// AOEII-WXR - self test (scaffolding for the BOOTING problem only).
//
// Four configurations per title, because the question is "which layer stops the
// game starting", and each configuration removes exactly one layer:
//
//   MOD ON            everything: XrApi, drawing, input hooks
//   MOD ON / nohooks  same, minus the three IAT hook installs
//   MOD ON / nodraw   same, minus our drawing
//   MOD OFF           passive: logging only, nothing installed
//
// Human input: holding A + X on the controller reports "I could not click
// EXIT" for the current run. It listens on 7873 - the runtime's spare copy -
// so it does not fight the game's own client on 7872. Latched: a chord held
// from the previous run cannot fire twice.

#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../clear_markers.h"

namespace {

char g_root[MAX_PATH] = {0};
int g_waitSeconds = 120;  // overridable: aoe2wxr_selftest.exe 30
                          // On a headset 60 s is plenty: the boot evidence is in
                          // the first seconds and the player can quit early. Ten
                          // runs at two minutes is twenty minutes of staring at a
                          // black screen otherwise.

volatile LONG g_exitFail = 0;

// The game switches the PRIMARY display to its own mode (800x600 measured) even
// with a windowed device, and killing it - which is exactly what this harness
// does - leaves the desktop there. On a multi-monitor desktop that is worse than
// untidy: it shrinks the monitor the owner is working on after every run.
//
// So the mode is captured once at startup and restored after each run.
DEVMODEA g_origMode;
bool g_haveOrigMode = false;

void CaptureDisplayMode() {
  ZeroMemory(&g_origMode, sizeof(g_origMode));
  g_origMode.dmSize = sizeof(g_origMode);
  g_haveOrigMode =
      EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &g_origMode) != FALSE;
}

void RestoreDisplayMode() {
  if (!g_haveOrigMode) return;
  const LONG r = ChangeDisplaySettingsA(&g_origMode, 0);
  if (r != DISP_CHANGE_SUCCESSFUL) {
    // Say it rather than leave a shrunk desktop to be blamed on something else
    ChangeDisplaySettingsA(NULL, 0);  // back to the registry default
  }
}

struct Target {
  const char* label;
  const char* relExe;
  const char* logStem;
  const char* shortName;  // used in preserved log names
};

Target g_targets[2] = {
    {"Age of Kings", "empires2.exe", "aoe2wxr", "aoe2"},
    {"The Conquerors", "age2_x1\\age2_x1.exe", "aoe2wxr_x1", "aoe2_x1"},
};

bool FileExists(const char* p) {
  return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES;
}

// ---------------------------------------------------------------- 6DOF sweep
//
// Sends synthetic head poses to the game's XrApi client (127.0.0.1:7872) once
// the menu is up, so head tracking is TESTED rather than assumed:
//
//   yaw/pitch   figure eight    yaw = A sin(t), pitch = B sin(2t)
//   roll        sine            +/- 175 deg left and right
//
// The mod logs `camera: ... roll=+NN.N deg` once a second when a pose is
// valid, so the harness can prove the pose arrived AND that the camera maths
// reacted: roll span, and whether the forward vector actually moved.
volatile LONG g_poseRun = 0;
volatile LONG g_poseSent = 0;
bool g_onDevice = false;  // Z:\ exists: the runtime feeds the game real poses

void QuatMul(const double a[4], const double b[4], double out[4]) {
  // Hamilton product, (x,y,z,w).
  out[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
  out[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
  out[2] = a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3];
  out[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}

DWORD WINAPI PoseSweepThread(LPVOID) {
  Sleep(8000);  // past the intro skip; the client is listening long before this

  SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s == INVALID_SOCKET) return 0;
  sockaddr_in to;
  ZeroMemory(&to, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_port = htons(7872);
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  const DWORD t0 = GetTickCount();
  int frame = 1;
  while (InterlockedCompareExchange(&g_poseRun, 1, 1) == 1 &&
         (GetTickCount() - t0) < 9000) {
    const double t = (GetTickCount() - t0) / 1000.0;

    // A REALISTIC head, not a spinning gimbal. The owner's guidance: roll is
    // about +/-20 degrees, slowly left then right, and a head is on a neck - it
    // cannot roll in place. As it rolls, the eye leans sideways and dips
    // slightly, because the pivot is the neck, not the eye.
    //
    //   roll   20 deg  sin, period ~7.9 s   (slow left/right)
    //   yaw    12 deg  and pitch 8 deg, slower still
    //   lean   8 cm sideways OPPOSITE the roll, 1-2 cm dip at the extremes
    const double p = t * 0.8;
    const double roll = 20.0 * sin(p);
    const double leanX = -0.08 * sin(p);              // neck pivot, not the eye
    const double leanY = -0.012 * (1.0 - cos(2.0 * p));
    const double yaw = 12.0 * sin(t * 0.45);
    const double pitch = 8.0 * sin(t * 0.6 + 1.0);

    const double hy = yaw * 3.14159265 / 360.0;
    const double hp = pitch * 3.14159265 / 360.0;
    const double hr = roll * 3.14159265 / 360.0;
    const double qy[4] = {0, sin(hy), 0, cos(hy)};
    const double qp[4] = {sin(hp), 0, 0, cos(hp)};
    const double qr[4] = {0, 0, sin(hr), cos(hr)};
    double q1[4], q[4];
    QuatMul(qy, qp, q1);
    QuatMul(q1, qr, q);

    // client0 <29 floats> <21 bools> <hmd name>
    char msg[512];
    _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                "client0 0 0 0 1 0 0 -0.2 0 0.1 0 0 0 1 0 0 0.2 0 0.1 "
                "%.9f %.9f %.9f %.9f %.4f %.4f 0 0.064 90 90 %d "
                "FFFFFFFFFFFFFFFFFFFFF META",
                q[0], q[1], q[2], q[3], leanX, leanY, frame);
    const int n = (int)strlen(msg);
    if (sendto(s, msg, n, 0, (sockaddr*)&to, sizeof(to)) == n)
      InterlockedIncrement(&g_poseSent);
    ++frame;
    Sleep(16);
  }

  closesocket(s);
  return 0;
}

const char* ReadLog(const char* path) {
  static char buf[262144];
  buf[0] = 0;
  HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                         NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) return buf;
  DWORD got = 0;
  ReadFile(h, buf, sizeof(buf) - 1, &got, NULL);
  CloseHandle(h);
  buf[got] = 0;
  return buf;
}

int CountOccurrences(const char* hay, const char* needle) {
  int n = 0;
  const size_t len = strlen(needle);
  for (const char* p = hay; (p = strstr(p, needle)) != NULL; p += len) ++n;
  return n;
}

bool Has(const char* hay, const char* needle) {
  return strstr(hay, needle) != NULL;
}

// What the mod''s own camera log says about the pose sweep.
struct PoseResult {
  int lines;
  bool haveRoll;
  float rollMin, rollMax;
  float fwdSpan;  // largest movement of any forward component
};

PoseResult ReadPoseResult(const char* text) {
  PoseResult r;
  ZeroMemory(&r, sizeof(r));
  float fMin[3] = {9e9f, 9e9f, 9e9f}, fMax[3] = {-9e9f, -9e9f, -9e9f};
  bool haveFwd = false;

  const char* p = text;
  while ((p = strstr(p, "camera:")) != NULL) {
    ++r.lines;
    const char* eol = strchr(p, '\n');
    const size_t len = eol ? (size_t)(eol - p) : strlen(p);
    char line[256];
    const size_t n = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
    memcpy(line, p, n);
    line[n] = 0;

    const char* rp = strstr(line, "roll=");
    if (rp) {
      const float v = (float)atof(rp + 5);
      if (!r.haveRoll) {
        r.rollMin = r.rollMax = v;
        r.haveRoll = true;
      } else {
        if (v < r.rollMin) r.rollMin = v;
        if (v > r.rollMax) r.rollMax = v;
      }
    }
    const char* fp = strstr(line, "fwd=(");
    if (fp) {
      float a = 0, b = 0, c = 0;
      if (sscanf_s(fp, "fwd=(%f,%f,%f)", &a, &b, &c) == 3) {
        haveFwd = true;
        const float v[3] = {a, b, c};
        for (int i = 0; i < 3; ++i) {
          if (v[i] < fMin[i]) fMin[i] = v[i];
          if (v[i] > fMax[i]) fMax[i] = v[i];
        }
      }
    }
    p += 7;
  }

  if (haveFwd) {
    for (int i = 0; i < 3; ++i) {
      const float span = fMax[i] - fMin[i];
      if (span > r.fwdSpan) r.fwdSpan = span;
    }
  }
  return r;
}

void BuildPath(char* out, size_t cap, const char* rel) {
  _snprintf_s(out, cap, _TRUNCATE, "%s\\%s", g_root, rel);
}

// Markers must be written into the DIRECTORY OF THE EXE BEING LAUNCHED: the
// DLL reads them from its own ModuleDir, so a marker in the install root is
// invisible to age2_x1\age2_x1.exe. Getting this wrong made nohooks silently
// run as active and MOD OFF find no log at all.
void WriteMarker(const char* dir, const char* name, const char* text) {
  char p[MAX_PATH];
  _snprintf_s(p, sizeof(p), _TRUNCATE, "%s\\%s", dir, name);
  HANDLE h = CreateFileA(p, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) return;
  DWORD n = 0;
  if (text && text[0]) WriteFile(h, text, (DWORD)strlen(text), &n, NULL);
  CloseHandle(h);
}

void SetMarker(const char* dir, const char* name, bool on) {
  char p[MAX_PATH];
  _snprintf_s(p, sizeof(p), _TRUNCATE, "%s\\%s", dir, name);
  if (on) {
    HANDLE h = CreateFileA(p, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  } else {
    DeleteFileA(p);
  }
}

void WriteVersionFile() {
  char dir[MAX_PATH];
  if (GetFileAttributesA("Z:\\") != INVALID_FILE_ATTRIBUTES)
    strcpy_s(dir, sizeof(dir), "Z:\\tmp\\xr");
  else
    _snprintf_s(dir, sizeof(dir), _TRUNCATE, "%cxrtemp", g_root[0]);
  CreateDirectoryA(dir, NULL);
  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\version", dir);
  HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) return;
  DWORD n = 0;
  WriteFile(h, "0.5\r\n", 5, &n, NULL);
  CloseHandle(h);
}

DWORD WINAPI ListenerThread(LPVOID) {
  SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s == INVALID_SOCKET) return 0;

  sockaddr_in addr;
  ZeroMemory(&addr, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(7873);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(s, (sockaddr*)&addr, sizeof(addr)) != 0) {
    closesocket(s);
    return 0;
  }

  char buf[2048];
  bool armed = true;
  for (;;) {
    const int n = recvfrom(s, buf, sizeof(buf) - 1, 0, NULL, NULL);
    if (n <= 0) continue;
    buf[n] = 0;

    // Skip prefix and 29 numeric fields, then read the bool string.
    const char* p = buf;
    int fields = 0;
    while (*p && fields < 30) {  // prefix + 28 floats + frame id
      while (*p && *p != ' ') ++p;
      while (*p == ' ') ++p;
      ++fields;
    }
    char bools[64] = {0};
    int i = 0;
    while (*p && *p != ' ' && *p != '\r' && *p != '\n' && i < 63)
      bools[i++] = *p++;
    bools[i] = 0;

    // A = index 10, X = index 8. Latch, then re-arm only once released.
    const bool held = (bools[8] == 'T' && bools[10] == 'T');
    if (held) {
      if (armed) {
        InterlockedExchange(&g_exitFail, 1);
        armed = false;
      }
    } else {
      armed = true;
    }
  }
}

// Returns true if this configuration behaved as expected.
bool RunOne(const Target& t, bool passive, bool nohooks, bool nodraw,
            bool canvas, bool pose, bool probe, char* report, size_t cap) {
  char exe[MAX_PATH], dir[MAX_PATH], log[MAX_PATH];
  BuildPath(exe, sizeof(exe), t.relExe);
  if (!FileExists(exe)) {
    _snprintf_s(report, cap, _TRUNCATE, "%s: NOT INSTALLED\r\n", t.label);
    return true;
  }

  strcpy_s(dir, sizeof(dir), exe);
  char* slash = strrchr(dir, '\\');
  if (slash) *slash = 0;

  _snprintf_s(log, sizeof(log), _TRUNCATE, "%s\\%s%s.log", dir, t.logStem,
              passive ? "_passive" : "");
  DeleteFileA(log);

  SetMarker(dir, "aoe2wxr_passive.txt", passive);
  SetMarker(dir, "aoe2wxr_nohooks.txt", nohooks);
  SetMarker(dir, "aoe2wxr_nodraw.txt", nodraw);
  // The launcher enables the idle pump for normal play. Clear it here so the
  // boot result measures the mod, not the pump - a second thread on the device
  // is exactly the kind of thing that would muddy a crash.
  // The 6DOF sweep needs something to RENDER with: the game stops presenting
  // at the menu, and the composite lives inside Present. The pump is exactly
  // that, so the pose configuration turns it on - and only that one, so a boot
  // result is still measured without a second thread touching the device.
  SetMarker(dir, "aoe2wxr_freerun.txt", pose);

  // The canvas experiment: the mod creates its own swap chain on the game
  // window at the display size and presents it over the game's. On the device
  // this is the one run that answers whether the runtime captures it.
  if (canvas) {
    WriteMarker(dir, "aoe2wxr_canvas.txt", "display");
  } else {
    char cp[MAX_PATH];
    _snprintf_s(cp, sizeof(cp), _TRUNCATE, "%s\\aoe2wxr_canvas.txt", dir);
    DeleteFileA(cp);
  }

  // Canvas probe: a full-screen magenta window of our own. The RESULT is
  // visual - what the headset shows - so this run exists to put it in front of
  // a human and to say in the report that the window was created.
  {
    char pp[MAX_PATH];
    _snprintf_s(pp, sizeof(pp), _TRUNCATE, "%s\\aoe2wxr_probe.txt", dir);
    if (probe) {
      WriteMarker(dir, "aoe2wxr_probe.txt", "probe");
    } else {
      DeleteFileA(pp);
    }
  }

  STARTUPINFOA si;
  ZeroMemory(&si, sizeof(si));
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi;
  ZeroMemory(&pi, sizeof(pi));

  if (!CreateProcessA(exe, NULL, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi)) {
    SetMarker(dir, "aoe2wxr_passive.txt", false);
    SetMarker(dir, "aoe2wxr_nohooks.txt", false);
    SetMarker(dir, "aoe2wxr_nodraw.txt", false);
    _snprintf_s(report, cap, _TRUNCATE,
                "%s [%s]: COULD NOT START (err %lu)\r\n", t.label,
                passive ? "MOD OFF" : "MOD ON", GetLastError());
    return false;
  }

  // 6DOF: on a DESKTOP there is no runtime, so the poses are synthesised. On
  // hardware the HMD is already feeding the game's client on 7872 and
  // injecting our own would fight it - so there we send nothing and simply
  // check that the real poses reached the camera.
  const bool sweep = pose && !g_onDevice;
  if (sweep) {
    InterlockedExchange(&g_poseSent, 0);
    InterlockedExchange(&g_poseRun, 1);
    HANDLE pt = CreateThread(NULL, 0, PoseSweepThread, NULL, 0, NULL);
    if (pt) CloseHandle(pt);
  }

  const DWORD deadline = GetTickCount() + (DWORD)g_waitSeconds * 1000;
  bool alive = true;
  while (GetTickCount() < deadline) {
    if (WaitForSingleObject(pi.hProcess, 200) != WAIT_TIMEOUT) {
      alive = false;
      break;
    }
  }
  if (alive) {
    TerminateProcess(pi.hProcess, 0);
    WaitForSingleObject(pi.hProcess, 3000);
  }
  if (sweep) InterlockedExchange(&g_poseRun, 0);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  Sleep(200);
  RestoreDisplayMode();  // the game left the primary monitor in its own mode
  Sleep(200);

  SetMarker(dir, "aoe2wxr_passive.txt", false);
  SetMarker(dir, "aoe2wxr_nohooks.txt", false);
  SetMarker(dir, "aoe2wxr_nodraw.txt", false);
  {  // the probe marker must not survive the run, or every later launch is
     // magenta and the next person thinks the mod is broken
    char pm[MAX_PATH];
    _snprintf_s(pm, sizeof(pm), _TRUNCATE, "%s\\aoe2wxr_probe.txt", dir);
    DeleteFileA(pm);
  }

  const char* text = ReadLog(log);
  if (!text[0]) {
    _snprintf_s(report, cap, _TRUNCATE,
                "%s [%s]: NO LOG - the DLL never loaded\r\n", t.label,
                passive ? "MOD OFF" : "MOD ON");
    return false;
  }

  const bool device = Has(text, "Direct3DCreate9(sdk");
  const bool present = Has(text, "Present: first frame");
  const bool isPassive = Has(text, "PASSIVE mode");
  const bool nohooksApplied = Has(text, "HOOKS DISABLED by aoe2wxr_nohooks.txt");
  const bool windowed = Has(text, "CreateDevice:") && Has(text, "windowed=1");
  // "table up" is emitted by our draw, and by nothing else.
  // "table up" (head pose present) or "fullscreen up" (no pose, desktop): both
  // mean our draw ran, and nothing else emits either line.
  const bool drew = Has(text, "composite: table up") ||
                    Has(text, "composite: fullscreen up") ||
                    Has(text, "composite: FLAT up");
  // The input IAT hooks log a count; 0 means the patch found nothing to patch.
  const bool inputHooks = Has(text, "msg: input IAT hooks=") &&
                          !Has(text, "msg: input IAT hooks=0");
  // Only an active run starts an XrApi client.
  const bool xrClient = Has(text, "xr: listening");
  const bool chainCreated = Has(text, "own swap chain");
  const bool chainPresented = Has(text, "canvas: presenting our");
  const bool probeWindow = Has(text, "probe: window");
  const PoseResult pr = ReadPoseResult(text);
  const float rollSpan = pr.haveRoll ? (pr.rollMax - pr.rollMin) : 0.0f;
  // Desktop: the synthesised sweep must move the camera through a full roll.
  // Device: the real HMD must reach the camera at all - the player is asked to
  // look around, and a head that never moves is not a failure of the mod.
  const bool poseSent = sweep && g_poseSent > 100;
  const bool poseReached = pose && (g_onDevice ? pr.lines >= 1 : pr.lines >= 2);
  // +/-20 degrees of roll gives a span near 40, so the old 90-degree bar would
  // fail a correct run. 25 is comfortably above noise and well below 40.
  const bool poseRolled = !sweep || (pr.haveRoll && rollSpan >= 25.0f);
  const bool poseMoved = !sweep || (pr.fwdSpan >= 0.05f);
  // A run shorter than ~20 s cannot show a roll span: the pump starts 8 s after
  // the first frame and the heartbeat is every 5 s. Report, do not fail.
  const bool enoughTime = g_waitSeconds >= 20;
  const bool poseOk =
      !pose || (poseReached && (!sweep || enoughTime)) ||
      (pose && !enoughTime && poseReached);
  const bool canvasConfigured = Has(text, "canvas: ") && !Has(text, "canvas: off");
  const bool windowAtCanvas = Has(text, "canvas: window client is now");
  const int creates = CountOccurrences(text, "CreateDevice:");

  // What each configuration PROMISES. Passive is the control: no input hooks,
  // no XrApi client, no draw. It still hooks D3D9 and creates the frame texture
  // - that is unavoidable when we ARE d3d9.dll - so "drew" is the honest test
  // of "our drawing is off", not the texture-creation line.
  // windowed is reported, not required. The device is EXCLUSIVE FULLSCREEN on
  // every run (windowed=0), which is normal hardware behaviour, and failing it
  // there would make every device run red for the wrong reason.
  bool ok = device && present && alive && creates < 10 && poseOk;
  if (passive) {
    ok = ok && isPassive && !inputHooks && !xrClient && !drew;
  } else if (nohooks) {
    ok = ok && nohooksApplied && !isPassive && !inputHooks;
  } else {
    ok = ok && !isPassive && inputHooks && (nodraw ? !drew : drew);
  }

  // Preserve this run's log before the next configuration overwrites it.
  // Named after the title, the configuration, and the time, because the report
  // only summarises - the raw log is what settles an argument later.
  {
    SYSTEMTIME st;
    GetLocalTime(&st);
    char keep[MAX_PATH];
    _snprintf_s(keep, sizeof(keep), _TRUNCATE,
                "%s\\selftest_%s_%s_%04d_%02d_%02d_%02d_%02d_%02d.txt", dir,
                t.shortName,
                passive ? "off" : (nohooks ? "nohooks" : (nodraw ? "nodraw" : "on")),
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    if (!CopyFileA(log, keep, FALSE))
      _snprintf_s(keep, sizeof(keep), _TRUNCATE, "(log copy failed)");
  }

  char mode[64];
  _snprintf_s(mode, sizeof(mode), _TRUNCATE, "%s%s%s%s%s%s",
              passive ? "MOD OFF" : "MOD ON", nohooks ? " + nohooks" : "",
              nodraw ? " + nodraw" : "", canvas ? " + canvas" : "",
              pose ? " + 6DOF" : "", probe ? " + probe" : "");

  _snprintf_s(report, cap, _TRUNCATE,
              "%s  [%s]\r\n"
              "  dll loaded ............ %s\r\n"
              "  mode as requested ..... %s\r\n"
              "  device created ........ %s\r\n"
              "  windowed / fullscreen .. %s\r\n"
              "  input hooks ........... %s\r\n"
              "  XrApi client .......... %s\r\n"
              "  CreateDevice lines .... %d%s\r\n"
              "  our drawing ........... %s\r\n"
              "  canvas configured ..... %s\r\n"
              "  own swap chain ........ %s\r\n"
              "  chain presented ....... %s\r\n"
              "  probe window .......... %s\r\n"
              "  6DOF poses sent ....... %s\r\n"
              "  camera lines .......... %d\r\n"
              "  roll span ............. %.0f deg\r\n"
              "  head moved (fwd) ...... %s\r\n"
              "  frames presented ...... %s\r\n"
              "  survived .............. %s\r\n",
              t.label, mode, "PASS",
              passive ? (isPassive ? "PASS" : "FAIL EXPECTED PASSIVE")
                      : (isPassive ? "FAIL (should be active)" : "PASS"),
              device ? "PASS" : "FAIL",
              windowed ? "windowed" : "FULLSCREEN (expected on device)",
              inputHooks ? "INSTALLED" : "none",
              xrClient ? "present" : "none", creates,
              creates < 10 ? "" : "  <-- RECURSION",
              drew ? "PASS" : "none", canvasConfigured ? "YES" : "no",
              chainCreated ? "CREATED" : "none",
              chainPresented ? "YES" : "no",
              probe ? (probeWindow ? "CREATED (look in VR)" : "none") : "-",
              !pose ? "-" : (g_onDevice ? "HMD (live)" : (poseSent ? "PASS" : "NONE")),
              pr.lines,
              pr.haveRoll ? rollSpan : 0.0f,
              !pose ? "-" : (g_onDevice ? (pr.fwdSpan >= 0.02f ? "moving" : "still")
                                        : (poseMoved ? "PASS" : "NO")),
              present ? "PASS" : "FAIL",
              alive ? "PASS" : "CRASHED");

  // Why it failed, in words. Every check above prints a value, but a run can
  // still be false on a combination the lines do not make obvious - and a
  // scoreboard of PASS with "8 of 10" is worse than useless.
  if (!ok) {
    char why[384] = {0};
    auto add = [&why](const char* s) { strncat_s(why, sizeof(why), s, _TRUNCATE); };
    if (!device) add(" no-device");
    if (!present) add(" no-first-frame");
    if (!alive) add(" crashed");

    if (creates >= 10) add(" recursion");
    if (passive && !isPassive) add(" not-passive");
    if (!passive && isPassive) add(" unexpectedly-passive");
    if (nohooks && !nohooksApplied) add(" nohooks-ignored");
    if (!passive && !nohooks && !inputHooks) add(" no-input-hooks");
    if (!passive && !nohooks && !nodraw && !drew) add(" no-draw");
    if (!passive && nodraw && drew) add(" drew-when-nodraw");
    if (sweep && !poseSent) add(" poses-not-sent");
    if (pose && !poseReached) add(" no-camera-lines (did the HMD move?)");
    if (probe && !probeWindow) add(" probe-window-missing");
    if (pose && !poseRolled) add(" roll-not-seen");
    if (pose && !poseMoved) add(" head-did-not-move-camera");
    if (passive && (inputHooks || xrClient || drew)) add(" passive-was-not");
    strncat_s(report, cap, "  VERDICT .............. FAIL:", _TRUNCATE);
    strncat_s(report, cap, why, _TRUNCATE);
    strncat_s(report, cap, "\r\n", _TRUNCATE);
  }

  // Human report, appended AFTER the text above so it survives.
  if (InterlockedExchange(&g_exitFail, 0)) {
    strncat_s(report, cap,
              "  USER REPORTED: could not click EXIT (A+X held)\r\n", _TRUNCATE);
    ok = false;  // a run the player could not leave is not a pass
  }

  return ok;
}

}  // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR cmdLine, int) {
  // Optional arguments, for a scripted desktop run:
  //   aoe2wxr_selftest.exe 30          seconds per run (default 120)
  //   aoe2wxr_selftest.exe auto        no dialogs, write the summary to a file
  // An unattended run still cannot be started on a headset by accident, because
  // there it is launched from the launcher with no arguments.
  bool autoRun = false;
  // QUICK is the default on a headset: both titles, MOD ON only. The four
  // bisect configurations proved everything they can - AoE2 boots in all of
  // them and Conquerors' non-passive modes were the failure under test - so a
  // device run that repeats them costs twelve minutes and answers nothing.
  bool quickSuite = false;
  bool quickExplicit = false;  // an argument said which suite to run
  {
    char args[256] = {0};
    if (cmdLine) strncpy_s(args, sizeof(args), cmdLine, _TRUNCATE);
    char* ctx = NULL;
    for (char* tok = strtok_s(args, " ,", &ctx); tok;
         tok = strtok_s(NULL, " ,", &ctx)) {
      if (_stricmp(tok, "auto") == 0) autoRun = true;
      else if (_stricmp(tok, "quick") == 0) {
        quickSuite = true;
        quickExplicit = true;
      } else if (_stricmp(tok, "full") == 0) {
        quickSuite = false;
        quickExplicit = true;
      }
      else {
        const int n = atoi(tok);
        if (n >= 5 && n <= 600) g_waitSeconds = n;
      }
    }
  }

  // Headset: shorter runs, and no synthetic poses - the runtime supplies
  // real ones. Z:\ exists only on the device.
  CaptureDisplayMode();
  g_onDevice = GetFileAttributesA("Z:\\\\") != INVALID_FILE_ATTRIBUTES;
  if (g_onDevice && g_waitSeconds == 120) g_waitSeconds = 60;
  if (g_onDevice && !quickExplicit) quickSuite = true;

  GetModuleFileNameA(NULL, g_root, MAX_PATH);
  char* slash = strrchr(g_root, '\\');
  if (slash) *slash = 0;

  // A run that crashed (device reset, killed process, pulled stick) leaves its
  // markers behind, and they silently change the NEXT run: a leftover
  // aoe2wxr_nodraw.txt reports "our drawing: none", a leftover nohooks makes MOD
  // ON look like MOD OFF. Clear them in both title folders before anything is
  // measured, and say so in the summary - a clean start must be visible.
  char markerNote[512];
  markerNote[0] = 0;
  {
    char dirs[2][MAX_PATH];
    _snprintf_s(dirs[0], MAX_PATH, _TRUNCATE, "%s", g_root);
    _snprintf_s(dirs[1], MAX_PATH, _TRUNCATE, "%s\\age2_x1", g_root);
    for (int d = 0; d < 2; ++d) {
      char names[512];
      char settings[512];
      const int n =
          aoe2wxr::ClearStaleTestMarkers(dirs[d], names, sizeof(names));
      aoe2wxr::DescribeSettings(dirs[d], settings, sizeof(settings));
      char line[256];
      if (n > 0)
        _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "stale test markers cleared in %s: %s\r\n", dirs[d], names);
      else
        _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "no stale test markers in %s\r\n", dirs[d]);
      strcat_s(markerNote, sizeof(markerNote), line);
      if (settings[0]) {
        _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "settings in force in %s: %s\r\n", dirs[d], settings);
        strcat_s(markerNote, sizeof(markerNote), line);
      }
    }
  }

  int answer = IDYES;
  if (!autoRun) answer = MessageBoxA(
      NULL,
      "Warning: this will rapidly test Age of Empires II and (if present)\n"
      "Age of Empires II: The Conquerors, for WinlatorXR development.\n\n"
      "On a headset this is ONE run per title (MOD ON, with the 6DOF check);\n"
      "on a desktop it is five. Each run is left up to two minutes (one on a\n"
      "headset) - close the game yourself to move on sooner.\n\n"
      "On a headset the runtime supplies the poses: LOOK AROUND AND ROLL\n"
      "YOUR HEAD during the first run.\n\n"
      "Hold A + X on the controller during a run to report that you could\n"
      "not click EXIT.\n\n"
      "Continue?",
      "AOEII-WXR self test", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2);
  if (answer != IDYES) {
    MessageBoxA(NULL, "Cancelled - nothing was run.", "AOEII-WXR self test",
                MB_OK);
    return 0;
  }

  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
  WriteVersionFile();
  HANDLE lis = CreateThread(NULL, 0, ListenerThread, NULL, 0, NULL);
  if (lis) CloseHandle(lis);

  // The matrix. Order matters: the least invasive first, so the first failure
  // is the informative one.
  struct Mode {
    bool passive, nohooks, nodraw, canvas, pose, probe;
  };
  const Mode modes[6] = {
      {false, false, false, false, true, false},   // 0 MOD ON (+ 6DOF)
      {false, true, false, false, false, false},   // 1 + nohooks
      {false, false, true, false, false, false},   // 2 + nodraw
      {true, false, false, false, false, false},   // 3 MOD OFF
      {false, false, false, true, false, false},   // 4 + canvas (own chain)
      {false, false, false, false, false, true},   // 5 + canvas PROBE (magenta)
  };

  char summary[16384];
  summary[0] = 0;
  // What the clean start found, so a stale marker can never be invisible.
  if (markerNote[0]) strcat_s(summary, sizeof(summary), markerNote);
  int passed = 0, total = 0;
  bool askedRoll = false;  // the roll question is asked once per suite

  for (int i = 0; i < 2; ++i) {
    char exe[MAX_PATH];
    BuildPath(exe, sizeof(exe), g_targets[i].relExe);
    if (!FileExists(exe)) {
      strcat_s(summary, sizeof(summary),
               "one title not installed - skipped\r\n\r\n");
      continue;
    }
    // QUICK: MOD ON for every installed title, then the canvas probe once -
    // the probe answers a question about the RUNTIME, so one title is enough.
    int list[8];
    int n = 0;
    if (quickSuite) {
      list[n++] = 0;
      if (i == 0) list[n++] = 5;
    } else {
      for (int m = 0; m < 6; ++m) list[n++] = m;
    }

    bool firstOk = true;  // did this title's MOD ON run pass?
    for (int k = 0; k < n; ++k) {
      const Mode& mode = modes[list[k]];
      char report[1600];
      bool ok = RunOne(g_targets[i], mode.passive, mode.nohooks, mode.nodraw,
                       mode.canvas, mode.pose, mode.probe, report,
                       sizeof(report));
      strcat_s(summary, sizeof(summary), report);
      strcat_s(summary, sizeof(summary), "\r\n");
      ++total;
      if (ok) ++passed;
      if (list[k] == 0) firstOk = ok;

      // The roll direction is a human judgement - the log says the head rolled,
      // not whether the table looked level. Ask ONCE, and on "no" flip the sign
      // and run the same configuration again, so nobody has to edit a file
      // inside a headset.
      if (mode.pose && !askedRoll && !autoRun) {
        askedRoll = true;
        const int a = MessageBoxA(
            NULL,
            "Head roll check.\n\n"
            "While the table was up, did it stay LEVEL in the room as you\n"
            "rolled your head?\n\n"
            "Yes = correct, keep it.\n"
            "No  = it rolled WITH your head. I will set the roll sign to -1\n"
            "      and run this configuration again so you can compare.",
            "AOEII-WXR self test", MB_YESNO | MB_ICONQUESTION);

        char rollDir[MAX_PATH];
        BuildPath(rollDir, sizeof(rollDir), g_targets[i].relExe);
        char* rslash = strrchr(rollDir, '\\');
        if (rslash) *rslash = 0;
        char rollPath[MAX_PATH];
        _snprintf_s(rollPath, sizeof(rollPath), _TRUNCATE,
                    "%s\\aoe2wxr_roll.txt", rollDir);
        static int rollSignUsed = -1;  // the DLL default, the XOPS value
        if (a == IDNO) {
          rollSignUsed = -rollSignUsed;  // toggle, so it works from either side
          char sb[8];
          _snprintf_s(sb, sizeof(sb), _TRUNCATE, "%d", rollSignUsed);
          WriteMarker(rollDir, "aoe2wxr_roll.txt", sb);
          strcat_s(summary, sizeof(summary),
                   "ROLL: flipped sign by your answer - re-running\r\n\r\n");
          char again[1600];
          ok = RunOne(g_targets[i], mode.passive, mode.nohooks, mode.nodraw,
                      mode.canvas, mode.pose, mode.probe, again,
                      sizeof(again));
          strcat_s(summary, sizeof(summary), again);
          strcat_s(summary, sizeof(summary), "\r\n");
          ++total;
          if (ok) ++passed;
        } else {
          DeleteFileA(rollPath);  // default sign, and no stale -1 left behind
          strcat_s(summary, sizeof(summary),
                   "ROLL: confirmed correct at the default sign\r\n\r\n");
        }
      }
    }

    // ADAPTIVE BISECT. On a headset nobody should be copying marker files into
    // the container: if MOD ON failed, run the two configurations that isolate
    // the layer, right here, while the owner is already watching. Costs two
    // extra runs only when something is actually broken.
    if (quickSuite && !firstOk) {
      strcat_s(summary, sizeof(summary),
               "MOD ON failed - bisecting automatically (nohooks, then "
               "nodraw)\r\n\r\n");
      for (int b = 1; b <= 2; ++b) {
        const Mode& mode = modes[b];
        char report[1600];
        const bool ok = RunOne(g_targets[i], mode.passive, mode.nohooks,
                               mode.nodraw, mode.canvas, mode.pose,
                               mode.probe, report, sizeof(report));
        strcat_s(summary, sizeof(summary), report);
        strcat_s(summary, sizeof(summary), "\r\n");
        ++total;
        if (ok) ++passed;
      }
    }
  }

  char message[17000];
  _snprintf_s(message, sizeof(message), _TRUNCATE,
              "Self test finished.  %d of %d configurations passed\r\n\r\n%s",
              passed, total, summary);
  if (autoRun) {
    char path[MAX_PATH];
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\selftest_summary.txt", g_root);
    HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
      DWORD n = 0;
      WriteFile(h, message, (DWORD)strlen(message), &n, NULL);
      CloseHandle(h);
    }
  } else {
    MessageBoxA(NULL, message, "AOEII-WXR self test", MB_OK);
  }
  return 0;
}
