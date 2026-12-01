#include "table.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../log.h"

namespace wxr {
namespace {

// Eye height 1.50 m: the owner's decision (QC 2026-11-30). It was 1.60 while the
// table was being placed; 1.50 is the shipping default and what the launcher
// writes into aoe2wxr_table.txt.
TableGeom g_table = {1.50f, 0.75f, 1.60f, 1.20f, 0.35f, 90.0f};
bool g_loaded = false;
FILETIME g_stamp = {0, 0};

void Apply(const char* key, const char* value) {
  const float v = (float)atof(value);
  if (v <= 0.0f && strcmp(key, "table_y") != 0) return;  // nonsense, keep

  if (strcmp(key, "eye_height") == 0)      g_table.eyeHeight = v;
  else if (strcmp(key, "table_y") == 0)    g_table.tableY = v;
  else if (strcmp(key, "table_w") == 0)    g_table.tableW = v;
  else if (strcmp(key, "table_d") == 0)    g_table.tableD = v;
  else if (strcmp(key, "table_near") == 0) g_table.tableNear = v;
  else if (strcmp(key, "fov_y") == 0)      g_table.fovY = v;
}

void Load() {
  g_loaded = true;

  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_table.txt", ModuleDir());

  HANDLE h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (h == INVALID_HANDLE_VALUE) {
    Log("table: no config, using defaults (eye=%.2f y=%.2f w=%.2f d=%.2f "
        "near=%.2f fov=%.0f)",
        g_table.eyeHeight, g_table.tableY, g_table.tableW, g_table.tableD,
        g_table.tableNear, g_table.fovY);
    return;
  }

  BY_HANDLE_FILE_INFORMATION info;
  if (GetFileInformationByHandle(h, &info)) g_stamp = info.ftLastWriteTime;

  char buf[1024];
  DWORD got = 0;
  ReadFile(h, buf, sizeof(buf) - 1, &got, NULL);
  CloseHandle(h);
  buf[got] = 0;

  // key=value per line; '#' starts a comment. Deliberately dumb.
  char* line = buf;
  while (line && *line) {
    char* nl = strpbrk(line, "\r\n");
    if (nl) *nl = 0;
    char* hash = strchr(line, '#');
    if (hash) *hash = 0;

    char* eq = strchr(line, '=');
    if (eq) {
      *eq = 0;
      char* k = line;
      char* v = eq + 1;
      while (*k == ' ' || *k == '\t') ++k;
      while (*v == ' ' || *v == '\t') ++v;
      char* ke = k + strlen(k);
      while (ke > k && (ke[-1] == ' ' || ke[-1] == '\t')) *--ke = 0;
      Apply(k, v);
    }
    line = nl ? nl + 1 : NULL;
  }

  Log("table: config loaded (eye=%.2f y=%.2f w=%.2f d=%.2f near=%.2f "
      "fov=%.0f)",
      g_table.eyeHeight, g_table.tableY, g_table.tableW, g_table.tableD,
      g_table.tableNear, g_table.fovY);
}

}  // namespace

const TableGeom& Table() {
  char path[MAX_PATH];
  _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aoe2wxr_table.txt",
              ModuleDir());

  if (!g_loaded) {
    Load();
    return g_table;
  }

  // Re-read when the file's timestamp moves, so tuning is live.
  WIN32_FILE_ATTRIBUTE_DATA fad;
  if (GetFileAttributesExA(path, GetFileExInfoStandard, &fad)) {
    if (CompareFileTime(&fad.ftLastWriteTime, &g_stamp) != 0) {
      g_stamp = fad.ftLastWriteTime;
      Load();
    }
  }
  return g_table;
}

}  // namespace wxr
