// AOEII-WXR - the room, in metres, in one place.
//
// These are the numbers a human tunes by looking at the table, so they live in
// a text file next to the DLL rather than in the binary:
//
//   aoe2wxr_table.txt
//     eye_height=1.60     metres, floor to eyes (XrApi positions are
//                         HEAD-CENTRED, so there is no floor in the data)
//     table_y=0.75        table surface height
//     table_w=1.60        across, +/- half
//     table_near=0.35     nearest edge, metres in front of the player
//     table_d=1.20        depth, away from the player
//     fov_y=90            vertical field of view, degrees
//
// Missing file, missing key or nonsense value = the default, logged once. The
// file is re-read when it changes, so tuning never needs a rebuild.

#pragma once

namespace wxr {

struct TableGeom {
  float eyeHeight;
  float tableY;
  float tableW;
  float tableD;
  float tableNear;
  float fovY;
};

// Loads on first use and whenever the file's timestamp changes.
const TableGeom& Table();

}  // namespace wxr
