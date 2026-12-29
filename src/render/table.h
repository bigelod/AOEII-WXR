// AOEII-WXR - the room, in metres, in one place.
//
// These are the numbers a human tunes by looking at the table, so they live in
// a text file next to the DLL rather than in the binary:
//
//   aoe2wxr_table.txt
//     eye_height=1.50     metres, floor to eyes (XrApi positions are
//                         HEAD-CENTRED, so there is no floor in the data)
//     table_y=0.75        table surface height (the transform's Y position)
//     table_w=1.60        across, +/- half (before scale)
//     table_near=0.55     nearest edge, metres in front of the player
//     table_d=1.20        depth, away from the player (before scale)
//     fov_y=90            vertical field of view, degrees
//     table_x=0.00        transform: centre offset X, metres (signed)
//     table_z=0.00        transform: centre offset Z, metres (signed, +away)
//     table_yaw=0         transform: yaw about the table's up axis, degrees
//                         (signed; positive turns the far edge toward +X)
//     table_scale=1.0     transform: uniform scale of W and D about the
//                         centre (clamped 0.3..3.0 - a zero-size table is
//                         unrecoverable without a reset)
//
// The transform (x/y/z/yaw/scale) is where the table SITS in the room; the
// geometry keys are what the table IS. Defaults are the identity transform,
// so a config without the new keys behaves exactly as before this existed.
//
// Missing file, missing key or nonsense value = the default, logged once. The
// file is re-read when it changes, so tuning never needs a rebuild.

#pragma once

#include <math.h>

namespace wxr {

struct TableGeom {
  float eyeHeight;
  float tableY;
  float tableW;
  float tableD;
  float tableNear;
  float fovY;
  float tableX;      // centre offset, metres (room frame)
  float tableZ;      // centre offset, metres (room frame, +away from player)
  float tableYaw;    // degrees about +Y; + turns the far edge toward +X
  float tableScale;  // uniform, about the centre
};

// The table centre in room coordinates (metres, Y up, +Z away, left-handed
// as everywhere in the render layer). tableY is the centre's height because
// the table is horizontal - yaw only, never tilt.
inline void TableCentre(const TableGeom& t, float out[3]) {
  out[0] = t.tableX;
  out[1] = t.tableY;
  out[2] = t.tableNear + t.tableD * 0.5f + t.tableZ;
}

inline float TableHalfW(const TableGeom& t) {
  return t.tableW * t.tableScale * 0.5f;
}
inline float TableHalfD(const TableGeom& t) {
  return t.tableD * t.tableScale * 0.5f;
}

// Room (x,z) -> table-local (lx,lz), metres relative to the centre, BEFORE
// scale is applied to extents (lx/lz are compared against TableHalfW/D).
// Forward rotation (local -> room) is its transpose:
//   wx = cx + lx*cos + lz*sin ;  wz = cz - lx*sin + lz*cos
inline void TableToLocal(const TableGeom& t, float wx, float wz, float& lx,
                         float& lz) {
  float c[3];
  TableCentre(t, c);
  const float a = t.tableYaw * 0.0174532925f;
  const float cs = cosf(a), sn = sinf(a);
  const float dx = wx - c[0], dz = wz - c[2];
  lx = dx * cs - dz * sn;
  lz = dx * sn + dz * cs;
}

inline void TableToWorld(const TableGeom& t, float lx, float lz, float& wx,
                         float& wz) {
  float c[3];
  TableCentre(t, c);
  const float a = t.tableYaw * 0.0174532925f;
  const float cs = cosf(a), sn = sinf(a);
  wx = c[0] + lx * cs + lz * sn;
  wz = c[2] - lx * sn + lz * cs;
}

// Loads on first use and whenever the file's timestamp changes.
const TableGeom& Table();

// Live transform (border-grip manipulation). Runtime only: the config file is
// not rewritten until an explicit Save exists.
void TableSetTransform(float tableX, float tableY, float tableZ,
                       float tableYawDeg, float tableScale);

}  // namespace wxr
