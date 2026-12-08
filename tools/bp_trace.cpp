// bp_trace - one-shot breakpoint tracer for empires2.exe startup diagnosis.
//
// Launches the target under DEBUG_ONLY_THIS_PROCESS, plants one-shot INT3
// breakpoints at the graphics-init gates in sub_45E5E0 (empires2 preferred
// VAs; relocated by the actual exe load base), logs registers at each hit,
// and at the MessageBoxA callsite reads the dialog caption/text straight
// off the target stack. One-shot: each breakpoint is restored and removed
// on first hit (init gates execute once).
//
// Build (x86, matches target bitness):
//   cl /nologo /MT /W4 bp_trace.cpp /Fe:bp_trace.exe
//
// Usage: bp_trace.exe <exePath> <workDir> [timeoutSeconds]
//
// Written 2026-12-07 for the parked empires2.exe startup failure
// ("Could not initialize graphics system"). Addresses are for the
// test-copy empires2.exe (image base 0x400000).

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct Bp {
  DWORD va;          // preferred VA
  const char* name;
  BYTE orig;
  DWORD addr;        // relocated VA (base + va - 0x400000)
  bool armed;
  bool isMessageBox;
  bool isBppCheck;
};

static Bp g_bps[] = {
  {0x0045E65B, "DirectDrawCreate.ret", 0, 0, false, false, false},
  {0x0045E682, "ModeEnum45E040.ret", 0, 0, false, false, false},
  {0x0045E698, "CoopLevelNormal.ret", 0, 0, false, false, false},
  {0x0045E6D4, "GetDisplayMode.ret", 0, 0, false, false, false},
  {0x0045E6EA, "BppCheck.cmp(eax=descBpp?)", 0, 0, false, false, true},
  {0x0045E711, "CoopLevelFullscreen.ret", 0, 0, false, false, false},
  {0x0045E741, "SetDisplayMode8bpp.ret", 0, 0, false, false, false},
  {0x0045E7C9, "CallSlot14.ret", 0, 0, false, false, false},
  {0x0045E808, "CallSlot10.ret", 0, 0, false, false, false},
  {0x0045E82F, "CallSlot20.ret", 0, 0, false, false, false},
  {0x0045E850, "Call45EC00.ret", 0, 0, false, false, false},
  {0x0045E889, "CallSlot2C.ret", 0, 0, false, false, false},
  {0x0047885F, "MessageBoxA.call", 0, 0, false, true, false},
};
static const int kBpCount = (int)(sizeof(g_bps) / sizeof(g_bps[0]));

static HANDLE g_proc = NULL;
static HANDLE g_thread = NULL;

static bool ReadMem(DWORD addr, void* buf, SIZE_T len) {
  SIZE_T got = 0;
  return ReadProcessMemory(g_proc, (LPCVOID)(DWORD_PTR)addr, buf, len, &got) &&
         got == len;
}

static bool WriteMem(DWORD addr, const void* buf, SIZE_T len) {
  DWORD oldProt = 0;
  if (!VirtualProtectEx(g_proc, (LPVOID)(DWORD_PTR)addr, len,
                        PAGE_EXECUTE_READWRITE, &oldProt))
    return false;
  SIZE_T put = 0;
  BOOL ok = WriteProcessMemory(g_proc, (LPVOID)(DWORD_PTR)addr, buf, len, &put);
  DWORD dummy = 0;
  VirtualProtectEx(g_proc, (LPVOID)(DWORD_PTR)addr, len, oldProt, &dummy);
  return ok && put == len;
}

static void ReadAnsiString(DWORD addr, char* out, size_t cap) {
  out[0] = 0;
  if (!addr) return;
  char buf[1024];
  SIZE_T got = 0;
  if (ReadProcessMemory(g_proc, (LPCVOID)(DWORD_PTR)addr, buf, sizeof(buf) - 1, &got)) {
    size_t n = 0;
    while (n < got && buf[n]) ++n;
    if (n >= cap) n = cap - 1;
    memcpy(out, buf, n);
    out[n] = 0;
  }
}

