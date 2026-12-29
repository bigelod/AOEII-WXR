// AOEII-WXR - self test (lean rewrite, 2026-12-07; auto-bisect 2026-12-08).
//
// One MOD ON run per installed title. Boot the game, let the intro skip
// itself, send a synthetic 6DOF pose sweep (desktop only — on a headset
// the runtime supplies real poses), kill the game at the deadline, and
// check the mod's own log for: DLL loaded (stamp line), intro skipped,
// device created, our drawing ran, XrApi client present, input hooks
// installed, camera reacted to poses, process survived.
//
// If MOD ON fails, the harness bisects BY ITSELF (the owner cannot easily
// add/rename marker files on a headset): retry with input hooks off,
// then also skip/EULA threads off, then passive (logging only). One
// variable changes per step; the summary names the first configuration
// that boots. Exit code 0 only if every title passes in NORMAL mode.
//
// No dialogs. Markers are set and cleared by the harness only — they are
// removed at the end of every run (a leftover probe marker once
// magentafied a normal launch). Usage:
//   aoe2wxr_selftest.exe [secondsPerTitle]
// default 45 s desktop, 30 s headset; legacy "quick"/"auto" tokens are
// accepted and ignored except numbers. Summary goes to
// selftest_summary.txt beside this exe; raw logs are preserved beside
// each title as selftest_<title>_<mode>_<timestamp>.txt.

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
int g_waitSeconds = 45;
bool g_onDevice = false;

// Result of the last RunOne, for the main loop's post-crash handling: a hard
// crash can leave the container's D3D/DXVK state unusable for later runs
// (measured 2026-12-29: Conquerors MOD ON crashed in the XR init thread and
// every later row then stalled inside CreateDevice, including passive - which
// works in a fresh session via the launcher's Launch un-modded). In that case
// run no ladder and say so instead of blaming the game.
DWORD g_lastExitCode = 0;
bool g_lastEarlyDeath = false;
bool g_lastCrashLine = false;

// The game switches the PRIMARY display to its own mode (800x600 measured)
// even with a windowed device, and killing it leaves the desktop there.
// Capture once, restore after every run.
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
  if (ChangeDisplaySettingsA(&g_origMode, 0) != DISP_CHANGE_SUCCESSFUL)
    ChangeDisplaySettingsA(NULL, 0);
}

struct Target {
  const char* label;
  const char* relExe;
  const char* logStem;
  const char* shortName;
};

Target g_targets[2] = {
    {"Age of Kings", "empires2.exe", "aoe2wxr", "aoe2"},
    {"The Conquerors", "age2_x1\\age2_x1.exe", "aoe2wxr_x1", "aoe2_x1"},
};

bool FileExists(const char* p) {
  return GetFileAttributesA(p) != INVALID_FILE_ATTRIBUTES;
}

// ------------------------------------------------------------------ modes
// The bisect ladder (2026-12-29: noxr/nopump are single-variable rows in
// NORMAL mode, not nested under nohooks - the nohooks row itself now stalls
// before first Present on age2_x1, so nesting hid the runtime question):
//   kNormal   everything on (freerun pump on, as in normal play)
//   kNoHooks  input IAT hooks off
//   kNoXr     XR client off (idle pump only), everything else normal
//   kNoPump   idle pump off (XR client only), everything else normal
//   kNoSkip   nohooks + skip/EULA threads off (noskip marker)
//   kPassive  logging only (control: no hooks, no XrApi, no draw, no pump)
enum class Mode { kNormal, kNoHooks, kNoSkip, kNoXr, kNoPump, kPassive };

const char* ModeName(Mode m) {
  switch (m) {
    case Mode::kNormal: return "on";
    case Mode::kNoHooks: return "nohooks";
    case Mode::kNoSkip: return "nohooks+noskip";
    case Mode::kNoXr: return "noxr";
    case Mode::kNoPump: return "nopump";
    case Mode::kPassive: return "passive";
  }
  return "?";
}

const char* ModeLabel(Mode m) {
  switch (m) {
    case Mode::kNormal: return "MOD ON";
    case Mode::kNoHooks: return "MOD ON + nohooks";
    case Mode::kNoSkip: return "MOD ON + nohooks + noskip";
    case Mode::kNoXr: return "MOD ON + noxr";
    case Mode::kNoPump: return "MOD ON + nopump";
    case Mode::kPassive: return "MOD OFF (passive)";
  }
  return "?";
}

