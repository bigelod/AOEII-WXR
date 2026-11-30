// AOEII-WXR - XrApi 0.5 InputAPI probe, VR-mode client.
//
// It behaves like the mod does: writes `version` = 0.5, receives poses and
// buttons on 7872, and sends `0 0 1 0 ...` (MODE_VR = 1) on 7278 so the
// runtime enters VR mode and suppresses its own mouse. That is the
// configuration we actually care about.
//
// Controller buttons from the packet drive InputAPI messages:
//
//   A -> M,true,false,false,false,false   left click
//   B -> M,false,true,false,false,false   right click
//   Y -> M,false,false,true,false,false   middle click
//   X -> M,false,false,false,true,false   scroll up, 500 ms later M,false,false,false,false,true  scroll down
//
// The same keys on a physical keyboard do the same thing, so this can be
// exercised on a desktop too. Everything goes to D:\mousetest.txt, blanked at
// start and flushed per line: the sandbox is killed, not shut down.

#include <winsock2.h>
#include <ws2tcpip.h>

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

HWND g_log = NULL;
HWND g_status = NULL;
char g_dir[MAX_PATH] = {0};
char g_logPath[MAX_PATH] = {0};
SOCKET g_rx = INVALID_SOCKET;
SOCKET g_tx = INVALID_SOCKET;
char g_buttons[32] = {0};
long g_packets = 0;
DWORD g_lastSend = 0;
bool g_prev[4] = {false, false, false, false};  // A, B, X, Y
bool g_connected = false;

const USHORT kPosePort = 7872;
const USHORT kOutPort = 7278;
const int kBtnA = 10, kBtnB = 11, kBtnX = 8, kBtnY = 9;

void Log(const char* fmt, ...) {
  char body[512];
  va_list ap;
  va_start(ap, fmt);
  _vsnprintf_s(body, sizeof(body), _TRUNCATE, fmt, ap);
  va_end(ap);

  SYSTEMTIME st;
  GetLocalTime(&st);
  char line[640];
  _snprintf_s(line, sizeof(line), _TRUNCATE, "[%02d:%02d:%02d] %s\r\n",
              st.wHour, st.wMinute, st.wSecond, body);

  if (g_logPath[0]) {
    HANDLE h = CreateFileA(g_logPath, FILE_APPEND_DATA, FILE_SHARE_READ, NULL,
                           OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h != INVALID_HANDLE_VALUE) {
      DWORD n = 0;
      WriteFile(h, line, (DWORD)lstrlenA(line), &n, NULL);
      FlushFileBuffers(h);
      CloseHandle(h);
    }
  }
  if (g_log) {
    const int len = GetWindowTextLengthA(g_log);
    SendMessageA(g_log, EM_SETSEL, (WPARAM)len, (LPARAM)len);
    SendMessageA(g_log, EM_REPLACESEL, FALSE, (LPARAM)line);
    SendMessageA(g_log, EM_SCROLLCARET, 0, 0);
  }
}

void WriteText(const char* path, const char* text) {
  HANDLE h = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                         CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) return;
  DWORD n = 0;
  WriteFile(h, text, (DWORD)lstrlenA(text), &n, NULL);
  CloseHandle(h);
}

bool SendTo(USHORT port, const char* line) {
  if (g_tx == INVALID_SOCKET) return false;
  sockaddr_in to;
  ZeroMemory(&to, sizeof(to));
  to.sin_family = AF_INET;
  to.sin_port = htons(port);
  to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  return sendto(g_tx, line, (int)lstrlenA(line), 0, (sockaddr*)&to,
                sizeof(to)) != SOCKET_ERROR;
}

void SendInputApi(const char* msg, const char* what) {
  g_lastSend = GetTickCount();
  const bool ok = SendTo(7728, msg);
  Log("INPUTAPI %-13s %s %s", what, msg, ok ? "" : "  <-- SEND FAILED");
  if (g_status) {
    char s[200];
    _snprintf_s(s, sizeof(s), _TRUNCATE, "last: %s  %s  (%s)", what, msg,
                ok ? "sent" : "FAILED");
    SetWindowTextA(g_status, s);
  }
}

void DoScrollPair() {
  SendInputApi("M,false,false,false,true,false", "scroll up");
  Sleep(500);
  SendInputApi("M,false,false,false,false,true", "scroll down");
}

DWORD WINAPI ScrollThread(LPVOID) {
  DoScrollPair();
  return 0;
}

void OnButton(const char* which) {
  if (_stricmp(which, "A") == 0) {
    SendInputApi("M,true,false,false,false,false", "left click");
  } else if (_stricmp(which, "B") == 0) {
    SendInputApi("M,false,true,false,false,false", "right click");
  } else if (_stricmp(which, "Y") == 0) {
    SendInputApi("M,false,false,true,false,false", "middle click");
  } else if (_stricmp(which, "X") == 0) {
    HANDLE t = CreateThread(NULL, 0, ScrollThread, NULL, 0, NULL);
    if (t) CloseHandle(t);
  }
}

