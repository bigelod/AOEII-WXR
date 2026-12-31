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
// same rule Stage 7 requires and for the same reason. Strengthened
// 2026-12-07: only one hand can click at a time - while a press is held
// (armed or mid-drag) the other hand cannot start a click or a drag at all.
//
// Coordinates: the ray is built in the SAME space as the table (metres, Y up,
// +Z away from the player, left-handed), so there is one conversion and no
// frame-of-reference trap. XrApi hand positions are head-centred, so the eye
// height from the table config is what puts them in the room.

#pragma once

namespace wxr {

// What the ray is pointing at. The owner's rules (2026-12-07): click-and-
// drag is possible only when pointing at the GROUND (the table); a press on
// a sprite - trees, rocks, berries, animals, buildings, military,
// villagers - is a click only, never a drag. A drag begun on the ground
// continues along the ground (ray ∩ table plane) for as long as the button
// is held, until released - sprites crossed on the way do not interrupt it.
// The mouse is stopped at the borders even during a drag (the edge margin),
// so a drag to the table's edge cannot scroll the screen. Today every hit
// is ground (there are no billboards yet); Stage 11's billboard hit test
// sets kSurfaceSprite where its nearest-hit-wins picking stops at a sprite
// instead of the table, while the ground projection is tracked separately.
enum PointerSurface {
  kSurfaceNone = 0,
  kSurfaceGround = 1,  // the tabletop
  kSurfaceSprite = 2,  // a standing object (Stage 11; not produced yet)
};

struct PointerHit {
  bool valid;       // the ray met a surface
  int surface;      // PointerSurface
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

// The ring just outside the table rectangle (3D table only) where a grip grabs
// the table instead of being sent to the game as a right click.
constexpr float kTableBorderWidth = 0.15f;
bool PointerBorderVisible();     // ring should be drawn this frame
bool PointerTableGrabActive();   // a grip is currently moving/scaling the table

// Snapshot of the pointer/input state for the optional aoe2wxr_status.json
// (written only when the aoe2wxr_analysis.txt marker is present).
struct PointerStatus {
  bool hitValid = false;
  int surface = 0;
  int hand = -1;
  int px = 0, py = 0;
  float u = 0.0f, v = 0.0f;
  float world[3] = {0.0f, 0.0f, 0.0f};
  bool borderVisible = false;
  bool uiPanel = false;
  bool grabActive = false;
  bool grabTwoHand = false;
  int grabHand = -1;
  int selectionCount = -1;
  const char* selectionSource = "unmapped";
  bool placementActive = false;
  const char* placementSource = "unmapped";
  const char* lastAction = "none";
  const char* stickScroll = "none";
  unsigned inputApiFailures = 0;
};
void PointerGetStatus(PointerStatus* out);

}  // namespace wxr