// Ladder order (step 1..5 = index 0..4).
const Mode kLadder[5] = {Mode::kNoHooks, Mode::kNoXr, Mode::kNoPump,
                         Mode::kNoSkip, Mode::kPassive};

// ---------------------------------------------------------------- 6DOF sweep
volatile LONG g_poseRun = 0;
volatile LONG g_poseSent = 0;

void QuatMul(const double a[4], const double b[4], double out[4]) {
  out[0] = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
  out[1] = a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0];
  out[2] = a[3] * b[2] - a[0] * b[1] + a[1] * b[3] + a[2] * b[0];
  out[3] = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
}

DWORD WINAPI PoseSweepThread(LPVOID) {
  Sleep(8000);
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
    const double p = t * 0.8;
    const double roll = 20.0 * sin(p);
    const double leanX = -0.08 * sin(p);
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

struct PoseResult {
  int lines;
  bool haveRoll;
  float rollMin, rollMax;
  float fwdSpan;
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

// Every marker the harness ever sets. Deleted at the end of every run so
// nothing outlives us (a leftover probe marker once magentafied a launch).
void DeleteTransientMarkers(const char* dir) {
  static const char* kNames[] = {
      "aoe2wxr_passive.txt", "aoe2wxr_nohooks.txt", "aoe2wxr_nodraw.txt",
      "aoe2wxr_probe.txt",   "aoe2wxr_canvas.txt",  "aoe2wxr_census.txt",
      "aoe2wxr_freerun.txt", "aoe2wxr_noskip.txt",  "aoe2wxr_clicks.txt",
      "aoe2wxr_noxr.txt",    "aoe2wxr_nopump.txt",
  };
  for (int i = 0; i < (int)(sizeof(kNames) / sizeof(kNames[0])); ++i) {
    char p[MAX_PATH];
    _snprintf_s(p, sizeof(p), _TRUNCATE, "%s\\%s", dir, kNames[i]);
    DeleteFileA(p);
  }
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

// The mod's click replay (click_script.cpp) drives menu -> skirmish with
// posted messages, so a self-test run reaches TABLE mode on its own - on
// a headset the owner cannot be clicking through menus at the same time
// as wearing the HMD for the pose check. Coordinates are the recorded
// 800x600 menu clicks (tools/census_clicks.template.txt, 2026-12-01);
// menu resolution is 800x600 on desktop and device alike.
void WriteClicks(const char* dir) {
  static const char* kClicks =
      "441 349 2000\r\n"
      "570 357 2000\r\n"
      "365 87 2500\r\n"
      "537 171 4000\r\n"
      "79 564 3000\r\n"
      "wait 60000\r\n";
  char p[MAX_PATH];
  _snprintf_s(p, sizeof(p), "%s\\aoe2wxr_clicks.txt", dir);
  HANDLE h = CreateFileA(p, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) return;
  DWORD n = 0;
  WriteFile(h, kClicks, (DWORD)strlen(kClicks), &n, NULL);
  CloseHandle(h);
}

void ApplyMode(const char* dir, Mode m) {
  DeleteTransientMarkers(dir);
  SetMarker(dir, "aoe2wxr_freerun.txt", m != Mode::kPassive);
  SetMarker(dir, "aoe2wxr_nohooks.txt",
            m == Mode::kNoHooks || m == Mode::kNoSkip);
  SetMarker(dir, "aoe2wxr_noskip.txt", m == Mode::kNoSkip);
  SetMarker(dir, "aoe2wxr_noxr.txt", m == Mode::kNoXr);
  SetMarker(dir, "aoe2wxr_nopump.txt", m == Mode::kNoPump);
  SetMarker(dir, "aoe2wxr_passive.txt", m == Mode::kPassive);
}

void WriteVersionFile() {
  char dir[MAX_PATH];
  if (GetFileAttributesA("Z:\\") != INVALID_FILE_ATTRIBUTES)
    strcpy_s(dir, sizeof(dir), "Z:\\tmp\\xr");
  else
    _snprintf_s(dir, sizeof(dir), _TRUNCATE, "%c:\\xrtemp", g_root[0]);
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

// The mod cannot clean up after a TerminateProcess (DLL_PROCESS_DETACH is not
// guaranteed under Wine/Box64, and a killed process never runs it). The self
// test does the same two things itself after every game stop, so Run Tests
// leaves WinlatorXR flat (MODE_VR=0) and no stale vr/input_version behind:
//   - send one MODE_VR=0 packet to 7278;
//   - delete vr and input_version from the handshake dir.
void CleanupXrSession() {
  SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (s != INVALID_SOCKET) {
    sockaddr_in to;
    ZeroMemory(&to, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons(7278);
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const char msg[] = "0 0 0 0 90.00 90.00";
    for (int i = 0; i < 3; ++i) {
      sendto(s, msg, (int)strlen(msg), 0, (sockaddr*)&to, sizeof(to));
      Sleep(20);
    }
    closesocket(s);
  }
  char dir[MAX_PATH];
  if (GetFileAttributesA("Z:\\") != INVALID_FILE_ATTRIBUTES)
    strcpy_s(dir, sizeof(dir), "Z:\\tmp\\xr");
  else
    _snprintf_s(dir, sizeof(dir), _TRUNCATE, "%c:\\xrtemp", g_root[0]);
  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\vr", dir);
  DeleteFileA(path);
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\input_version", dir);
  DeleteFileA(path);
}

// One run in one configuration. Expectations follow the mode: passive must
// have NO hooks/XrApi/draw; nohooks must show the disabled line and no IAT
// installs; noskip must NOT skip the intro (movies play) but must boot;
// normal must pass everything including poses.
bool RunOne(const Target& t, Mode mode, char* report, size_t cap,
            bool* installed) {
  *installed = true;
  g_lastExitCode = 0;
  g_lastEarlyDeath = false;
  g_lastCrashLine = false;
  char exe[MAX_PATH], dir[MAX_PATH], log[MAX_PATH];
  BuildPath(exe, sizeof(exe), t.relExe);
  if (!FileExists(exe)) {
    *installed = false;
    _snprintf_s(report, cap, _TRUNCATE, "%s: NOT INSTALLED (skipped)\r\n", t.label);
    return true;
  }

  strcpy_s(dir, sizeof(dir), exe);
  char* slash = strrchr(dir, '\\');
  if (slash) *slash = 0;

  const bool passive = (mode == Mode::kPassive);
  // The mod itself suffixes passive logs (log.cpp): aoe2wxr_passive.log /
  // aoe2wxr_x1_passive.log. Read the file this mode actually wrote.
  _snprintf_s(log, sizeof(log), "%s\\%s%s.log", dir, t.logStem,
              passive ? "_passive" : "");
  DeleteFileA(log);

  ApplyMode(dir, mode);
  if (mode == Mode::kNormal) WriteClicks(dir);  // reach a skirmish unaided

  STARTUPINFOA si;
  ZeroMemory(&si, sizeof(si));
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi;
  ZeroMemory(&pi, sizeof(pi));

  if (!CreateProcessA(exe, NULL, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi)) {
    _snprintf_s(report, cap, _TRUNCATE, "%s [%s]: COULD NOT START (err %lu)\r\n", t.label,
                ModeLabel(mode), GetLastError());
    DeleteTransientMarkers(dir);
    return false;
  }

  const bool sweep = !g_onDevice && mode == Mode::kNormal;
  if (sweep) {
    InterlockedExchange(&g_poseSent, 0);
    InterlockedExchange(&g_poseRun, 1);
    HANDLE pt = CreateThread(NULL, 0, PoseSweepThread, NULL, 0, NULL);
    if (pt) CloseHandle(pt);
  }

  const DWORD deadline = GetTickCount() + (DWORD)g_waitSeconds * 1000;
  bool alive = true;
  DWORD exitCode = 0;
  while (GetTickCount() < deadline) {
    if (WaitForSingleObject(pi.hProcess, 200) != WAIT_TIMEOUT) {
      alive = false;
      GetExitCodeProcess(pi.hProcess, &exitCode);
      break;
    }
  }
  if (alive) {
    TerminateProcess(pi.hProcess, 0);
    WaitForSingleObject(pi.hProcess, 3000);
    GetExitCodeProcess(pi.hProcess, &exitCode);
  }
  if (sweep) InterlockedExchange(&g_poseRun, 0);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  Sleep(200);
  CleanupXrSession();
  RestoreDisplayMode();
  DeleteTransientMarkers(dir);
  Sleep(200);

  const char* text = ReadLog(log);
  if (!text[0]) {
    _snprintf_s(report, cap, _TRUNCATE, "%s [%s]: NO LOG - the DLL never loaded\r\n",
                t.label, ModeLabel(mode));
    return false;
  }

  {
    SYSTEMTIME st;
    GetLocalTime(&st);
    char keep[MAX_PATH];
    _snprintf_s(keep, sizeof(keep),
                "%s\\selftest_%s_%s_%04d_%02d_%02d_%02d%02d%02d.txt", dir,
                t.shortName, ModeName(mode), st.wYear, st.wMonth, st.wDay,
                st.wHour, st.wMinute, st.wSecond);
    CopyFileA(log, keep, FALSE);
  }

  const bool dllLoaded = Has(text, "AOEII-WXR d3d9 built");
  const bool device = Has(text, "Direct3DCreate9(sdk");
  const bool firstFrame = Has(text, "Present: first frame");
  const bool introSkipped = Has(text, "game moved on");
  const bool drew = Has(text, "composite: table up") ||
                    Has(text, "composite: fullscreen up") ||
                    Has(text, "composite: FLAT up");
  const bool xrClient = Has(text, "xr: listening");
  const bool isPassive = Has(text, "PASSIVE mode");
  const bool hooksDisabled = Has(text, "HOOKS DISABLED by aoe2wxr_nohooks.txt");
  const bool inputHooks = Has(text, "msg: input IAT hooks=") &&
                          !Has(text, "msg: input IAT hooks=0");
  const bool windowed = Has(text, "windowed=1");
  const int creates = CountOccurrences(text, "CreateDevice:");

  const PoseResult pr = ReadPoseResult(text);
  const float rollSpan = pr.haveRoll ? (pr.rollMax - pr.rollMin) : 0.0f;
  // Poses only gate in normal mode. On device, menu-only runs have no
  // TABLE mode (MODE_VR=0 stops the stream by design) -> reported, not
  // failed. Desktop: fwd span is the robust signal (roll span aliases
  // against the 5 s camera heartbeat at short waits).
  const bool sawTable =
      Has(text, "mode: TABLE") || Has(text, "composite: table up");
  bool posesOk = true;
  const char* poseState = "-";
  if (mode == Mode::kNormal) {
    if (g_onDevice) {
      posesOk = !sawTable || pr.lines >= 1;
      poseState = sawTable ? (posesOk ? "PASS" : "FAIL") : "SKIP - menu only";
    } else if (g_waitSeconds >= 20) {
      posesOk = pr.lines >= 2 && pr.fwdSpan >= 0.03f;
      poseState = posesOk ? "PASS" : "FAIL";
    } else {
      poseState = "short run - reported only";
    }
  }

  // Survived = still running at the deadline, OR exited cleanly (our
  // shutdown line in the log). A user/script click on EXIT during a long
  // run is not a crash, and counting it as one sends the bisect ladder
  // chasing ghosts (measured 2026-12-08: AoK click script hit Exit,
  // clean shutdown, old logic reported CRASHED + false diagnosis).
  const bool cleanExit = Has(text, "shutdown");
  const bool survived = alive || cleanExit;
  g_lastExitCode = exitCode;
  g_lastEarlyDeath = !alive && !cleanExit;
  g_lastCrashLine = Has(text, "[crash]");
  const bool xrSkipped = Has(text, "XR client skipped");
  const bool pumpSkipped = Has(text, "idle pump skipped");
  bool ok = dllLoaded && device && firstFrame && survived && creates < 10;
  if (mode == Mode::kPassive) {
    ok = ok && isPassive && !inputHooks && !xrClient && !drew;
  } else if (mode == Mode::kNoXr) {
    ok = ok && inputHooks && !isPassive && !xrClient && xrSkipped && drew;
  } else if (mode == Mode::kNoPump) {
    ok = ok && inputHooks && !isPassive && xrClient && pumpSkipped && drew;
  } else if (mode == Mode::kNoHooks || mode == Mode::kNoSkip) {
    ok = ok && hooksDisabled && !isPassive && xrClient && drew;
  } else {
    ok = ok && introSkipped && drew && xrClient && inputHooks && posesOk;
  }

  char why[256] = {0};
  auto add = [&why](const char* s) { strncat_s(why, sizeof(why), s, _TRUNCATE); };
  if (!dllLoaded) add(" no-stamp");
  if (!device) add(" no-device");
  if (!firstFrame) add(" no-first-frame");
  if (!survived) add(" crashed-or-exited-early");
  if (creates >= 10) add(" create-device-recursion");
  if (mode == Mode::kNormal && !introSkipped) add(" intro-not-skipped");
  if (mode == Mode::kNormal && !drew) add(" no-draw");
  if (mode == Mode::kNormal && !xrClient) add(" no-xr-client");
  if (mode == Mode::kNormal && !inputHooks) add(" no-input-hooks");
  if ((mode == Mode::kNoHooks || mode == Mode::kNoSkip) && !hooksDisabled)
    add(" nohooks-ignored");
  if (mode == Mode::kNoXr && xrClient) add(" noxr-ignored");
  if (mode == Mode::kNoXr && !inputHooks) add(" no-input-hooks");
  if (mode == Mode::kNoPump) {
    if (!xrClient) add(" no-xr-client");
    if (!inputHooks) add(" no-input-hooks");
  }
  if (mode == Mode::kPassive && !isPassive) add(" not-passive");
  if (mode == Mode::kPassive && (inputHooks || xrClient || drew))
    add(" passive-was-not");
  if (mode == Mode::kNormal && !posesOk) add(" pose-not-reached-or-not-moved");

  char surviv[96];
  if (alive)
    _snprintf_s(surviv, sizeof(surviv), _TRUNCATE,
                "PASS (alive at deadline, killed; code=0x%08lx)", exitCode);
  else if (cleanExit)
    _snprintf_s(surviv, sizeof(surviv), _TRUNCATE,
                "clean exit (code=0x%08lx)", exitCode);
  else
    _snprintf_s(surviv, sizeof(surviv), _TRUNCATE,
                "FAIL (exited early, code=0x%08lx)", exitCode);

  _snprintf_s(report, cap, _TRUNCATE,
              "%s  [%s]\r\n"
              "  dll loaded ..... %s\r\n"
              "  intro skipped .. %s\r\n"
              "  device ......... %s (%s)\r\n"
              "  drawing ........ %s\r\n"
              "  XrApi client ... %s\r\n"
              "  input hooks .... %s\r\n"
              "  poses .......... %s (camera lines %d, roll span %.0f deg, fwd span %.2f)\r\n"
              "  survived ....... %s\r\n"
              "  VERDICT: %s%s\r\n",
              t.label, ModeLabel(mode),
              dllLoaded ? "PASS" : "FAIL",
              (mode == Mode::kNoSkip)
                  ? (introSkipped ? "skipped?!" : "off (expected)")
                  : (introSkipped ? "PASS" : "FAIL"),
              device ? "PASS" : "FAIL",
              windowed ? "windowed" : "FULLSCREEN (expected on device)",
              drew ? "PASS" : "none",
              xrClient ? "present" : "none",
              inputHooks ? "INSTALLED" : "none",
              poseState, pr.lines, rollSpan, pr.fwdSpan, surviv,
              ok ? "PASS" : "FAIL", ok ? "" : why);
  return ok;
}

// ---------------------------------------------------------- resume state
//
// A hard crash can poison the container's D3D state, so the only safe way to
// continue the bisect is one run per container boot: the selftest saves where
// it got to in selftest_resume.txt, and the next invocation (after the owner
// relaunches the container and presses Run Tests again) continues from the
// next row instead of re-running the crashing one. Deleted once the run
// completes (every title either passed or exhausted its rows). The
// "step" encoding is: 0 = MOD ON; 1..5 = kLadder[step-1]; 6 = title
// exhausted (no rows left).
struct ResumeState {
  bool active = false;
  int title = 0;
  int step = 0;
  int passed = 0;
  int total = 0;
};

void ResumePath(char* out, size_t cap) {
  _snprintf_s(out, cap, _TRUNCATE, "%s\\selftest_resume.txt", g_root);
}

bool LoadResume(ResumeState& r) {
  char path[MAX_PATH];
  ResumePath(path, sizeof(path));
  HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) return false;
  char b[256] = {0};
  DWORD got = 0;
  ReadFile(h, b, sizeof(b) - 1, &got, NULL);
  CloseHandle(h);
  int t = -1, s = -1, p = -1, tot = -1;
  char* line = b;
  while (line && *line) {
    char* nl = strpbrk(line, "\r\n");
    if (nl) *nl = 0;
    if (strncmp(line, "title=", 6) == 0) t = atoi(line + 6);
    else if (strncmp(line, "step=", 5) == 0) s = atoi(line + 5);
    else if (strncmp(line, "passed=", 7) == 0) p = atoi(line + 7);
    else if (strncmp(line, "total=", 6) == 0) tot = atoi(line + 6);
    line = nl ? nl + 1 : NULL;
  }
  if (t < 0 || t > 1 || s < 0 || s > 6 || p < 0 || tot < 0) return false;
  r.active = true;
  r.title = t;
  r.step = s;
  r.passed = p;
  r.total = tot;
  return true;
}

void SaveResume(int title, int step, int passed, int total) {
  ResumeState r;
  r.active = true;
  r.title = title;
  r.step = step;
  r.passed = passed;
  r.total = total;
  char path[MAX_PATH];
  ResumePath(path, sizeof(path));
  char text[128];
  _snprintf_s(text, sizeof(text), _TRUNCATE,
              "title=%d\r\nstep=%d\r\npassed=%d\r\ntotal=%d\r\n", title, step,
              passed, total);
  HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    DWORD n = 0;
    WriteFile(h, text, (DWORD)strlen(text), &n, NULL);
    CloseHandle(h);
  }
}

void ClearResume() {
  char path[MAX_PATH];
  ResumePath(path, sizeof(path));
  DeleteFileA(path);
}

}  // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR cmdLine, int) {
  // Optional: first numeric token = seconds per run (5..600). Other tokens
  // ignored (legacy "quick"/"auto" still work). No dialogs, ever.
  bool haveWait = false;
  if (cmdLine) {
    char args[256] = {0};
    strncpy_s(args, sizeof(args), cmdLine, _TRUNCATE);
    char* ctx = NULL;
    for (char* tok = strtok_s(args, " ,", &ctx); tok;
         tok = strtok_s(NULL, " ,", &ctx)) {
      const int n = atoi(tok);
      if (n >= 5 && n <= 600) {
        g_waitSeconds = n;
        haveWait = true;
      }
    }
  }

  CaptureDisplayMode();
  g_onDevice = GetFileAttributesA("Z:\\") != INVALID_FILE_ATTRIBUTES;
  if (g_onDevice && !haveWait) g_waitSeconds = 60;  // clicks -> skirmish -> TABLE needs the time

  GetModuleFileNameA(NULL, g_root, MAX_PATH);
  char* slash = strrchr(g_root, '\\');
  if (slash) *slash = 0;

  // Signal file for the launcher's completion popup. Never let a previous
  // run's leftover fire an instant popup for this run.
  {
    char stale[MAX_PATH];
    _snprintf_s(stale, sizeof(stale), _TRUNCATE, "%s\\test_finished.txt",
                g_root);
    DeleteFileA(stale);
  }

  char note[1024] = {0};
  {
    char dirs[2][MAX_PATH];
    _snprintf_s(dirs[0], MAX_PATH, "%s", g_root);
    _snprintf_s(dirs[1], MAX_PATH, "%s\\age2_x1", g_root);
    for (int d = 0; d < 2; ++d) {
      char names[512], settings[512], line[256];
      const int n = aoe2wxr::ClearStaleTestMarkers(dirs[d], names, sizeof(names));
      aoe2wxr::DescribeSettings(dirs[d], settings, sizeof(settings));
      if (n > 0)
        _snprintf_s(line, sizeof(line),
                    "stale markers cleared in %s: %s\r\n", dirs[d], names);
      else
        _snprintf_s(line, sizeof(line), "no stale markers in %s\r\n", dirs[d]);
      strcat_s(note, sizeof(note), line);
      if (settings[0]) {
        _snprintf_s(line, sizeof(line), "settings in force in %s: %s\r\n",
                    dirs[d], settings);
        strcat_s(note, sizeof(note), line);
      }
    }
  }

  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
  WriteVersionFile();

  ResumeState resume;
  const bool resumed = LoadResume(resume);

  char summary[16384] = {0};
  strcat_s(summary, sizeof(summary), note);
  if (resumed) {
    char line[256];
    _snprintf_s(line, sizeof(line), _TRUNCATE,
                "RESUMED after an earlier crash: continuing %s (%d of %d "
                "already passed)\r\n\r\n",
                g_targets[resume.title].label, resume.passed, resume.total);
    strcat_s(summary, sizeof(summary), line);
  }
  int passed = resumed ? resume.passed : 0;
  int total = resumed ? resume.total : 0;
  bool stoppedForCrash = false;
  for (int i = 0; i < 2; ++i) {
    if (resumed && i < resume.title) continue;  // handled in an earlier boot
    const bool resumedHere = resumed && i == resume.title;
    const int startStep = resumedHere ? resume.step : 0;
    if (startStep >= 6) continue;  // title exhausted in an earlier boot

    char exe[MAX_PATH];
    BuildPath(exe, sizeof(exe), g_targets[i].relExe);
    if (!FileExists(exe)) {
      strcat_s(summary, sizeof(summary), "one title not installed - skipped\r\n\r\n");
      continue;
    }
    if (!resumedHere) ++total;

    int ladderStart = 0;
    if (startStep == 0) {
      char report[1600];
      bool installed = true;
      bool ok = RunOne(g_targets[i], Mode::kNormal, report, sizeof(report),
                       &installed);
      strcat_s(summary, sizeof(summary), report);
      strcat_s(summary, sizeof(summary), "\r\n");
      if (ok) {
        ++passed;
        ClearResume();
        continue;
      }

      // A hard crash (or an early death with a nonzero code) can poison the
      // container's D3D/DXVK state for every later process in this session: on
      // 2026-12-29 Conquerors MOD ON crashed in the XR init thread (0xC0000005)
      // and all five ladder rows, including passive, then stalled inside
      // CreateDevice - while Launch un-modded (passive) boots fine in a fresh
      // session. Save where to resume and stop this boot's testing.
      if (g_lastCrashLine || (g_lastEarlyDeath && g_lastExitCode != 0)) {
        SaveResume(i, 1, passed, total);
        char line[512];
        _snprintf_s(line, sizeof(line), _TRUNCATE,
                    "DIAGNOSIS: %s MOD ON failed early (code=0x%08lx%s). "
                    "A hard crash can leave the container's D3D state unusable "
                    "for later runs in this session (passive then stalls in "
                    "CreateDevice even though Launch un-modded works fresh). "
                    "Progress saved: relaunch the container and press Run "
                    "Tests to continue with %s.\r\n\r\n",
                    g_targets[i].label, g_lastExitCode,
                    g_lastCrashLine ? ", [crash] line in the log" : "",
                    ModeLabel(kLadder[0]));
        strcat_s(summary, sizeof(summary), line);
        stoppedForCrash = true;
        break;
      }

      strcat_s(summary, sizeof(summary),
               "MOD ON failed - bisecting (nohooks, then noxr, then nopump, "
               "then nohooks+noskip, then passive)...\r\n\r\n");
    } else {
      ladderStart = startStep - 1;
      char line[256];
      _snprintf_s(line, sizeof(line), _TRUNCATE,
                  "Continuing the bisect from %s (earlier rows are in the "
                  "earlier run's logs/summary).\r\n\r\n",
                  ModeLabel(kLadder[ladderStart]));
      strcat_s(summary, sizeof(summary), line);
    }

    const char* diagnosis = "boots in NO configuration (incl. passive) - "
                            "problem is below the mod (container/game files)";
    for (int k = ladderStart; k < 5; ++k) {
      char rep[1600];
      bool inst2 = true;
      const bool ok2 = RunOne(g_targets[i], kLadder[k], rep, sizeof(rep), &inst2);
      strcat_s(summary, sizeof(summary), rep);
      strcat_s(summary, sizeof(summary), "\r\n");
      if (ok2) {
        char line[256];
        _snprintf_s(line, sizeof(line),
                    "DIAGNOSIS: %s boots with %s\r\n\r\n", g_targets[i].label,
                    ModeLabel(kLadder[k]));
        strcat_s(summary, sizeof(summary), line);
        diagnosis = nullptr;
        ClearResume();
        break;
      }
      if (g_lastCrashLine || (g_lastEarlyDeath && g_lastExitCode != 0)) {
        const int nextStep = k + 2;  // kLadder[k] is step k+1; next is k+2
        char line[512];
        if (nextStep <= 5) {
          SaveResume(i, nextStep, passed, total);
          _snprintf_s(line, sizeof(line), _TRUNCATE,
                      "DIAGNOSIS: %s %s failed early (code=0x%08lx%s). "
                      "Progress saved: relaunch the container and press Run "
                      "Tests to continue with %s.\r\n\r\n",
                      g_targets[i].label, ModeLabel(kLadder[k]), g_lastExitCode,
                      g_lastCrashLine ? ", [crash] line in the log" : "",
                      ModeLabel(kLadder[nextStep - 1]));
        } else {
          // Last row for this title crashed; move on to the next title on the
          // next boot (or clear if this was the last title).
          if (i + 1 < 2)
            SaveResume(i, 6, passed, total);
          else
            ClearResume();
          _snprintf_s(line, sizeof(line), _TRUNCATE,
                      "DIAGNOSIS: %s %s failed early (code=0x%08lx%s) - the "
                      "last configuration for this title. %s\r\n\r\n",
                      g_targets[i].label, ModeLabel(kLadder[k]), g_lastExitCode,
                      g_lastCrashLine ? ", [crash] line in the log" : "",
                      i + 1 < 2
                          ? "Progress saved: relaunch the container and press "
                            "Run Tests to continue with the next title."
                          : "Relaunch the container before testing again.");
        }
        strcat_s(summary, sizeof(summary), line);
        stoppedForCrash = true;
        break;
      }
    }
    if (stoppedForCrash) break;
    if (diagnosis) {
      char line[320];
      _snprintf_s(line, sizeof(line), "DIAGNOSIS: %s %s\r\n\r\n",
                  g_targets[i].label, diagnosis);
      strcat_s(summary, sizeof(summary), line);
      ClearResume();
    }
  }

  DeleteTransientMarkers(g_root);
  {
    char d[MAX_PATH];
    _snprintf_s(d, sizeof(d), "%s\\age2_x1", g_root);
    DeleteTransientMarkers(d);
  }
  CleanupXrSession();  // final safety: leave the runtime flat after Run Tests

  char message[18000];
  _snprintf_s(message, sizeof(message),
              "AOEII-WXR self test (lean) - %d of %d passed (normal mode)\r\n"
              "root=%s  per-title wait=%ds  device=%s\r\n\r\n%s",
              passed, total, g_root, g_waitSeconds,
              g_onDevice ? "yes" : "no", summary);

  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), "%s\\selftest_summary.txt", g_root);
  HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h != INVALID_HANDLE_VALUE) {
    DWORD n = 0;
    WriteFile(h, message, (DWORD)strlen(message), &n, NULL);
    CloseHandle(h);
  }
  OutputDebugStringA(message);

  // Short completion note for the launcher's popup: the headline result and
  // any DIAGNOSIS lines, not the whole per-run report (still in
  // selftest_summary.txt). Written last, as the run's final act.
  {
    char fin[2048];
    _snprintf_s(fin, sizeof(fin), _TRUNCATE,
                "AOEII-WXR self test finished\r\n"
                "%d of %d titles passed (normal mode)\r\n"
                "device=%s  per-title wait=%ds\r\n",
                passed, total, g_onDevice ? "yes" : "no", g_waitSeconds);
    if (stoppedForCrash)
      strcat_s(fin, sizeof(fin),
               "Progress saved: relaunch the container and press Run Tests "
               "to continue.\r\n");
    const char* p = summary;
    while ((p = strstr(p, "DIAGNOSIS:")) != NULL) {
      const char* nl = strchr(p, '\r');
      if (!nl) nl = strchr(p, '\n');
      const size_t len = nl ? (size_t)(nl - p) : strlen(p);
      if (len + 4 < sizeof(fin) - strlen(fin)) {
        strncat_s(fin, sizeof(fin), p, len);
        strcat_s(fin, sizeof(fin), "\r\n");
      }
      p += 10;
    }
    strcat_s(fin, sizeof(fin), "Full report: selftest_summary.txt\r\n");

    _snprintf_s(path, sizeof(path), "%s\\test_finished.txt", g_root);
    HANDLE fh = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (fh != INVALID_HANDLE_VALUE) {
      DWORD n = 0;
      WriteFile(fh, fin, (DWORD)strlen(fin), &n, NULL);
      CloseHandle(fh);
    }
  }
  return (total > 0 && passed == total) ? 0 : 1;
}
