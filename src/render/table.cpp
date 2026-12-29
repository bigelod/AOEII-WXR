#include "table.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../log.h"

namespace wxr {
namespace {

// Eye height 1.50 m: the owner's decision (QC 2026-11-30). It was 1.60 while the
// table was being placed; 1.50 is the shipping default and what the shipped
// aoe2wxr_table.txt carries. The transform defaults are the identity: a
// config with no table_x/z/yaw/scale keys behaves exactly as before.
TableGeom g_table = {1.50f, 0.75f, 1.60f, 1.20f, 0.55f, 90.0f,
                     0.0f,  0.0f,  0.0f,  1.0f};
bool g_loaded = false;
FILETIME g_stamp = {0, 0};

void Apply(const char* key, const char* value) {
  const float v = (float)atof(value);

  // Signed transform keys first: zero and negatives are real values here,
  // which the guard below (written for the all-positive geometry keys)
  // would wrongly reject.
  if (strcmp(key, "table_x") == 0)   { g_table.tableX = v; return; }
  if (strcmp(key, "table_z") == 0)   { g_table.tableZ = v; return; }
  if (strcmp(key, "table_yaw") == 0) {
    g_table.tableYaw = v < -180.0f ? -180.0f : (v > 180.0f ? 180.0f : v);
    return;
  }
  if (strcmp(key, "table_scale") == 0) {
    if (v <= 0.0f) return;  // a zero-size table is unrecoverable: nonsense
    g_table.tableScale = v < 0.3f ? 0.3f : (v > 3.0f ? 3.0f : v);
    return;
  }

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
        "near=%.2f fov=%.0f x=%.2f z=%.2f yaw=%.1f scale=%.2f)",
        g_table.eyeHeight, g_table.tableY, g_table.tableW, g_table.tableD,
        g_table.tableNear, g_table.fovY, g_table.tableX, g_table.tableZ,
        g_table.tableYaw, g_table.tableScale);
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
      "fov=%.0f x=%.2f z=%.2f yaw=%.1f scale=%.2f)",
      g_table.eyeHeight, g_table.tableY, g_table.tableW, g_table.tableD,
      g_table.tableNear, g_table.fovY, g_table.tableX, g_table.tableZ,
      g_table.tableYaw, g_table.tableScale);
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

void TableSetTransform(float tableX, float tableY, float tableZ,
                       float tableYawDeg, float tableScale) {
  if (!g_loaded) Table();
  g_table.tableX = tableX;
  g_table.tableY = tableY;
  g_table.tableZ = tableZ;
  while (tableYawDeg > 180.0f) tableYawDeg -= 360.0f;
  while (tableYawDeg < -180.0f) tableYawDeg += 360.0f;
  g_table.tableYaw = tableYawDeg;
  g_table.tableScale =
      tableScale < 0.3f ? 0.3f : (tableScale > 3.0f ? 3.0f : tableScale);
}

}  // namespace wxr
