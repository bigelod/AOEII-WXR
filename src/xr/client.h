// AOEII-WXR - the XrApi 0.5 client.
//
// XrApi is not OpenXR. It is two UDP sockets on localhost carrying
// whitespace-separated ASCII, a handshake done through files, and one red
// square drawn into our own output. See Docs/general_wxr/XRAPI_V0_4_DESC.md
// sections 1-4 for the protocol this implements.
//
// Deliberately 0.5: 0.4 is 0.5 minus the InputAPI listener, and the intro skip
// needs InputAPI on device, so 0.5 costs nothing. The version is read ONCE by
// the runtime and an unrecognised value yields total silence, so the string is
// written verbatim and nowhere else.

#pragma once

#include <windows.h>

namespace wxr {

struct XrPose {
  float q[4];  // x, y, z, w - normalised on ingest
  float p[3];  // metres, XrApi convention
};

// Everything the renderer needs, written by the receive thread and read by the
// frame. Plain floats and a flag; torn reads are possible in principle and
// harmless in practice at this size, and a lock around 60 Hz pose reads is a
// worse trade than a frame of mixed data.
struct XrState {
  bool valid;         // at least one packet has been parsed
  XrPose left, right, hmd;
  float stickLeft[2];
  float stickRight[2];
  float ipd;          // metres
  float fovX, fovY;   // tangents of half-angles, as received
  int frameId;
  char buttons[32];   // T/F run, 19 or 21 chars, NUL terminated
  int buttonCount;
  char hmdName[64];
  DWORD lastPacketMs;
};

// Bind, handshake, start the receive thread. Safe to call once; returns false
// if winsock or the socket could not be set up, which is logged rather than
// fatal - the game must still run without us.
bool XrInit();

// Deferred form: XrInit on its own thread. Call from the Direct3DCreate9
// export instead of XrInit - age2_x1 on device dies at the export call
// when socket setup runs inline on the game's init thread (2026-12-08).
void XrInitAsync();

// Best-effort clean shutdown (DLL_PROCESS_DETACH, or a clean exit): tell the
// runtime MODE_VR=0 so it leaves immersive presentation, then remove the
// handshake files (vr / input_version) so no stale client remains. A killed
// process cannot run this - the self-test sends the same packet and removes
// the files itself after terminating a game.
void XrShutdown();

// The latest state. Never null; `valid` is false until the first packet.
const XrState& XrGetState();

// Send the outbound mode/FOV packet. Called once per Present. Open, sendto,
// close - XRAPI_V0_4_DESC.md section 4 says not to hold a send socket open
// without a measured reason.
// vr = false sends MODE_VR = 0, which the runtime documents as "sends no data,
// good for menus": the window is shown flat and its own mouse works there.
void XrSendModes(float fovXDeg, float fovYDeg, bool vr);

// The handshake directory in use (also where `system` is read from).
const char* XrHandshakeDir();

}  // namespace wxr
