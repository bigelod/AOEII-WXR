#include "xrapi.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace wxr {
namespace {

// The real encoder emits a "client0" prefix. The HTML field table lists only
// the payload, but every working client matches the prefix (see
// XRAPI_V0_4_DESC.md: "Note client0, not client - the token is a prefix").
// The relay keeps it so both strict and tolerant client parsers accept us.
constexpr const char* kPrefix = "client0";

}  // namespace

std::string FormatFloatPrecision(float value, int decimals) {
  // Never emit nan or inf: a client's float parser may stop at the first one.
  if (!std::isfinite(value)) value = 0.0f;

  // Keep the token bounded. A tracked pose is never near this; a broken
  // runtime value should not produce a truncated token.
  value = std::clamp(value, -1.0e9f, 1.0e9f);
  if (decimals < 0) decimals = 0;
  if (decimals > 9) decimals = 9;

  char buf[64];
  std::snprintf(buf, sizeof(buf), "%.*f", decimals, value);

  // "-0.0" / "-0.000" is legal but noisy and looks like a signed axis.
  if (buf[0] == '-') {
    bool all_zero = true;
    for (const char* p = buf + 1; *p; ++p) {
      if (*p != '0' && *p != '.') {
        all_zero = false;
        break;
      }
    }
    if (all_zero) return std::string(buf + 1);
  }
  return std::string(buf);
}

std::string FormatFloat(float value) {
  return FormatFloatPrecision(value, 3);
}

std::string FormatSync(float value) {
  if (!std::isfinite(value)) return "0";
  // XrVersion01.encode: String.format("%d", (int)axes[HMD_SYNC]).
  // The sync pixel is a red byte, so the relay loops 0..255.
  const int sync = static_cast<int>(std::clamp(value, 0.0f, 255.0f));
  return std::to_string(sync);
}

const char* GetButtonName(int index) {
  static const char* kNames[kButtonCount] = {
      "L_GRIP",
      "L_MENU",
      "L_THUMBSTICK_PRESS",
      "L_THUMBSTICK_LEFT",
      "L_THUMBSTICK_RIGHT",
      "L_THUMBSTICK_UP",
      "L_THUMBSTICK_DOWN",
      "L_TRIGGER",
      "L_X",
      "L_Y",
      "R_A",
      "R_B",
      "R_GRIP",
      "R_THUMBSTICK_PRESS",
      "R_THUMBSTICK_LEFT",
      "R_THUMBSTICK_RIGHT",
      "R_THUMBSTICK_UP",
      "R_THUMBSTICK_DOWN",
      "R_TRIGGER",
  };
  if (index < 0 || index >= kButtonCount) return "?";
  return kNames[index];
}

void XrVersion04::AppendBase(std::string& out, const Packet& packet) const {
  out.clear();
  out.reserve(640);

  out += kPrefix;

  auto add = [&](int index, int decimals) {
    out += ' ';
    out += FormatFloatPrecision(packet.axes[index], decimals);
  };

  // Exactly XrVersion01.encode: poses %.3f, thumbsticks %.1f, IPD %.4f,
  // FOV %.2f, HMD_SYNC %d. The HTML groups all 29 as "floats", but the
  // authoritative encoder does not format them uniformly.
  add(AX_L_QX, 3);
  add(AX_L_QY, 3);
  add(AX_L_QZ, 3);
  add(AX_L_QW, 3);
  add(AX_L_STICK_X, 1);
  add(AX_L_STICK_Y, 1);
  add(AX_L_X, 3);
  add(AX_L_Y, 3);
  add(AX_L_Z, 3);

  add(AX_R_QX, 3);
  add(AX_R_QY, 3);
  add(AX_R_QZ, 3);
  add(AX_R_QW, 3);
  add(AX_R_STICK_X, 1);
  add(AX_R_STICK_Y, 1);
  add(AX_R_X, 3);
  add(AX_R_Y, 3);
  add(AX_R_Z, 3);

  add(AX_HMD_QX, 3);
  add(AX_HMD_QY, 3);
  add(AX_HMD_QZ, 3);
  add(AX_HMD_QW, 3);
  add(AX_HMD_X, 3);
  add(AX_HMD_Y, 3);
  add(AX_HMD_Z, 3);
  add(AX_HMD_IPD, 4);
  add(AX_HMD_FOVX, 2);
  add(AX_HMD_FOVY, 2);

  // Frame id. Integer, not a float: SixDOFinator parses this token with
  // int.TryParse and busy-waits until it changes, so "0.000" would hang it.
  out += ' ';
  out += FormatSync(packet.axes[AX_HMD_SYNC]);

  // Section 2: 19 T/F characters, one token.
  out += ' ';
  for (int i = 0; i < kButtonCount; ++i) {
    out += packet.buttons[i] ? 'T' : 'F';
  }
}

void XrVersion04::AppendFlags(std::string& out, const Packet& packet) const {
  // XrVersion03.getFlags() returns " " + immersive + sbs.
  out += ' ';
  out += packet.immersive ? 'T' : 'F';
  out += packet.sbs ? 'T' : 'F';
}

std::string XrVersion04::Encode(const Packet& packet) const {
  std::string out;
  AppendBase(out, packet);
  AppendFlags(out, packet);
  return out;
}

std::string XrVersion05::Encode(const Packet& packet) const {
  std::string out;
  AppendBase(out, packet);

  auto append_suffix = [&]() {
    // HMD_ALTITUDE, LG_QX..QW, RG_QX..QW.
    for (int i = 0; i < kSuffixCount; ++i) {
      out += ' ';
      out += FormatFloatPrecision(packet.suffix[i], 3);
    }
  };

  if (flags_before_suffix_) {
    // Compatibility with the simplified brief / older parsers that expect
    // 19 buttons, TF, then the suffix.
    AppendFlags(out, packet);
    append_suffix();
  } else {
    // The runtime: XrVersion05.encode() adds the suffix, then XrInput appends
    // getFlags(), so the flags are the LAST token.
    append_suffix();
    AppendFlags(out, packet);
  }
  return out;
}

}  // namespace wxr