int main(int argc, char** argv) {
  if (argc < 3) {
    printf("usage: bp_trace.exe <exePath> <workDir> [timeoutSec]\n");
    return 2;
  }
  const char* exePath = argv[1];
  const char* workDir = argv[2];
  const DWORD timeoutSec = (argc > 3) ? (DWORD)atol(argv[3]) : 90;

  STARTUPINFOW si;
  ZeroMemory(&si, sizeof(si));
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi;
  ZeroMemory(&pi, sizeof(pi));

  {
    // Real launch with wide strings (paths may contain spaces).
    wchar_t wexe[MAX_PATH], wdir[MAX_PATH], wcmd[MAX_PATH * 2];
    MultiByteToWideChar(CP_ACP, 0, exePath, -1, wexe, MAX_PATH);
    MultiByteToWideChar(CP_ACP, 0, workDir, -1, wdir, MAX_PATH);
    _snwprintf_s(wcmd, sizeof(wcmd) / sizeof(wchar_t), _TRUNCATE, L"\"%s\"", wexe);
    if (!CreateProcessW(wexe, wcmd, NULL, NULL, FALSE,
                        DEBUG_ONLY_THIS_PROCESS, NULL, wdir, &si, &pi)) {
      printf("CreateProcess failed gle=%lu\n", GetLastError());
      return 3;
    }
  }
  g_proc = pi.hProcess;
  g_thread = pi.hThread;
  printf("launched pid=%lu\n", pi.dwProcessId);
  fflush(stdout);

  DWORD exeBase = 0;
  DWORD deadline = GetTickCount() + timeoutSec * 1000;
  bool done = false;

  while (!done) {
    if (GetTickCount() > deadline) {
      printf("TIMEOUT - terminating\n");
      TerminateProcess(g_proc, 2);
      break;
    }
    DEBUG_EVENT de;
    ZeroMemory(&de, sizeof(de));
    if (!WaitForDebugEvent(&de, 500)) continue;

    DWORD cont = DBG_CONTINUE;
    switch (de.dwDebugEventCode) {
      case CREATE_PROCESS_DEBUG_EVENT:
        exeBase = (DWORD)(DWORD_PTR)de.u.CreateProcessInfo.lpBaseOfImage;
        printf("exe base = 0x%08lx\n", exeBase);
        fflush(stdout);
        // Plant breakpoints (slide from preferred 0x400000).
        for (int i = 0; i < kBpCount; ++i) {
          Bp& b = g_bps[i];
          b.addr = b.va - 0x400000 + exeBase;
          if (!ReadMem(b.addr, &b.orig, 1)) {
            printf("BP %s: read orig failed at 0x%08lx\n", b.name, b.addr);
            continue;
          }
          BYTE cc = 0xCC;
          if (WriteMem(b.addr, &cc, 1)) {
            b.armed = true;
            printf("BP armed %s @0x%08lx orig=%02x\n", b.name, b.addr, b.orig);
          } else {
            printf("BP %s: write failed\n", b.name);
          }
        }
        fflush(stdout);
        break;

      case EXCEPTION_DEBUG_EVENT: {
        const EXCEPTION_RECORD& er = de.u.Exception.ExceptionRecord;
        if (er.ExceptionCode == EXCEPTION_BREAKPOINT) {
          CONTEXT ctx;
          ZeroMemory(&ctx, sizeof(ctx));
          ctx.ContextFlags = CONTEXT_FULL;
          // Thread handle: use the event's thread if we have it.
          HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, de.dwThreadId);
          if (!th) th = g_thread;
          if (GetThreadContext(th, &ctx)) {
            DWORD hit = ctx.Eip - 1;
            for (int i = 0; i < kBpCount; ++i) {
              Bp& b = g_bps[i];
              if (!b.armed || b.addr != hit) continue;
              printf("\nHIT %s @0x%08lx\n", b.name, hit);
              printf("  eax=0x%08lx ebx=0x%08lx ecx=0x%08lx edx=0x%08lx "
                     "esi=0x%08lx edi=0x%08lx ebp=0x%08lx esp=0x%08lx\n",
                     ctx.Eax, ctx.Ebx, ctx.Ecx, ctx.Edx, ctx.Esi, ctx.Edi,
                     ctx.Ebp, ctx.Esp);
              if (b.isBppCheck) {
                DWORD v = 0;
                if (ReadMem(ctx.Esp + 0x64, &v, 4))
                  printf("  [esp+64h] = 0x%08lx (%lu)\n", v, v);
              }
              if (b.isMessageBox) {
                DWORD args[4] = {0};
                ReadMem(ctx.Esp, args, sizeof(args));
                char text[1024], cap[1024];
                ReadAnsiString(args[1], text, sizeof(text));
                ReadAnsiString(args[2], cap, sizeof(cap));
                printf("  MessageBox hWnd=0x%08lx lpText=0x%08lx lpCaption=0x%08lx uType=0x%08lx\n",
                       args[0], args[1], args[2], args[3]);
                printf("  CAPTION: %s\n", cap);
                printf("  TEXT: %s\n", text);
                printf("  edi(error/string id)=0x%08lx (%lu)\n", ctx.Edi, ctx.Edi);
                fflush(stdout);
                TerminateProcess(g_proc, 0);
                done = true;
              }
              // One-shot: restore original byte, rewind EIP, continue.
              WriteMem(b.addr, &b.orig, 1);
              b.armed = false;
              ctx.Eip = b.addr;
              SetThreadContext(th, &ctx);
              break;
            }
          }
          if (th != g_thread) CloseHandle(th);
        }
        break;
      }

      case OUTPUT_DEBUG_STRING_EVENT: {
        char buf[1024];
        DWORD n = de.u.DebugString.lpDebugStringData
                      ? de.u.DebugString.nDebugStringLength : 0;
        if (n && n < sizeof(buf) &&
            ReadMem((DWORD)(DWORD_PTR)de.u.DebugString.lpDebugStringData, buf, n)) {
          buf[n] = 0;
          printf("DBGOUT: %s", buf);
        }
        break;
      }

      case EXIT_PROCESS_DEBUG_EVENT:
        printf("\nprocess exited code=%lu\n", de.u.ExitProcess.dwExitCode);
        done = true;
        break;

      default:
        break;
    }
    ContinueDebugEvent(de.dwProcessId, de.dwThreadId, cont);
    fflush(stdout);
  }

  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  printf("bp_trace done\n");
  return 0;
}
