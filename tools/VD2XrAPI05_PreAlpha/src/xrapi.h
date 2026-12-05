// XrApi wire format, V0.4 and V0.5 only.
//
// Mirrors WinlatorXR's Java class hierarchy: XrVersion04 is the base, and
// XrVersion05 extends it with the InputAPI listener and the 9-float suffix.
// One sender uses either class, exactly as the runtime does.
//
// Sources, in order:
//   1. XrVersion05.java (cmod_bionic) - encode and ports
//   2. xrapi05.html - field names only
//   3. XrActivity.java - lifecycle only
//   4. XrAPIUDPTester - parsing style, opposite direction
//
// Do not add 0.6/0.7, binary packets, space declarations, locate requests or
// controller definitions here. This file is deliberately only 0.4 and 0.5.

#pragma once

#include <cstddef>
#include <string>

namespace wxr {

// The V0.4 float array, in the order the HTML table and the 0.5 encoder use.
constexpr int kAxisCount = 29;

// The V0.4 button string. Exactly GUEST_BUTTON_COUNT = 19 characters.
constexpr int kButtonCount = 19;

// V0.5 appends HMD_ALTITUDE plus the two grip quaternions.
constexpr int kSuffixCount = 9;

enum AxisIndex {
  AX_L_QX = 0, AX_L_QY, AX_L_QZ, AX_L_QW,
  AX_L_STICK_X, AX_L_STICK_Y,
  AX_L_X, AX_L_Y, AX_L_Z,

  AX_R_QX = 9, AX_R_QY, AX_R_QZ, AX_R_QW,
  AX_R_STICK_X, AX_R_STICK_Y,
  AX_R_X, AX_R_Y, AX_R_Z,

  AX_HMD_QX = 18, AX_HMD_QY, AX_HMD_QZ, AX_HMD_QW,
  AX_HMD_X, AX_HMD_Y, AX_HMD_Z,
  AX_HMD_IPD, AX_HMD_FOVX, AX_HMD_FOVY, AX_HMD_SYNC
};

// Wire order, not enum order. Keep this list in step with GetButtonName().
enum ButtonIndex {
  BTN_L_GRIP = 0,
  BTN_L_MENU,
  BTN_L_THUMBSTICK_PRESS,
  BTN_L_THUMBSTICK_LEFT,
  BTN_L_THUMBSTICK_RIGHT,
  BTN_L_THUMBSTICK_UP,
  BTN_L_THUMBSTICK_DOWN,
  BTN_L_TRIGGER,
  BTN_L_X,
  BTN_L_Y,

  BTN_R_A,
  BTN_R_B,
  BTN_R_GRIP,
  BTN_R_THUMBSTICK_PRESS,
  BTN_R_THUMBSTICK_LEFT,
  BTN_R_THUMBSTICK_RIGHT,
  BTN_R_THUMBSTICK_UP,
  BTN_R_THUMBSTICK_DOWN,
  BTN_R_TRIGGER
};

struct Packet {
  float axes[kAxisCount] = {};
  bool buttons[kButtonCount] = {};
  bool immersive = false;
  bool sbs = false;
  float suffix[kSuffixCount] = {};
};

class XrVersion {
 public:
  virtual ~XrVersion() = default;
  virtual const char* Name() const = 0;
  virtual bool HasInputApi() const = 0;
  virtual std::string Encode(const Packet& packet) const = 0;
};

// V0.4: the base packet. 29 floats, 19 button chars, one 2-char flag token.
class XrVersion04 : public XrVersion {
 public:
  const char* Name() const override { return "0.4"; }
  bool HasInputApi() const override { return false; }
  std::string Encode(const Packet& packet) const override;

 protected:
  // The 29 floats followed by the 19 button characters. No flags and no
  // suffix: that is XrVersion01.encode(), the base every later version extends.
  void AppendBase(std::string& out, const Packet& packet) const;

  // XrVersion03.getFlags(): one space, then immersive and SBS.
  void AppendFlags(std::string& out, const Packet& packet) const;
};

// V0.5: base + the 9-float suffix, then the flags. This mirrors XrInput:
//   xrAPI.encode(axes, buttons, 0) + xrAPI.getFlags()
// where XrVersion05.encode() already contains the suffix. The flags therefore
// come last, after the suffix, not between the buttons and the suffix.
//
// flags_before_suffix is a compatibility switch for parsers written against
// the simplified "append the suffix to the complete V0.4 packet" brief. The
// default matches the runtime.
class XrVersion05 : public XrVersion04 {
 public:
  explicit XrVersion05(bool flags_before_suffix = false)
      : flags_before_suffix_(flags_before_suffix) {}

  const char* Name() const override { return "0.5"; }
  bool HasInputApi() const override { return true; }
  std::string Encode(const Packet& packet) const override;

 private:
  bool flags_before_suffix_ = false;
};

// The runtime's own mixed precision:
//   poses %.3f, thumbsticks %.1f, IPD %.4f, FOV %.2f, HMD_SYNC %d.
// A uniform %.3f is not the wire format and breaks int.TryParse on HMD_SYNC.
std::string FormatFloat(float value);                    // %.3f
std::string FormatFloatPrecision(float value, int decimals);
std::string FormatSync(float value);                     // "%d"

const char* GetButtonName(int index);

}  // namespace wxr
