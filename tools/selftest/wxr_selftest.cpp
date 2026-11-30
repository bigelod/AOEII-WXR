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
#include <string.h>

namespace {

char g_root[MAX_PATH] = {0};
const int kWaitSeconds = 120;

volatile LONG g_exitFail = 0;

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

void BuildPath(char* out, size_t cap, const char* rel) {
  _snprintf_s(out, cap, _TRUNCATE, "%s\\%s", g_root, rel);
}

void SetMarker(const char* name, bool on) {
  char p[MAX_PATH];
  BuildPath(p, sizeof(p), name);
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
            char* report, size_t cap) {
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

  SetMarker("aoe2wxr_passive.txt", passive);
  SetMarker("aoe2wxr_nohooks.txt", nohooks);
  SetMarker("aoe2wxr_nodraw.txt", nodraw);

  STARTUPINFOA si;
  ZeroMemory(&si, sizeof(si));
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi;
  ZeroMemory(&pi, sizeof(pi));

  if (!CreateProcessA(exe, NULL, NULL, NULL, FALSE, 0, NULL, dir, &si, &pi)) {
    SetMarker("aoe2wxr_passive.txt", false);
    SetMarker("aoe2wxr_nohooks.txt", false);
    SetMarker("aoe2wxr_nodraw.txt", false);
    _snprintf_s(report, cap, _TRUNCATE,
                "%s [%s]: COULD NOT START (err %lu)\r\n", t.label,
                passive ? "MOD OFF" : "MOD ON", GetLastError());
    return false;
  }

  const DWORD deadline = GetTickCount() + (DWORD)kWaitSeconds * 1000;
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
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  Sleep(400);

  SetMarker("aoe2wxr_passive.txt", false);
  SetMarker("aoe2wxr_nohooks.txt", false);
  SetMarker("aoe2wxr_nodraw.txt", false);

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
  const bool windowed = Has(text, "CreateDevice:") && Has(text, "windowed=1");
  const bool drew = Has(text, "composite:");
  const int hooks = CountOccurrences(text, "CreateDevice hook=1");
  const int creates = CountOccurrences(text, "CreateDevice:");

  // Expected shape per configuration.
  bool ok = device && present && alive && isPassive == passive;
  if (!passive) {
    ok = ok && windowed && creates < 10;
    ok = ok && (nohooks ? hooks == 0 : hooks == 1);
    ok = ok && (nodraw ? !drew : true);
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
  _snprintf_s(mode, sizeof(mode), _TRUNCATE, "%s%s%s",
              passive ? "MOD OFF" : "MOD ON", nohooks ? " + nohooks" : "",
              nodraw ? " + nodraw" : "");

  _snprintf_s(report, cap, _TRUNCATE,
              "%s  [%s]\r\n"
              "  dll loaded ............ %s\r\n"
              "  passive mode .......... %s\r\n"
              "  device created ........ %s\r\n"
              "  borderless (windowed=1) %s\r\n"
              "  hooks installed ....... %d\r\n"
              "  CreateDevice lines .... %d%s\r\n"
              "  our drawing ........... %s\r\n"
              "  frames presented ...... %s\r\n"
              "  survived .............. %s\r\n",
              t.label, mode, "PASS",
              passive ? (isPassive ? "PASS" : "FAIL EXPECTED PASSIVE")
                      : (isPassive ? "FAIL (should be active)" : "PASS"),
              device ? "PASS" : "FAIL", windowed ? "PASS" : "FAIL", hooks,
              creates, creates < 10 ? "" : "  <-- RECURSION",
              drew ? "PASS" : "n/a", present ? "PASS" : "FAIL",
              alive ? "PASS" : "CRASHED");

  // Human report, appended AFTER the text above so it survives.
  if (InterlockedExchange(&g_exitFail, 0)) {
    strncat_s(report, cap,
              "  USER REPORTED: could not click EXIT (A+X held)\r\n", _TRUNCATE);
    ok = false;  // a run the player could not leave is not a pass
  }

  return ok;
}

}  // namespace

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
  GetModuleFileNameA(NULL, g_root, MAX_PATH);
  char* slash = strrchr(g_root, '\\');
  if (slash) *slash = 0;

  const int answer = MessageBoxA(
      NULL,
      "Warning: this will rapidly test Age of Empires II and (if present)\n"
      "Age of Empires II: The Conquerors, four times each, for WinlatorXR\n"
      "mod development.\n\n"
      "Each run is left up to 120 seconds; close the game yourself to move\n"
      "on sooner, otherwise it is closed for you.\n\n"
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
    bool passive, nohooks, nodraw;
  };
  const Mode modes[4] = {
      {false, false, false},  // MOD ON
      {false, true, false},   // MOD ON + nohooks
      {false, false, true},   // MOD ON + nodraw
      {true, false, false},   // MOD OFF
  };

  char summary[16384];
  summary[0] = 0;
  int passed = 0, total = 0;

  for (int i = 0; i < 2; ++i) {
    char exe[MAX_PATH];
    BuildPath(exe, sizeof(exe), g_targets[i].relExe);
    if (!FileExists(exe)) {
      strcat_s(summary, sizeof(summary),
               "one title not installed - skipped\r\n\r\n");
      continue;
    }
    for (int m = 0; m < 4; ++m) {
      char report[1600];
      const bool ok = RunOne(g_targets[i], modes[m].passive, modes[m].nohooks,
                             modes[m].nodraw, report, sizeof(report));
      strcat_s(summary, sizeof(summary), report);
      strcat_s(summary, sizeof(summary), "\r\n");
      ++total;
      if (ok) ++passed;
    }
  }

  char message[17000];
  _snprintf_s(message, sizeof(message), _TRUNCATE,
              "Self test finished.  %d of %d configurations passed\r\n\r\n%s",
              passed, total, summary);
  MessageBoxA(NULL, message, "AOEII-WXR self test", MB_OK);
  return 0;
}
