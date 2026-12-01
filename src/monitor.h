// AOEII-WXR - which monitor the mod and its probe should use.
// See monitor.cpp for the selection order.

#pragma once

#include <windows.h>

namespace wxr {

struct MonitorPick {
  int x, y, w, h;
  bool primary;
  char label[64];
};

// Honours aoe2wxr_monitor.txt ("1920x1080", an index, or "primary"); otherwise
// prefers a 1920x1080 monitor, else the primary.
MonitorPick PickMonitor();

}  // namespace wxr