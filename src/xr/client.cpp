#include "client.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <string.h>

#include "../log.h"

namespace wxr {
namespace {

XrState g_state;
char g_dir[MAX_PATH] = {0};
SOCKET g_recv = INVALID_SOCKET;
volatile LONG g_run = 0;
volatile LONG g_packets = 0;
volatile LONG g_parseFailures = 0;
DWORD g_lastRawLog = 0;
DWORD g_lastButtonLog = 0;

const USHORT kPosePort = 7872;   // 7873 is a duplicate, not a fallback
const USHORT kOutPort = 7278;
const DWORD kRawLogEveryMs = 5000;

void WriteText(const char* path, const char* text) {
  HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) {
    Log("xr: could not write %s err=%lu", path, GetLastError());
    return;
  }
  DWORD n = 0;
  WriteFile(h, text, (DWORD)strlen(text), &n, NULL);
  CloseHandle(h);
}

void Normalise(float q[4]) {
  const float n2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3];
  if (n2 < 1e-12f) {
    q[0] = q[1] = q[2] = 0.0f;
    q[3] = 1.0f;
    return;
  }
  const float inv = 1.0f / (float)sqrt(n2);
  q[0] *= inv;
  q[1] *= inv;
  q[2] *= inv;
  q[3] *= inv;
}

// One token at a time, tolerant of extra whitespace and of trailing tokens we
// do not recognise - the format gains fields at the end between versions and a
// strict parser rejects packets it could have used.
const char* NextToken(const char* p, char* out, size_t cap) {
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
  if (!*p) return NULL;
  size_t n = 0;
  while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
    if (n + 1 < cap) out[n++] = *p;
    ++p;
  }
  out[n] = 0;
  return p;
}

// client <28 floats> <frame id> <bool string> <HMD name>
bool Parse(const char* text) {
  char tok[128];

  const char* p = NextToken(text, tok, sizeof(tok));
  if (!p) return false;
  // The token is a PREFIX: a real capture reads client0, not client.
  if (_strnicmp(tok, "client", 6) != 0) return false;

  float v[29];
  for (int i = 0; i < 29; ++i) {
    p = NextToken(p, tok, sizeof(tok));
    if (!p) return false;
    char* end = NULL;
    v[i] = strtof(tok, &end);
    if (end == tok) return false;  // not a number
  }

  XrState s;
  ZeroMemory(&s, sizeof(s));
  for (int i = 0; i < 4; ++i) {
    s.left.q[i] = v[0 + i];
    s.right.q[i] = v[9 + i];
    s.hmd.q[i] = v[18 + i];
  }
  s.stickLeft[0] = v[4];
  s.stickLeft[1] = v[5];
  s.stickRight[0] = v[13];
  s.stickRight[1] = v[14];
  for (int i = 0; i < 3; ++i) {
    s.left.p[i] = v[6 + i];
    s.right.p[i] = v[15 + i];
    s.hmd.p[i] = v[22 + i];
  }
  s.ipd = v[25];
  s.fovX = v[26];
  s.fovY = v[27];
  s.frameId = (int)v[28];

  p = NextToken(p, tok, sizeof(tok));
  if (!p) return false;
  strncpy_s(s.buttons, sizeof(s.buttons), tok, _TRUNCATE);
  s.buttonCount = (int)strlen(s.buttons);

  p = NextToken(p, tok, sizeof(tok));
  strncpy_s(s.hmdName, sizeof(s.hmdName), p ? tok : "META", _TRUNCATE);

  // Unconditionally, on every packet: tester quaternions are routinely several
  // percent long and that reads as asymmetric hands.
  Normalise(s.left.q);
  Normalise(s.right.q);
  Normalise(s.hmd.q);

  s.valid = true;
  s.lastPacketMs = GetTickCount();

  const bool buttonsChanged = !g_state.valid ||
                              strcmp(g_state.buttons, s.buttons) != 0;

  g_state = s;

  if (buttonsChanged) {
    const DWORD now = GetTickCount();
    // Normal level, but rate-limited: this is the artefact the button table is
    // built from at Checkpoint 4, and it must be visible without the verbose
    // flag being discovered first.
    if (now - g_lastButtonLog > 200) {
      g_lastButtonLog = now;
      Log("xr: buttons=%s (%d chars)", g_state.buttons, g_state.buttonCount);
    }
  }
  return true;
}