// ---------------------------------------------------------------- XrApi in

bool Btn(const char* s, int i) {
  return s && i >= 0 && i < (int)strlen(s) && s[i] == 'T';
}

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

void HandlePacket(char* buf) {
  char tok[128];
  const char* p = NextToken(buf, tok, sizeof(tok));
  if (!p || _strnicmp(tok, "client", 6) != 0) return;

  for (int i = 0; i < 29; ++i) {
    p = NextToken(p, tok, sizeof(tok));
    if (!p) return;
  }
  p = NextToken(p, tok, sizeof(tok));  // bool string
  if (!p) return;

  ++g_packets;
  if (!g_connected) {
    g_connected = true;
    Log("XrAPI CONNECTED - first packet received (%ld bytes), buttons=%s",
        (long)strlen(buf), tok);
  }

  if (strcmp(g_buttons, tok) != 0) {
    strncpy_s(g_buttons, sizeof(g_buttons), tok, _TRUNCATE);

    // 3-6 and 14-17 are THUMBSTICK DIRECTIONS, held booleans - confirmed in
    // the XrApi UDP Tester (Form1.cs). They are the map-scroll input, and they
    // arrive as state, so nothing has to be pulsed.
    char sticks[64] = "";
    if (Btn(g_buttons, 5)) lstrcatA(sticks, "L-UP ");
    if (Btn(g_buttons, 6)) lstrcatA(sticks, "L-DOWN ");
    if (Btn(g_buttons, 3)) lstrcatA(sticks, "L-LEFT ");
    if (Btn(g_buttons, 4)) lstrcatA(sticks, "L-RIGHT ");
    if (Btn(g_buttons, 16)) lstrcatA(sticks, "R-UP ");
    if (Btn(g_buttons, 17)) lstrcatA(sticks, "R-DOWN ");
    if (Btn(g_buttons, 14)) lstrcatA(sticks, "R-LEFT ");
    if (Btn(g_buttons, 15)) lstrcatA(sticks, "R-RIGHT ");

    Log("XrAPI buttons=%s%s%s", g_buttons,
        sticks[0] ? "  sticks: " : "", sticks);
    if (g_status) SetWindowTextA(g_status, sticks[0] ? sticks : "sticks centred");
  }

  const bool a = Btn(g_buttons, kBtnA);
  const bool b = Btn(g_buttons, kBtnB);
  const bool x = Btn(g_buttons, kBtnX);
  const bool y = Btn(g_buttons, kBtnY);

  if (a && !g_prev[0]) OnButton("A");
  if (b && !g_prev[1]) OnButton("B");
  if (x && !g_prev[2]) OnButton("X");
  if (y && !g_prev[3]) OnButton("Y");
  g_prev[0] = a;
  g_prev[1] = b;
  g_prev[2] = x;
  g_prev[3] = y;
}

DWORD WINAPI RxThread(LPVOID) {
  char buf[2048];
  for (;;) {
    fd_set rd;
    FD_ZERO(&rd);
    FD_SET(g_rx, &rd);
    timeval tv;
    tv.tv_sec = 0;
    tv.tv_usec = 50000;
    if (select(0, &rd, NULL, NULL, &tv) <= 0) continue;

    sockaddr_in from;
    int len = sizeof(from);
    const int n = recvfrom(g_rx, buf, sizeof(buf) - 1, 0, (sockaddr*)&from, &len);
    if (n <= 0) continue;
    buf[n] = 0;
    HandlePacket(buf);
  }
}

