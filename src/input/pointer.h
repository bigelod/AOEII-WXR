// AOEII-WXR - the laser pointer: ray from a controller, onto the table, to a
// game pixel.
//
// The maths is the part worth getting right, because everything the pointer
// does later (selection, dragging a box, hitting the HUD) is the same ray
// against a different surface.
//
// Ownership (the owner's rule, 2026-11-29): exactly one controller is the
// pointer at a time, and it is "whichever one is pressing the trigger or grip".
// A held button keeps ownership, so a drag cannot be stolen mid-gesture - the
// same rule Stage 7 requires and for the same reason.
//
// Coordinates: the ray is built in the SAME space as the table (metres, Y up,
// +Z away from the player, left-handed), so there is one conversion and no
// frame-of-reference trap. XrApi hand positions are head-centred, so the eye
// height from the table config is what puts them in the room.

#pragma once

namespace wxr {

struct PointerHit {
  bool valid;       // the ray met the table
  int hand;         // 0 left, 1 right, -1 none
  float world[3];   // hit point, metres, our table space
  float u, v;       // table UV, 0..1 (v=0 at the FAR edge)
  int px, py;       // game pixel in the backbuffer
};

// Call once per frame, before drawing. Cheap; does no I/O.
void PointerUpdate();

// Latest hit. Stays valid from the last frame in which the ray met the table -
// a cursor that freezes is better than one that jumps (the same rule as a
// dropped pose).
const PointerHit& Pointer();

// The backbuffer size, so UVs can become pixels. Called by the render layer
// when the texture is (re)created.
void PointerSetFrameSize(unsigned w, unsigned h);

}  // namespace wxr
