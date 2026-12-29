// AOEII-WXR - clear the test markers a crashed run may have left behind.
//
// Shared by the launcher and by the self test, because both start the game and
// both can be interrupted: a device that dies mid-run, a killed process, a
// removed USB stick. The markers they write are how the DLL is told what to do,
// so a stale one does not fail loudly - it silently changes the next run. A
// leftover aoe2wxr_nodraw.txt makes every run report "we drew nothing", a
// leftover aoe2wxr_nohooks.txt makes MOD ON look like MOD OFF, and a leftover
// aoe2wxr_freerun.txt turns the idle pump on when it should be off. Two minutes
// of confusion, every time, and the log never says why.
//
// ONLY transient markers are cleared. Anything that is a CHOICE - the roll
// sign, the monitor, the edge margin, the table config, spoof points, the
// flat/fullscreen controls - belongs to the player and is reported, not
// deleted. aoe2wxr_roll.txt is the interesting one: the self test changes it
// while answering the roll question, so it is left in place but named in the
// log, where a stale value is visible instead of silent.

#pragma once

#include <windows.h>
#include <stdio.h>
#include <string.h>

namespace aoe2wxr {

// Markers that must never outlive a run. Keep this list to files written by the
// harness or by a diagnostic probe; a file a person edits on purpose does not
// belong here.
inline int ClearStaleTestMarkers(const char* dir, char* names, size_t cap) {
  static const char* kTransient[] = {
      "aoe2wxr_freerun.txt",     // idle pump: changes the frame clock
      "aoe2wxr_passive.txt",     // log-only: no table, no pointer
      "aoe2wxr_nohooks.txt",     // hooks off: proves nothing about MOD ON
      "aoe2wxr_nodraw.txt",      // drawing off: "our drawing: none"
      "aoe2wxr_noprobe.txt",     // no magenta probe window
      "aoe2wxr_probe.txt",       // create the probe
      "aoe2wxr_canvas.txt",      // canvas override
      "aoe2wxr_verbose.txt",     // per-frame logging
      "aoe2wxr_nofocus.txt",     // the game must take focus for a real run
      "aoe2wxr_clicks.txt",      // replays clicks at start-up
      "aoe2wxr_keytest.txt",     // keyboard delivery probe
      "aoe2wxr_redtest.txt",     // sync pixel probe
      "aoe2wxr_noskip.txt",      // no intro skip: the menus never arrive
      "aoe2wxr_stateblock.txt",  // per-frame state save/restore
      "aoe2wxr_census.txt",      // S2 census hooks (marker-gated at startup)
      "aoe2wxr_noxr.txt",        // diagnostic: skip XR client (age2_x1 bisect)
      "aoe2wxr_nopump.txt",      // diagnostic: skip idle pump (age2_x1 bisect)
      "aoe2wxr_selection.txt",   // test override: selection count for pc_test
  };
  if (names && cap) names[0] = 0;
  int removed = 0;
  for (int i = 0; i < (int)(sizeof(kTransient) / sizeof(kTransient[0])); ++i) {
    char p[MAX_PATH];
    _snprintf_s(p, sizeof(p), _TRUNCATE, "%s\\%s", dir, kTransient[i]);
    if (GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES) continue;
    if (!DeleteFileA(p)) continue;
    ++removed;
    if (names && cap) {
      const size_t used = strlen(names);
      if (used + strlen(kTransient[i]) + 2 < cap) {
        if (used) strcat_s(names, cap, " ");
        strcat_s(names, cap, kTransient[i]);
      }
    }
  }
  return removed;
}

// Settings that are deliberately NOT cleared, so the log shows what was in
// force. A stale value here is then visible rather than silent.
inline void DescribeSettings(const char* dir, char* out, size_t cap) {
  static const char* kSettings[] = {
      "aoe2wxr_roll.txt",        // roll sign
      "aoe2wxr_monitor.txt",     // chosen monitor
      "aoe2wxr_edgemargin.txt",  // pointer edge margin
      "aoe2wxr_table.txt",       // table geometry/placement
      "aoe2wxr_spoof.txt",       // pointer spoof points
      "aoe2wxr_flat.txt",        // force the 2D control presentation
      "aoe2wxr_fullscreen.txt",  // force the full-screen fallback
      "aoe2wxr_analysis.txt",    // opt-in mod status snapshot for analysis
  };
  if (out && cap) out[0] = 0;
  bool first = true;
  for (int i = 0; i < (int)(sizeof(kSettings) / sizeof(kSettings[0])); ++i) {
    char p[MAX_PATH];
    _snprintf_s(p, sizeof(p), _TRUNCATE, "%s\\%s", dir, kSettings[i]);
    if (GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES) continue;
    const size_t used = strlen(out);
    if (used + strlen(kSettings[i]) + 3 >= cap) break;
    if (!first) strcat_s(out, cap, ", ");
    strcat_s(out, cap, kSettings[i]);
    first = false;
  }
}

}  // namespace aoe2wxr