void SetupXrApi() {
  const bool haveZ = GetFileAttributesA("Z:\\") != INVALID_FILE_ATTRIBUTES;
  if (haveZ)
    lstrcpynA(g_dir, "Z:\\tmp\\xr", MAX_PATH);
  else {
    char module[MAX_PATH] = {0};
    GetModuleFileNameA(NULL, module, MAX_PATH);
    char drive[4] = {'C', ':', '\\', 0};
    if (module[0] && module[1] == ':') {
      drive[0] = module[0];
      drive[1] = ':';
    }
    wsprintfA(g_dir, "%sxrtemp", drive);
  }
  CreateDirectoryA(g_dir, NULL);

  char path[MAX_PATH];
  wsprintfA(path, "%s\\version", g_dir);
  WriteText(path, "0.5\r\n");
  wsprintfA(path, "%s\\vr", g_dir);
  WriteText(path, "VR");
  wsprintfA(path, "%s\\input_version", g_dir);
  WriteText(path, "0.1");

  Log("handshake dir: %s%s", g_dir, haveZ ? "  (headset)" : "  (no Z:\\ - desktop)");

  g_rx = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  sockaddr_in addr;
  ZeroMemory(&addr, sizeof(addr));
  addr.sin_family = AF_INET;
  addr.sin_port = htons(kPosePort);
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  if (bind(g_rx, (sockaddr*)&addr, sizeof(addr)) != 0)
    Log("bind %u FAILED err=%d - another client may hold it", (unsigned)kPosePort,
        WSAGetLastError());
  else
    Log("listening for XrApi on 127.0.0.1:%u", (unsigned)kPosePort);

  HANDLE t = CreateThread(NULL, 0, RxThread, NULL, 0, NULL);
  if (t) CloseHandle(t);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  // The receive side: an injected click landing on this panel. Without this the
  // probe can only prove it SENT a message, never that a click happened - which
  // is the thing under test.
  if (msg == WM_LBUTTONDOWN || msg == WM_RBUTTONDOWN || msg == WM_MBUTTONDOWN ||
      msg == WM_MOUSEWHEEL) {
    const int x = (int)(short)LOWORD(lp);
    const int y = (int)(short)HIWORD(lp);

    const DWORD now = GetTickCount();
    const DWORD since = g_lastSend ? (now - g_lastSend) : 0xFFFFFFFF;
    const bool afterOurs = g_lastSend && since < 1500;

    if (msg == WM_MOUSEWHEEL) {
      Log("RECEIVED wheel %+d  %s", (int)(short)HIWORD(wp),
          afterOurs ? "<- from our INPUTAPI message" : "<- NOT from us");
    } else {
      Log("RECEIVED %s click at (%d,%d)  %s",
          msg == WM_LBUTTONDOWN ? "LEFT"
                                : (msg == WM_RBUTTONDOWN ? "RIGHT" : "MIDDLE"),
          x, y, afterOurs ? "<- from our INPUTAPI message" : "<- NOT from us");
    }
    return 0;
  }

  switch (msg) {
    case WM_TIMER:
      // MODE_VR = 1, MODE_3D = 0, FOV 104.5 - the mode the mod ships in. This
      // is what makes the runtime suppress its own mouse, which is why the
      // warp tests worked once that control was off.
      if (wp == 1) SendTo(kOutPort, "0 0 1 0 104.5 104.5");
      return 0;
    case WM_DESTROY:
      PostQuitMessage(0);
      return 0;
    default:
      return DefWindowProcA(hwnd, msg, wp, lp);
  }
}

}  // namespace

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR, int) {
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
  g_tx = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);

  // Log path: D:\mousetest.txt when D: exists, else beside the exe.
  // Always beside the exe. A container can have a D: that exists but points
  // somewhere the player cannot find, and an earlier build preferred it - which
  // is exactly how a log goes missing. The exe's own folder is the one place
  // that is always visible and always where the files were put.
  {
    char module[MAX_PATH] = {0};
    GetModuleFileNameA(NULL, module, MAX_PATH);
    char* slash = strrchr(module, '\\');
    if (slash) *slash = 0;
    _snprintf_s(g_logPath, sizeof(g_logPath), _TRUNCATE, "%s\\mousetest.txt",
                module);
  }
  {
    SYSTEMTIME st;
    GetLocalTime(&st);
    char hdr[256];
    _snprintf_s(hdr, sizeof(hdr), _TRUNCATE,
                "=== WXR XrApi InputAPI probe %04d-%02d-%02d %02d:%02d:%02d ===\r\n",
                st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    WriteText(g_logPath, hdr);
  }

  WNDCLASSA wc;
  ZeroMemory(&wc, sizeof(wc));
  wc.lpfnWndProc = WndProc;
  wc.hInstance = inst;
  wc.hCursor = LoadCursor(NULL, IDC_ARROW);
  wc.hbrBackground = (HBRUSH)GetStockObject(DKGRAY_BRUSH);
  wc.lpszClassName = "WXRXrProbe";
  RegisterClassA(&wc);

  const int SW = GetSystemMetrics(SM_CXSCREEN);
  const int SH = GetSystemMetrics(SM_CYSCREEN);
  HWND f = CreateWindowExA(WS_EX_TOPMOST, "WXRXrProbe",
                           "XrApi InputAPI probe", WS_POPUP, 0, 0, SW, SH, NULL,
                           NULL, inst, NULL);
  if (!f) return 1;



  SetupXrApi();
  Log("A=left B=right Y=middle X=scroll up+down; close with Alt+F4");

  SetTimer(f, 1, 16, NULL);
  ShowWindow(f, SW_SHOW);
  UpdateWindow(f);

  MSG msg;
  while (GetMessageA(&msg, NULL, 0, 0) > 0) {
    TranslateMessage(&msg);
    DispatchMessageA(&msg);
  }
  return 0;
}