DWORD WINAPI RecvThread(LPVOID) {
  char buf[2048];
  while (InterlockedCompareExchange(&g_run, 1, 1) == 1) {
    // 50 ms select keeps shutdown prompt without polling hard.
    fd_set rd;
    FD_ZERO(&rd);
    FD_SET(g_recv, &rd);
    timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 50000;
    const int ready = select(0, &rd, NULL, NULL, &tv);
    if (ready <= 0) continue;

    sockaddr_in from;
    int fromLen = sizeof(from);
    const int n = recvfrom(g_recv, buf, sizeof(buf) - 1, 0, (sockaddr*)&from,
                           &fromLen);
    if (n <= 0) continue;
    buf[n] = 0;

    const long count = InterlockedIncrement(&g_packets);
    if (count == 1) {
      Log("xr: first packet from %s:%u (%d bytes)", "127.0.0.1",
          (unsigned)ntohs(from.sin_port), n);
    }

    if (Parse(buf)) {
      const DWORD now = GetTickCount();
      if (Verbose() && now - g_lastRawLog > kRawLogEveryMs) {
        g_lastRawLog = now;
        Log("xr raw: %s", buf);
      }
    } else {
      const long bad = InterlockedIncrement(&g_parseFailures);
      if (bad <= 3 || Verbose())
        Log("xr: could not parse a %d-byte packet: %.120s", n, buf);
    }
  }
  return 0;
}

}  // namespace

const XrState& XrGetState() { return g_state; }

const char* XrHandshakeDir() { return g_dir; }

bool XrInit() {
  if (g_recv != INVALID_SOCKET) return true;
  Log("xr: init start (tid=%lu)", GetCurrentThreadId());

  // Z:\tmp\xr on a headset; otherwise <drive of our module>:\xrtemp. Derived,
  // never hardcoded - a desktop box may have no D: at all.
  const bool haveZ = GetFileAttributesA("Z:\\") != INVALID_FILE_ATTRIBUTES;
  if (haveZ) {
    strcpy_s(g_dir, sizeof(g_dir), "Z:\\tmp\\xr");
  } else {
    char module[MAX_PATH] = {0};
    GetModuleFileNameA(NULL, module, MAX_PATH);
    char drive[4] = {'C', ':', '\\', 0};
    if (module[0] && module[1] == ':') {
      drive[0] = module[0];
      drive[1] = ':';
    }
    _snprintf_s(g_dir, sizeof(g_dir), _TRUNCATE, "%sxrtemp", drive);
  }
  CreateDirectoryA(g_dir, NULL);

  WSADATA wsa;
  if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
    Log("xr: WSAStartup failed err=%d - no poses", WSAGetLastError());
    return false;
  }
  Log("xr: WSAStartup ok (tid=%lu ws2_32=%p wsock32=%p)", GetCurrentThreadId(),
      (void*)GetModuleHandleA("ws2_32.dll"),
      (void*)GetModuleHandleA("WSOCK32.dll"));

  // Fine-grained markers: the 2026-12-29 device crash was an access violation
  // in this thread between "WSAStartup ok" and "bind ok" (tid pinned by the
  // crash filter), so bracket every call in that stretch.
  Log("xr: socket() ->");
  g_recv = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  Log("xr: socket() returned %ld", (long)g_recv);
  if (g_recv == INVALID_SOCKET) {
    Log("xr: socket() failed err=%d", WSAGetLastError());
    return false;
  }

  sockaddr_in addr;
  ZeroMemory(&addr, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(kPosePort);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  Log("xr: bind modules mswsock=%p wshtcpip=%p ntdll=%p kernel32=%p",
      (void*)GetModuleHandleA("mswsock.dll"),
      (void*)GetModuleHandleA("wshtcpip.dll"),
      (void*)GetModuleHandleA("ntdll.dll"),
      (void*)GetModuleHandleA("kernel32.dll"));
  Log("xr: bind() -> fd=%ld port=%u len=%u", (long)g_recv,
      (unsigned)ntohs(addr.sin_port), (unsigned)sizeof(addr));
  const int br = bind(g_recv, (sockaddr*)&addr, sizeof(addr));
  Log("xr: bind() returned %d", br);
  if (br != 0) {
    const int berr = WSAGetLastError();
    Log("xr: bind %u failed err=%d - another client may hold it",
        (unsigned)kPosePort, berr);
    closesocket(g_recv);
    g_recv = INVALID_SOCKET;
    return false;
  }
  Log("xr: bind ok on %u", (unsigned)kPosePort);

  // We want VR, and we speak 0.5. Write after the runtime is up; it wipes this
  // directory at startup, and our DLL loads with the game, which is later.
  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\version", g_dir);
  WriteText(path, "0.5\r\n");
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\vr", g_dir);
  WriteText(path, "VR");

  // `system` is the cleanest "am I on a headset" test, and its absence just
  // means we are on a desktop.
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\system", g_dir);
  const bool haveSystem = GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
  if (haveSystem) {
    char sys[512] = {0};
    HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
      DWORD got = 0;
      ReadFile(h, sys, sizeof(sys) - 1, &got, NULL);
      CloseHandle(h);
      for (char* c = sys; *c; ++c)
        if (*c == '\r' || *c == '\n') *c = ' ';
      Log("xr: system='%s'", sys);
    }
  }

  Log("xr: handshake files written");
  InterlockedExchange(&g_run, 1);
  HANDLE t = CreateThread(NULL, 0, RecvThread, NULL, 0, NULL);
  if (t) CloseHandle(t);

  Log("xr: listening on 127.0.0.1:%u dir=%s system=%d", (unsigned)kPosePort,
      g_dir, haveSystem ? 1 : 0);

  // SendFirstFrame (Interstellar Marines' XRAPI.cs pattern): one outbound
  // packet right now, at client init, to awaken WinlatorXR before the first
  // Present. MODE_VR=0 here (menu state, as IM sends it); PresentFrame's
  // per-frame XrSendModes takes over from the first frame. Without this the
  // runtime sees no client until the first present, and a title whose
  // presents stop early (menu) may never wake it at all.
  XrSendModes(90.0f, 90.0f, false);
  Log("xr: first frame sent to awaken WinlatorXR");
  return true;
}

