// AOEII-WXR - the presentation layer, step one.
//
// Stage 6a: take the game's finished frame off the backbuffer into a texture and
// draw it back ourselves, full screen and undistorted. The image should be
// IDENTICAL to what the game produces; the point is to prove the machinery
// (default-pool texture, reset handling, state save/restore, drawing in a
// Present hook) before any of it is turned into a table in a room.
//
// Doing it this way means a regression is unambiguous: if the game still looks
// right, the composite is sound and Stage 6b can move the quad in space. If it
// looks wrong, the fault is here and not in the camera maths.
//
// Everything here is D3D9 fixed-function and XYZRHW vertices on purpose: no
// shaders, no matrices, nothing to get wrong, and nothing to recompile on a
// device with no build tools.

#pragma once

#include <d3d9.h>

namespace wxr {

// Create/recreate the offscreen texture for a device. Call after CreateDevice
// and after every successful Reset - a D3DPOOL_DEFAULT resource cannot survive
// one, and the device is reset routinely on device (5 times in 49 seconds was
// measured).
bool CompositeCreate(IDirect3DDevice9* dev);

// Release everything before the device is reset.
void CompositeRelease();

// Tell the composite what size the GAME's frame is inside the backbuffer.
// Equal to the backbuffer in the normal case; smaller when our canvas override
// has enlarged the device, in which case the game draws 1:1 at the top-left.
// Call before CompositeCreate.
void CompositeSetSource(UINT w, UINT h);

// Whether the wrapper scales the game into the backbuffer (1), blits it 1:1
// (0), or it is not yet known (-1). Learned from the device's own StretchRect,
// so no dxwrapper.ini setting is trusted or required.
void CompositeSetWrapperScales(int scales);

// Tell the runtime what angular field our current projection actually covers
// (degrees; horizontal is derived from the vertical fov and the frame aspect).
void CompositeGetRenderFovDeg(float* fovXDeg, float* fovYDeg);

// Copy the backbuffer into the frame texture. Call ONLY on a frame the game
// itself has just drawn - capturing on an idle frame copies our own output.
bool CompositeCapture(IDirect3DDevice9* dev);

// Clear and draw the captured frame back (full screen, or on the table when a
// head pose is available). Returns false if there is nothing to draw, in which
// case the caller must leave the frame alone.
bool CompositeDraw(IDirect3DDevice9* dev);

}  // namespace wxr