DWORD WINAPI XrInitThread(LPVOID) {
  // 2026-12-29 device logs: age2_x1 crashed inside bind() when the XR client
  // started at the first Present (~3.0 s), while the same call succeeds in
  // empires2 and age2_x1's own later Winsock use (skip thread, ~8 s) works.
  // Give age2_x1 three more seconds past its first Present before touching
  // Winsock on this thread, in case the game is still initialising its own
  // network stack at that moment. Logged so the next crash log shows the time.
  char lower[MAX_PATH];
  strncpy_s(lower, sizeof(lower), ModuleDir(), _TRUNCATE);
  CharLowerA(lower);
  if (strstr(lower, "age2_x1") != NULL) {
    Log("xr: age2_x1 init delayed 3000 ms (bind crash workaround test)");
    Sleep(3000);
  }
  XrInit();
  return 0;
}

// Deferred init: run XrInit on its own thread instead of inline in the
// Direct3DCreate9 export. Measured on device 2026-12-08: age2_x1 exits
// cleanly at ~2.1 s - exactly when Dd7to9 first calls our export - with
// no sdk log line, in every active configuration (bisect-proven: hooks
// and skip threads exonerated, passive boots). XrInit's WSAStartup/socket
// setup on the game's init thread is the remaining suspect (AoK survives
// the same call). A detached thread off the export stack cannot stall
// the game's device creation; poses simply start a moment later.
void XrInitAsync() {
  static volatile LONG started = 0;
  if (InterlockedCompareExchange(&started, 1, 0) != 0) return;
  HANDLE t = CreateThread(NULL, 0, XrInitThread, NULL, 0, NULL);
  if (t) {
    CloseHandle(t);
  } else {
    Log("xr: init thread failed err=%lu - initialising inline", GetLastError());
    XrInit();
  }
}

void XrSendModes(float fovXDeg, float fovYDeg, bool vr) {
  if (g_recv == INVALID_SOCKET) return;

  static SOCKET out = INVALID_SOCKET;
  if (out == INVALID_SOCKET) {
    out = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (out == INVALID_SOCKET) return;
  }

  // MODE_VR=1 (VR), MODE_3D=0 (mono) - the project's settled mode. FOV in
  // DEGREES and applied only above 1; a pair of tangents would be silently
  // ignored by the runtime.
  // <Lhap> <Rhap> <MODE_VR> <MODE_3D> <FOVx> <FOVy>. MODE_VR 1 = VR, 0 = off
  // (menus: flat, runtime sends no pose data, its own mouse works).
  char msg[96];
  _snprintf_s(msg, sizeof(msg), _TRUNCATE, "0 0 %d 0 %.2f %.2f", vr ? 1 : 0,
              fovXDeg, fovYDeg);

  sockaddr_in to;
  ZeroMemory(&to, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_port = htons(kOutPort);
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

  sendto(out, msg, (int)strlen(msg), 0, (sockaddr*)&to, sizeof(to));
}

void XrShutdown() {
  static volatile LONG once = 0;
  if (InterlockedCompareExchange(&once, 1, 0) != 0) return;
  const bool hadSocket = g_recv != INVALID_SOCKET;
  if (hadSocket) {
    // MODE_VR=0 drops the runtime out of immersive presentation back to its
    // flat window before we disappear (observed after Run Tests: the launcher
    // returned while the runtime was still in full PCVR mode).
    XrSendModes(90.0f, 90.0f, false);
  }
  int removed = 0;
  if (g_dir[0]) {
    char path[MAX_PATH];
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\vr", g_dir);
    if (DeleteFileA(path)) ++removed;
    _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\input_version", g_dir);
    if (DeleteFileA(path)) ++removed;
  }
  InterlockedExchange(&g_run, 0);
  if (hadSocket || removed)
    Log("xr: shutdown - MODE_VR=0 sent=%d handshake files removed=%d",
        hadSocket ? 1 : 0, removed);
}

}  // namespace wxr
