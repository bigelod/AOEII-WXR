#define _CRT_SECURE_NO_WARNINGS
// VD2XrAPI05 - Virtual Desktop (VDXR) -> XrAPI 0.4 / 0.5 relay.
//
// Reads HMD and controller tracking through OpenXR from VDXR on the same PC,
// builds the two arrays the Java runtime builds (getAxes / getButtons), and
// sends one ASCII XrAPI packet per frame to 127.0.0.1:7872. That lets a
// WinlatorXR mod run in a Virtual Desktop desktop window for fast PC-side
// development, with no headset APK, no SteamVR and no WinlatorXR.
//
// Deliberately implements 0.4 and 0.5 only. No 0.6/0.7, no binary packets, no
// dynamic spaces, no locate requests, no reference-space or controller
// definitions, no Z:/tmp/xr handshake, no rendering and no sync pixel.
//
// Build: Visual Studio 2022, x64. See README.md.

#include "capture.h"
#include "input_forward.h"
#include "udp.h"
#include "xrapi.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <d3d11.h>
#include <dwmapi.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include <conio.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <share.h>
#include <shellapi.h>
#include <string>
#include <timeapi.h>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "winmm.lib")

using Microsoft::WRL::ComPtr;

// Defined after EnsureVisibleConsole(); called from the frame loop, so these
// need declarations outside the anonymous namespace below.
void PumpTrayMessages();
void ShowTrayBalloon(const char* title, const char* text);
void OpenMenuWindow();
void ToggleMenuWindow();
// Immersive-mode sliders: a laser click sets the value, the thumbstick nudges it.
// Defined with the rest of the menu window, used by the surface input code.
bool MenuSliderClick(HWND child, POINT point);
bool MenuSliderNudge(POINT point, float stickY);void StopMenuPanel();
bool StartMenuPanel();
bool UpdateMenuGdi();
void UpdateLayoutButtons();

// Ctrl+Alt+M opens the mode/window menu. Defined before the anonymous
// namespace so the hotkey pump can see it.
constexpr UINT kMenuHotkeyId = 2;

namespace {

// ---------------------------------------------------------------------------
// Constants
// ---------------------------------------------------------------------------

constexpr float kPi = 3.14159265358979323846f;
constexpr float kStickThreshold = 0.7f;   // directional booleans
constexpr float kStickDeadzone = 0.15f;   // radial, below this becomes 0
constexpr float kDefaultIpd = 0.063f;
constexpr float kDefaultFov = 90.0f;
constexpr uint32_t kSyncWrap = 256;      // HMD_SYNC loops 0..255
constexpr uint64_t kSendIntervalMs = 11;   // cap at ~90 Hz
constexpr uint64_t kMinFrameMs = 11;       // pace the loop like the send rate

// Loop profiling, printed with -verbose once per second. Cheap enough to leave
// in: five QPC reads per iteration.
struct LoopProfile {
  double eventsUs = 0.0;
  double socketsUs = 0.0;
  double frameUs = 0.0;
  double frameFnUs = 0.0;
  double waitUs = 0.0;
  double beginUs = 0.0;
  double syncUs = 0.0;
  double endUs = 0.0;
  double sendUs = 0.0;
  int frames = 0;
};
LoopProfile g_profile;

// Exponential average of the time xrWaitFrame spends pacing. VDXR busy-waits
// for it; -low-cpu sleeps most of it first.
double g_waitEmaUs = 0.0;

double UsSince(const std::chrono::steady_clock::time_point& start) {
  return std::chrono::duration<double, std::micro>(
             std::chrono::steady_clock::now() - start)
      .count();
}
constexpr uint64_t kStatsIntervalMs = 1000;
constexpr uint64_t kLossLogIntervalMs = 2000;
constexpr uint64_t kStickLogIntervalMs = 250;
constexpr int kMaxDatagramsPerFrame = 64;
constexpr size_t kMaxInputQueue = 256;

// ---------------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------------

struct Config {
  std::string xrapi = "0.5";
  std::string ip = "127.0.0.1";
  uint16_t portOut = 7872;
  uint16_t portIn = 7278;
  uint16_t portInput = 7728;
  std::vector<uint16_t> extraPorts;
  bool forwardInput = false;
  bool strictParse = false;
  bool verbose = false;
  bool immersive = false;
  bool sbs = false;
  bool flipX = false;
  bool flipY = false;
  bool flipZ = false;
  bool useStage = false;
  bool haptics = true;  // forward the mod's 7278 haptics to the controllers
  bool flagsBeforeSuffix = false;
  bool noXr = false;
  bool noHotkeys = false;
  int forceGraphics = 0;  // 0 auto, 1 headless, 2 D3D11

  // Presentation mode: D3D11 session with a projection layer for the game and
  // a world-locked quad for the desktop/panel.
  bool present = true;
  std::string gameWindow;      // title substring, "desktop", "monitor", or empty
  std::string gameHwndText;    // explicit HWND, hex or decimal
  bool noPicker = false;
  bool forceGameMonitor = false;  // project the full monitor as the game layer
  int monitor = 0;
  float screenDistance = 2.2f;  // flat desktop plane distance
  float captureGamma = 1.28f;   // darkens captures to offset compositor washout
  float captureScale = 0.84f;
  float gameDistance = 0.40f;   // face-locked quad distance; below 0.019 m is black
  bool gameScaleGiven = false;   // -game-scale / -game-distance override the file
  float gameScale = 1.0f;       // face-locked quad size, >1 overscans the view
  float screenFov = 58.0f;     // flat plane width in degrees
  std::string panelMode = "auto";  // auto | on | off
  std::string panelTitle;
  float panelDistance = 2.0f;   // further out, but 3x the size
  float panelWidth = 4.8f;      // ~1.5x the apparent size of 1.6 m at 1.0 m
  float panelHeightOffset = 0.45f;  // sits above the plane's centre
  float panelSuperSample = 1.5f;  // panel texels vs capture pixels
  float panelGap = 0.15f;
  bool panelRight = true;
  bool panelCentered = true;  // a 4.8 m panel only makes sense straight ahead
  bool panelLayoutGiven = false;   // any -panel-* placement flag was passed
  bool screenLayoutGiven = false;  // -screen-distance/-screen-fov was passed
  bool panelFlip180 = false;       // roll the panel 180 deg (upside-down HMDs)
  bool focusPanel = false;
  bool listWindows = false;
  bool markers = true;
  bool flipHandZ = true;  // Quest 2-style 180 deg local-Z hand roll
  bool lowCpu = false;    // sleep away most of xrWaitFrame's busy wait
  std::string logPath;
  bool help = false;
  bool selftest = false;
};

Config g_cfg;

FILE* g_logFile = nullptr;

// Defined here because the once-per-second status line uses it before the
// socket section below.
std::unique_ptr<wxr::XrVersion> g_version;

// ---------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------

std::atomic<bool> g_exit{false};
std::atomic<uint64_t> g_lastLoopTickMs{0};

void LogV(const char* fmt, va_list ap) {
  char body[1024];
  _vsnprintf_s(body, sizeof(body), _TRUNCATE, fmt, ap);

  SYSTEMTIME st;
  GetLocalTime(&st);

  std::printf("[%02d:%02d:%02d.%03d] %s\n", st.wHour, st.wMinute, st.wSecond,
              st.wMilliseconds, body);
  std::fflush(stdout);

  if (g_logFile) {
    std::fprintf(g_logFile, "[%02d:%02d:%02d.%03d] %s\n", st.wHour,
                 st.wMinute, st.wSecond, st.wMilliseconds, body);
    std::fflush(g_logFile);
  }
}

void Log(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  LogV(fmt, ap);
  va_end(ap);
}

void VLog(const char* fmt, ...) {
  if (!g_cfg.verbose) return;
  va_list ap;
  va_start(ap, fmt);
  LogV(fmt, ap);
  va_end(ap);
}

void RateLimitedLog(const char* fmt, ...) {
  static uint64_t last = 0;
  const uint64_t now = GetTickCount64();
  if (now - last < kLossLogIntervalMs) return;
  last = now;

  va_list ap;
  va_start(ap, fmt);
  LogV(fmt, ap);
  va_end(ap);
}

// ---------------------------------------------------------------------------
// Small helpers
// ---------------------------------------------------------------------------

bool EqualsCI(const std::string& a, const char* b) {
  return _stricmp(a.c_str(), b) == 0;
}

std::string Lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string Trim(const std::string& s) {
  size_t b = 0;
  size_t e = s.size();
  while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

std::vector<std::string> Split(const std::string& s, char sep) {
  std::vector<std::string> out;
  size_t start = 0;
  for (;;) {
    const size_t pos = s.find(sep, start);
    if (pos == std::string::npos) {
      out.push_back(s.substr(start));
      break;
    }
    out.push_back(s.substr(start, pos - start));
    start = pos + 1;
  }
  return out;
}

bool ParseU16(const std::string& text, uint16_t& out) {
  const std::string s = Trim(text);
  if (s.empty()) return false;
  char* end = nullptr;
  errno = 0;
  const long v = std::strtol(s.c_str(), &end, 10);
  if (errno != 0 || end == s.c_str() || *end != '\0' || v < 1 || v > 65535) {
    return false;
  }
  out = static_cast<uint16_t>(v);
  return true;
}

bool ParseIntValue(const std::string& text, int& out) {
  const std::string s = Trim(text);
  if (s.empty()) return false;
  char* end = nullptr;
  errno = 0;
  const long v = std::strtol(s.c_str(), &end, 10);
  if (errno != 0 || end == s.c_str() || *end != '\0') return false;
  out = static_cast<int>(v);
  return true;
}

bool ParseFloatValue(const std::string& text, float& out) {
  const std::string s = Trim(text);
  if (s.empty()) return false;
  char* end = nullptr;
  errno = 0;
  const float v = std::strtof(s.c_str(), &end);
  if (errno != 0 || end == s.c_str() || *end != '\0' || !std::isfinite(v)) {
    return false;
  }
  out = v;
  return true;
}

int CountTokens(const std::string& s) {
  int n = 0;
  bool in = false;
  for (char c : s) {
    if (std::isspace(static_cast<unsigned char>(c))) {
      in = false;
    } else if (!in) {
      in = true;
      ++n;
    }
  }
  return n;
}

int DecimalDigits(const std::string& token) {
  const size_t dot = token.find('.');
  if (dot == std::string::npos) return 0;
  return static_cast<int>(token.size() - dot - 1);
}

int ParseFloats(const std::string& text, float* out, int maxValues) {
  int n = 0;
  size_t i = 0;
  while (i < text.size() && n < maxValues) {
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
    if (i >= text.size()) break;

    const size_t start = i;
    while (i < text.size() && !std::isspace(static_cast<unsigned char>(text[i]))) ++i;
    const std::string token = text.substr(start, i - start);

    // XrVersion02.parseAppInputValues skips a malformed value but keeps the
    // slot; later fields do not shift left. Store NaN so the caller leaves the
    // previous value alone, then continue to the next token.
    char* end = nullptr;
    const float v = std::strtof(token.c_str(), &end);
    out[n] = (end == token.c_str() || *end != '\0') ? std::nanf("") : v;
    ++n;
  }
  return n;
}

// Java Byte.parseByte: optional sign, decimal digits, -128..127, no trailing
// junk and no surrounding whitespace. Returns false for a non-number or an
// out-of-range number.
bool ParseSignedByte(const std::string& token, int& out) {
  const std::string s = token;
  if (s.empty()) return false;

  // strtol() skips leading whitespace; Java's Byte.parseByte does not.
  const unsigned char first = static_cast<unsigned char>(s[0]);
  if (!std::isdigit(first) && s[0] != '+' && s[0] != '-') return false;

  char* end = nullptr;
  errno = 0;
  const long v = std::strtol(s.c_str(), &end, 10);
  if (errno != 0 || end == s.c_str() || *end != '\0') return false;
  if (v < -128 || v > 127) return false;
  out = static_cast<int>(v);
  return true;
}

bool ParseTolerantBool(const std::string& token, bool& out) {
  const std::string s = Lower(Trim(token));
  if (s == "1" || s == "true" || s == "t") {
    out = true;
    return true;
  }
  if (s == "0" || s == "false" || s == "f") {
    out = false;
    return true;
  }
  out = false;
  return false;
}

// Java Boolean.parseBoolean is true only for "true", case-insensitive. It does
// not trim, so neither do we in strict mode.
bool ParseStrictBool(const std::string& token) {
  return Lower(token) == "true";
}

// ---------------------------------------------------------------------------
// Quaternion / pose maths
// ---------------------------------------------------------------------------

XrPosef IdentityPose() {
  XrPosef p = {};
  p.orientation.w = 1.0f;
  return p;
}

void NormalizeQuat(XrQuaternionf& q) {
  const float n2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
  if (!std::isfinite(n2) || n2 < 1e-12f) {
    q.x = q.y = q.z = 0.0f;
    q.w = 1.0f;
    return;
  }
  const float inv = 1.0f / std::sqrt(n2);
  q.x *= inv;
  q.y *= inv;
  q.z *= inv;
  q.w *= inv;
}

XrQuaternionf QuatMul(const XrQuaternionf& a, const XrQuaternionf& b) {
  XrQuaternionf r;
  r.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
  r.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
  r.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
  r.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
  return r;
}

XrVector3f QuatRotate(const XrQuaternionf& q, const XrVector3f& v) {
  const XrVector3f u = {q.x, q.y, q.z};
  const float uvx = u.y * v.z - u.z * v.y;
  const float uvy = u.z * v.x - u.x * v.z;
  const float uvz = u.x * v.y - u.y * v.x;
  const float uuvx = u.y * uvz - u.z * uvy;
  const float uuvy = u.z * uvx - u.x * uvz;
  const float uuvz = u.x * uvy - u.y * uvx;
  const float w2 = 2.0f * q.w;

  XrVector3f r;
  r.x = v.x + w2 * uvx + 2.0f * uuvx;
  r.y = v.y + w2 * uvy + 2.0f * uuvy;
  r.z = v.z + w2 * uvz + 2.0f * uuvz;
  return r;
}

XrQuaternionf YawQuat(float yaw) {
  XrQuaternionf q;
  q.x = 0.0f;
  q.y = std::sin(yaw * 0.5f);
  q.z = 0.0f;
  q.w = std::cos(yaw * 0.5f);
  return q;
}

XrQuaternionf QuatConjugate(const XrQuaternionf& q) {
  XrQuaternionf out = {-q.x, -q.y, -q.z, q.w};
  return out;
}

XrVector3f VecAdd(const XrVector3f& a, const XrVector3f& b) {
  return {a.x + b.x, a.y + b.y, a.z + b.z};
}

XrVector3f VecSub(const XrVector3f& a, const XrVector3f& b) {
  return {a.x - b.x, a.y - b.y, a.z - b.z};
}

XrVector3f VecScale(const XrVector3f& v, float s) {
  return {v.x * s, v.y * s, v.z * s};
}

float VecDot(const XrVector3f& a, const XrVector3f& b) {
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

XrVector3f VecCross(const XrVector3f& a, const XrVector3f& b) {
  return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
          a.x * b.y - a.y * b.x};
}

float VecLength(const XrVector3f& v) {
  return std::sqrt(VecDot(v, v));
}

XrVector3f VecNormalize(const XrVector3f& v) {
  const float len = VecLength(v);
  if (len < 1e-6f) return {0.0f, 0.0f, 0.0f};
  return {v.x / len, v.y / len, v.z / len};
}

// Matrix columns are the local X, Y and Z axes in world space.
XrQuaternionf QuatFromBasis(const XrVector3f& x, const XrVector3f& y,
                            const XrVector3f& z) {
  const float m00 = x.x, m01 = y.x, m02 = z.x;
  const float m10 = x.y, m11 = y.y, m12 = z.y;
  const float m20 = x.z, m21 = y.z, m22 = z.z;
  const float trace = m00 + m11 + m22;

  XrQuaternionf q = {0.0f, 0.0f, 0.0f, 1.0f};
  if (trace > 0.0f) {
    const float s = std::sqrt(trace + 1.0f) * 2.0f;
    q.w = 0.25f * s;
    q.x = (m21 - m12) / s;
    q.y = (m02 - m20) / s;
    q.z = (m10 - m01) / s;
  } else if (m00 > m11 && m00 > m22) {
    const float s = std::sqrt(1.0f + m00 - m11 - m22) * 2.0f;
    q.w = (m21 - m12) / s;
    q.x = 0.25f * s;
    q.y = (m01 + m10) / s;
    q.z = (m02 + m20) / s;
  } else if (m11 > m22) {
    const float s = std::sqrt(1.0f + m11 - m00 - m22) * 2.0f;
    q.w = (m02 - m20) / s;
    q.x = (m01 + m10) / s;
    q.y = 0.25f * s;
    q.z = (m12 + m21) / s;
  } else {
    const float s = std::sqrt(1.0f + m22 - m00 - m11) * 2.0f;
    q.w = (m10 - m01) / s;
    q.x = (m02 + m20) / s;
    q.y = (m12 + m21) / s;
    q.z = 0.25f * s;
  }
  NormalizeQuat(q);
  return q;
}

XrQuaternionf AxisAngleQuat(const XrVector3f& axis, float angle) {
  const XrVector3f a = VecNormalize(axis);
  const float s = std::sin(angle * 0.5f);
  XrQuaternionf q = {a.x * s, a.y * s, a.z * s, std::cos(angle * 0.5f)};
  NormalizeQuat(q);
  return q;
}

// Rotation whose local +Z faces `to`, with world up kept as upright as
// possible. Used for controller marker billboards.
XrQuaternionf LookAtQuat(const XrVector3f& from, const XrVector3f& to) {
  XrVector3f f = VecNormalize(VecSub(to, from));
  if (VecLength(f) < 1e-5f) return IdentityPose().orientation;

  XrVector3f r = {f.z, 0.0f, -f.x};  // world up (0,1,0) x forward
  if (VecLength(r) < 1e-5f) r = {1.0f, 0.0f, 0.0f};
  r = VecNormalize(r);

  const XrVector3f u = VecCross(f, r);
  return QuatFromBasis(r, u, f);
}

// Shortest rotation that turns `from` into `to`. Used to turn a controller's
// swing into a panel tilt without also applying its twist.
XrQuaternionf QuatShortestArc(const XrVector3f& from, const XrVector3f& to) {
  const XrVector3f a = VecNormalize(from);
  const XrVector3f b = VecNormalize(to);
  const float d = std::clamp(VecDot(a, b), -1.0f, 1.0f);
  if (d > 0.9999f) return IdentityPose().orientation;
  if (d < -0.9999f) {
    XrVector3f axis = VecCross(a, {1.0f, 0.0f, 0.0f});
    if (VecLength(axis) < 1e-4f) axis = VecCross(a, {0.0f, 1.0f, 0.0f});
    return AxisAngleQuat(axis, kPi);
  }
  const XrVector3f axis = VecCross(a, b);
  return AxisAngleQuat(axis, std::acos(d));
}

// A frame from the two controllers: X along the line between them, Z from
// their average forward. This is what makes a two-hand grab behave like a
// rigid object held in both hands, including the twist about that line.
XrQuaternionf QuatFromHands(const XrVector3f& leftPos, const XrVector3f& rightPos,
                            const XrQuaternionf& leftQuat,
                            const XrQuaternionf& rightQuat) {
  XrVector3f x = VecNormalize(VecSub(rightPos, leftPos));
  if (VecLength(x) < 1e-4f) x = {1.0f, 0.0f, 0.0f};

  const XrVector3f forward = VecNormalize(
      VecAdd(QuatRotate(leftQuat, {0.0f, 0.0f, -1.0f}),
             QuatRotate(rightQuat, {0.0f, 0.0f, -1.0f})));
  XrVector3f z = VecSub(forward, VecScale(x, VecDot(forward, x)));
  if (VecLength(z) < 1e-3f) z = VecCross(x, {0.0f, 1.0f, 0.0f});
  z = VecNormalize(z);
  XrVector3f y = VecCross(z, x);

  // Keep the frame's up pointing up: Quest 3 controllers' "forward" can leave
  // the basis inverted, which turns the panel image upside down.
  if (VecDot(y, {0.0f, 1.0f, 0.0f}) < 0.0f) {
    y = VecScale(y, -1.0f);
    z = VecScale(z, -1.0f);
  }
  return QuatFromBasis(x, y, z);
}

// Ray from an aim pose against a flat panel. Returns the world hit, the UV on
// the panel (0..1, v down) and the hit point in panel-local space.
bool IntersectPanel(const XrPosef& aim, const XrPosef& panelPose,
                    const XrExtent2Df& panelSize, XrVector3f& hit,
                    XrVector2f& uv, XrVector3f& local, float& distance) {
  const XrVector3f forward = QuatRotate(aim.orientation, {0.0f, 0.0f, -1.0f});
  const XrVector3f normal = QuatRotate(panelPose.orientation, {0.0f, 0.0f, 1.0f});
  const float denom = VecDot(forward, normal);
  if (std::fabs(denom) < 1e-5f) return false;

  const float t = VecDot(VecSub(panelPose.position, aim.position), normal) / denom;
  if (t <= 0.0f) return false;

  hit = VecAdd(aim.position, VecScale(forward, t));
  const XrQuaternionf inv = QuatConjugate(panelPose.orientation);
  local = QuatRotate(inv, VecSub(hit, panelPose.position));

  if (std::fabs(local.x) > panelSize.width * 0.5f ||
      std::fabs(local.y) > panelSize.height * 0.5f) {
    return false;
  }

  uv.x = local.x / panelSize.width + 0.5f;
  uv.y = 0.5f - local.y / panelSize.height;
  distance = t;
  return true;
}

// Ray against a quad's infinite plane, ignoring the rectangle. Two-hand grabs
// use this so the hands do not have to stay inside the panel while the line
// between them turns, and the laser can be stopped by the flat plane.
bool IntersectPlane(const XrPosef& aim, const XrPosef& planePose,
                    XrVector3f& hit, float& distance) {
  const XrVector3f forward = QuatRotate(aim.orientation, {0.0f, 0.0f, -1.0f});
  const XrVector3f normal = QuatRotate(planePose.orientation, {0.0f, 0.0f, 1.0f});
  const float denom = VecDot(forward, normal);
  if (std::fabs(denom) < 1e-5f) return false;

  const float t =
      VecDot(VecSub(planePose.position, aim.position), normal) / denom;
  if (t <= 0.0f) return false;

  hit = VecAdd(aim.position, VecScale(forward, t));
  distance = t;
  return true;
}

float YawOf(const XrQuaternionf& q) {
  const float siny = 2.0f * (q.w * q.y + q.x * q.z);
  const float cosy = 1.0f - 2.0f * (q.y * q.y + q.z * q.z);
  return std::atan2(siny, cosy);
}

// A mirror is not a rotation: reflecting X negates position.x and the other two
// quaternion vector components (the axis is a pseudovector). Applying two
// flips composes correctly to the equivalent 180-degree rotation.
void ApplyFlips(XrPosef& p) {
  if (g_cfg.flipX) {
    p.position.x = -p.position.x;
    p.orientation.y = -p.orientation.y;
    p.orientation.z = -p.orientation.z;
  }
  if (g_cfg.flipY) {
    p.position.y = -p.position.y;
    p.orientation.x = -p.orientation.x;
    p.orientation.z = -p.orientation.z;
  }
  if (g_cfg.flipZ) {
    p.position.z = -p.position.z;
    p.orientation.x = -p.orientation.x;
    p.orientation.y = -p.orientation.y;
  }
}

struct Recenter {
  bool active = false;
  float yaw = 0.0f;   // radians
  float x = 0.0f;
  float z = 0.0f;
};

Recenter g_recenter;

void ApplyRecenter(XrPosef& p) {
  if (!g_recenter.active) return;

  const XrQuaternionf inv = YawQuat(-g_recenter.yaw);
  const XrVector3f rel = {p.position.x - g_recenter.x, p.position.y,
                          p.position.z - g_recenter.z};
  p.position = QuatRotate(inv, rel);
  p.orientation = QuatMul(inv, p.orientation);
}

// ---------------------------------------------------------------------------
// OpenXR state
// ---------------------------------------------------------------------------

struct HandActions {
  XrAction aimPose = XR_NULL_HANDLE;
  XrAction gripPose = XR_NULL_HANDLE;
  XrAction triggerClick = XR_NULL_HANDLE;
  XrAction squeezeClick = XR_NULL_HANDLE;
  XrAction stickClick = XR_NULL_HANDLE;
  XrAction triggerValue = XR_NULL_HANDLE;
  XrAction squeezeValue = XR_NULL_HANDLE;
  XrAction stickX = XR_NULL_HANDLE;
  XrAction stickY = XR_NULL_HANDLE;
  XrAction menuClick = XR_NULL_HANDLE;  // left only
  XrAction xClick = XR_NULL_HANDLE;     // left only
  XrAction yClick = XR_NULL_HANDLE;     // left only
  XrAction aClick = XR_NULL_HANDLE;     // right only
  XrAction bClick = XR_NULL_HANDLE;     // right only
  XrAction haptic = XR_NULL_HANDLE;
  XrSpace aimSpace = XR_NULL_HANDLE;
  XrSpace gripSpace = XR_NULL_HANDLE;
  XrPath subactionPath = XR_NULL_PATH;
};

struct XrContext {
  XrInstance instance = XR_NULL_HANDLE;
  XrSystemId systemId = XR_NULL_SYSTEM_ID;
  XrSession session = XR_NULL_HANDLE;
  XrSessionState state = XR_SESSION_STATE_UNKNOWN;

  bool sessionRunning = false;
  bool exitRequested = false;
  bool instanceLost = false;
  bool recreateSession = false;
  bool actionsAttached = false;

  bool headlessAvailable = false;
  bool d3d11Available = false;
  bool headless = true;

  XrSpace baseSpace = XR_NULL_HANDLE;
  XrSpace stageSpace = XR_NULL_HANDLE;
  XrSpace viewSpace = XR_NULL_HANDLE;

  XrActionSet actionSet = XR_NULL_HANDLE;
  HandActions left;
  HandActions right;

  XrViewConfigurationType viewConfigType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
  std::vector<XrViewConfigurationView> viewConfigs;

  PFN_xrGetD3D11GraphicsRequirementsKHR pfnD3D11Requirements = nullptr;
  ComPtr<ID3D11Device> d3dDevice;
  ComPtr<ID3D11DeviceContext> d3dContext;
  XrSwapchain swapchain = XR_NULL_HANDLE;
  std::vector<XrSwapchainImageD3D11KHR> swapchainImages;
  uint32_t swapW = 0;
  uint32_t swapH = 0;
};

XrContext g_xr;

// ---------------------------------------------------------------------------
// Presentation: one flat quad for the captured monitor/game, one optional
// flat quad for the VS Code / OpenCode window.
// ---------------------------------------------------------------------------

struct PresentLayer {
  wxr::CaptureSource capture;
  XrSwapchain swapchain = XR_NULL_HANDLE;
  std::vector<XrSwapchainImageD3D11KHR> images;
  std::vector<ComPtr<ID3D11RenderTargetView>> rtvs;
  uint32_t width = 0;
  uint32_t height = 0;
  DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM;
  bool active = false;
  bool isPanel = false;
  bool isProjection = false;
  ComPtr<ID3D11ShaderResourceView> staticSrv;  // marker texture, if any
  XrPosef pose = IdentityPose();
  XrExtent2Df size = {1.0f, 1.0f};
};

PresentLayer g_mainLayer;
PresentLayer g_panelLayer;
PresentLayer g_menuLayer;  // the mode/window menu, shown as a quad in VR
PresentLayer g_cursorLayer;  // pointer sprite for the flat panels
PresentLayer g_grabDotLayer;  // "remote grab hand" dot on a gripped surface
PresentLayer g_grabFrameLayer;  // two-hand grab debug frame, one translucent quad
PresentLayer g_floorLayer;        // procedural starfield behind the face-locked view
PresentLayer g_markerLayer;
PresentLayer g_laserLayer;
bool g_showOutlines = false;  // white border baked around each captured image
ComPtr<ID3D11ShaderResourceView> g_whiteSrv;
bool g_markersEnabled = true;
bool g_laserEnabled = true;
// The picture frame drawn between the handles during a two-hand grab. It shows
// the frame the panel is taking its rotation from, so a wrong basis is visible.
bool g_showGrabFrame = true;

struct PanelInteraction {
  bool dragging = false;
  int dragHand = -1;  // 0 left, 1 right; the hand that owns the drag
  XrVector3f localPoint = {};
  float distance = 0.0f;
  // Which hand holds each mouse button down on this surface (left, right,
  // middle), or -1. A hand that pressed keeps the button until it releases it,
  // so the other trigger cannot take the pointer over mid-drag.
  int held[3] = {-1, -1, -1};    // hand the click acts on (cursor/ownership)
  int heldBy[3] = {-1, -1, -1};  // hand whose button is physically down

  XrQuaternionf startGripOrientation = IdentityPose().orientation;
  XrQuaternionf startPanelOrientation = IdentityPose().orientation;
  XrQuaternionf startGripQuat = IdentityPose().orientation;
  XrQuaternionf lastCubeQuat = IdentityPose().orientation;
  XrVector3f startPanelNormal = {0.0f, 0.0f, 1.0f};
  float extraRoll = 0.0f;

  bool twoHand = false;
  XrVector3f startLeftHit = {};
  XrVector3f startRightHit = {};
  float startDistance = 0.0f;
  XrVector3f startMid = {};
  XrPosef startPose = IdentityPose();
  XrExtent2Df startSize = {1.0f, 1.0f};
  XrVector3f startLeftLocal = {};
  XrVector3f startRightLocal = {};
  bool wasGrabbing = false;
  uint64_t lastClickMs = 0;  // keeps the cursor still for the double-click window
  int lastClickHand = -1;    // the hand that made that click; only it can repeat
  long lastClickX = 0;       // where the first click of a pair actually landed
  long lastClickY = 0;

  // Click or drag? A press is armed until the hand either moves past the 6DOF
  // deadzone (a drag, dispatched immediately) or is released inside it (a click,
  // dispatched at the press point). Flat-mode mouse only.
  bool armed[3] = {false, false, false};
  bool downSent[3] = {false, false, false};
  XrVector3f pressAim[3] = {};
  long pressX[3] = {};
  long pressY[3] = {};
  bool swallowed[3] = {false, false, false};  // press handled as a synthesised
                                              // double-click; nothing to release
  float currentScale = 1.0f;  // two-hand stretch, keeps dots with the edges
  XrPosef loggedPose = IdentityPose();
  XrExtent2Df loggedSize = {0.0f, 0.0f};
  bool hasLogged = false;
  uint64_t lastLogMs = 0;
};
PanelInteraction g_panelInteraction;
PanelInteraction g_planeInteraction;
PanelInteraction g_menuInteraction;

// A hand that is holding a grab owns that surface until it releases the grip,
// so a laser cannot pick up a second panel mid-grab.
enum class GrabSurface { None, Panel, Plane, Menu };

// The surface the pointer moved the PC mouse on. Exactly one layer gets a
// cursor per frame, and its position inside that image is read back from the
// real mouse position, so the drawn cursor is always exactly where a click
// lands.
GrabSurface g_cursorSurface = GrabSurface::None;

std::string g_dumpFramePath;  // -dump-frame: write one composited frame as BMP
bool g_dumpedFrame = false;
ComPtr<ID3D11BlendState> g_bakeBlend;
GrabSurface g_leftGrab = GrabSurface::None;
GrabSurface g_rightGrab = GrabSurface::None;

// Whichever hand last clicked owns the pointer until the other one clicks.
int g_dominantHand = 1;  // 0 = left, 1 = right

// The mouse buttons are owned by the hand that pressed them, across surfaces,
// until that hand releases. Together with PanelInteraction::held this is what
// stops a second trigger from stealing a drag that is already in progress.
int g_mouseOwner[3] = {-1, -1, -1};  // 0 left, 1 right, -1 nobody

// Set while a controller chord is being held. The chord's press must not also
// click or grab, and it must stay swallowed until the buttons are released.
bool g_gripChordLatched = false;
bool g_triggerChordLatched = false;

bool g_presentReady = false;
bool g_presentSetupTried = false;
bool g_gameIsMonitor = false;  // game layer is the whole desktop, not one window

// Sprite quads (cursor, grab dot, markers, laser) carry straight-alpha
// textures. Without these flags the runtime composites them as opaque, which
// shows their transparent area as black.
constexpr XrCompositionLayerFlags kAlphaLayerFlags =
    XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT |
    XR_COMPOSITION_LAYER_UNPREMULTIPLIED_ALPHA_BIT;

// The built-in rig: two 16:9 panels of the same size, both 2.2 m away and facing
// the owner straight ahead - the desktop on the bottom, VS Code on the top, with
// a 0.1 m gap between them. Anything else is either a -panel-* / -screen-* flag
// or the owner's saved layout in VD2XrAPI05.layout.
constexpr XrPosef kDefaultPanelPose = {
    {0.0f, 0.0f, 0.0f, 1.0f},        // orientation: square to the view
    {0.0f, 0.50f, -2.20f}};          // VS Code: upper half
constexpr XrExtent2Df kDefaultPanelSize = {1.60f, 0.90f};
constexpr XrPosef kDefaultPlanePose = {
    {0.0f, 0.0f, 0.0f, 1.0f},
    {0.0f, -0.50f, -2.20f}};         // desktop: lower half
constexpr XrExtent2Df kDefaultPlaneSize = {1.60f, 0.90f};

// Two rig presets, both stored relative to the headset so they survive a
// session: the flat desktop layout, and the immersive layout used in VR mode.
// Toggling VR off saves the panel's VR position; toggling it on restores it.
struct LayoutPresets {
  bool valid = false;
  XrPosef panelPose = IdentityPose();      // flat-mode panel
  XrExtent2Df panelSize = {0.0f, 0.0f};
  XrPosef panelVrPose = IdentityPose();    // VR-mode panel
  XrExtent2Df panelVrSize = {0.0f, 0.0f};
  bool haveVr = false;
  XrPosef planePose = IdentityPose();
  XrExtent2Df planeSize = {0.0f, 0.0f};
  XrPosef anchorPose = IdentityPose();
  // Presentation preferences, saved with the rig: the immersive quad's size and
  // distance and whether the two-hand grab frame is drawn.
  bool havePrefs = false;
  float gameScale = 1.0f;
  float gameDistance = 0.40f;
  bool showGrabFrame = true;
};
LayoutPresets g_savedLayout;
bool g_savedLayoutApplied = false;
bool g_manualCapture = false;  // tray picked a capture; do not auto-switch back

// Live presentation mode reported by the mod on 7278: 1 = VR, so the capture
// is a face-locked quad; anything else (0 disabled, 2 screen, 3 screen+mouse)
// is shown as a flat plane fixed in space, HWXR's non-VR mode. Until the mod
// has sent anything, the flat plane is what you see.
int g_lastModeVr = 1;
bool g_modSpoke = false;

// Presentation mode, chosen by the owner (tray menu / chord), not by the mod:
// flat by default; VR mode face-locks the capture. MODE_VR is still logged.
bool g_vrMode = false;

// Face-locked only while the owner has VR mode on.
bool ModFaceLocked() { return g_vrMode; }
bool g_blitReady = false;
ComPtr<ID3D11VertexShader> g_blitVS;
ComPtr<ID3D11PixelShader> g_blitPS;
ComPtr<ID3D11PixelShader> g_blitPSOpaque;  // same blit, alpha forced to 1
ComPtr<ID3D11SamplerState> g_blitSampler;
HWND g_panelHwnd = nullptr;
HWND g_menuHwnd = nullptr;  // the mode/window menu window, defined below
bool g_menuGdiMode = false;  // menu panel fed by PrintWindow, not WGC
bool g_debugWindow = false;   // console visible? off by default
XrPosef g_currentHmdPose = IdentityPose();  // latest head pose, for layout saves
HWND g_gameHwnd = nullptr;
bool g_gameMode = false;
constexpr UINT kFocusHotkeyId = 1;

struct HandFrame {
  XrPosef aim = IdentityPose();
  XrPosef grip = IdentityPose();
  bool aimValid = false;
  bool gripValid = false;
  bool tracked = false;

  float stick[2] = {};
  bool triggerClick = false;
  bool squeezeClick = false;
  bool stickClick = false;
  bool menuClick = false;
  bool xClick = false;
  bool yClick = false;
  bool aClick = false;
  bool bClick = false;
  float triggerValue = 0.0f;
  float squeezeValue = 0.0f;
};

struct FrameData {
  XrPosef hmd = IdentityPose();
  bool hmdValid = false;
  float altitude = 0.0f;
  float ipd = kDefaultIpd;
  float fovX = kDefaultFov;
  float fovY = kDefaultFov;
  HandFrame left;
  HandFrame right;
  XrView views[2] = {};
  uint32_t viewCount = 0;
  bool viewsValid = false;
  XrTime displayTime = 0;
};

std::string XrResultText(XrResult result) {
  char buf[XR_MAX_RESULT_STRING_SIZE] = {};
  if (g_xr.instance != XR_NULL_HANDLE) {
    xrResultToString(g_xr.instance, result, buf);
  } else {
    switch (result) {
      case XR_ERROR_RUNTIME_UNAVAILABLE:
        return "XR_ERROR_RUNTIME_UNAVAILABLE (no OpenXR runtime)";
      case XR_ERROR_INITIALIZATION_FAILED:
        return "XR_ERROR_INITIALIZATION_FAILED";
      case XR_ERROR_API_VERSION_UNSUPPORTED:
        return "XR_ERROR_API_VERSION_UNSUPPORTED";
      case XR_ERROR_EXTENSION_NOT_PRESENT:
        return "XR_ERROR_EXTENSION_NOT_PRESENT";
      default:
        std::snprintf(buf, sizeof(buf), "XrResult %d", static_cast<int>(result));
        break;
    }
  }
  return std::string(buf);
}

bool CheckXr(XrResult result, const char* what, bool fatal = false) {
  if (XR_SUCCEEDED(result)) return true;
  Log("%s failed: %s (%d)", what, XrResultText(result).c_str(),
      static_cast<int>(result));
  if (fatal) g_exit.store(true);
  return false;
}

const char* StateName(XrSessionState state) {
  switch (state) {
    case XR_SESSION_STATE_IDLE: return "IDLE";
    case XR_SESSION_STATE_READY: return "READY";
    case XR_SESSION_STATE_SYNCHRONIZED: return "SYNCHRONIZED";
    case XR_SESSION_STATE_VISIBLE: return "VISIBLE";
    case XR_SESSION_STATE_FOCUSED: return "FOCUSED";
    case XR_SESSION_STATE_STOPPING: return "STOPPING";
    case XR_SESSION_STATE_LOSS_PENDING: return "LOSS_PENDING";
    case XR_SESSION_STATE_EXITING: return "EXITING";
    default: return "UNKNOWN";
  }
}

bool IsRunningState(XrSessionState state) {
  return state == XR_SESSION_STATE_SYNCHRONIZED ||
         state == XR_SESSION_STATE_VISIBLE || state == XR_SESSION_STATE_FOCUSED;
}

XrPath MakePath(const char* text) {
  XrPath path = XR_NULL_PATH;
  const XrResult r = xrStringToPath(g_xr.instance, text, &path);
  if (XR_FAILED(r)) {
    Log("xrStringToPath('%s') failed: %s", text, XrResultText(r).c_str());
    return XR_NULL_PATH;
  }
  return path;
}

XrAction CreateAction(const char* name, XrActionType type, XrPath subaction) {
  XrActionCreateInfo ci = {XR_TYPE_ACTION_CREATE_INFO};
  std::snprintf(ci.actionName, sizeof(ci.actionName), "%s", name);
  std::snprintf(ci.localizedActionName, sizeof(ci.localizedActionName), "%s", name);
  ci.actionType = type;
  ci.countSubactionPaths = 1;
  ci.subactionPaths = &subaction;

  XrAction action = XR_NULL_HANDLE;
  const XrResult r = xrCreateAction(g_xr.actionSet, &ci, &action);
  if (XR_FAILED(r)) {
    Log("xrCreateAction('%s') failed: %s", name, XrResultText(r).c_str());
    return XR_NULL_HANDLE;
  }
  return action;
}

void AddBinding(std::vector<XrActionSuggestedBinding>& bindings, XrAction action,
                const char* pathText) {
  if (action == XR_NULL_HANDLE) return;
  const XrPath path = MakePath(pathText);
  if (path == XR_NULL_PATH) return;
  XrActionSuggestedBinding binding = {};
  binding.action = action;
  binding.binding = path;
  bindings.push_back(binding);
}

XrAction CreateBoundAction(XrActionType type, const char* name,
                           const char* pathText, XrPath subaction,
                           std::vector<XrActionSuggestedBinding>& bindings) {
  XrAction action = CreateAction(name, type, subaction);
  if (action != XR_NULL_HANDLE) AddBinding(bindings, action, pathText);
  return action;
}

bool CreateHandActions(bool left,
                       std::vector<XrActionSuggestedBinding>& bindings) {
  HandActions& h = left ? g_xr.left : g_xr.right;
  const char* hand = left ? "left" : "right";
  h.subactionPath = MakePath(left ? "/user/hand/left" : "/user/hand/right");
  if (h.subactionPath == XR_NULL_PATH) return false;

  char path[128];

  auto input = [&](const char* component) {
    std::snprintf(path, sizeof(path), "/user/hand/%s/input/%s", hand, component);
    return path;
  };
  auto output = [&](const char* component) {
    std::snprintf(path, sizeof(path), "/user/hand/%s/output/%s", hand, component);
    return path;
  };

  h.aimPose = CreateBoundAction(XR_ACTION_TYPE_POSE_INPUT,
                                (std::string(hand) + "_aim_pose").c_str(),
                                input("aim/pose"), h.subactionPath, bindings);
  h.gripPose = CreateBoundAction(XR_ACTION_TYPE_POSE_INPUT,
                                 (std::string(hand) + "_grip_pose").c_str(),
                                 input("grip/pose"), h.subactionPath, bindings);
  h.triggerClick = CreateBoundAction(
      XR_ACTION_TYPE_BOOLEAN_INPUT, (std::string(hand) + "_trigger_click").c_str(),
      input("trigger/click"), h.subactionPath, bindings);
  h.squeezeClick = CreateBoundAction(
      XR_ACTION_TYPE_BOOLEAN_INPUT, (std::string(hand) + "_squeeze_click").c_str(),
      input("squeeze/click"), h.subactionPath, bindings);
  h.stickClick = CreateBoundAction(
      XR_ACTION_TYPE_BOOLEAN_INPUT, (std::string(hand) + "_stick_click").c_str(),
      input("thumbstick/click"), h.subactionPath, bindings);
  h.triggerValue = CreateBoundAction(
      XR_ACTION_TYPE_FLOAT_INPUT, (std::string(hand) + "_trigger_value").c_str(),
      input("trigger/value"), h.subactionPath, bindings);
  h.squeezeValue = CreateBoundAction(
      XR_ACTION_TYPE_FLOAT_INPUT, (std::string(hand) + "_squeeze_value").c_str(),
      input("squeeze/value"), h.subactionPath, bindings);
  h.stickX = CreateBoundAction(XR_ACTION_TYPE_FLOAT_INPUT,
                               (std::string(hand) + "_stick_x").c_str(),
                               input("thumbstick/x"), h.subactionPath, bindings);
  h.stickY = CreateBoundAction(XR_ACTION_TYPE_FLOAT_INPUT,
                               (std::string(hand) + "_stick_y").c_str(),
                               input("thumbstick/y"), h.subactionPath, bindings);

  if (left) {
    h.menuClick = CreateBoundAction(
        XR_ACTION_TYPE_BOOLEAN_INPUT, "left_menu_click", input("menu/click"),
        h.subactionPath, bindings);
    h.xClick = CreateBoundAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "left_x_click",
                                 input("x/click"), h.subactionPath, bindings);
    h.yClick = CreateBoundAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "left_y_click",
                                 input("y/click"), h.subactionPath, bindings);
  } else {
    h.aClick = CreateBoundAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "right_a_click",
                                 input("a/click"), h.subactionPath, bindings);
    h.bClick = CreateBoundAction(XR_ACTION_TYPE_BOOLEAN_INPUT, "right_b_click",
                                 input("b/click"), h.subactionPath, bindings);
  }

  if (g_cfg.haptics) {
    h.haptic = CreateBoundAction(XR_ACTION_TYPE_VIBRATION_OUTPUT,
                                 (std::string(hand) + "_haptic").c_str(),
                                 output("haptic"), h.subactionPath, bindings);
  }

  return h.aimPose != XR_NULL_HANDLE && h.gripPose != XR_NULL_HANDLE;
}

bool CreateActions() {
  XrActionSetCreateInfo ci = {XR_TYPE_ACTION_SET_CREATE_INFO};
  std::snprintf(ci.actionSetName, sizeof(ci.actionSetName), "xrapi");
  std::snprintf(ci.localizedActionSetName, sizeof(ci.localizedActionSetName),
                "XrApi");
  ci.priority = 0;

  if (!CheckXr(xrCreateActionSet(g_xr.instance, &ci, &g_xr.actionSet),
               "xrCreateActionSet")) {
    return false;
  }

  std::vector<XrActionSuggestedBinding> bindings;
  if (!CreateHandActions(true, bindings)) return false;
  if (!CreateHandActions(false, bindings)) return false;

  XrInteractionProfileSuggestedBinding suggestion = {
      XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
  suggestion.interactionProfile =
      MakePath("/interaction_profiles/oculus/touch_controller");
  suggestion.countSuggestedBindings =
      static_cast<uint32_t>(bindings.size());
  suggestion.suggestedBindings = bindings.data();

  if (!CheckXr(xrSuggestInteractionProfileBindings(g_xr.instance, &suggestion),
               "xrSuggestInteractionProfileBindings")) {
    Log("The runtime may not know /interaction_profiles/oculus/touch_controller.");
  }

  Log("actions: %zu suggested bindings on oculus/touch_controller",
      bindings.size());
  return true;
}

XrSpace CreateReferenceSpace(XrReferenceSpaceType type) {
  XrReferenceSpaceCreateInfo ci = {XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
  ci.referenceSpaceType = type;
  ci.poseInReferenceSpace = IdentityPose();

  XrSpace space = XR_NULL_HANDLE;
  const XrResult r = xrCreateReferenceSpace(g_xr.session, &ci, &space);
  if (XR_FAILED(r)) {
    VLog("xrCreateReferenceSpace(%d) failed: %s", static_cast<int>(type),
         XrResultText(r).c_str());
    return XR_NULL_HANDLE;
  }
  return space;
}

bool CreateActionSpace(XrAction action, XrPath subaction, XrSpace& out) {
  if (action == XR_NULL_HANDLE) return false;
  XrActionSpaceCreateInfo ci = {XR_TYPE_ACTION_SPACE_CREATE_INFO};
  ci.action = action;
  ci.subactionPath = subaction;
  ci.poseInActionSpace = IdentityPose();
  const XrResult r = xrCreateActionSpace(g_xr.session, &ci, &out);
  if (XR_FAILED(r)) {
    Log("xrCreateActionSpace failed: %s", XrResultText(r).c_str());
    out = XR_NULL_HANDLE;
    return false;
  }
  return true;
}

void DestroyLayerSwapchain(PresentLayer& layer);
void LogCaptureGeometry();
bool MainCaptureScreenRect(RECT& rect);

void DestroySessionResources() {
  auto destroy = [](XrSpace& space) {
    if (space != XR_NULL_HANDLE) {
      xrDestroySpace(space);
      space = XR_NULL_HANDLE;
    }
  };

  destroy(g_xr.left.aimSpace);
  destroy(g_xr.left.gripSpace);
  destroy(g_xr.right.aimSpace);
  destroy(g_xr.right.gripSpace);
  destroy(g_xr.viewSpace);
  destroy(g_xr.stageSpace);
  destroy(g_xr.baseSpace);

  if (g_xr.swapchain != XR_NULL_HANDLE) {
    xrDestroySwapchain(g_xr.swapchain);
    g_xr.swapchain = XR_NULL_HANDLE;
  }
  g_xr.swapchainImages.clear();
  g_xr.swapW = 0;
  g_xr.swapH = 0;
  DestroyLayerSwapchain(g_mainLayer);
  DestroyLayerSwapchain(g_panelLayer);
  DestroyLayerSwapchain(g_markerLayer);
  DestroyLayerSwapchain(g_laserLayer);
  DestroyLayerSwapchain(g_grabFrameLayer);
  g_xr.actionsAttached = false;
}

bool CreateSpaces() {
  const XrReferenceSpaceType baseType =
      g_cfg.useStage ? XR_REFERENCE_SPACE_TYPE_STAGE
                     : XR_REFERENCE_SPACE_TYPE_LOCAL;

  g_xr.baseSpace = CreateReferenceSpace(baseType);
  if (g_xr.baseSpace == XR_NULL_HANDLE && g_cfg.useStage) {
    Log("-space STAGE unavailable; falling back to LOCAL");
    g_xr.baseSpace = CreateReferenceSpace(XR_REFERENCE_SPACE_TYPE_LOCAL);
  }
  if (g_xr.baseSpace == XR_NULL_HANDLE) {
    Log("could not create a base reference space");
    return false;
  }

  // Separate STAGE space for HMD_ALTITUDE even when the base is LOCAL.
  g_xr.stageSpace = CreateReferenceSpace(XR_REFERENCE_SPACE_TYPE_STAGE);
  g_xr.viewSpace = CreateReferenceSpace(XR_REFERENCE_SPACE_TYPE_VIEW);
  if (g_xr.viewSpace == XR_NULL_HANDLE) {
    Log("could not create the VIEW space");
    return false;
  }

  if (!CreateActionSpace(g_xr.left.aimPose, g_xr.left.subactionPath,
                         g_xr.left.aimSpace) ||
      !CreateActionSpace(g_xr.left.gripPose, g_xr.left.subactionPath,
                         g_xr.left.gripSpace) ||
      !CreateActionSpace(g_xr.right.aimPose, g_xr.right.subactionPath,
                         g_xr.right.aimSpace) ||
      !CreateActionSpace(g_xr.right.gripPose, g_xr.right.subactionPath,
                         g_xr.right.gripSpace)) {
    Log("could not create one or more pose action spaces");
    return false;
  }

  return true;
}

bool CreateD3D11Device() {
  if (g_xr.d3dDevice) return true;
  if (!g_xr.pfnD3D11Requirements) {
    Log("xrGetD3D11GraphicsRequirementsKHR is unavailable");
    return false;
  }

  XrGraphicsRequirementsD3D11KHR req = {XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
  if (!CheckXr(g_xr.pfnD3D11Requirements(g_xr.instance, g_xr.systemId, &req),
               "xrGetD3D11GraphicsRequirementsKHR")) {
    return false;
  }

  VLog("D3D11 adapter LUID %08lx:%08lx, min feature level 0x%x",
       static_cast<unsigned long>(req.adapterLuid.HighPart),
       static_cast<unsigned long>(req.adapterLuid.LowPart),
       static_cast<unsigned>(req.minFeatureLevel));

  ComPtr<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
    Log("CreateDXGIFactory1 failed");
    return false;
  }

  ComPtr<IDXGIAdapter1> adapter;
  for (UINT i = 0;; ++i) {
    ComPtr<IDXGIAdapter1> candidate;
    if (factory->EnumAdapters1(i, &candidate) == DXGI_ERROR_NOT_FOUND) break;
    DXGI_ADAPTER_DESC1 desc = {};
    candidate->GetDesc1(&desc);
    if (desc.AdapterLuid.LowPart == req.adapterLuid.LowPart &&
        desc.AdapterLuid.HighPart == req.adapterLuid.HighPart) {
      adapter = candidate;
      break;
    }
  }

  const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0,
                                      D3D_FEATURE_LEVEL_10_1,
                                      D3D_FEATURE_LEVEL_10_0};
  UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
  D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;

  HRESULT hr = D3D11CreateDevice(
      adapter.Get(), adapter ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE,
      nullptr, flags, levels, _countof(levels), D3D11_SDK_VERSION,
      g_xr.d3dDevice.GetAddressOf(), &obtained, g_xr.d3dContext.GetAddressOf());

  if (FAILED(hr) && adapter) {
    // The LUID match can fail on some drivers; a default device still works.
    adapter.Reset();
    hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                           levels, _countof(levels), D3D11_SDK_VERSION,
                           g_xr.d3dDevice.GetAddressOf(), &obtained,
                           g_xr.d3dContext.GetAddressOf());
  }

  if (FAILED(hr)) {
    Log("D3D11CreateDevice failed: HRESULT 0x%08lx",
        static_cast<unsigned long>(hr));
    return false;
  }

  Log("D3D11 device created (feature level 0x%x)", static_cast<unsigned>(obtained));
  return true;
}

bool CreateSwapchain() {
  if (g_xr.viewConfigs.empty()) {
    Log("no view configuration views");
    return false;
  }

  uint32_t formatCount = 0;
  if (!CheckXr(xrEnumerateSwapchainFormats(g_xr.session, 0, &formatCount, nullptr),
               "xrEnumerateSwapchainFormats")) {
    return false;
  }
  if (formatCount == 0) {
    Log("no swapchain formats");
    return false;
  }

  std::vector<int64_t> formats(formatCount);
  if (!CheckXr(xrEnumerateSwapchainFormats(g_xr.session, formatCount, &formatCount,
                                           formats.data()),
               "xrEnumerateSwapchainFormats")) {
    return false;
  }

  int64_t chosen = formats[0];
  auto has = [&](int64_t f) {
    return std::find(formats.begin(), formats.end(), f) != formats.end();
  };
  if (has(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)) {
    chosen = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
  } else if (has(DXGI_FORMAT_R8G8B8A8_UNORM)) {
    chosen = DXGI_FORMAT_R8G8B8A8_UNORM;
  } else if (has(DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)) {
    chosen = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
  } else if (has(DXGI_FORMAT_B8G8R8A8_UNORM)) {
    chosen = DXGI_FORMAT_B8G8R8A8_UNORM;
  }

  const uint32_t width = g_xr.viewConfigs[0].recommendedImageRectWidth;
  const uint32_t height = g_xr.viewConfigs[0].recommendedImageRectHeight;
  const uint32_t arraySize = static_cast<uint32_t>(g_xr.viewConfigs.size());

  XrSwapchainCreateInfo ci = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
  ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
  ci.format = chosen;
  ci.sampleCount = 1;
  ci.width = width;
  ci.height = height;
  ci.faceCount = 1;
  ci.arraySize = arraySize;
  ci.mipCount = 1;

  if (!CheckXr(xrCreateSwapchain(g_xr.session, &ci, &g_xr.swapchain),
               "xrCreateSwapchain")) {
    return false;
  }

  uint32_t imageCount = 0;
  if (!CheckXr(xrEnumerateSwapchainImages(g_xr.swapchain, 0, &imageCount, nullptr),
               "xrEnumerateSwapchainImages")) {
    return false;
  }
  if (imageCount == 0) {
    Log("swapchain has no images");
    return false;
  }

  g_xr.swapchainImages.assign(imageCount, {});
  for (auto& image : g_xr.swapchainImages) {
    image.type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
    image.next = nullptr;
  }
  if (!CheckXr(xrEnumerateSwapchainImages(
                   g_xr.swapchain, imageCount, &imageCount,
                   reinterpret_cast<XrSwapchainImageBaseHeader*>(
                       g_xr.swapchainImages.data())),
               "xrEnumerateSwapchainImages")) {
    return false;
  }

  // Clear once to black. This is a dummy layer: the relay never renders real
  // frames into it, but it must not show uninitialised memory either.
  for (auto& image : g_xr.swapchainImages) {
    D3D11_RENDER_TARGET_VIEW_DESC desc = {};
    desc.Format = static_cast<DXGI_FORMAT>(chosen);
    desc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (SUCCEEDED(g_xr.d3dDevice->CreateRenderTargetView(image.texture, &desc,
                                                         rtv.GetAddressOf()))) {
      const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
      g_xr.d3dContext->ClearRenderTargetView(rtv.Get(), black);
    }
  }
  g_xr.d3dContext->Flush();

  g_xr.swapW = width;
  g_xr.swapH = height;
  Log("dummy swapchain: %ux%u, %u images, format %lld", width, height, imageCount,
      static_cast<long long>(chosen));
  return true;
}

// ---------------------------------------------------------------------------
// Presentation: game projection / desktop quad / VS Code panel quad
// ---------------------------------------------------------------------------

bool g_panelLayoutInitialized = false;

void UpdatePresentationLayout();

DXGI_FORMAT ChoosePresentFormat(const std::vector<int64_t>& formats) {
  auto has = [&](int64_t f) {
    return std::find(formats.begin(), formats.end(), f) != formats.end();
  };
  if (has(DXGI_FORMAT_B8G8R8A8_UNORM)) return DXGI_FORMAT_B8G8R8A8_UNORM;
  if (has(DXGI_FORMAT_R8G8B8A8_UNORM)) return DXGI_FORMAT_R8G8B8A8_UNORM;
  if (has(DXGI_FORMAT_B8G8R8A8_UNORM_SRGB)) {
    return DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
  }
  if (has(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)) {
    return DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
  }
  return formats.empty() ? DXGI_FORMAT_UNKNOWN
                         : static_cast<DXGI_FORMAT>(formats[0]);
}

void DestroyLayerSwapchain(PresentLayer& layer) {
  for (auto& rtv : layer.rtvs) rtv.Reset();
  layer.rtvs.clear();
  layer.images.clear();
  if (layer.swapchain != XR_NULL_HANDLE) {
    xrDestroySwapchain(layer.swapchain);
    layer.swapchain = XR_NULL_HANDLE;
  }
  layer.width = 0;
  layer.height = 0;
  layer.active = false;
}

bool CreateLayerSwapchain(PresentLayer& layer, uint32_t width, uint32_t height) {
  DestroyLayerSwapchain(layer);
  if (width == 0 || height == 0) {
    Log("present: layer has zero size");
    return false;
  }

  uint32_t formatCount = 0;
  if (!CheckXr(xrEnumerateSwapchainFormats(g_xr.session, 0, &formatCount,
                                           nullptr),
               "xrEnumerateSwapchainFormats(present)")) {
    return false;
  }
  if (formatCount == 0) {
    Log("present: no swapchain formats");
    return false;
  }

  std::vector<int64_t> formats(formatCount);
  if (!CheckXr(xrEnumerateSwapchainFormats(g_xr.session, formatCount,
                                           &formatCount, formats.data()),
               "xrEnumerateSwapchainFormats(present)")) {
    return false;
  }

  const DXGI_FORMAT chosen = ChoosePresentFormat(formats);
  if (chosen == DXGI_FORMAT_UNKNOWN) {
    Log("present: no usable swapchain format");
    return false;
  }
  if (chosen == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
      chosen == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) {
    Log("present: only sRGB swapchain formats are available; colours may shift");
  }

  XrSwapchainCreateInfo ci = {XR_TYPE_SWAPCHAIN_CREATE_INFO};
  ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT |
                  XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
  ci.format = chosen;
  ci.sampleCount = 1;
  ci.width = width;
  ci.height = height;
  ci.faceCount = 1;
  ci.arraySize = 1;
  ci.mipCount = 1;

  if (!CheckXr(xrCreateSwapchain(g_xr.session, &ci, &layer.swapchain),
               "xrCreateSwapchain(present)")) {
    return false;
  }

  uint32_t imageCount = 0;
  if (!CheckXr(xrEnumerateSwapchainImages(layer.swapchain, 0, &imageCount,
                                          nullptr),
               "xrEnumerateSwapchainImages(present)")) {
    DestroyLayerSwapchain(layer);
    return false;
  }
  if (imageCount == 0) {
    Log("present: swapchain has no images");
    DestroyLayerSwapchain(layer);
    return false;
  }

  layer.images.assign(imageCount, {});
  for (auto& image : layer.images) {
    image.type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
    image.next = nullptr;
  }
  if (!CheckXr(xrEnumerateSwapchainImages(
                   layer.swapchain, imageCount, &imageCount,
                   reinterpret_cast<XrSwapchainImageBaseHeader*>(
                       layer.images.data())),
               "xrEnumerateSwapchainImages(present)")) {
    DestroyLayerSwapchain(layer);
    return false;
  }

  for (auto& image : layer.images) {
    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc = {};
    rtvDesc.Format = chosen;
    rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(g_xr.d3dDevice->CreateRenderTargetView(
            image.texture, &rtvDesc, rtv.GetAddressOf()))) {
      Log("present: CreateRenderTargetView failed");
      DestroyLayerSwapchain(layer);
      return false;
    }
    layer.rtvs.push_back(std::move(rtv));
  }

  layer.width = width;
  layer.height = height;
  layer.format = chosen;
  layer.active = true;
  Log("present: %s swapchain %ux%u, %u images, format %lld",
      layer.isPanel ? "panel" : (layer.isProjection ? "game" : "desktop"),
      width, height, imageCount, static_cast<long long>(chosen));
  return true;
}

bool InitBlitPipeline() {
  if (g_blitReady) return true;
  if (!g_xr.d3dDevice) return false;

  // The capture shader darkens the image: the compositor lifts midtones and
  // greys the blacks, and that cannot be fixed at the swapchain (only UNORM
  // formats are offered), so it is compensated here. Sprites, the cursor and the
  // floor do NOT use this shader.
  char hlsl[2048] = {};
  std::snprintf(hlsl, sizeof(hlsl), R"(
Texture2D src : register(t0);
SamplerState samp : register(s0);
struct VSOut {
  float4 pos : SV_POSITION;
  float2 uv : TEXCOORD0;
};
VSOut VSMain(uint id : SV_VertexID) {
  VSOut o;
  float2 uv = float2((id << 1) & 2, id & 2);
  o.uv = uv;
  o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
  return o;
}
float4 PSMain(VSOut i) : SV_Target {
  return src.Sample(samp, i.uv);
}
float4 PSMainOpaque(VSOut i) : SV_Target {
  float3 c = src.Sample(samp, i.uv).rgb;
  c = pow(max(c, 0.0), %.4f) * %.4f;
  return float4(c, 1.0);
}
)", g_cfg.captureGamma, g_cfg.captureScale);
  const char* kBlitHlsl = hlsl;

  ComPtr<ID3DBlob> vsBlob;
  ComPtr<ID3DBlob> psBlob;
  ComPtr<ID3DBlob> errorBlob;

  HRESULT hr = D3DCompile(kBlitHlsl, std::strlen(kBlitHlsl), "blit", nullptr,
                          nullptr, "VSMain", "vs_5_0", 0, 0,
                          vsBlob.GetAddressOf(), errorBlob.GetAddressOf());
  if (FAILED(hr)) {
    if (errorBlob) {
      Log("present: VSMain compile failed: %.*s",
          static_cast<int>(errorBlob->GetBufferSize()),
          static_cast<const char*>(errorBlob->GetBufferPointer()));
    } else {
      Log("present: VSMain compile failed (0x%08lx)",
          static_cast<unsigned long>(hr));
    }
    return false;
  }

  errorBlob.Reset();
  hr = D3DCompile(kBlitHlsl, std::strlen(kBlitHlsl), "blit", nullptr, nullptr,
                  "PSMain", "ps_5_0", 0, 0, psBlob.GetAddressOf(),
                  errorBlob.GetAddressOf());
  if (FAILED(hr)) {
    if (errorBlob) {
      Log("present: PSMain compile failed: %.*s",
          static_cast<int>(errorBlob->GetBufferSize()),
          static_cast<const char*>(errorBlob->GetBufferPointer()));
    } else {
      Log("present: PSMain compile failed (0x%08lx)",
          static_cast<unsigned long>(hr));
    }
    return false;
  }

  ComPtr<ID3DBlob> opaqueBlob;
  ComPtr<ID3DBlob> opaqueError;
  if (FAILED(D3DCompile(kBlitHlsl, std::strlen(kBlitHlsl), "blit", nullptr,
                        nullptr, "PSMainOpaque", "ps_5_0", 0, 0,
                        opaqueBlob.GetAddressOf(),
                        opaqueError.GetAddressOf()))) {
    Log("present: PSMainOpaque compile failed");
  } else if (FAILED(g_xr.d3dDevice->CreatePixelShader(
                 opaqueBlob->GetBufferPointer(), opaqueBlob->GetBufferSize(),
                 nullptr, g_blitPSOpaque.GetAddressOf()))) {
    Log("present: CreatePixelShader(opaque) failed");
  }

  if (FAILED(g_xr.d3dDevice->CreateVertexShader(
          vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr,
          g_blitVS.GetAddressOf()))) {
    Log("present: CreateVertexShader failed");
    return false;
  }
  if (FAILED(g_xr.d3dDevice->CreatePixelShader(
          psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr,
          g_blitPS.GetAddressOf()))) {
    Log("present: CreatePixelShader failed");
    return false;
  }

  D3D11_SAMPLER_DESC samplerDesc = {};
  samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
  samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
  samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
  samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
  samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
  samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
  if (FAILED(g_xr.d3dDevice->CreateSamplerState(
          &samplerDesc, g_blitSampler.GetAddressOf()))) {
    Log("present: CreateSamplerState failed");
    return false;
  }

  // Straight-alpha blend for the baked cursor diagnostic: the sprite is drawn
  // over the captured image, in the same picture as the Windows cursor.
  D3D11_BLEND_DESC blendDesc = {};
  blendDesc.RenderTarget[0].BlendEnable = TRUE;
  blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
  blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
  blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
  blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
  blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
  blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
  blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
  g_xr.d3dDevice->CreateBlendState(&blendDesc, g_bakeBlend.GetAddressOf());

  // 1x1 white, used for the panel outline baked around each capture.
  {
    const uint32_t white = 0xFFFFFFFFu;
    D3D11_TEXTURE2D_DESC whiteDesc = {};
    whiteDesc.Width = 1;
    whiteDesc.Height = 1;
    whiteDesc.MipLevels = 1;
    whiteDesc.ArraySize = 1;
    whiteDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    whiteDesc.SampleDesc.Count = 1;
    whiteDesc.Usage = D3D11_USAGE_IMMUTABLE;
    whiteDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA whiteData = {};
    whiteData.pSysMem = &white;
    whiteData.SysMemPitch = sizeof(white);
    ComPtr<ID3D11Texture2D> whiteTexture;
    if (SUCCEEDED(g_xr.d3dDevice->CreateTexture2D(
            &whiteDesc, &whiteData, whiteTexture.GetAddressOf()))) {
      D3D11_SHADER_RESOURCE_VIEW_DESC whiteSrv = {};
      whiteSrv.Format = whiteDesc.Format;
      whiteSrv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
      whiteSrv.Texture2D.MipLevels = 1;
      g_xr.d3dDevice->CreateShaderResourceView(
          whiteTexture.Get(), &whiteSrv, g_whiteSrv.GetAddressOf());
    }
  }

  g_blitReady = true;
  Log("present: blit pipeline ready");
  return true;
}

bool CreateMarkerTexture() {
  if (g_markerLayer.staticSrv) return true;
  if (!g_xr.d3dDevice) return false;

  constexpr int size = 128;
  // Two rows in one texture: the left hand's marker (red) on top, the right
  // hand's (blue) below. Each quad picks its row with subImage.imageRect, so a
  // screenshot shows which physical controller the relay treats as "left".
  constexpr int height = size * 2;
  std::vector<uint32_t> pixels(static_cast<size_t>(size) * height, 0);

  auto drawMarker = [&](int rowBase, uint32_t ringColour) {
    auto set = [&](int x, int y, uint32_t color) {
      if (x >= 0 && x < size && y >= 0 && y < size) {
        pixels[static_cast<size_t>(rowBase + y) * size + x] = color;
      }
    };

    // A plain filled circle in the hand's colour, with a thin white rim so it
    // still reads over a same-coloured background.
    for (int y = 0; y < size; ++y) {
      for (int x = 0; x < size; ++x) {
        const float dx = (x + 0.5f) / size * 2.0f - 1.0f;
        const float dy = (y + 0.5f) / size * 2.0f - 1.0f;
        const float r = std::sqrt(dx * dx + dy * dy);
        if (r <= 0.78f) set(x, y, ringColour);
        if (r > 0.78f && r < 0.86f) set(x, y, 0xFFFFFFFFu);
      }
    }
  };

  drawMarker(0, 0xFFFF0000u);   // BGRA red   - left hand
  drawMarker(size, 0xFF0000FFu);  // BGRA blue  - right hand

  D3D11_TEXTURE2D_DESC desc = {};
  desc.Width = size;
  desc.Height = height;
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_IMMUTABLE;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

  D3D11_SUBRESOURCE_DATA data = {};
  data.pSysMem = pixels.data();
  data.SysMemPitch = size * sizeof(uint32_t);

  ComPtr<ID3D11Texture2D> texture;
  if (FAILED(g_xr.d3dDevice->CreateTexture2D(&desc, &data,
                                              texture.GetAddressOf()))) {
    Log("present: marker texture creation failed");
    return false;
  }

  D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
  srvDesc.Format = desc.Format;
  srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
  srvDesc.Texture2D.MipLevels = 1;
  if (FAILED(g_xr.d3dDevice->CreateShaderResourceView(
          texture.Get(), &srvDesc, g_markerLayer.staticSrv.GetAddressOf()))) {
    Log("present: marker SRV creation failed");
    return false;
  }

  return true;
}

// Classic Windows-style pointer: white arrow, thin black outline, 32x32.
bool CreateCursorTexture() {
  if (g_cursorLayer.staticSrv) return true;
  if (!g_xr.d3dDevice) return false;

  constexpr int size = 32;
  std::vector<uint32_t> pixels(static_cast<size_t>(size) * size, 0);

  // Arrow polygon, apex at the top-left pointing up and slightly left.
  const float poly[][2] = {
      {4.0f, 2.0f},  {4.0f, 25.0f}, {10.0f, 19.0f}, {13.0f, 27.0f},
      {17.0f, 25.0f}, {14.0f, 17.0f}, {22.0f, 17.0f}};
  constexpr int count = static_cast<int>(std::size(poly));

  auto inside = [&](float x, float y) {
    bool in = false;
    for (int i = 0, j = count - 1; i < count; j = i++) {
      const float xi = poly[i][0], yi = poly[i][1];
      const float xj = poly[j][0], yj = poly[j][1];
      if (((yi > y) != (yj > y)) &&
          (x < (xj - xi) * (y - yi) / (yj - yi) + xi)) {
        in = !in;
      }
    }
    return in;
  };

  std::vector<uint8_t> mask(static_cast<size_t>(size) * size, 0);
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      mask[static_cast<size_t>(y) * size + x] =
          inside(x + 0.5f, y + 0.5f) ? 1 : 0;
    }
  }

  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const uint8_t solid = mask[static_cast<size_t>(y) * size + x];
      if (solid) {
        pixels[static_cast<size_t>(y) * size + x] = 0xFFFFFFFFu;  // white
        continue;
      }
      bool border = false;
      for (int dy = -1; dy <= 1 && !border; ++dy) {
        for (int dx = -1; dx <= 1 && !border; ++dx) {
          const int nx = x + dx, ny = y + dy;
          if (nx < 0 || ny < 0 || nx >= size || ny >= size) continue;
          if (mask[static_cast<size_t>(ny) * size + nx]) border = true;
        }
      }
      if (border) {
        pixels[static_cast<size_t>(y) * size + x] = 0xFF000000u;  // black
      }
    }
  }

  D3D11_TEXTURE2D_DESC desc = {};
  desc.Width = size;
  desc.Height = size;
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_IMMUTABLE;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

  D3D11_SUBRESOURCE_DATA data = {};
  data.pSysMem = pixels.data();
  data.SysMemPitch = size * sizeof(uint32_t);

  ComPtr<ID3D11Texture2D> texture;
  if (FAILED(g_xr.d3dDevice->CreateTexture2D(&desc, &data,
                                              texture.GetAddressOf()))) {
    Log("present: cursor texture creation failed");
    return false;
  }

  D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
  srvDesc.Format = desc.Format;
  srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
  srvDesc.Texture2D.MipLevels = 1;
  if (FAILED(g_xr.d3dDevice->CreateShaderResourceView(
          texture.Get(), &srvDesc, g_cursorLayer.staticSrv.GetAddressOf()))) {
    Log("present: cursor SRV creation failed");
    return false;
  }

  return true;
}

// Soft disc used as the "remote grab" hand touching a panel.
bool CreateGrabDotTexture() {
  if (g_grabDotLayer.staticSrv) return true;
  if (!g_xr.d3dDevice) return false;

  constexpr int size = 64;
  std::vector<uint32_t> pixels(static_cast<size_t>(size) * size, 0);
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const float dx = (x + 0.5f) / size * 2.0f - 1.0f;
      const float dy = (y + 0.5f) / size * 2.0f - 1.0f;
      const float r2 = dx * dx + dy * dy;
      if (r2 > 1.0f) continue;

      // Shade a hemisphere so the billboard reads as a lit 3D sphere: bright
      // top-left highlight, darker rim, thin cyan rim light.
      const float nz = std::sqrt(std::max(0.0f, 1.0f - r2));
      const float lightX = -0.45f, lightY = 0.55f, lightZ = 0.70f;
      const float ndotl =
          std::max(0.0f, dx * lightX + (-dy) * lightY + nz * lightZ);
      const float shade = 0.28f + 0.72f * ndotl;
      const float spec = std::pow(ndotl, 24.0f);
      const float rim = std::pow(1.0f - nz, 2.2f);

      const float baseR = 0.78f, baseG = 0.92f, baseB = 1.0f;
      float red = baseR * shade + spec;
      float green = baseG * shade + spec;
      float blue = baseB * shade + spec;
      red = std::clamp(red + rim * 0.15f, 0.0f, 1.0f);
      green = std::clamp(green + rim * 0.35f, 0.0f, 1.0f);
      blue = std::clamp(blue + rim * 0.45f, 0.0f, 1.0f);

      const float alpha = std::clamp((1.0f - std::sqrt(r2)) / 0.12f, 0.0f, 1.0f);
      pixels[static_cast<size_t>(y) * size + x] =
          (static_cast<uint32_t>(alpha * 255.0f) << 24) |
          (static_cast<uint32_t>(red * 255.0f) << 16) |
          (static_cast<uint32_t>(green * 255.0f) << 8) |
          static_cast<uint32_t>(blue * 255.0f);
    }
  }

  D3D11_TEXTURE2D_DESC desc = {};
  desc.Width = size;
  desc.Height = size;
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_IMMUTABLE;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

  D3D11_SUBRESOURCE_DATA data = {};
  data.pSysMem = pixels.data();
  data.SysMemPitch = size * sizeof(uint32_t);

  ComPtr<ID3D11Texture2D> texture;
  if (FAILED(g_xr.d3dDevice->CreateTexture2D(&desc, &data,
                                              texture.GetAddressOf()))) {
    Log("present: grab dot texture creation failed");
    return false;
  }

  D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
  srvDesc.Format = desc.Format;
  srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
  srvDesc.Texture2D.MipLevels = 1;
  if (FAILED(g_xr.d3dDevice->CreateShaderResourceView(
          texture.Get(), &srvDesc, g_grabDotLayer.staticSrv.GetAddressOf()))) {
    Log("present: grab dot SRV creation failed");
    return false;
  }
  return true;
}

// The two-hand grab debug frame. One quad with a bright border and a faint
// fill: it shows the plane the panel is taking its rotation from without
// hiding the window behind it, and it costs one composition layer instead of
// the four an edge-only version needed (VDXR refused a 12-layer submission).
bool CreateGrabFrameTexture() {
  if (g_grabFrameLayer.staticSrv) return true;
  if (!g_xr.d3dDevice) return false;

  // 160x96 matches the quad's 5:3 aspect, so a texel is square in world space
  // and the border is the same thickness on all four sides.
  constexpr int width = 160;
  constexpr int height = 96;
  constexpr int border = 5;
  std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);
  for (int y = 0; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      const int edge = std::min(std::min(x, width - 1 - x),
                                std::min(y, height - 1 - y));
      // BGRA. The border is a saturated cyan so it reads over both a dark game
      // and a bright document; the interior is the same hue at low alpha, so the
      // window stays legible.
      const uint32_t alpha = edge < border ? 240u : 30u;
      const uint32_t red = edge < border ? 40u : 60u;
      const uint32_t green = edge < border ? 200u : 180u;
      const uint32_t blue = 255u;
      pixels[static_cast<size_t>(y) * width + x] =
          (alpha << 24) | (red << 16) | (green << 8) | blue;
    }
  }

  D3D11_TEXTURE2D_DESC desc = {};
  desc.Width = width;
  desc.Height = height;
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_IMMUTABLE;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

  D3D11_SUBRESOURCE_DATA data = {};
  data.pSysMem = pixels.data();
  data.SysMemPitch = width * sizeof(uint32_t);

  ComPtr<ID3D11Texture2D> texture;
  if (FAILED(g_xr.d3dDevice->CreateTexture2D(&desc, &data,
                                              texture.GetAddressOf()))) {
    Log("present: grab frame texture creation failed");
    return false;
  }

  D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
  srvDesc.Format = desc.Format;
  srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
  srvDesc.Texture2D.MipLevels = 1;
  if (FAILED(g_xr.d3dDevice->CreateShaderResourceView(
          texture.Get(), &srvDesc,
          g_grabFrameLayer.staticSrv.GetAddressOf()))) {
    Log("present: grab frame SRV creation failed");
    return false;
  }
  return true;
}

bool CreateLaserTexture() {
  if (g_laserLayer.staticSrv) return true;
  if (!g_xr.d3dDevice) return false;

  constexpr int width = 16;
  // Two rows: left hand red, right hand blue, matching the controller markers.
  constexpr int rowHeight = 128;
  constexpr int height = rowHeight * 2;
  std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, 0);

  for (int y = 0; y < height; ++y) {
    const bool isLeft = y < rowHeight;
    for (int x = 0; x < width; ++x) {
      const float dx = std::fabs((x + 0.5f) - width * 0.5f) / (width * 0.5f);
      const float alpha = std::clamp(1.0f - dx * 1.4f, 0.0f, 1.0f);
      const uint32_t a = static_cast<uint32_t>(alpha * 255.0f);
      const uint32_t red = isLeft ? 255u : 90u;
      const uint32_t green = isLeft ? 70u : 150u;
      const uint32_t blue = isLeft ? 70u : 255u;
      pixels[static_cast<size_t>(y) * width + x] =
          (a << 24) | (red << 16) | (green << 8) | blue;
    }
  }

  D3D11_TEXTURE2D_DESC desc = {};
  desc.Width = width;
  desc.Height = height;
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_IMMUTABLE;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

  D3D11_SUBRESOURCE_DATA data = {};
  data.pSysMem = pixels.data();
  data.SysMemPitch = width * sizeof(uint32_t);

  ComPtr<ID3D11Texture2D> texture;
  if (FAILED(g_xr.d3dDevice->CreateTexture2D(&desc, &data,
                                              texture.GetAddressOf()))) {
    Log("present: laser texture creation failed");
    return false;
  }

  D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
  srvDesc.Format = desc.Format;
  srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
  srvDesc.Texture2D.MipLevels = 1;
  if (FAILED(g_xr.d3dDevice->CreateShaderResourceView(
          texture.Get(), &srvDesc, g_laserLayer.staticSrv.GetAddressOf()))) {
    Log("present: laser SRV creation failed");
    return false;
  }

  return true;
}

// Composite the pointer into the layer's image, at the PC mouse position mapped
// into the rect that layer was captured from. This is the only cursor drawn per
// frame, and because it is placed from the mouse itself it always coincides with
// where a click lands.
bool LayerCursorUv(const PresentLayer& layer, HWND window, bool menuClient,
                   XrVector2f& uv) {
  (void)layer;
  RECT area = {};
  POINT origin = {0, 0};
  if (!window) {
    if (!MainCaptureScreenRect(area)) return false;
    origin = {area.left, area.top};
  } else if (menuClient) {
    if (!GetClientRect(window, &area)) return false;
    if (!ClientToScreen(window, &origin)) return false;
  } else {
    if (!GetWindowRect(window, &area)) return false;
    origin = {area.left, area.top};
  }

  const int width = area.right - area.left;
  const int height = area.bottom - area.top;
  if (width <= 0 || height <= 0) return false;

  POINT cursor = {};
  if (!GetCursorPos(&cursor)) return false;
  if (cursor.x < origin.x || cursor.y < origin.y) return false;
  if (cursor.x >= origin.x + width || cursor.y >= origin.y + height) {
    return false;
  }

  uv.x = static_cast<float>(cursor.x - origin.x) / width;
  uv.y = static_cast<float>(cursor.y - origin.y) / height;
  return true;
}

void DrawCursorIntoLayer(const PresentLayer& layer, uint32_t imageIndex,
                         const XrVector2f& uv) {
  if (!g_blitReady || !g_bakeBlend || !g_cursorLayer.staticSrv) return;
  if (imageIndex >= layer.rtvs.size() || !layer.rtvs[imageIndex]) return;
  ID3D11DeviceContext* context = g_xr.d3dContext.Get();
  if (!context) return;

  // 32 px at the capture's own pixel scale, so the panel's 1.5x supersample
  // keeps it the same apparent size as on the desktop.
  float scale = 1.0f;
  if (layer.capture.width > 0) {
    scale = static_cast<float>(layer.width) /
            static_cast<float>(layer.capture.width);
  }
  const float size = std::clamp(32.0f * scale, 16.0f, 128.0f);

  // The texture's arrow tip is at texel (4, 2) of 32; put it on the pixel.
  D3D11_VIEWPORT viewport = {};
  viewport.TopLeftX = uv.x * layer.width - size * (4.0f / 32.0f);
  viewport.TopLeftY = uv.y * layer.height - size * (2.0f / 32.0f);
  viewport.Width = size;
  viewport.Height = size;
  viewport.MaxDepth = 1.0f;

  context->RSSetViewports(1, &viewport);
  // The cursor is composited into the captured image, so it must NOT inherit the
  // opaque capture shader: its transparency is what makes it an arrow.
  context->PSSetShader(g_blitPS.Get(), nullptr, 0);
  context->OMSetBlendState(g_bakeBlend.Get(), nullptr, 0xffffffff);
  ID3D11ShaderResourceView* srv = g_cursorLayer.staticSrv.Get();
  context->PSSetShaderResources(0, 1, &srv);
  context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context->Draw(3, 0);
  ID3D11ShaderResourceView* nullSrv = nullptr;
  context->PSSetShaderResources(0, 1, &nullSrv);
  context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
}

// A white border baked into the captured image, so the edge of a panel is
// visible against a dark background and its true size is obvious. Four thin
// viewports of a 1x1 white texture: no extra composition layers.
void DrawOutlineIntoLayer(const PresentLayer& layer, uint32_t imageIndex,
                          float thickness) {
  if (!g_blitReady || !g_whiteSrv || !g_xr.d3dContext) return;
  if (imageIndex >= layer.rtvs.size() || !layer.rtvs[imageIndex]) return;

  ID3D11DeviceContext* context = g_xr.d3dContext.Get();
  ID3D11ShaderResourceView* srv = g_whiteSrv.Get();
  context->PSSetShaderResources(0, 1, &srv);
  // White, opaque; the capture shader is fine here, but be explicit.
  context->PSSetShader(g_blitPSOpaque ? g_blitPSOpaque.Get() : g_blitPS.Get(),
                       nullptr, 0);

  const float w = static_cast<float>(layer.width);
  const float h = static_cast<float>(layer.height);
  const float t = std::max(1.0f, thickness);

  const D3D11_VIEWPORT edges[4] = {
      {0.0f, 0.0f, w, t, 0.0f, 1.0f},          // top
      {0.0f, h - t, w, t, 0.0f, 1.0f},         // bottom
      {0.0f, 0.0f, t, h, 0.0f, 1.0f},          // left
      {w - t, 0.0f, t, h, 0.0f, 1.0f},         // right
  };
  for (const D3D11_VIEWPORT& edge : edges) {
    D3D11_VIEWPORT viewport = edge;
    context->RSSetViewports(1, &viewport);
    context->Draw(3, 0);
  }

  ID3D11ShaderResourceView* nullSrv = nullptr;
  context->PSSetShaderResources(0, 1, &nullSrv);
}

// A Tron-style floor: a world-locked horizontal grid of neon green lines on
// black, 8 cells per texture and 2.5 m per cell, so it reads as a fixed
// reference floor under the player rather than something glued to the head.
bool CreateFloorTexture() {
  if (g_floorLayer.staticSrv) return true;
  if (!g_xr.d3dDevice) return false;

  constexpr int size = 1000;   // divisible by cells, so the lines land on pixels
  constexpr int cells = 5;     // 2 m squares on the 10 m floor
  constexpr int cell = size / cells;
  // A 1 px bright vector with a 2 px Gaussian halo, faded hard so the grid reads
  // as wireframe rather than glowing bars.
  constexpr float sigma = 1.2f;
  constexpr float coreRadius = 0.75f;
  std::vector<uint32_t> pixels(static_cast<size_t>(size) * size, 0xFF000000u);

  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const int mx = x % cell;
      const int my = y % cell;
      const float dx = static_cast<float>(std::min(mx, cell - mx));
      const float dy = static_cast<float>(std::min(my, cell - my));

      // Gaussian falloff from each axis' nearest line, combined as a union so a
      // crossing glows like two tubes meeting.
      const float gx = std::exp(-(dx * dx) / (2.0f * sigma * sigma));
      const float gy = std::exp(-(dy * dy) / (2.0f * sigma * sigma));
      const float glow = 1.0f - (1.0f - gx) * (1.0f - gy);
      const float core = (dx < coreRadius || dy < coreRadius) ? 1.0f : 0.0f;
      // Squaring the falloff keeps the soft edge next to the line but kills the
      // long tail: black again within about 5 px.
      const float intensity =
          std::clamp(std::max(core, std::pow(glow, 2.2f) * 0.9f), 0.0f, 1.0f) *
          0.65f;
      if (intensity <= 0.004f) continue;  // black between the lines

      // Vector green: thin bright core, phosphor halo, no red except the core.
      const float coreBoost = core;
      const uint32_t r =
          static_cast<uint32_t>((coreBoost * 40.0f) * intensity);
      const uint32_t g =
          static_cast<uint32_t>((175.0f + coreBoost * 70.0f) * intensity);
      const uint32_t b =
          static_cast<uint32_t>((30.0f + coreBoost * 50.0f) * intensity);
      pixels[static_cast<size_t>(y) * size + x] =
          (255u << 24) | (r << 16) | (g << 8) | b;
    }
  }

  D3D11_TEXTURE2D_DESC desc = {};
  desc.Width = size;
  desc.Height = size;
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_IMMUTABLE;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

  D3D11_SUBRESOURCE_DATA data = {};
  data.pSysMem = pixels.data();
  data.SysMemPitch = size * sizeof(uint32_t);

  ComPtr<ID3D11Texture2D> texture;
  if (FAILED(g_xr.d3dDevice->CreateTexture2D(&desc, &data,
                                              texture.GetAddressOf()))) {
    Log("present: sky texture creation failed");
    return false;
  }

  D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
  srvDesc.Format = desc.Format;
  srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
  srvDesc.Texture2D.MipLevels = 1;
  if (FAILED(g_xr.d3dDevice->CreateShaderResourceView(
          texture.Get(), &srvDesc, g_floorLayer.staticSrv.GetAddressOf()))) {
    Log("present: sky SRV creation failed");
    return false;
  }
  return true;
}

void BlitLayer(PresentLayer& layer, uint32_t imageIndex) {
  if (!g_blitReady || !g_xr.d3dContext) return;
  if (imageIndex >= layer.rtvs.size() || !layer.rtvs[imageIndex]) return;

  ID3D11DeviceContext* context = g_xr.d3dContext.Get();
  ID3D11RenderTargetView* rtv = layer.rtvs[imageIndex].Get();

  D3D11_VIEWPORT viewport = {};
  viewport.Width = static_cast<float>(layer.width);
  viewport.Height = static_cast<float>(layer.height);
  viewport.MaxDepth = 1.0f;

  context->OMSetRenderTargets(1, &rtv, nullptr);
  context->RSSetViewports(1, &viewport);
  context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
  context->IASetInputLayout(nullptr);
  context->VSSetShader(g_blitVS.Get(), nullptr, 0);
  context->PSSetShader(g_blitPS.Get(), nullptr, 0);

  ID3D11SamplerState* sampler = g_blitSampler.Get();
  context->PSSetSamplers(0, 1, &sampler);

  ID3D11ShaderResourceView* srv =
      layer.staticSrv ? layer.staticSrv.Get()
                      : (layer.capture.hasFrame ? layer.capture.srv.Get()
                                                : nullptr);
  // Captures are opaque images; sprites carry their alpha.
  if (!layer.staticSrv && g_blitPSOpaque) {
    context->PSSetShader(g_blitPSOpaque.Get(), nullptr, 0);
  }
  if (srv) {
    context->PSSetShaderResources(0, 1, &srv);
    context->Draw(3, 0);
    ID3D11ShaderResourceView* nullSrv = nullptr;
    context->PSSetShaderResources(0, 1, &nullSrv);
  } else {
    const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    context->ClearRenderTargetView(rtv, black);
  }
}

// 32-bit BMP, bottom-up rows, BGRA (the swapchain format is B8G8R8A8).
bool WriteBmp32(const char* path, const uint8_t* pixels, int width, int height,
                int pitch) {
  if (width <= 0 || height <= 0) return false;
  FILE* file = nullptr;
  if (fopen_s(&file, path, "wb") != 0 || !file) return false;

  const uint32_t rowBytes = static_cast<uint32_t>(width) * 4u;
  const uint32_t offset = 54;
  const uint32_t fileBytes = offset + rowBytes * static_cast<uint32_t>(height);
  const uint32_t infoSize = 40;
  const int32_t w = width;
  const int32_t h = height;
  const uint16_t planes = 1;
  const uint16_t bits = 32;

  uint8_t header[54] = {};
  header[0] = 'B';
  header[1] = 'M';
  std::memcpy(header + 2, &fileBytes, 4);
  std::memcpy(header + 10, &offset, 4);
  std::memcpy(header + 14, &infoSize, 4);
  std::memcpy(header + 18, &w, 4);
  std::memcpy(header + 22, &h, 4);
  std::memcpy(header + 26, &planes, 2);
  std::memcpy(header + 28, &bits, 2);
  std::fwrite(header, 1, sizeof(header), file);

  std::vector<uint8_t> row(rowBytes);
  for (int y = height - 1; y >= 0; --y) {
    std::memcpy(row.data(), pixels + static_cast<size_t>(y) * pitch, rowBytes);
    std::fwrite(row.data(), 1, rowBytes, file);
  }
  std::fclose(file);
  return true;
}

// Diagnostic: write the composited image, cursor included, so the placement can
// be measured instead of described.
bool DumpLayerImage(PresentLayer& layer, uint32_t imageIndex, const char* path) {
  if (!g_xr.d3dDevice || !g_xr.d3dContext) return false;
  if (imageIndex >= layer.images.size()) return false;
  ID3D11Texture2D* source = layer.images[imageIndex].texture;
  if (!source) return false;

  D3D11_TEXTURE2D_DESC desc = {};
  source->GetDesc(&desc);
  desc.Usage = D3D11_USAGE_STAGING;
  desc.BindFlags = 0;
  desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
  desc.MiscFlags = 0;
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.SampleDesc.Count = 1;
  desc.SampleDesc.Quality = 0;

  ComPtr<ID3D11Texture2D> staging;
  if (FAILED(g_xr.d3dDevice->CreateTexture2D(&desc, nullptr,
                                              staging.GetAddressOf()))) {
    return false;
  }
  g_xr.d3dContext->CopyResource(staging.Get(), source);

  D3D11_MAPPED_SUBRESOURCE mapped = {};
  if (FAILED(g_xr.d3dContext->Map(staging.Get(), 0, D3D11_MAP_READ, 0,
                                  &mapped))) {
    return false;
  }
  const bool ok =
      WriteBmp32(path, static_cast<const uint8_t*>(mapped.pData),
                 static_cast<int>(desc.Width), static_cast<int>(desc.Height),
                 static_cast<int>(mapped.RowPitch));
  g_xr.d3dContext->Unmap(staging.Get(), 0);
  if (ok) Log("dump: wrote %s (%ux%u)", path, desc.Width, desc.Height);
  return ok;
}

bool AcquireBlitRelease(PresentLayer& layer, GrabSurface cursorSurface =
                                                GrabSurface::None,
                        bool outline = false) {
  if (!layer.active || layer.swapchain == XR_NULL_HANDLE) return false;

  uint32_t imageIndex = 0;
  XrSwapchainImageAcquireInfo acquire = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
  if (XR_FAILED(
          xrAcquireSwapchainImage(layer.swapchain, &acquire, &imageIndex))) {
    RateLimitedLog("present: xrAcquireSwapchainImage failed");
    return false;
  }

  XrSwapchainImageWaitInfo wait = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
  wait.timeout = XR_INFINITE_DURATION;
  const XrResult waitResult = xrWaitSwapchainImage(layer.swapchain, &wait);

  BlitLayer(layer, imageIndex);

  if (outline && g_showOutlines) {
    // Two pixels at the capture's own scale, so it stays visible supersampled.
    float scale = 1.0f;
    if (layer.capture.width > 0) {
      scale = static_cast<float>(layer.width) /
              static_cast<float>(layer.capture.width);
    }
    DrawOutlineIntoLayer(layer, imageIndex, 2.0f * std::max(1.0f, scale));
  }

  // One cursor per frame: only the surface the pointer is on gets one, and its
  // position comes from the real PC mouse position inside that capture.
  if (cursorSurface != GrabSurface::None && cursorSurface == g_cursorSurface) {
    const bool menu = cursorSurface == GrabSurface::Menu;
    HWND window = menu ? g_menuHwnd
                       : (cursorSurface == GrabSurface::Panel ? g_panelHwnd
                                                              : nullptr);
    XrVector2f uv = {};
    if (LayerCursorUv(layer, window, menu, uv)) {
      DrawCursorIntoLayer(layer, imageIndex, uv);
    }
  }

  // Colour check: dump the first composited *desktop* frame whether or not the
  // cursor is on it, so the relay's own image can be compared with a screen grab.
  if (!g_dumpedFrame && !g_dumpFramePath.empty() && &layer == &g_mainLayer) {
    g_dumpedFrame = DumpLayerImage(layer, imageIndex, g_dumpFramePath.c_str());
  }

  XrSwapchainImageReleaseInfo release = {
      XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
  xrReleaseSwapchainImage(layer.swapchain, &release);

  if (XR_FAILED(waitResult)) {
    RateLimitedLog("present: xrWaitSwapchainImage failed");
    return false;
  }
  return true;
}

bool SetupPresentation() {
  if (g_presentSetupTried) return g_presentReady;
  g_presentSetupTried = true;

  if (!g_xr.d3dDevice || !g_xr.d3dContext) {
    Log("present: no D3D11 device");
    return false;
  }

  std::string error;
  if (!wxr::CaptureModuleInit(error)) {
    Log("present: %s", error.c_str());
    return false;
  }
  if (!InitBlitPipeline()) return false;

  // Main image: the selected game window, or the primary monitor.
  bool mainStarted = false;
  const bool wantGame =
      g_cfg.forceGameMonitor || (g_gameHwnd && IsWindow(g_gameHwnd));

  if (g_gameHwnd && IsWindow(g_gameHwnd)) {
    if (wxr::StartWindowCapture(g_mainLayer.capture, g_gameHwnd,
                                g_xr.d3dDevice, false, error)) {
      g_gameMode = true;
      g_gameIsMonitor = false;
      g_mainLayer.isProjection = true;
      mainStarted = true;
      Log("present: game window \"%s\"",
          wxr::WindowTitle(g_gameHwnd).c_str());
    } else {
      Log("present: game window capture failed: %s", error.c_str());

      // A launcher can expose several windows with the same title; the first
      // one may be a helper WGC rejects. Try the others before falling back.
      if (!g_cfg.gameWindow.empty() &&
          !EqualsCI(g_cfg.gameWindow, "desktop") &&
          !EqualsCI(g_cfg.gameWindow, "none") &&
          !EqualsCI(g_cfg.gameWindow, "monitor")) {
        for (HWND candidate : wxr::FindWindowsByTitle(g_cfg.gameWindow)) {
          if (candidate == g_gameHwnd) continue;
          if (wxr::StartWindowCapture(g_mainLayer.capture, candidate,
                                      g_xr.d3dDevice, false, error)) {
            g_gameHwnd = candidate;
            g_gameMode = true;
            g_gameIsMonitor = false;
            g_mainLayer.isProjection = true;
            mainStarted = true;
            Log("present: game window \"%s\"",
                wxr::WindowTitle(g_gameHwnd).c_str());
            break;
          }
        }
      }
    }
  }

  if (!mainStarted && wantGame) {
    if (wxr::StartMonitorCapture(g_mainLayer.capture, g_cfg.monitor,
                                 g_xr.d3dDevice, error)) {
      g_gameMode = true;
      g_gameIsMonitor = true;
      g_mainLayer.isProjection = true;
      mainStarted = true;
      Log("present: full monitor as game projection (window capture "
          "unavailable)");
    } else {
      Log("present: game monitor capture failed: %s", error.c_str());
    }
  }

  if (!mainStarted) {
    if (wxr::StartMonitorCapture(g_mainLayer.capture, g_cfg.monitor,
                                 g_xr.d3dDevice, error)) {
      g_gameMode = false;
      g_gameIsMonitor = true;
      g_mainLayer.isProjection = false;
      mainStarted = true;
      Log("present: desktop monitor %d", g_cfg.monitor);
    } else {
      Log("present: desktop capture failed: %s", error.c_str());
    }
  }
  if (!mainStarted) return false;

  // Optional VS Code / OpenCode panel. Never fatal if it is absent.
  if (g_cfg.panelMode != "off") {
    std::string needle = g_cfg.panelTitle;
    if (needle.empty()) {
      for (const char* candidate :
           {"Visual Studio Code", "OpenCode", "Code"}) {
        const HWND found = wxr::FindWindowByTitle(candidate);
        if (found) {
          needle = candidate;
          g_panelHwnd = found;
          break;
        }
      }
    } else {
      g_panelHwnd = wxr::FindWindowByTitle(needle);
    }

    if (g_panelHwnd && g_panelHwnd == g_gameHwnd) {
      Log("present: panel window is the game window; skipping panel");
      g_panelHwnd = nullptr;
    }

    if (g_panelHwnd) {
      if (wxr::StartWindowCapture(g_panelLayer.capture, g_panelHwnd,
                                  g_xr.d3dDevice, false, error)) {
        g_panelLayer.isPanel = true;
        Log("present: panel window \"%s\"",
            wxr::WindowTitle(g_panelHwnd).c_str());
        if (g_cfg.focusPanel) {
          if (IsIconic(g_panelHwnd)) ShowWindow(g_panelHwnd, SW_RESTORE);
          SetForegroundWindow(g_panelHwnd);
        }
        if (RegisterHotKey(nullptr, kFocusHotkeyId, MOD_CONTROL | MOD_ALT,
                           'V')) {
          Log("focus hotkey: Ctrl+Alt+V focuses the panel");
        } else {
          Log("focus hotkey: Ctrl+Alt+V registration failed");
        }
      } else {
        Log("present: panel capture failed: %s", error.c_str());
        g_panelHwnd = nullptr;
      }
    } else {
      Log("present: no VS Code/OpenCode window matched; continuing without "
          "the panel");
    }
  }

  g_presentReady = true;
  return true;
}

// The panel quad covers a wide angle, so give it more texels than the capture
// has: sampling a larger texture is sharper than sampling a 1:1 one when the
// quad fills a lot of the view.
void PanelSwapchainSize(uint32_t& width, uint32_t& height) {
  width = g_panelLayer.capture.width;
  height = g_panelLayer.capture.height;
  const float ss = std::clamp(g_cfg.panelSuperSample, 1.0f, 2.0f);
  if (ss <= 1.001f) return;
  width = static_cast<uint32_t>(width * ss + 0.5f);
  height = static_cast<uint32_t>(height * ss + 0.5f);
}

bool CreatePresentationSwapchains() {
  if (!g_presentReady) return false;

  if (!CreateLayerSwapchain(g_mainLayer, g_mainLayer.capture.width,
                            g_mainLayer.capture.height)) {
    return false;
  }

  if (g_panelHwnd && g_panelLayer.capture.active) {
    uint32_t panelW = 0;
    uint32_t panelH = 0;
    PanelSwapchainSize(panelW, panelH);
    if (!CreateLayerSwapchain(g_panelLayer, panelW, panelH)) {
      Log("present: panel swapchain failed; continuing without the panel");
      g_panelLayer.active = false;
    } else {
      Log("present: panel swapchain %ux%u (%.2fx capture %ux%u)", panelW,
          panelH, g_cfg.panelSuperSample, g_panelLayer.capture.width,
          g_panelLayer.capture.height);
    }
  }

  g_markersEnabled = g_cfg.markers;
  if (g_markersEnabled) {
    if (!CreateMarkerTexture()) {
      g_markersEnabled = false;
    } else if (!CreateLayerSwapchain(g_markerLayer, 128, 256)) {
      Log("present: marker swapchain failed; markers disabled");
      g_markersEnabled = false;
    }

    if (!CreateLaserTexture()) {
      g_laserEnabled = false;
    } else if (!CreateLayerSwapchain(g_laserLayer, 16, 256)) {
      Log("present: laser swapchain failed; laser disabled");
      g_laserEnabled = false;
    }

    // The cursor is composited into the captured image, not a layer: it needs a
    // texture, not a swapchain.
    CreateCursorTexture();
    if (CreateGrabDotTexture()) {
      if (!CreateLayerSwapchain(g_grabDotLayer, 64, 64)) {
        Log("present: grab dot swapchain failed");
      }
    }
    if (CreateGrabFrameTexture()) {
      if (!CreateLayerSwapchain(g_grabFrameLayer, 160, 96)) {
        Log("present: grab frame swapchain failed");
      }
    }
  } else {
    g_laserEnabled = false;
  }

  if (CreateFloorTexture()) {
    if (!CreateLayerSwapchain(g_floorLayer, 1024, 1024)) {
      Log("present: sky swapchain failed");
    }
  }

  UpdatePresentationLayout();
  LogCaptureGeometry();
  return true;
}

void UpdatePresentationLayout() {
  // The flat plane. The default is a layout captured from a session the owner
  // liked (the `desktop:` log line); -screen-distance/-screen-fov replace it
  // with a computed one.
  if (!g_cfg.screenLayoutGiven) {
    g_mainLayer.pose = kDefaultPlanePose;
    g_mainLayer.size = kDefaultPlaneSize;
  } else if (g_mainLayer.capture.width > 0 &&
             g_mainLayer.capture.height > 0) {
    const float aspect = static_cast<float>(g_mainLayer.capture.width) /
                         static_cast<float>(g_mainLayer.capture.height);
    const float fovRad = g_cfg.screenFov * (kPi / 180.0f);
    const float width =
        2.0f * g_cfg.screenDistance * std::tan(fovRad * 0.5f);
    g_mainLayer.pose = IdentityPose();
    g_mainLayer.pose.position = {0.0f, 0.0f, -g_cfg.screenDistance};
    g_mainLayer.size = {width, width / aspect};
  }

  // Panel initial placement. Same rule: the captured default unless the owner
  // passed an explicit layout flag.
  if (!g_panelLayoutInitialized && g_panelLayer.capture.width > 0 &&
      g_panelLayer.capture.height > 0) {
    if (!g_cfg.panelLayoutGiven) {
      g_panelLayer.pose = kDefaultPanelPose;
      g_panelLayer.size = kDefaultPanelSize;
    } else {
      const float aspect = static_cast<float>(g_panelLayer.capture.width) /
                           static_cast<float>(g_panelLayer.capture.height);
      const float panelW = g_cfg.panelWidth;
      const float panelH = panelW / aspect;
      const float x =
          g_cfg.panelCentered
              ? 0.0f
              : (g_cfg.panelRight ? 1.0f : -1.0f) *
                    (panelW * 0.5f + g_cfg.panelGap);
      const float y = g_cfg.panelHeightOffset;
      const float z = -g_cfg.panelDistance;
      const float yaw = std::atan2(-x, -z);

      g_panelLayer.pose = IdentityPose();
      g_panelLayer.pose.position = {x, y, z};
      g_panelLayer.pose.orientation = YawQuat(yaw);
      g_panelLayer.size = {panelW, panelH};
    }
    g_panelLayoutInitialized = true;
  }
}

// ---------------------------------------------------------------------------
// Saved layout (default rig placement)
// ---------------------------------------------------------------------------

std::string LayoutFilePath() {
  char path[MAX_PATH] = {};
  const DWORD length = GetModuleFileNameA(nullptr, path, MAX_PATH);
  std::string file(path, length);
  const size_t slash = file.find_last_of("\\/");
  if (slash != std::string::npos) file.resize(slash + 1);
  file += "VD2XrAPI05.layout";
  return file;
}

bool SaveLayout(const char* path, const LayoutPresets& layout) {
  FILE* file = nullptr;
  if (fopen_s(&file, path, "w") != 0 || !file) {
    Log("layout: cannot write '%s'", path);
    return false;
  }
  auto write = [&](const char* key, const XrPosef& pose,
                   const XrExtent2Df& size) {
    std::fprintf(file, "%s %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f\n", key,
                 pose.position.x, pose.position.y, pose.position.z,
                 pose.orientation.x, pose.orientation.y, pose.orientation.z,
                 pose.orientation.w, size.width, size.height);
  };
  write("panel", layout.panelPose, layout.panelSize);
  write("panel_vr", layout.panelVrPose, layout.panelVrSize);
  write("plane", layout.planePose, layout.planeSize);
  std::fprintf(file, "anchor %.4f %.4f %.4f %.4f %.4f %.4f %.4f\n",
               layout.anchorPose.position.x, layout.anchorPose.position.y,
               layout.anchorPose.position.z, layout.anchorPose.orientation.x,
               layout.anchorPose.orientation.y, layout.anchorPose.orientation.z,
               layout.anchorPose.orientation.w);
  std::fprintf(file, "prefs %.3f %.3f %d\n", layout.gameScale,
               layout.gameDistance, layout.showGrabFrame ? 1 : 0);
  std::fclose(file);
  Log("layout: saved to '%s'", path);
  return true;
}

bool LoadLayout(const char* path, LayoutPresets& out) {
  FILE* file = nullptr;
  if (fopen_s(&file, path, "r") != 0 || !file) return false;

  char key[16] = {};
  LayoutPresets loaded;
  bool havePanel = false;
  bool havePlane = false;
  bool haveAnchor = false;

  while (std::fscanf(file, "%15s", key) == 1) {
    XrPosef pose;
    XrExtent2Df size = {0.0f, 0.0f};
    if (std::strcmp(key, "panel") == 0 ||
        std::strcmp(key, "panel_vr") == 0) {
      const int got = std::fscanf(
          file, "%f %f %f %f %f %f %f %f %f", &pose.position.x,
          &pose.position.y, &pose.position.z, &pose.orientation.x,
          &pose.orientation.y, &pose.orientation.z, &pose.orientation.w,
          &size.width, &size.height);
      if (got == 9) {
        if (std::strcmp(key, "panel") == 0) {
          loaded.panelPose = pose;
          loaded.panelSize = size;
          havePanel = true;
        } else {
          loaded.panelVrPose = pose;
          loaded.panelVrSize = size;
          // A zero-size row means "never saved in VR", not "a panel of size
          // zero": applying it would make the panel invisible on entry.
          loaded.haveVr = size.width > 0.01f && size.height > 0.01f;
        }
      }
    } else if (std::strcmp(key, "plane") == 0) {
      const int got = std::fscanf(
          file, "%f %f %f %f %f %f %f %f %f", &pose.position.x,
          &pose.position.y, &pose.position.z, &pose.orientation.x,
          &pose.orientation.y, &pose.orientation.z, &pose.orientation.w,
          &size.width, &size.height);
      if (got == 9) {
        loaded.planePose = pose;
        loaded.planeSize = size;
        havePlane = true;
      }
    } else if (std::strcmp(key, "prefs") == 0) {
      float scale = 1.0f;
      float distance = 0.40f;
      int grabFrame = 1;
      const int got = std::fscanf(file, "%f %f %d", &scale, &distance, &grabFrame);
      if (got == 3 && scale >= 0.5f && scale <= 2.0f && distance >= 0.05f &&
          distance <= 2.0f) {
        loaded.gameScale = scale;
        loaded.gameDistance = distance;
        loaded.showGrabFrame = grabFrame != 0;
        loaded.havePrefs = true;
      }
    } else if (std::strcmp(key, "anchor") == 0) {
      const int got = std::fscanf(
          file, "%f %f %f %f %f %f %f", &loaded.anchorPose.position.x,
          &loaded.anchorPose.position.y, &loaded.anchorPose.position.z,
          &loaded.anchorPose.orientation.x, &loaded.anchorPose.orientation.y,
          &loaded.anchorPose.orientation.z,
          &loaded.anchorPose.orientation.w);
      haveAnchor = got == 7;
    } else {
      char skip[256];
      if (!std::fgets(skip, sizeof(skip), file)) break;
    }
  }
  std::fclose(file);

  if (!havePanel || !havePlane || !haveAnchor) {
    Log("layout: '%s' is incomplete; ignoring", path);
    return false;
  }
  loaded.valid = true;
  out = loaded;
  Log("layout: loaded from '%s'", path);
  return true;
}

// Apply the preset for the requested mode. Layouts are stored in absolute base
// space, so they are used exactly as saved.
// Put the panel in front of and slightly right of the head, used when entering
// immersive mode with no saved VR placement: "a floating helper window over the
// experience", 1.6 m ahead, 0.45 m right, facing the head.
void PlacePanelForVr(const XrPosef& hmd) {
  const float aspect =
      (g_panelLayer.capture.width > 0 && g_panelLayer.capture.height > 0)
          ? static_cast<float>(g_panelLayer.capture.width) /
                static_cast<float>(g_panelLayer.capture.height)
          : 1.8f;
  const float width = 1.20f;
  g_panelLayer.size = {width, width / aspect};

  const XrVector3f offset = {0.45f, 0.05f, -1.60f};
  g_panelLayer.pose.position =
      VecAdd(hmd.position, QuatRotate(hmd.orientation, offset));
  // LookAtQuat puts the quad's +Z on the head, which is the side it draws from.
  g_panelLayer.pose.orientation =
      LookAtQuat(g_panelLayer.pose.position, hmd.position);
  NormalizeQuat(g_panelLayer.pose.orientation);
  g_panelLayoutInitialized = true;
  Log("panel: placed for VR at (%.2f, %.2f, %.2f) size %.2f x %.2f",
      g_panelLayer.pose.position.x, g_panelLayer.pose.position.y,
      g_panelLayer.pose.position.z, g_panelLayer.size.width,
      g_panelLayer.size.height);
}

void ApplyLayoutForMode(bool vr) {
  if (vr) {
    if (g_savedLayout.valid && g_savedLayout.haveVr) {
      g_panelLayer.pose = g_savedLayout.panelVrPose;
      g_panelLayer.size = g_savedLayout.panelVrSize;
      g_panelLayoutInitialized = true;
      return;
    }
    // No VR placement has ever been saved: put it where it is useful instead of
    // leaving it at the flat-layout position or a zero-size pose.
    PlacePanelForVr(g_currentHmdPose);
    return;
  }

  if (!g_savedLayout.valid) {
    // No preset at all: return to the built-in rig rather than leaving the panel
    // where immersive mode put it.
    g_panelLayer.pose = kDefaultPanelPose;
    g_panelLayer.size = kDefaultPanelSize;
    g_mainLayer.pose = kDefaultPlanePose;
    g_mainLayer.size = kDefaultPlaneSize;
    g_panelLayoutInitialized = true;
    return;
  }
  if (!g_cfg.panelLayoutGiven) {
    g_panelLayer.pose = g_savedLayout.panelPose;
    g_panelLayer.size = g_savedLayout.panelSize;
    g_panelLayoutInitialized = true;
  }
  if (!g_cfg.screenLayoutGiven) {
    g_mainLayer.pose = g_savedLayout.planePose;
    g_mainLayer.size = g_savedLayout.planeSize;
  }
}

// VR off: remember where the panel was left, restore the flat layout and write
// both presets. VR on: put the panel back where it was in VR.
// Any deliberate mode change ends the current manipulation: the grips are still
// held while the chord is held, and without this the panel keeps following them
// after the mode has already changed.
void CancelManipulation() {
  auto clear = [](PanelInteraction& state) {
    state.dragging = false;
    state.dragHand = -1;
    state.twoHand = false;
  };
  clear(g_panelInteraction);
  clear(g_planeInteraction);
  clear(g_menuInteraction);
  g_leftGrab = GrabSurface::None;
  g_rightGrab = GrabSurface::None;
}

void SetVrMode(bool on) {
  if (on == g_vrMode) return;

  CancelManipulation();

  if (on && g_menuHwnd && IsWindow(g_menuHwnd) &&
      IsWindowVisible(g_menuHwnd)) {
    // The menu is a flat-mode surface: entering immersive closes it rather than
    // leaving a popup over the game.
    StopMenuPanel();
    ShowWindow(g_menuHwnd, SW_HIDE);
    Log("menu: closed on entering immersive");
  }
  if (on) {
    g_vrMode = true;
    ApplyLayoutForMode(true);
    Log("mode: VR (panel preset restored)");
    return;
  }

  if (g_savedLayout.valid) {
    g_savedLayout.panelVrPose = g_panelLayer.pose;
    g_savedLayout.panelVrSize = g_panelLayer.size;
    g_savedLayout.haveVr = true;
  }
  g_vrMode = false;
  ApplyLayoutForMode(false);
  if (g_savedLayout.valid) {
    SaveLayout(LayoutFilePath().c_str(), g_savedLayout);
  }
  Log("mode: flat desktop (VR panel placement saved)");
}

// Startup: apply the flat preset relative to the first head pose.
void ApplySavedLayout(const XrPosef& hmdPose) {  if (!g_savedLayout.valid || g_savedLayoutApplied) return;
  g_savedLayoutApplied = true;
  g_currentHmdPose = hmdPose;
  ApplyLayoutForMode(false);
  Log("layout: applied relative to the current head pose");
}

// Back to the built-in rig, dropping any saved presets.
void ResetLayoutToDefault() {
  DeleteFileA(LayoutFilePath().c_str());
  g_savedLayout = LayoutPresets{};
  g_panelLayer.pose = kDefaultPanelPose;
  g_panelLayer.size = kDefaultPanelSize;
  g_panelLayoutInitialized = true;
  g_mainLayer.pose = kDefaultPlanePose;
  g_mainLayer.size = kDefaultPlaneSize;
  // Reset while immersive means the VR placement too: back to the built-in
  // "floating helper" position, not the flat panel's pose.
  if (g_vrMode) {
    PlacePanelForVr(g_currentHmdPose);
  }
  Log("layout: reset to the built-in defaults%s", g_vrMode ? " (VR)" : "");
}

// Save whichever preset the current mode owns, keeping the other one intact.
void SaveCurrentLayoutToFile() {
  g_savedLayout.valid = true;

  if (g_vrMode) {
    g_savedLayout.panelVrPose = g_panelLayer.pose;
    g_savedLayout.panelVrSize = g_panelLayer.size;
    g_savedLayout.haveVr = true;
  } else {
    g_savedLayout.panelPose = g_panelLayer.pose;
    g_savedLayout.panelSize = g_panelLayer.size;
    g_savedLayout.planePose = g_mainLayer.pose;
    g_savedLayout.planeSize = g_mainLayer.size;
  }
  // Presentation preferences are saved with the rig, whichever mode we are in.
  g_savedLayout.gameScale = g_cfg.gameScale;
  g_savedLayout.gameDistance = g_cfg.gameDistance;
  g_savedLayout.showGrabFrame = g_showGrabFrame;
  g_savedLayout.havePrefs = true;

  SaveLayout(LayoutFilePath().c_str(), g_savedLayout);
}

// -game-window can name a title whose real window is not up yet: a launcher,
// an updater prompt, or a game still starting. Keep looking and attach when it
// appears - and prefer to wait until the mod has actually sent a packet, so a
// launcher window that happens to match the title is not presented as the
// game.
void TryAttachGameWindow() {
  if (!g_presentReady || g_cfg.forceGameMonitor || g_manualCapture) return;
  if (g_cfg.gameWindow.empty()) return;
  if (EqualsCI(g_cfg.gameWindow, "monitor") ||
      EqualsCI(g_cfg.gameWindow, "desktop") ||
      EqualsCI(g_cfg.gameWindow, "none")) {
    return;
  }
  if (g_gameMode && !g_gameIsMonitor) return;  // already on a real window
  if (g_gameHwnd && IsWindow(g_gameHwnd)) return;

  static unsigned long long lastTry = 0;
  const unsigned long long now = GetTickCount64();
  if (now - lastTry < 2000) return;
  lastTry = now;

  HWND found = nullptr;
  for (HWND candidate : wxr::FindWindowsByTitle(g_cfg.gameWindow)) {
    if (candidate == g_panelHwnd) continue;
    if (IsIconic(candidate)) continue;
    found = candidate;
    break;
  }
  if (!found) return;

  // Wait for the mod's first packet: a launcher or updater prompt can carry the
  // same window title as the game, and clipping that to the view is never what
  // was wanted.
  if (!g_modSpoke) return;

  std::string error;
  if (!wxr::StartWindowCapture(g_mainLayer.capture, found, g_xr.d3dDevice,
                               false, error)) {
    RateLimitedLog("present: game window attach failed: %s", error.c_str());
    return;
  }

  if (!CreateLayerSwapchain(g_mainLayer, g_mainLayer.capture.width,
                            g_mainLayer.capture.height)) {
    Log("present: game window attach swapchain failed");
    g_mainLayer.active = false;
    wxr::StopCapture(g_mainLayer.capture);
    return;
  }

  g_gameHwnd = found;
  g_gameMode = true;
  g_gameIsMonitor = false;
  g_mainLayer.isProjection = true;
  UpdatePresentationLayout();
  Log("present: game window \"%s\" attached", wxr::WindowTitle(found).c_str());
}

// A game window that closes or crashes must not leave the headset showing a
// frozen frame. Fall back to the full monitor, the same rule used at startup
// when the window could not be captured.
void TryFallbackToMonitor() {
  if (!g_presentReady || !g_gameMode || !g_gameHwnd || g_manualCapture) return;
  if (IsWindow(g_gameHwnd)) return;

  static unsigned long long lastTry = 0;
  const unsigned long long now = GetTickCount64();
  if (now - lastTry < 2000) return;
  lastTry = now;

  Log("present: game window closed; falling back to the full monitor");
  wxr::StopCapture(g_mainLayer.capture);
  g_mainLayer.active = false;
  g_gameHwnd = nullptr;

  std::string error;
  if (!wxr::StartMonitorCapture(g_mainLayer.capture, g_cfg.monitor,
                                g_xr.d3dDevice, error)) {
    Log("present: monitor fallback failed: %s", error.c_str());
    return;
  }

  if (!CreateLayerSwapchain(g_mainLayer, g_mainLayer.capture.width,
                            g_mainLayer.capture.height)) {
    Log("present: monitor fallback swapchain failed");
    g_mainLayer.active = false;
    wxr::StopCapture(g_mainLayer.capture);
    return;
  }

  g_mainLayer.isProjection = true;
  g_gameIsMonitor = true;
  UpdatePresentationLayout();
}

// If the panel window is closed (or never matched at startup), keep looking so
// reopening VS Code brings the panel back without restarting the relay.
void TryReopenPanel() {
  if (g_cfg.panelMode == "off" || !g_presentReady) return;
  if (g_panelLayer.capture.active && g_panelHwnd && IsWindow(g_panelHwnd)) return;

  if (g_panelLayer.capture.active && (!g_panelHwnd || !IsWindow(g_panelHwnd))) {
    wxr::StopCapture(g_panelLayer.capture);
    g_panelLayer.active = false;
    g_panelHwnd = nullptr;
    Log("present: panel window closed");
  }

  static unsigned long long lastTry = 0;
  const unsigned long long now = GetTickCount64();
  if (now - lastTry < 2000) return;
  lastTry = now;

  const std::string needle =
      g_cfg.panelTitle.empty() ? std::string("Visual Studio Code")
                               : g_cfg.panelTitle;
  const HWND found = wxr::FindWindowByTitle(needle);
  if (!found || found == g_gameHwnd) return;

  // Some windows (store apps especially) exist but cannot be captured; do not
  // spend a capture attempt on the same one every two seconds.
  static HWND lastFailedHwnd = nullptr;
  static unsigned long long lastFailedMs = 0;
  if (found == lastFailedHwnd && now - lastFailedMs < 30000) return;

  std::string error;
  if (!wxr::StartWindowCapture(g_panelLayer.capture, found, g_xr.d3dDevice,
                               false, error)) {
    lastFailedHwnd = found;
    lastFailedMs = now;
    RateLimitedLog("present: panel reopen failed: %s", error.c_str());
    return;
  }

  g_panelHwnd = found;
  g_panelLayer.isPanel = true;
  if (g_panelLayer.capture.width != g_panelLayer.width ||
      g_panelLayer.capture.height != g_panelLayer.height ||
      !g_panelLayer.active) {
    if (!CreateLayerSwapchain(g_panelLayer, g_panelLayer.capture.width,
                              g_panelLayer.capture.height)) {
      Log("present: panel reopen swapchain failed");
      g_panelLayer.active = false;
      wxr::StopCapture(g_panelLayer.capture);
      g_panelHwnd = nullptr;
      return;
    }
    g_panelLayoutInitialized = false;  // place it somewhere findable again
  }

  Log("present: panel reopened \"%s\"", wxr::WindowTitle(found).c_str());
}

void PollPresentationCaptures() {
  std::string error;
  TryAttachGameWindow();
  TryFallbackToMonitor();
  TryReopenPanel();

  if (g_mainLayer.capture.active) {
    if (!wxr::PollCapture(g_mainLayer.capture, g_xr.d3dContext.Get(), error)) {
      RateLimitedLog("present: main capture: %s", error.c_str());
    }
  }
  if (g_panelLayer.capture.active) {
    if (!wxr::PollCapture(g_panelLayer.capture, g_xr.d3dContext.Get(), error)) {
      RateLimitedLog("present: panel capture: %s", error.c_str());
    }
  }
  if (g_menuLayer.active) {
    if (!g_menuHwnd || !IsWindow(g_menuHwnd) ||
        !IsWindowVisible(g_menuHwnd)) {
      StopMenuPanel();
    } else if (g_menuGdiMode) {
      UpdateMenuGdi();
    } else if (!wxr::PollCapture(g_menuLayer.capture, g_xr.d3dContext.Get(),
                                 error)) {
      RateLimitedLog("present: menu capture: %s", error.c_str());
    }
  }
}

// 1 = right, 2 = middle, anything else = left.
void SendMouseButtonEx(bool down, int button) {
  INPUT input = {};
  input.type = INPUT_MOUSE;
  if (button == 1) {
    input.mi.dwFlags = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
  } else if (button == 2) {
    input.mi.dwFlags = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
  } else {
    input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
  }
  SendInput(1, &input, sizeof(INPUT));
}

// One wheel notch per ~90 ms while the stick is held past the threshold, so a
// held stick scrolls at a readable rate instead of slamming to the end.
void SendWheelFromStick(float dy) {
  if (std::fabs(dy) < 0.5f) return;
  static uint64_t last = 0;
  const uint64_t now = GetTickCount64();
  if (now - last < 90) return;
  last = now;

  INPUT input = {};
  input.type = INPUT_MOUSE;
  input.mi.dwFlags = MOUSEEVENTF_WHEEL;
  input.mi.mouseData = static_cast<DWORD>(dy > 0.0f ? WHEEL_DELTA : -WHEEL_DELTA);
  SendInput(1, &input, sizeof(INPUT));
}

// Everything the click mapping depends on, so a reported offset can be checked
// against numbers instead of a screenshot. Verbose only; logged when the
// captures are (re)built.
void LogCaptureGeometry() {
  if (!g_cfg.verbose) return;

  auto rectOf = [](HWND hwnd, RECT& out) { return GetWindowRect(hwnd, &out) != 0; };
  auto logRect = [](const char* what, const RECT& r) {
    Log("cursor map: %s = %ldx%ld at (%ld,%ld)", what, r.right - r.left,
        r.bottom - r.top, r.left, r.top);
  };

  if (g_panelHwnd) {
    RECT window = {};
    RECT client = {};
    if (rectOf(g_panelHwnd, window)) logRect("panel window", window);
    if (GetClientRect(g_panelHwnd, &client)) {
      logRect("panel client", client);
    }
    Log("cursor map: panel uses the window rect (WGC); capture %ux%u",
        g_panelLayer.capture.width, g_panelLayer.capture.height);
  }
  if (g_mainLayer.capture.isWindow && g_mainLayer.capture.hwnd) {
    RECT window = {};
    if (rectOf(g_mainLayer.capture.hwnd, window)) logRect("game window", window);
    Log("cursor map: game uses the window rect; capture %ux%u",
        g_mainLayer.capture.width, g_mainLayer.capture.height);
  } else {
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    if (g_mainLayer.capture.monitor &&
        GetMonitorInfo(g_mainLayer.capture.monitor, &info)) {
      logRect("desktop monitor", info.rcMonitor);
    }
    Log("cursor map: desktop uses the monitor rect; capture %ux%u",
        g_mainLayer.capture.width, g_mainLayer.capture.height);
  }
  if (g_menuHwnd) {
    RECT client = {};
    if (GetClientRect(g_menuHwnd, &client)) logRect("menu client", client);
    Log("cursor map: menu uses the client rect (PrintWindow)");
  }
}

// Blend mode for the submitted frames. OPAQUE makes the runtime give us a black
// background; ALPHA_BLEND lets the runtime's own environment (Virtual Desktop's
// skybox) show through wherever our layers are transparent - a free skybox. It is
// chosen once the instance and system exist, and cached.
XrEnvironmentBlendMode ChooseEnvironmentBlendMode() {
  static XrEnvironmentBlendMode chosen = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
  static bool decided = false;
  if (decided) return chosen;
  decided = true;

  if (g_xr.instance == XR_NULL_HANDLE || g_xr.systemId == XR_NULL_SYSTEM_ID) {
    return chosen;
  }

  uint32_t count = 0;
  if (XR_FAILED(xrEnumerateEnvironmentBlendModes(
          g_xr.instance, g_xr.systemId,
          XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &count, nullptr)) ||
      count == 0) {
    Log("environment blend: opaque (runtime offers none)");
    return chosen;
  }

  std::vector<XrEnvironmentBlendMode> modes(count);
  if (XR_FAILED(xrEnumerateEnvironmentBlendModes(
          g_xr.instance, g_xr.systemId,
          XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, count, &count,
          modes.data()))) {
    Log("environment blend: opaque (enumeration failed)");
    return chosen;
  }

  for (XrEnvironmentBlendMode mode : modes) {
    if (mode == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND) {
      chosen = XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND;
    }
  }
  Log("environment blend: %s%s",
      chosen == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND ? "alpha blend" : "opaque",
      chosen == XR_ENVIRONMENT_BLEND_MODE_ALPHA_BLEND
          ? " (the runtime's environment shows behind our layers)"
          : "");
  return chosen;
}

bool MainCaptureScreenRect(RECT& rect) {
  if (g_mainLayer.capture.isWindow && g_mainLayer.capture.hwnd) {
    return GetWindowRect(g_mainLayer.capture.hwnd, &rect) != 0;
  }
  if (g_mainLayer.capture.monitor) {
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    if (GetMonitorInfo(g_mainLayer.capture.monitor, &info)) {
      rect = info.rcMonitor;
      return true;
    }
  }
  return false;
}

// One surface - the VS Code panel or the flat desktop plane - with the same
// gestures:
//   grip                grab and move (two hands: move, scale, yaw/pitch/roll)
//   grip + thumbstick   push away / pull closer
//   trigger             left click (flat pointer mode only)
//   A/X                 right click, B/Y middle click (flat pointer mode only)
//   thumbstick, no grip scroll the window under the laser (flat pointer mode)
// window is the real window the panel pixels come from; nullptr means the
// surface is the captured desktop/window, so the cursor maps onto that capture.
// A hand is "in use" while any control is engaged. Used to decide whether it
// may click or grab; hovering does not require it.
bool HandEngaged(const HandFrame& hand) {
  if (!hand.tracked) return false;
  return hand.squeezeClick || hand.triggerClick || hand.stickClick ||
         hand.menuClick || hand.xClick || hand.yClick || hand.aClick ||
         hand.bClick || std::fabs(hand.stick[0]) > 0.2f ||
         std::fabs(hand.stick[1]) > 0.2f;
}

// Direct UI clicks for our own window: the OS mouse path depends on focus and
// foreground, which a laser-driven virtual cursor cannot guarantee. We own this
// window, so press the control ourselves.
bool ClickMenuControlAt(float u, float v) {
  if (!g_menuHwnd || !IsWindow(g_menuHwnd)) return false;

  RECT client = {};
  if (!GetClientRect(g_menuHwnd, &client)) return false;
  POINT point = {
      static_cast<LONG>(std::clamp(u, 0.0f, 1.0f) * client.right),
      static_cast<LONG>(std::clamp(v, 0.0f, 1.0f) * client.bottom)};

  HWND child = ChildWindowFromPointEx(g_menuHwnd, point, CWP_SKIPINVISIBLE);
  if (!child || child == g_menuHwnd) return false;

  if (MenuSliderClick(child, point)) return true;

  wchar_t className[32] = {};
  GetClassNameW(child, className, 32);

  if (wcscmp(className, L"Button") == 0) {
    SendMessageW(child, BM_CLICK, 0, 0);
    return true;
  }
  if (wcscmp(className, L"ListBox") == 0) {
    const LRESULT item =
        SendMessageW(child, LB_ITEMFROMPOINT, 0, MAKELPARAM(point.x, point.y));
    if (HIWORD(item) == 0) {
      SendMessageW(child, LB_SETCURSEL, LOWORD(item), 0);
      SendMessageW(g_menuHwnd,
                   WM_COMMAND,
                   MAKEWPARAM(GetDlgCtrlID(child), LBN_SELCHANGE),
                   reinterpret_cast<LPARAM>(child));
    }
    return true;
  }
  return false;
}

// A double-click must be one gesture, not two lucky clicks. Windows' own window
// is tight for a laser aimed at 2 m, so a second primary press inside this
// longer window is turned into a complete double-click at the exact pixel the
// first click landed on.
constexpr uint64_t kDoubleClickWindowMs = 700;

// Hand travel that turns an armed press into a drag. Below this, the trigger is a
// click and is dispatched on release, so hand jitter cannot nudge a desktop icon.
constexpr float kClickDragMetres = 0.015f;

void UpdateSurface(const FrameData& frame, XrPosef& pose, XrExtent2Df& size,
                   PanelInteraction& state, const char* name, HWND window,
                   bool useCaptureRect, GrabSurface surface,
                   bool pointerAlways = false, unsigned hands = 3) {
  const bool pointerMode = pointerAlways || !ModFaceLocked();
  const bool leftAllowed = (hands & 1u) != 0;
  const bool rightAllowed = (hands & 2u) != 0;

  // A hand that is gripping is manipulating a surface. None of its trigger,
  // buttons or thumbstick deflection may reach the PC until it lets go; grip +
  // stick still pushes and pulls the surface further down.
  const bool leftUsable = !frame.left.squeezeClick;
  const bool rightUsable = !frame.right.squeezeClick;

  auto screenPoint = [&](const XrVector2f& uv, POINT& out) {
    RECT rect = {};
    if (window) {
      // Map the UV onto the rectangle that was actually captured. The menu is
      // PrintWindow client-only; every other window capture is Windows Graphics
      // Capture, which captures the whole window including its frame, so using
      // the client rect there shifts every click by the caption and border.
      RECT area = {};
      POINT origin = {0, 0};
      if (window && window == g_menuHwnd) {
        if (!GetClientRect(window, &area)) return false;
        if (!ClientToScreen(window, &origin)) return false;
      } else {
        if (!GetWindowRect(window, &area)) return false;
        origin = {area.left, area.top};
      }
      out.x = origin.x +
              static_cast<LONG>(uv.x * (area.right - area.left));
      out.y = origin.y +
              static_cast<LONG>(uv.y * (area.bottom - area.top));
      return true;
    }
    if (!useCaptureRect || !MainCaptureScreenRect(rect)) return false;
    out.x = rect.left + static_cast<LONG>(uv.x * (rect.right - rect.left));
    out.y = rect.top + static_cast<LONG>(uv.y * (rect.bottom - rect.top));
    return true;
  };

  auto hitFor = [&](const HandFrame& hand, XrVector3f& hit,
                    XrVector3f& local, XrVector2f& uv, float& distance) {
    if (!hand.tracked) return false;
    return IntersectPanel(hand.aim, pose, size, hit, uv, local, distance);
  };

  XrVector3f leftHit = {};
  XrVector3f rightHit = {};
  XrVector3f leftLocal = {};
  XrVector3f rightLocal = {};
  XrVector2f leftUv = {};
  XrVector2f rightUv = {};
  float leftDistance = 0.0f;
  float rightDistance = 0.0f;
  const bool leftHitPanel =
      leftAllowed && hitFor(frame.left, leftHit, leftLocal, leftUv, leftDistance);
  const bool rightHitPanel =
      rightAllowed &&
      hitFor(frame.right, rightHit, rightLocal, rightUv, rightDistance);
  const bool anyHit = leftHitPanel || rightHitPanel;

  // Hover moves the real cursor onto the surface, in pointer mode only. A hand
  // that holds a mouse button owns the pointer: nothing moves the cursor out
  // from under a drag. Otherwise the dominant hand drives it when it is on a
  // surface, and the other hand only when the dominant one is not. The cursor
  // is frozen for the double-click window after a click: hand jitter between
  // the two presses otherwise moves it out of the double-click box and Windows
  // never reports a double-click.
  bool clickHeld = false;
  int clickOwnerHand = -1;
  for (int which = 0; which < 3; ++which) {
    if (state.held[which] >= 0) {
      clickHeld = true;
      if (clickOwnerHand < 0) clickOwnerHand = state.held[which];
    }
  }
  // Dominance: the dominant hand owns the mouse and keeps it when lasers cross a
  // surface edge. Only an explicit action from a hand takes it - a trigger,
  // A/B, X/Y, or a stick scroll - and never while a button is held, so a drag
  // cannot be stolen mid-way.
  const bool anyButtonDown =
      g_mouseOwner[0] >= 0 || g_mouseOwner[1] >= 0 || g_mouseOwner[2] >= 0;
  if (!anyButtonDown && !clickOwnerHand) {
    const bool leftActs = leftUsable && (frame.left.triggerClick ||
                                         frame.left.xClick || frame.left.yClick);
    const bool rightActs = rightUsable && (frame.right.triggerClick ||
                                           frame.right.aClick ||
                                           frame.right.bClick);
    if (leftActs && !rightActs) g_dominantHand = 0;
    if (rightActs && !leftActs) g_dominantHand = 1;
  }

  // Move the cursor to the pointer hand. Called AFTER the button state is
  // updated, so the frame that releases a button already counts as "inside the
  // double-click window" and freezes too - otherwise the cursor jumps to the
  // current ray on release and the second click misses Windows' 4x4 px box.
  auto updateHoverCursor = [&]() {
    bool anyHeld = false;
    bool armedWaiting = false;
    for (int which = 0; which < 3; ++which) {
      anyHeld |= state.held[which] >= 0;
      if (state.armed[which] && !state.downSent[which]) armedWaiting = true;
    }
    if (!pointerMode) return;

    // While a press is still "armed" the cursor stays exactly on the press point:
    // if the hand never leaves the deadzone the click must land there, not where
    // the hand drifted to.
    if (armedWaiting) return;

    // Freeze only when nothing is held: a held button IS a drag, and a drag must
    // keep following the hand. The freeze exists for the gap between the two
    // clicks of a double-click.
    const uint64_t now = GetTickCount64();
    if (!anyHeld && state.lastClickMs != 0 &&
        now - state.lastClickMs <
            static_cast<uint64_t>(GetDoubleClickTime())) {
      return;
    }

    int hand = -1;
    for (int which = 0; which < 3; ++which) {
      if (state.held[which] >= 0) {
        hand = state.held[which];
        break;
      }
    }
    if (hand < 0) hand = g_dominantHand;
    if (!(hand == 0 ? leftHitPanel : rightHitPanel)) return;

    POINT point = {};
    const XrVector2f& uv = hand == 0 ? leftUv : rightUv;
    if (!screenPoint(uv, point)) return;
    SetCursorPos(point.x, point.y);
    g_cursorSurface = surface;  // this layer draws the cursor this frame
    if (g_cfg.verbose) {
      // Once a second: the surface, the hand, the UV, the pixel we asked for and
      // the pixel Windows reports. A mismatch here is the mapping or the process
      // DPI context; a match means the image and the pixel disagree.
      static uint64_t lastCurs = 0;
      if (now - lastCurs >= 1000) {
        lastCurs = now;
        POINT actual = {};
        GetCursorPos(&actual);
        VLog("cursor: %s hand %s uv=(%.3f, %.3f) set=(%ld, %ld) now=(%ld, %ld)",
             name, hand == 0 ? "left" : "right", uv.x, uv.y, point.x, point.y,
             actual.x, actual.y);
      }
    }
  };

  // Which hand's laser a press acts on: the pressing hand, which the dominance
  // rule above has just made dominant. If that laser is not on this surface
  // there is nothing to click - a press in mid-air does not click through the
  // other hand.
  auto pressedHand = [&](bool leftPressed, bool rightPressed) {
    const bool leftCan = leftPressed && leftHitPanel;
    const bool rightCan = rightPressed && rightHitPanel;
    if (leftCan && rightCan) return g_dominantHand;
    if (leftCan) return 0;
    if (rightCan) return 1;
    return -1;
  };
  const bool clickMode = pointerMode && !g_triggerChordLatched;
  const int triggerHand =
      clickMode ? pressedHand(frame.left.triggerClick && leftUsable &&
                                  leftHitPanel,
                              frame.right.triggerClick && rightUsable &&
                                  rightHitPanel)
                : -1;
  const int rightHandPress =
      clickMode ? pressedHand(frame.left.xClick && leftUsable && leftHitPanel,
                              frame.right.aClick && rightUsable && rightHitPanel)
                : -1;
  const int middleHandPress =
      clickMode ? pressedHand(frame.left.yClick && leftUsable && leftHitPanel,
                              frame.right.bClick && rightUsable && rightHitPanel)
                : -1;

  if (clickMode && ((frame.left.triggerClick && leftUsable) ||
                    (frame.right.triggerClick && rightUsable)) &&
      triggerHand < 0) {
    RateLimitedLog("click: trigger seen but not routed (%s mask=%u L=%d R=%d)",
                   name, hands, leftHitPanel ? 1 : 0, rightHitPanel ? 1 : 0);
  }

  if (g_cfg.verbose &&
      (frame.left.triggerClick || frame.right.triggerClick) && clickMode) {
    RateLimitedLog(
        "clickdbg %s: trig L=%d R=%d usable %d/%d hit %d/%d hand=%d held "
        "%d,%d,%d mode=%d",
        name, frame.left.triggerClick ? 1 : 0,
        frame.right.triggerClick ? 1 : 0, leftUsable ? 1 : 0,
        rightUsable ? 1 : 0, leftHitPanel ? 1 : 0, rightHitPanel ? 1 : 0,
        triggerHand, state.held[0], state.held[1], state.held[2],
        pointerMode ? 1 : 0);
  }

  auto claim = [&](int hand) {
    if (hand < 0) return;
    g_dominantHand = hand;
    POINT point = {};
    if (screenPoint(hand == 0 ? leftUv : rightUv, point)) {
      SetCursorPos(point.x, point.y);
      g_cursorSurface = surface;
    }
  };

  // Still pressing button `which` with hand `hand`? Release is decided from the
  // hand's own button level, not from this surface's routing mask, so a hand
  // that drifts off the surface still releases what it was holding.
  auto stillPressing = [&](int which, int hand) {
    if (hand < 0) return false;
    const HandFrame& h = hand == 0 ? frame.left : frame.right;
    if (!h.tracked) return false;
    if (!(hand == 0 ? leftHitPanel : rightHitPanel)) return false;
    switch (which) {
      case 0: return h.triggerClick;
      case 1: return hand == 0 ? h.xClick : h.aClick;
      default: return hand == 0 ? h.yClick : h.bClick;
    }
  };

  // The hand whose button is physically down for this button this frame, or -1.
  // It is what a press or release is measured against; the hand the click acts
  // on may be the other one when that is the hand on the surface.
  auto pressingSource = [&](int which) {
    auto down = [&](const HandFrame& h) {
      if (!h.tracked) return false;
      switch (which) {
        case 0: return h.triggerClick;
        case 1: return h.xClick || h.aClick;
        default: return h.yClick || h.bClick;
      }
    };
    if (down(frame.left)) return 0;
    if (down(frame.right)) return 1;
    return -1;
  };

  struct ClickButton {
    int which;
    int hand;  // the hand the click acts on this frame, or -1
  };
  const ClickButton buttons[3] = {
      {0, triggerHand},
      {1, rightHandPress},
      {2, middleHandPress},
  };

  for (const ClickButton& b : buttons) {
    int& held = state.held[b.which];
    int& heldBy = state.heldBy[b.which];
    if (b.hand >= 0 && g_cfg.verbose) {
      VLog("press %s: which=%d hand=%d held=%d owner=%d", name, b.which,
           b.hand, held, g_mouseOwner[b.which]);
    }
    if (b.hand >= 0 && held < 0) {
      // A button already down belongs to the hand that pressed it: the other
      // trigger must not take the drag over.
      if (g_mouseOwner[b.which] >= 0 && g_mouseOwner[b.which] != b.hand) {
        RateLimitedLog("click: button %d held by the other hand", b.which);
        continue;
      }
      held = b.hand;
      heldBy = pressingSource(b.which);
      if (heldBy < 0) heldBy = b.hand;
      if (!window || window != g_menuHwnd) g_mouseOwner[b.which] = b.hand;

      // A late second press from the SAME hand becomes one clean double-click,
      // at the exact pixel the first click landed on. Aiming a laser at 2 m
      // cannot reliably land twice inside Windows' 4x4 px box, so the gesture is
      // synthesised rather than hoped for; the physical press is swallowed. A
      // press from the other hand is always a fresh single click.
      const uint64_t pressNow = GetTickCount64();
      const bool sameHand = state.lastClickHand == b.hand;
      const uint64_t sinceClick =
          state.lastClickMs != 0 && pressNow >= state.lastClickMs
              ? pressNow - state.lastClickMs
              : 0;
      const bool menuSurface = window && window == g_menuHwnd;
      if (b.which == 0 && !menuSurface && sameHand && state.lastClickMs != 0 &&
          sinceClick > static_cast<uint64_t>(GetDoubleClickTime()) &&
          sinceClick <= kDoubleClickWindowMs) {
        state.swallowed[b.which] = true;
        state.lastClickMs = 0;  // the gesture is consumed
        SetCursorPos(state.lastClickX, state.lastClickY);
        SendMouseButtonEx(true, 0);
        SendMouseButtonEx(false, 0);
        Sleep(20);  // keep the two clicks distinct for the OS
        SendMouseButtonEx(true, 0);
        SendMouseButtonEx(false, 0);
        Log("click: double-click at (%ld, %ld) hand %s", state.lastClickX,
            state.lastClickY, b.hand == 0 ? "left" : "right");
        continue;
      }

      // Our own menu window: click the control directly instead of relying on
      // the OS mouse reaching a window that is not foreground.
      if (window && window == g_menuHwnd) {
        if (b.which == 0) {
          const XrVector2f& uv = b.hand == 0 ? leftUv : rightUv;
          ClickMenuControlAt(uv.x, uv.y);
        }
        claim(b.hand);
        continue;
      }

      // Put the cursor on THIS hand's laser before pressing. SendInput clicks at
      // the current cursor position, so pressing first would send the click to
      // wherever the hover pointer happened to be - which is the whole "the
      // other hand is clicking" and "the click misses the arrow" report.
      if (b.which == 0) {
        const bool withinOsWindow =
            sameHand && state.lastClickMs != 0 &&
            sinceClick <= static_cast<uint64_t>(GetDoubleClickTime());
        if (withinOsWindow) {
          // Second click inside Windows' own window: keep the cursor exactly
          // where the first one was, or jitter moves it out of the box.
          g_dominantHand = b.hand;
        } else {
          claim(b.hand);
        }
        state.lastClickMs = pressNow;
        state.lastClickHand = b.hand;
        POINT landed = {};
        if (GetCursorPos(&landed)) {
          state.lastClickX = landed.x;
          state.lastClickY = landed.y;
        }
      } else {
        claim(b.hand);
      }

      // Arm the press instead of committing it: if the hand stays inside the
      // 6DOF deadzone this becomes a clean click on release (at the press point),
      // and only past the deadzone does it commit as a drag. Flat-mode mouse
      // only - the menu path above has already returned.
      state.armed[b.which] = true;
      state.downSent[b.which] = false;
      state.pressAim[b.which] = (b.hand == 0 ? frame.left : frame.right).aim.position;
      {
        POINT at = {};
        if (GetCursorPos(&at)) {
          state.pressX[b.which] = at.x;
          state.pressY[b.which] = at.y;
        }
      }

      if (window == nullptr) {
        Log("click: desktop button %d hand %s (armed)", b.which,
            b.hand == 0 ? "left" : "right");
      }
      if (g_cfg.verbose) {
        POINT clicked = {};
        const XrVector2f& uv = b.hand == 0 ? leftUv : rightUv;
        if (screenPoint(uv, clicked)) {
          Log("click: %s button %d hand %s uv=(%.3f, %.3f) at (%ld, %ld)",
              name, b.which, b.hand == 0 ? "left" : "right", uv.x, uv.y,
              clicked.x, clicked.y);
        }
      }
      if (b.which == 0 && window && IsIconic(window)) {
        ShowWindow(window, SW_RESTORE);
        SetForegroundWindow(window);
      }
    } else if (held >= 0 &&
               !stillPressing(b.which, heldBy < 0 ? held : heldBy)) {
      if (state.swallowed[b.which]) {
        state.swallowed[b.which] = false;  // the press was a synthesised click
      } else if (!window || window != g_menuHwnd) {
        if (state.downSent[b.which]) {
          SendMouseButtonEx(false, b.which);  // end the drag
        } else if (state.armed[b.which]) {
          // Never left the deadzone: a click at the press point, not a 1-2 px
          // drag that nudges whatever was under the cursor.
          SetCursorPos(state.pressX[b.which], state.pressY[b.which]);
          SendMouseButtonEx(true, b.which);
          SendMouseButtonEx(false, b.which);
        }
      }
      state.armed[b.which] = false;
      state.downSent[b.which] = false;
      if (g_mouseOwner[b.which] == held) g_mouseOwner[b.which] = -1;
      held = -1;
      heldBy = -1;
    }
  }

  // Commit an armed press as a drag once the hand leaves the deadzone.
  for (int which = 0; which < 3; ++which) {
    if (!state.armed[which] || state.downSent[which]) continue;
    const int hand = state.heldBy[which] >= 0 ? state.heldBy[which]
                                              : state.held[which];
    if (hand < 0) continue;
    const HandFrame& h = hand == 0 ? frame.left : frame.right;
    const float travel =
        VecLength(VecSub(h.aim.position, state.pressAim[which]));
    if (travel <= kClickDragMetres) continue;

    // Move to where the hand is now and send the press: from here it is a drag.
    const XrVector2f& uv = hand == 0 ? leftUv : rightUv;
    POINT now = {};
    if (screenPoint(uv, now)) SetCursorPos(now.x, now.y);
    SendMouseButtonEx(true, which);
    state.downSent[which] = true;
    if (g_cfg.verbose) {
      VLog("drag %s: button %d after %.3f m", name, which, travel);
    }
  }

  updateHoverCursor();

  // Over the menu, a stick nudges the slider under the laser. Done here rather
  // than through the OS wheel so the direction is ours: up increases.
  if (surface == GrabSurface::Menu && g_menuHwnd && IsWindow(g_menuHwnd)) {
    const int hand = g_dominantHand;
    const bool hits = hand == 0 ? leftHitPanel : rightHitPanel;
    const float stickY = hand == 0 ? frame.left.stick[1] : frame.right.stick[1];
    if (hits && std::fabs(stickY) > 0.5f) {
      RECT client = {};
      if (GetClientRect(g_menuHwnd, &client)) {
        const XrVector2f& uv = hand == 0 ? leftUv : rightUv;
        POINT point = {
            static_cast<LONG>(std::clamp(uv.x, 0.0f, 1.0f) * client.right),
            static_cast<LONG>(std::clamp(uv.y, 0.0f, 1.0f) * client.bottom)};
        static uint64_t lastNudge = 0;
        const uint64_t now = GetTickCount64();
        if (now - lastNudge >= 80) {
          lastNudge = now;
          MenuSliderNudge(point, stickY);
        }
      }
    }
  }

  // Grabs and clicks need the hand to be actually in use; hovering does not.
  // A held chord (grips + stick clicks) must not also start a grab: the owner
  // asked for the chord press to do nothing else until the grips are released.
  const bool leftGripRaw = HandEngaged(frame.left) && frame.left.tracked &&
                           frame.left.squeezeClick;
  const bool rightGripRaw = HandEngaged(frame.right) && frame.right.tracked &&
                            frame.right.squeezeClick;
  const bool leftGrip = leftAllowed && leftGripRaw && !g_gripChordLatched;
  const bool rightGrip = rightAllowed && rightGripRaw && !g_gripChordLatched;

  // Only a hand that is not already holding something else may grab here.
  const bool leftFree = g_leftGrab == GrabSurface::None || g_leftGrab == surface;
  const bool rightFree =
      g_rightGrab == GrabSurface::None || g_rightGrab == surface;

  // Two hands: a rigid two-point grab on the controllers themselves. The line
  // between them sets the scale, the turn sets yaw/pitch/roll, and the midpoint
  // moves it. Rays are not involved, so hands pointing away still grab it, and
  // a two-hand grab may start when only one of the two lasers is on the surface.
  const bool twoHandEligible =
      leftGripRaw && rightGripRaw && !g_gripChordLatched && leftFree &&
      rightFree && (leftAllowed || rightAllowed || state.twoHand);
  if (twoHandEligible) {
    if (!state.twoHand) {
      state.twoHand = true;
      state.dragging = false;
      g_leftGrab = surface;
      g_rightGrab = surface;
      state.startLeftHit = frame.left.aim.position;
      state.startRightHit = frame.right.aim.position;
      const float span =
          VecLength(VecSub(state.startRightHit, state.startLeftHit));
      state.startDistance = span > 0.05f ? span : 0.0f;
      state.startMid =
          VecScale(VecAdd(state.startLeftHit, state.startRightHit), 0.5f);
      state.startPose = pose;
      state.startSize = size;
      state.startGripQuat = QuatFromHands(
          frame.left.aim.position, frame.right.aim.position,
          frame.left.aim.orientation, frame.right.aim.orientation);
      state.lastCubeQuat = state.startGripQuat;

      // Where each hand touched the surface, in the surface's own frame, so
      // the grab spheres stay glued to it while it moves and turns. The contact
      // point is where that hand's laser meets the surface, clamped to the
      // rectangle so the sphere is always on the panel rather than floating at
      // the controller's depth.
      auto localOf = [&](const HandFrame& hand) {
        XrVector3f world = {};
        float distance = 0.0f;
        if (!IntersectPlane(hand.aim, pose, world, distance)) {
          const XrVector3f normal =
              QuatRotate(pose.orientation, {0.0f, 0.0f, 1.0f});
          const float offset =
              VecDot(VecSub(hand.aim.position, pose.position), normal);
          world = VecSub(hand.aim.position, VecScale(normal, offset));
        }
        XrVector3f local = QuatRotate(QuatConjugate(pose.orientation),
                                      VecSub(world, pose.position));
        local.x = std::clamp(local.x, -size.width * 0.5f, size.width * 0.5f);
        local.y = std::clamp(local.y, -size.height * 0.5f, size.height * 0.5f);
        local.z = 0.0f;
        return local;
      };
      state.startLeftLocal = localOf(frame.left);
      state.startRightLocal = localOf(frame.right);
      state.currentScale = 1.0f;

      Log("%s: two-hand grab, span %.2f m", name, span);
    } else {
      const XrVector3f leftNow = frame.left.aim.position;
      const XrVector3f rightNow = frame.right.aim.position;
      const XrVector3f v0 = VecSub(state.startRightHit, state.startLeftHit);
      const XrVector3f v1 = VecSub(rightNow, leftNow);
      const XrVector3f midNow = VecScale(VecAdd(leftNow, rightNow), 0.5f);

      // A rigid frame from both controllers, so the surface turns with the
      // hands in every axis - yaw, pitch, roll and twist. Dead zone ~0.5
      // degrees. When the hand line becomes parallel to the controllers'
      // forward the frame is ill-defined, so the previous orientation is kept
      // rather than letting it jump or freeze.
      XrQuaternionf currentQuat = QuatFromHands(
          leftNow, rightNow, frame.left.aim.orientation,
          frame.right.aim.orientation);
      {
        const XrVector3f line = VecNormalize(VecSub(rightNow, leftNow));
        const XrVector3f forward = VecNormalize(
            VecAdd(QuatRotate(frame.left.aim.orientation, {0.0f, 0.0f, -1.0f}),
                   QuatRotate(frame.right.aim.orientation, {0.0f, 0.0f, -1.0f})));
        const XrVector3f perpendicular =
            VecSub(forward, VecScale(line, VecDot(forward, line)));
        if (VecLength(perpendicular) < 0.15f) {
          currentQuat = state.lastCubeQuat;
        } else {
          state.lastCubeQuat = currentQuat;
        }
      }
      XrQuaternionf delta =
          QuatMul(currentQuat, QuatConjugate(state.startGripQuat));
      NormalizeQuat(delta);
      const float angle =
          2.0f * std::acos(std::clamp(std::fabs(delta.w), 0.0f, 1.0f));
      if (angle < 0.01f) delta = IdentityPose().orientation;
      pose.orientation = QuatMul(delta, state.startPose.orientation);
      NormalizeQuat(pose.orientation);

      // Scale only while the hands separate along the line they started on.
      // Moving one hand forward changes that line's direction instead, which is
      // a yaw, so it must not zoom.
      float scale = 1.0f;
      const float len0 = VecLength(v0);
      const float len1 = VecLength(v1);
      if (len0 > 0.05f && len1 > 1e-3f) {
        const float alignment =
            std::fabs(VecDot(VecNormalize(v0), VecNormalize(v1)));
        if (alignment > 0.9f) {  // within ~25 degrees of the original line
          const float ratio = len1 / len0;
          if (ratio > 1.05f || ratio < 0.95f) {
            scale = std::clamp(ratio, 0.25f, 4.0f);
          }
        }
      }

      // The panel's rotation is taken straight from the virtual frame, so the
      // picture frame and the panel stay parallel and any rotation error shows.
      pose.orientation = currentQuat;
      if (g_cfg.panelFlip180) {
        pose.orientation = QuatMul(pose.orientation,
                                   AxisAngleQuat({0.0f, 0.0f, 1.0f}, kPi));
      }
      NormalizeQuat(pose.orientation);

      // Relative manipulation: the hands describe a virtual cube, and the panel
      // takes the cube's changes since the grab started - translation, rotation
      // and scale - applied to where the panel already was. It never snaps to
      // the hands.
      const XrVector3f midDelta = VecSub(midNow, state.startMid);
      pose.position = VecAdd(state.startPose.position, midDelta);
      size = {state.startSize.width * scale, state.startSize.height * scale};
      state.currentScale = scale;
    }
  } else if (state.twoHand) {
    state.twoHand = false;
  } else {
    // One-hand drag/tilt with whichever hand is gripping. Grabbing is what the
    // grip is for: in the flat view any surface, in VR only the panel.
    const bool leftDrag = leftGrip && !rightGrip;
    const HandFrame& dragHand = leftDrag ? frame.left : frame.right;
    const bool dragHits = leftDrag ? leftHitPanel : rightHitPanel;
    const XrVector3f& dragLocal = leftDrag ? leftLocal : rightLocal;
    const float dragDistance = leftDrag ? leftDistance : rightDistance;
    const bool gripping = leftDrag || (!leftDrag && rightGrip);
    const bool handFree = leftDrag ? leftFree : rightFree;

    if (gripping && handFree && dragHits && !state.dragging) {
      state.dragging = true;
      state.dragHand = leftDrag ? 0 : 1;
      if (leftDrag) {
        g_leftGrab = surface;
      } else {
        g_rightGrab = surface;
      }
      state.localPoint = dragLocal;
      state.distance = dragDistance;
      state.startGripOrientation = dragHand.aim.orientation;
      state.startPanelOrientation = pose.orientation;
    }

    if (state.dragging && gripping && dragHand.tracked) {
      const XrQuaternionf delta =
          QuatMul(dragHand.aim.orientation,
                  QuatConjugate(state.startGripOrientation));
      const XrVector3f swing = QuatRotate(delta, {0.0f, 0.0f, -1.0f});

      XrQuaternionf tilt = QuatShortestArc({0.0f, 0.0f, -1.0f}, swing);
      if (!std::isfinite(tilt.x) || !std::isfinite(tilt.y) ||
          !std::isfinite(tilt.z) || !std::isfinite(tilt.w)) {
        tilt = IdentityPose().orientation;
      }
      pose.orientation = QuatMul(tilt, state.startPanelOrientation);
      NormalizeQuat(pose.orientation);

      const XrVector3f forward =
          QuatRotate(dragHand.aim.orientation, {0.0f, 0.0f, -1.0f});
      const XrVector3f target =
          VecAdd(dragHand.aim.position, VecScale(forward, state.distance));
      const XrVector3f rotatedLocal = QuatRotate(
          pose.orientation,
          QuatRotate(QuatConjugate(state.startPanelOrientation),
                     state.localPoint));
      pose.position = VecSub(target, rotatedLocal);
    } else if (state.dragging && !gripping) {
      state.dragging = false;
      state.dragHand = -1;
    }

    // The gripping hand's own stick pushes/pulls. While dragging it adjusts
    // the grab distance instead of the position, or the drag would overwrite
    // it every frame.
    if (gripping) {
      const float dy = leftDrag ? frame.left.stick[1] : frame.right.stick[1];
      if (std::fabs(dy) > 0.15f) {
        // Relative to the current distance, so the push feels the same near and
        // far. Limits are only sanity bounds.
        const float distance =
            state.dragging ? state.distance : VecLength(pose.position);
        const float step =
            dy * 0.006f * std::clamp(distance, 0.5f, 10.0f);
        if (state.dragging) {
          state.distance = std::clamp(state.distance + step, 0.25f, 20.0f);
        } else if (anyHit) {
          const XrVector3f normal =
              QuatRotate(pose.orientation, {0.0f, 0.0f, 1.0f});
          pose.position = VecSub(pose.position, VecScale(normal, step));
        }
      }
    } else if (anyHit && pointerMode) {
      // Not gripping and nothing is clicking: the stick is the scroll wheel for
      // the window under the laser. A deliberate scroll from one hand also takes
      // the pointer, per the dominance rule.
      const float leftY = frame.left.stick[1];
      const float rightY = frame.right.stick[1];
      const bool leftScroll = leftUsable && std::fabs(leftY) > 0.5f;
      const bool rightScroll = rightUsable && std::fabs(rightY) > 0.5f;
      int scrollHand = g_dominantHand;
      if (leftScroll && !rightScroll) scrollHand = 0;
      if (rightScroll && !leftScroll) scrollHand = 1;
      if (!anyButtonDown) g_dominantHand = scrollHand;
      SendWheelFromStick(scrollHand == 0 ? leftY : rightY);
    }
  }

  // A hand that drops out releases only the buttons it owns. Releasing every
  // button here would also cancel a drag the other hand still holds.
  for (int which = 0; which < 3; ++which) {
    const int hand = state.heldBy[which] >= 0 ? state.heldBy[which]
                                              : state.held[which];
    if (hand < 0) continue;
    const HandFrame& h = hand == 0 ? frame.left : frame.right;
    if (h.tracked) continue;
    if (!window || window != g_menuHwnd) SendMouseButtonEx(false, which);
    if (g_mouseOwner[which] == hand) g_mouseOwner[which] = -1;
    state.held[which] = -1;
    state.heldBy[which] = -1;
  }
  if (!frame.left.tracked && !frame.right.tracked) {
    state.dragging = false;
    state.twoHand = false;
  }

  // Keep the surface in front of the head. The stick is relative, so these are
  // only sanity limits, not the usual range.
  {
    const float length = VecLength(pose.position);
    if (length > 20.0f) {
      pose.position = VecScale(VecNormalize(pose.position), 20.0f);
    } else if (length > 0.0f && length < 0.25f) {
      pose.position = VecScale(VecNormalize(pose.position), 0.25f);
    }
  }

  // When a grab ends, record where the surface was left so a good layout can be
  // baked in as the default.
  const bool grabbing = state.dragging || state.twoHand;
  if (state.wasGrabbing && !grabbing) {
    Log("%s placed: pos=(%.3f, %.3f, %.3f) size=(%.2f x %.2f) "
        "quat=(%.3f, %.3f, %.3f, %.3f)",
        name, pose.position.x, pose.position.y, pose.position.z, size.width,
        size.height, pose.orientation.x, pose.orientation.y,
        pose.orientation.z, pose.orientation.w);
    UpdateLayoutButtons();
  }
  state.wasGrabbing = grabbing;

  // Live logging while it is being moved, rate limited and only on a real
  // change, so the log shows the layout as it is dragged into place.
  const uint64_t nowMs = GetTickCount64();
  if (nowMs - state.lastLogMs >= 400 || !state.hasLogged) {
    const float moved =
        VecLength(VecSub(pose.position, state.loggedPose.position));
    const float resized =
        std::fabs(size.width - state.loggedSize.width) +
        std::fabs(size.height - state.loggedSize.height);
    const float turned = 1.0f - std::fabs(
        pose.orientation.x * state.loggedPose.orientation.x +
        pose.orientation.y * state.loggedPose.orientation.y +
        pose.orientation.z * state.loggedPose.orientation.z +
        pose.orientation.w * state.loggedPose.orientation.w);
    if (!state.hasLogged || moved > 0.01f || resized > 0.02f ||
        turned > 0.0005f) {
      state.loggedPose = pose;
      state.loggedSize = size;
      state.hasLogged = true;
      state.lastLogMs = nowMs;
      Log("%s: pos=(%.3f, %.3f, %.3f) size=(%.2f x %.2f) "
          "quat=(%.3f, %.3f, %.3f, %.3f)",
          name, pose.position.x, pose.position.y, pose.position.z, size.width,
          size.height, pose.orientation.x, pose.orientation.y,
          pose.orientation.z, pose.orientation.w);
    }
  }
}

enum class GSurface { None, Menu, Panel, Plane };

// Hover sweep counters, per hand: how many times each laser has entered a
// surface. Useful because "the laser was over the desktop" is otherwise a
// memory, not a measurement.
GSurface g_lastRoute[2] = {GSurface::None, GSurface::None};
unsigned g_hoverEnters[2] = {0, 0};

// The surface a hand's laser is on. Priority decides between surfaces that are
// actually visible (menu, then panel, then desktop), but a hit only counts when
// nothing else is nearer along the same ray: a panel behind the desktop plane is
// not on screen there, so it must not capture the click. In practice the nearer
// surface is the visible one, and priority settles near-ties.
GSurface NearestSurface(const HandFrame& hand, float& distance,
                        const char* name) {
  distance = 0.0f;
  constexpr float kOcclusionEpsilon = 0.001f;  // 1 mm

  auto hitDistance = [&](const PresentLayer& layer) {
    XrVector3f point = {};
    XrVector3f local = {};
    XrVector2f uv = {};
    float d = 0.0f;
    if (!layer.active) return -1.0f;
    if (!IntersectPanel(hand.aim, layer.pose, layer.size, point, uv, local, d)) {
      return -1.0f;
    }
    return d;
  };

  const float menuD = hitDistance(g_menuLayer);
  const float panelD = hitDistance(g_panelLayer);
  const float planeD = ModFaceLocked() ? -1.0f : hitDistance(g_mainLayer);

  // The menu is a small popup drawn on top of everything: if the laser crosses
  // it, it consumes the input regardless of what is nearer. The panel and the
  // desktop are different - the panel is huge, so a panel hit that is hidden
  // behind the desktop plane must not capture the click.
  auto visible = [&](float d) {
    if (d < 0.0f) return false;
    if (panelD >= 0.0f && panelD < d - kOcclusionEpsilon) return false;
    if (planeD >= 0.0f && planeD < d - kOcclusionEpsilon) return false;
    return true;
  };

  GSurface result = GSurface::None;
  if (menuD >= 0.0f) {
    distance = menuD;
    result = GSurface::Menu;
  } else if (visible(panelD)) {
    distance = panelD;
    result = GSurface::Panel;
  } else if (visible(planeD)) {
    distance = planeD;
    result = GSurface::Plane;
  }

  // Verbose, once a second per hand: what each surface offers, and what won.
  // A "no clicks dispatched" report is answered by these three numbers.
  if (g_cfg.verbose) {
    static uint64_t lastRouteLog[2] = {0, 0};
    const int side = (name && name[0] == 'r') ? 1 : 0;
    const uint64_t now = GetTickCount64();
    if (now - lastRouteLog[side] >= 1000) {
      lastRouteLog[side] = now;
      VLog("route %s: menu=%.2f panel=%.2f plane=%.2f -> %s", name, menuD,
           panelD, planeD,
           result == GSurface::Menu
               ? "menu"
               : (result == GSurface::Panel
                      ? "panel"
                      : (result == GSurface::Plane ? "plane" : "none")));
    }
  }

  return result;
}void UpdatePanelInteraction(const FrameData& frame, unsigned hands) {
  if (!g_panelHwnd || !IsWindow(g_panelHwnd) || !g_panelLayer.active) return;
  const PanelInteraction& state = g_panelInteraction;
  // An active grab must keep being updated even with no hand routed here, or a
  // grab that ended off-surface can never clear and masks every other surface.
  if (hands == 0 && state.held[0] < 0 && state.held[1] < 0 &&
      state.held[2] < 0 && !state.dragging && !state.twoHand) {
    return;
  }

  UpdateSurface(frame, g_panelLayer.pose, g_panelLayer.size, g_panelInteraction,
                "panel", g_panelHwnd, false, GrabSurface::Panel, false, hands);
}

// The flat plane behaves exactly like the panel - grab, scale, turn, push,
// scroll - except that its cursor target is the capture itself. The face-locked
// view is a display only: nothing clicks into a game that is not expecting it.
void UpdatePlanePointer(const FrameData& frame, unsigned hands) {
  if (ModFaceLocked() || !g_mainLayer.active) return;
  const PanelInteraction& state = g_planeInteraction;
  if (hands == 0 && state.held[0] < 0 && state.held[1] < 0 &&
      state.held[2] < 0 && !state.dragging && !state.twoHand) {
    return;
  }

  UpdateSurface(frame, g_mainLayer.pose, g_mainLayer.size, g_planeInteraction,
                "desktop", nullptr, true, GrabSurface::Plane, false, hands);
}

// Quads are single-sided: the same image on a second, reversed quad makes the
// panel readable from behind as well.
void AddBackFace(std::vector<XrCompositionLayerQuad>& quads,
                 const XrCompositionLayerQuad& front) {
  XrCompositionLayerQuad back = front;
  back.pose.orientation =
      QuatMul(front.pose.orientation, YawQuat(kPi));
  NormalizeQuat(back.pose.orientation);
  quads.push_back(back);
}

void EndFramePresent(const XrFrameState& frameState, const FrameData& frame) {
  if (!frameState.shouldRender) {
    XrFrameEndInfo end = {XR_TYPE_FRAME_END_INFO};
    end.displayTime = frameState.predictedDisplayTime;
    end.environmentBlendMode = ChooseEnvironmentBlendMode();
    end.layerCount = 0;
    end.layers = nullptr;
    CheckXr(xrEndFrame(g_xr.session, &end), "xrEndFrame(present-no-render)");
    return;
  }

  std::vector<XrCompositionLayerQuad> quads;
  quads.reserve(5);

  // Game: one head-locked stretched quad, seen by both eyes. No per-eye
  // projection: the same flat image is stretched over the view.
  //
  // The mod decides which of the two presentations is used: once it has sent a
  // packet, MODE_VR = 1 means face-locked; 0 (disabled), 2 (screen) and 3
  // (screen + mouse) mean the flat plane fixed in space, HWXR's non-VR mode
  // where 6DOF still enters the game. Before any packet, the flat plane is
  // what you get - clipping a launcher or a not-yet-started game to your face
  // is never what you wanted.
  const bool faceLocked = ModFaceLocked();  static int lastFaceLocked = -1;
  if ((faceLocked ? 1 : 0) != lastFaceLocked) {
    lastFaceLocked = faceLocked ? 1 : 0;
    if (!g_modSpoke) {
      Log("present: flat plane (no mod packets yet)");
    } else {
      Log("present: %s", faceLocked ? "face-locked VR view" : "flat plane");
    }
  }

  // Field of view, used by the face-locked game quad and the flat-mode skybox.
  float fovX = 90.0f;
  float fovY = 90.0f;
  if (frame.viewsValid && frame.viewCount > 0) {
    const float x = (frame.views[0].fov.angleRight -
                     frame.views[0].fov.angleLeft) * (180.0f / kPi);
    const float y = (frame.views[0].fov.angleDown -
                     frame.views[0].fov.angleUp) * (180.0f / kPi);
    if (std::isfinite(x) && x > 1.0f && x < 179.0f) fovX = x;
    if (std::isfinite(y) && y > 1.0f && y < 179.0f) fovY = y;
  }

  if (faceLocked && g_mainLayer.active && AcquireBlitRelease(g_mainLayer)) {
    const float d = g_cfg.gameDistance;
    // The scale multiplies the FOV-fitted size, so >1 overscans past the edges of
    // the view and <1 leaves a border, without changing the distance.
    const float scale = std::clamp(g_cfg.gameScale, 0.5f, 2.0f);
    const float width = 2.0f * d * std::tan(fovX * (kPi / 360.0f)) * scale;
    const float height = 2.0f * d * std::tan(fovY * (kPi / 360.0f)) * scale;

    XrCompositionLayerQuad quad = {XR_TYPE_COMPOSITION_LAYER_QUAD};
    // Face-locked but ROLL-FREE. In view space the quad inherits the head's roll,
    // and a mod that also rolls its own camera from the same pose (XOPS does)
    // ends up double-rolled: the image shears against the quad. Following the
    // head's position, yaw and pitch with world-up kept as the quad's up gives the
    // "window in front of my face" the owner expects, and the game owns the roll.
    const XrVector3f forward =
        QuatRotate(frame.hmd.orientation, {0.0f, 0.0f, -1.0f});
    const XrVector3f centre = VecAdd(frame.hmd.position, VecScale(forward, d));
    quad.space = g_xr.baseSpace;
    quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    quad.subImage.swapchain = g_mainLayer.swapchain;
    quad.subImage.imageRect.offset = {0, 0};
    quad.subImage.imageRect.extent = {
        static_cast<int32_t>(g_mainLayer.width),
        static_cast<int32_t>(g_mainLayer.height)};
    quad.subImage.imageArrayIndex = 0;
    quad.pose.position = centre;
    // LookAtQuat gives +Z toward the head (the side a quad draws on) with world
    // up as +Y, so no roll is carried over.
    quad.pose.orientation = LookAtQuat(centre, frame.hmd.position);
    NormalizeQuat(quad.pose.orientation);
    quad.size = {width, height};
    quads.push_back(quad);
  }

  if (!faceLocked && g_mainLayer.active &&
      AcquireBlitRelease(g_mainLayer, GrabSurface::Plane, true)) {
    // Tron floor: flat mode only, world-locked so it is a fixed reference under
    // the player rather than something glued to the head (which made people
    // seasick with the skybox). 20 x 20 m, 2.5 m grid cells, 1.5 m below the eye.
    if (g_floorLayer.active && AcquireBlitRelease(g_floorLayer)) {
      const float floorSize = 10.0f;  // 5 cells x 2 m
      XrCompositionLayerQuad floor = {XR_TYPE_COMPOSITION_LAYER_QUAD};
      floor.space = g_xr.baseSpace;
      floor.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
      floor.subImage.swapchain = g_floorLayer.swapchain;
      floor.subImage.imageRect.offset = {0, 0};
      floor.subImage.imageRect.extent = {
          static_cast<int32_t>(g_floorLayer.width),
          static_cast<int32_t>(g_floorLayer.height)};
      floor.subImage.imageArrayIndex = 0;
      // Lay the quad flat: local +Z (its visible face) points up.
      floor.pose.orientation = AxisAngleQuat({1.0f, 0.0f, 0.0f}, -kPi * 0.5f);
      floor.pose.position = {0.0f, -1.50f, 0.0f};
      floor.size = {floorSize, floorSize};
      quads.push_back(floor);
    }

    XrCompositionLayerQuad quad = {XR_TYPE_COMPOSITION_LAYER_QUAD};
    quad.space = g_xr.baseSpace;
    quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    quad.subImage.swapchain = g_mainLayer.swapchain;
    quad.subImage.imageRect.offset = {0, 0};
    quad.subImage.imageRect.extent = {
        static_cast<int32_t>(g_mainLayer.width),
        static_cast<int32_t>(g_mainLayer.height)};
    quad.subImage.imageArrayIndex = 0;
    quad.pose = g_mainLayer.pose;
    quad.size = g_mainLayer.size;
    quads.push_back(quad);
    if (quads.size() < 14) AddBackFace(quads, quad);
  }

  if (g_panelLayer.active &&
      AcquireBlitRelease(g_panelLayer, GrabSurface::Panel, true)) {
    XrCompositionLayerQuad quad = {XR_TYPE_COMPOSITION_LAYER_QUAD};
    quad.space = g_xr.baseSpace;
    quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    quad.subImage.swapchain = g_panelLayer.swapchain;
    quad.subImage.imageRect.offset = {0, 0};
    quad.subImage.imageRect.extent = {
        static_cast<int32_t>(g_panelLayer.width),
        static_cast<int32_t>(g_panelLayer.height)};
    quad.subImage.imageArrayIndex = 0;
    quad.pose = g_panelLayer.pose;
    quad.size = g_panelLayer.size;
    quads.push_back(quad);
    if (quads.size() < 14) AddBackFace(quads, quad);
  }

  // The menu window is a captured panel too, so it can be scaled up and read
  // in the headset instead of on the desktop.
  if (g_menuLayer.active && AcquireBlitRelease(g_menuLayer, GrabSurface::Menu, true)) {
    XrCompositionLayerQuad quad = {XR_TYPE_COMPOSITION_LAYER_QUAD};
    quad.space = g_xr.baseSpace;
    quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    quad.subImage.swapchain = g_menuLayer.swapchain;
    quad.subImage.imageRect.offset = {0, 0};
    quad.subImage.imageRect.extent = {
        static_cast<int32_t>(g_menuLayer.width),
        static_cast<int32_t>(g_menuLayer.height)};
    quad.subImage.imageArrayIndex = 0;
    quad.pose = g_menuLayer.pose;
    quad.size = g_menuLayer.size;
    quads.push_back(quad);
    if (quads.size() < 14) AddBackFace(quads, quad);
  }


  // Soft spheres where hands are gripping: the "remote grab hand" touching a
  // surface. One per hand in a two-hand grab, one at the grab point otherwise.
  if (g_grabDotLayer.active) {
    auto addDotAt = [&](const XrPosef& planePose, const XrVector3f& anchor) {
      const XrVector3f normal =
          QuatRotate(planePose.orientation, {0.0f, 0.0f, 1.0f});
      const float distance = VecLength(VecSub(anchor, frame.hmd.position));
      const float size = std::clamp(distance * 0.03f, 0.012f, 0.25f);

      if (!AcquireBlitRelease(g_grabDotLayer)) return;
      XrCompositionLayerQuad quad = {XR_TYPE_COMPOSITION_LAYER_QUAD};
      quad.space = g_xr.baseSpace;
      quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
      quad.layerFlags = kAlphaLayerFlags;
      quad.subImage.swapchain = g_grabDotLayer.swapchain;
      quad.subImage.imageRect.offset = {0, 0};
      quad.subImage.imageRect.extent = {64, 64};
      quad.subImage.imageArrayIndex = 0;
      quad.pose.position = VecAdd(anchor, VecScale(normal, 0.008f));
      quad.pose.orientation =
          LookAtQuat(quad.pose.position, frame.hmd.position);
      quad.size = {size, size};
      quads.push_back(quad);
    };

    auto addGrabDots = [&](const XrPosef& planePose,
                           const PanelInteraction& state) {
      if (state.twoHand) {
        addDotAt(planePose,
                 VecAdd(planePose.position,
                        QuatRotate(planePose.orientation,
                                   VecScale(state.startLeftLocal,
                                            state.currentScale))));
        addDotAt(planePose,
                 VecAdd(planePose.position,
                        QuatRotate(planePose.orientation,
                                   VecScale(state.startRightLocal,
                                            state.currentScale))));
      } else if (state.dragging) {
        addDotAt(planePose,
                 VecAdd(planePose.position,
                        QuatRotate(planePose.orientation, state.localPoint)));
      }
    };

    if (g_panelLayer.active) addGrabDots(g_panelLayer.pose, g_panelInteraction);
    if (g_menuLayer.active) addGrabDots(g_menuLayer.pose, g_menuInteraction);
    if (!faceLocked && g_mainLayer.active) {
      addGrabDots(g_mainLayer.pose, g_planeInteraction);
    }
  }

  if (g_markersEnabled && g_markerLayer.active &&
      AcquireBlitRelease(g_markerLayer)) {
    auto addMarker = [&](const HandFrame& hand, bool isLeft) {
      if (!hand.tracked) return;
      // In immersive mode the hands are hidden unless they are over a panel:
      // controller graphics floating over the game are noise there.
      if (faceLocked) {
        const GSurface routed = g_lastRoute[isLeft ? 0 : 1];
        if (routed != GSurface::Panel && routed != GSurface::Menu) return;
      }
      XrCompositionLayerQuad quad = {XR_TYPE_COMPOSITION_LAYER_QUAD};
      quad.space = g_xr.baseSpace;
      quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
      quad.layerFlags = kAlphaLayerFlags;
      quad.subImage.swapchain = g_markerLayer.swapchain;
      // Top row red = left hand, bottom row blue = right hand.
      const int32_t half = static_cast<int32_t>(g_markerLayer.height / 2);
      quad.subImage.imageRect.offset = {0, isLeft ? 0 : half};
      quad.subImage.imageRect.extent = {
          static_cast<int32_t>(g_markerLayer.width), half};
      quad.subImage.imageArrayIndex = 0;
      quad.pose.position = hand.aim.position;
      quad.pose.orientation =
          LookAtQuat(hand.aim.position, frame.hmd.position);
      quad.size = {0.05f, 0.05f};
      quads.push_back(quad);
    };
    addMarker(frame.left, true);
    addMarker(frame.right, false);
  }

  if (g_markersEnabled && g_laserEnabled && g_laserLayer.active &&
      AcquireBlitRelease(g_laserLayer)) {
    auto addLaser = [&](const HandFrame& hand, bool gripping, bool isLeft) {
      if (!hand.tracked) return;
      // While a hand is holding a surface the grab sphere replaces its laser.
      if (gripping) return;

      const XrVector3f start = hand.aim.position;
      const XrVector3f forward =
          QuatRotate(hand.aim.orientation, {0.0f, 0.0f, -1.0f});
      XrVector3f end = VecAdd(start, VecScale(forward, 2.0f));

      // Nearest surface along the ray: VS Code panel, menu panel, flat plane.
      float bestDistance = 1e9f;
      bool hitSurface = false;

      auto consider = [&](const XrPosef& planePose, const XrExtent2Df& planeSize) {
        XrVector3f h = {};
        XrVector3f l = {};
        XrVector2f uv = {};
        float d = 0.0f;
        if (IntersectPanel(hand.aim, planePose, planeSize, h, uv, l, d) &&
            d < bestDistance) {
          bestDistance = d;
          end = h;
          hitSurface = true;
        }
      };

      if (g_panelLayer.active) consider(g_panelLayer.pose, g_panelLayer.size);
      if (g_menuLayer.active) consider(g_menuLayer.pose, g_menuLayer.size);
      if (!faceLocked && g_mainLayer.active) {
        XrVector3f h = {};
        float d = 0.0f;
        if (IntersectPlane(hand.aim, g_mainLayer.pose, h, d) && d < bestDistance) {
          bestDistance = d;
          end = h;
          hitSurface = true;
        }
      }

      // In the face-locked view a laser would sit on top of the game, so it
      // only appears while the hand points at a panel.
      if (faceLocked && !hitSurface) return;

      const float length = VecLength(VecSub(end, start));
      if (length <= 1e-3f) return;

      const XrVector3f rayDir = VecNormalize(VecSub(end, start));
      const XrVector3f center = VecScale(VecAdd(start, end), 0.5f);
      XrVector3f view =
          VecNormalize(VecSub(frame.hmd.position, center));
      XrVector3f z = VecNormalize(
          VecSub(view, VecScale(rayDir, VecDot(view, rayDir))));
      if (VecLength(z) < 1e-4f) z = {0.0f, 0.0f, 1.0f};
      const XrVector3f x = VecNormalize(VecCross(rayDir, z));

      XrCompositionLayerQuad quad = {XR_TYPE_COMPOSITION_LAYER_QUAD};
      quad.space = g_xr.baseSpace;
      quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
      quad.layerFlags = kAlphaLayerFlags;
      quad.subImage.swapchain = g_laserLayer.swapchain;
      // Top row red = left hand, bottom row blue = right hand.
      const int32_t half = static_cast<int32_t>(g_laserLayer.height / 2);
      quad.subImage.imageRect.offset = {0, isLeft ? 0 : half};
      quad.subImage.imageRect.extent = {
          static_cast<int32_t>(g_laserLayer.width), half};
      quad.subImage.imageArrayIndex = 0;
      quad.pose.position = center;
      quad.pose.orientation = QuatFromBasis(x, rayDir, z);
      quad.size = {0.006f, length};
      quads.push_back(quad);
    };

    // No lasers at all while both grips are held - that is manipulation time,
    // and the spheres/frame are the only visuals.
    const bool bothGripsHeld =
        (frame.left.squeezeClick || frame.left.squeezeValue > 0.5f) &&
        (frame.right.squeezeClick || frame.right.squeezeValue > 0.5f);
    if (!bothGripsHeld) {
      addLaser(frame.left, frame.left.squeezeClick, true);
      addLaser(frame.right, frame.right.squeezeClick, false);
    }
  }

  // Debug: a translucent frame held between the hands - width spans the hands,
  // it faces along the hand line's frame, so rotation is visually obvious. One
  // quad, not the four an edge-only version needed: the interior fill shows the
  // plane the panel is rotated by and the window behind it stays readable.
  // Menu toggle, on by default.
  if (g_showGrabFrame && g_grabFrameLayer.active && quads.size() <= 9 &&
      (g_panelInteraction.twoHand || g_planeInteraction.twoHand ||
       g_menuInteraction.twoHand) &&
      AcquireBlitRelease(g_grabFrameLayer)) {
    const XrVector3f mid = VecScale(
        VecAdd(frame.left.aim.position, frame.right.aim.position), 0.5f);
    const float span =
        VecLength(VecSub(frame.right.aim.position, frame.left.aim.position));
    XrQuaternionf frameQuat = QuatFromHands(
        frame.left.aim.position, frame.right.aim.position,
        frame.left.aim.orientation, frame.right.aim.orientation);

    // A quad is only visible from its +Z side, and the hand frame's +Z points
    // away from the owner, so turn it to the eye. The texture is symmetric, so
    // the half turn costs nothing visually.
    const XrVector3f normal = QuatRotate(frameQuat, {0.0f, 0.0f, 1.0f});
    if (VecDot(normal, VecSub(frame.hmd.position, mid)) < 0.0f) {
      frameQuat = QuatMul(frameQuat, YawQuat(kPi));
      NormalizeQuat(frameQuat);
    }

    // A centimetre toward the eye, so it never sits inside the surface it is
    // describing.
    const XrVector3f toEye = VecSub(frame.hmd.position, mid);
    const XrVector3f offset =
        VecLength(toEye) > 1e-3f ? VecScale(VecNormalize(toEye), 0.01f)
                                 : XrVector3f{0.0f, 0.0f, 0.0f};

    const float width = std::max(span, 0.05f);
    XrCompositionLayerQuad quad = {XR_TYPE_COMPOSITION_LAYER_QUAD};
    quad.space = g_xr.baseSpace;
    quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    quad.layerFlags = kAlphaLayerFlags;
    quad.subImage.swapchain = g_grabFrameLayer.swapchain;
    quad.subImage.imageRect.offset = {0, 0};
    quad.subImage.imageRect.extent = {
        static_cast<int32_t>(g_grabFrameLayer.width),
        static_cast<int32_t>(g_grabFrameLayer.height)};
    quad.subImage.imageArrayIndex = 0;
    quad.pose.position = VecAdd(mid, offset);
    quad.pose.orientation = frameQuat;
    quad.size = {width, width * 0.6f};
    quads.push_back(quad);
  }

  std::vector<const XrCompositionLayerBaseHeader*> layers;
  layers.reserve(quads.size());
  for (const auto& quad : quads) {
    layers.push_back(
        reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad));
  }

  XrFrameEndInfo end = {XR_TYPE_FRAME_END_INFO};
  end.displayTime = frameState.predictedDisplayTime;
  end.environmentBlendMode = ChooseEnvironmentBlendMode();
  end.layerCount = static_cast<uint32_t>(layers.size());
  end.layers = layers.empty() ? nullptr : layers.data();

  const XrResult result = xrEndFrame(g_xr.session, &end);
  if (XR_FAILED(result)) {
    RateLimitedLog("xrEndFrame(present) failed: %s",
                   XrResultText(result).c_str());
  }
}

bool CreateSession() {
  if (g_xr.session != XR_NULL_HANDLE) return true;

  bool created = false;

  // Prefer headless only when presentation is off. Presentation needs a
  // graphics-bound session so it can submit layers.
  if (g_cfg.forceGraphics != 2 && g_xr.headlessAvailable && !g_cfg.present) {
    XrSessionCreateInfo ci = {XR_TYPE_SESSION_CREATE_INFO};
    ci.systemId = g_xr.systemId;
    const XrResult r = xrCreateSession(g_xr.instance, &ci, &g_xr.session);
    if (XR_SUCCEEDED(r)) {
      g_xr.headless = true;
      created = true;
      Log("session: headless (XR_MND_headless)");
    } else {
      Log("headless session failed: %s", XrResultText(r).c_str());
      g_xr.session = XR_NULL_HANDLE;
      if (g_cfg.forceGraphics == 1) return false;
      Log("falling back to a D3D11 session with a dummy swapchain");
    }
  }

  if (!created && g_cfg.forceGraphics != 1 && g_xr.d3d11Available) {
    if (!CreateD3D11Device()) return false;

    XrGraphicsBindingD3D11KHR binding = {XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};
    binding.device = g_xr.d3dDevice.Get();

    XrSessionCreateInfo ci = {XR_TYPE_SESSION_CREATE_INFO};
    ci.next = &binding;
    ci.systemId = g_xr.systemId;
    const XrResult r = xrCreateSession(g_xr.instance, &ci, &g_xr.session);
    if (XR_SUCCEEDED(r)) {
      g_xr.headless = false;
      created = true;
      Log("session: D3D11 (%s)",
          g_cfg.present ? "presentation layers" : "dummy swapchain fallback");
    } else {
      Log("D3D11 session failed: %s", XrResultText(r).c_str());
      g_xr.session = XR_NULL_HANDLE;
    }
  }

  if (!created) {
    Log("could not create an OpenXR session.");
    Log("This relay needs either XR_MND_headless or the D3D11 extension.");
    return false;
  }

  if (!CreateSpaces()) return false;

  if (!g_xr.headless) {
    if (g_cfg.present) {
      if (!SetupPresentation()) return false;
      if (!CreatePresentationSwapchains()) return false;
    } else {
      if (!CreateSwapchain()) return false;
    }
  }

  XrSessionActionSetsAttachInfo attach = {XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
  attach.countActionSets = 1;
  attach.actionSets = &g_xr.actionSet;
  if (!CheckXr(xrAttachSessionActionSets(g_xr.session, &attach),
               "xrAttachSessionActionSets")) {
    return false;
  }
  g_xr.actionsAttached = true;

  g_xr.state = XR_SESSION_STATE_IDLE;
  g_xr.sessionRunning = false;
  return true;
}

void PollEvents() {
  if (g_xr.instance == XR_NULL_HANDLE) return;

  for (;;) {
    XrEventDataBuffer event = {XR_TYPE_EVENT_DATA_BUFFER};
    const XrResult r = xrPollEvent(g_xr.instance, &event);
    if (r == XR_EVENT_UNAVAILABLE) break;
    if (XR_FAILED(r)) {
      Log("xrPollEvent failed: %s", XrResultText(r).c_str());
      if (r == XR_ERROR_INSTANCE_LOST) {
        g_xr.instanceLost = true;
        g_xr.exitRequested = true;
      }
      break;
    }

    switch (event.type) {
      case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
        const auto* changed =
            reinterpret_cast<const XrEventDataSessionStateChanged*>(&event);
        if (changed->session != g_xr.session) break;

        g_xr.state = changed->state;
        Log("session state: %s", StateName(g_xr.state));

        if (g_xr.state == XR_SESSION_STATE_READY) {
          XrSessionBeginInfo begin = {XR_TYPE_SESSION_BEGIN_INFO};
          begin.primaryViewConfigurationType = g_xr.viewConfigType;
          if (CheckXr(xrBeginSession(g_xr.session, &begin), "xrBeginSession")) {
            g_xr.sessionRunning = true;
          }
        } else if (g_xr.state == XR_SESSION_STATE_STOPPING) {
          if (g_xr.sessionRunning) {
            CheckXr(xrEndSession(g_xr.session), "xrEndSession");
            g_xr.sessionRunning = false;
          }
        } else if (g_xr.state == XR_SESSION_STATE_LOSS_PENDING) {
          g_xr.sessionRunning = false;
          g_xr.recreateSession = true;
        } else if (g_xr.state == XR_SESSION_STATE_EXITING) {
          g_xr.exitRequested = true;
        }
        break;
      }

      case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING:
        Log("instance loss pending - exiting");
        g_xr.instanceLost = true;
        g_xr.exitRequested = true;
        break;

      case XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING:
        VLog("reference space change pending");
        break;

      case XR_TYPE_EVENT_DATA_INTERACTION_PROFILE_CHANGED:
        VLog("interaction profile changed");
        break;

      case XR_TYPE_EVENT_DATA_EVENTS_LOST:
        Log("OpenXR event queue overflowed");
        break;

      default:
        VLog("unhandled OpenXR event type %d", static_cast<int>(event.type));
        break;
    }
  }
}

// ---------------------------------------------------------------------------
// Frame data
// ---------------------------------------------------------------------------

struct LastPose {
  XrPosef pose = IdentityPose();
  bool valid = false;
  uint64_t lastLogMs = 0;
};

LastPose g_lastHmd;
LastPose g_lastLeftAim;
LastPose g_lastLeftGrip;
LastPose g_lastRightAim;
LastPose g_lastRightGrip;

bool UpdatePose(XrSpace space, XrTime time, LastPose& last, XrPosef& out,
                const char* name) {
  if (space == XR_NULL_HANDLE || g_xr.baseSpace == XR_NULL_HANDLE || time == 0) {
    out = last.valid ? last.pose : IdentityPose();
    return false;
  }

  XrSpaceLocation location = {XR_TYPE_SPACE_LOCATION};
  const XrResult r = xrLocateSpace(space, g_xr.baseSpace, time, &location);
  const bool valid =
      XR_SUCCEEDED(r) &&
      (location.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) != 0 &&
      (location.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0 &&
      std::isfinite(location.pose.position.x) &&
      std::isfinite(location.pose.position.y) &&
      std::isfinite(location.pose.position.z) &&
      std::isfinite(location.pose.orientation.x) &&
      std::isfinite(location.pose.orientation.y) &&
      std::isfinite(location.pose.orientation.z) &&
      std::isfinite(location.pose.orientation.w);

  if (valid) {
    out = location.pose;
    ApplyFlips(out);
    if (!last.valid) VLog("%s: tracking acquired", name);
    last.pose = out;
    last.valid = true;
    return true;
  }

  const uint64_t now = GetTickCount64();
  if (now - last.lastLogMs > kLossLogIntervalMs) {
    last.lastLogMs = now;
    Log("%s: tracking lost%s", name,
        last.valid ? " - holding last pose" : " - no pose yet");
  }
  out = last.valid ? last.pose : IdentityPose();
  return false;
}

float ReadFloatAction(XrAction action, XrPath subaction) {
  if (action == XR_NULL_HANDLE) return 0.0f;
  XrActionStateGetInfo get = {XR_TYPE_ACTION_STATE_GET_INFO};
  get.action = action;
  get.subactionPath = subaction;

  XrActionStateFloat state = {XR_TYPE_ACTION_STATE_FLOAT};
  if (XR_FAILED(xrGetActionStateFloat(g_xr.session, &get, &state))) return 0.0f;
  if (!state.isActive) return 0.0f;
  return std::isfinite(state.currentState) ? state.currentState : 0.0f;
}

bool ReadBoolAction(XrAction action, XrPath subaction) {
  if (action == XR_NULL_HANDLE) return false;
  XrActionStateGetInfo get = {XR_TYPE_ACTION_STATE_GET_INFO};
  get.action = action;
  get.subactionPath = subaction;

  XrActionStateBoolean state = {XR_TYPE_ACTION_STATE_BOOLEAN};
  if (XR_FAILED(xrGetActionStateBoolean(g_xr.session, &get, &state))) return false;
  return state.isActive && state.currentState;
}

void ApplyStickDeadzone(float& x, float& y) {
  const float magnitude = std::sqrt(x * x + y * y);
  if (magnitude < kStickDeadzone) {
    x = 0.0f;
    y = 0.0f;
    return;
  }
  x = std::clamp(x, -1.0f, 1.0f);
  y = std::clamp(y, -1.0f, 1.0f);
}

uint64_t g_lastStickLogMs = 0;

void BuildHand(HandActions& actions, bool isLeft, XrTime time, bool actionsSynced,
               HandFrame& out) {
  const char* name = isLeft ? "left" : "right";
  LastPose& lastAim = isLeft ? g_lastLeftAim : g_lastRightAim;
  LastPose& lastGrip = isLeft ? g_lastLeftGrip : g_lastRightGrip;

  out.aimValid = UpdatePose(actions.aimSpace, time, lastAim, out.aim, name);
  out.gripValid = UpdatePose(actions.gripSpace, time, lastGrip, out.grip,
                             isLeft ? "left grip" : "right grip");
  out.tracked = out.aimValid;

  if (!actionsSynced) {
    return;
  }

  const float rawX = ReadFloatAction(actions.stickX, actions.subactionPath);
  const float rawY = ReadFloatAction(actions.stickY, actions.subactionPath);
  out.stick[0] = rawX;
  out.stick[1] = rawY;
  ApplyStickDeadzone(out.stick[0], out.stick[1]);

  out.triggerValue = ReadFloatAction(actions.triggerValue, actions.subactionPath);
  out.squeezeValue = ReadFloatAction(actions.squeezeValue, actions.subactionPath);
  // Deadzone: a trigger or grip counts as pressed only past half travel. The
  // runtime's own click booleans fire much earlier - on a light touch - which
  // made grips grab (and gate the hand) while merely resting a finger on them.
  // The boolean is still used if the runtime exposes no analog value at all.
  out.triggerClick = actions.triggerValue != XR_NULL_HANDLE
                         ? out.triggerValue > 0.5f
                         : ReadBoolAction(actions.triggerClick,
                                          actions.subactionPath);
  out.squeezeClick = actions.squeezeValue != XR_NULL_HANDLE
                         ? out.squeezeValue > 0.5f
                         : ReadBoolAction(actions.squeezeClick,
                                          actions.subactionPath);
  out.stickClick = ReadBoolAction(actions.stickClick, actions.subactionPath);

  if (isLeft) {
    out.menuClick = ReadBoolAction(actions.menuClick, actions.subactionPath);
    out.xClick = ReadBoolAction(actions.xClick, actions.subactionPath);
    out.yClick = ReadBoolAction(actions.yClick, actions.subactionPath);
  } else {
    out.aClick = ReadBoolAction(actions.aClick, actions.subactionPath);
    out.bClick = ReadBoolAction(actions.bClick, actions.subactionPath);
  }

  if (g_cfg.verbose) {
    const uint64_t now = GetTickCount64();
    if (now - g_lastStickLogMs >= kStickLogIntervalMs) {
      g_lastStickLogMs = now;
      VLog("%s stick raw=(%.3f, %.3f) sent=(%.3f, %.3f) trig=%.3f squeeze=%.3f",
           name, rawX, rawY, out.stick[0], out.stick[1], out.triggerValue,
           out.squeezeValue);
    }
  }

  // A lost hand must not keep stale buttons or sticks asserted.
  if (!out.tracked) {
    out.stick[0] = 0.0f;
    out.stick[1] = 0.0f;
    out.triggerClick = false;
    out.squeezeClick = false;
    out.stickClick = false;
    out.menuClick = false;
    out.xClick = false;
    out.yClick = false;
    out.aClick = false;
    out.bClick = false;
    out.triggerValue = 0.0f;
    out.squeezeValue = 0.0f;
  }
}

// VDXR charges about 13 ms of CPU for a single VIEW->STAGE locate - most of
// the relay's whole budget - and does it on every frame if asked. The
// base-to-stage Y offset is effectively constant, so sample it once a second
// and offset the base-space height instead.
constexpr uint64_t kStageRefreshMs = 1000;
float g_stageOffsetY = 0.0f;
bool g_stageOffsetValid = false;
uint64_t g_stageOffsetMs = 0;

void RefreshStageOffset(XrTime time, float baseYPreFlip) {
  if (g_xr.stageSpace == XR_NULL_HANDLE || g_xr.viewSpace == XR_NULL_HANDLE ||
      time == 0) {
    return;
  }

  const uint64_t now = GetTickCount64();
  if (g_stageOffsetValid && now - g_stageOffsetMs < kStageRefreshMs) return;

  XrSpaceLocation stage = {XR_TYPE_SPACE_LOCATION};
  if (XR_SUCCEEDED(xrLocateSpace(g_xr.viewSpace, g_xr.stageSpace, time, &stage)) &&
      (stage.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0 &&
      std::isfinite(stage.pose.position.y)) {
    g_stageOffsetY = stage.pose.position.y - baseYPreFlip;
    g_stageOffsetValid = true;
    g_stageOffsetMs = now;
  }
}

void BuildFrameData(XrTime time, bool actionsSynced, FrameData& frame) {
  frame.displayTime = time;
  const auto fnStart = std::chrono::steady_clock::now();

  // xrLocateViews comes before the space locates: sync, views, then spaces.
  XrViewState viewState = {XR_TYPE_VIEW_STATE};
  for (auto& view : frame.views) view.type = XR_TYPE_VIEW;

  XrViewLocateInfo locate = {XR_TYPE_VIEW_LOCATE_INFO};
  locate.viewConfigurationType = g_xr.viewConfigType;
  locate.displayTime = time;
  locate.space = g_xr.baseSpace;

  XrResult r = XR_ERROR_SESSION_NOT_RUNNING;
  if (time != 0 && g_xr.baseSpace != XR_NULL_HANDLE) {
    r = xrLocateViews(g_xr.session, &locate, &viewState,
                      static_cast<uint32_t>(std::size(frame.views)),
                      &frame.viewCount, frame.views);
  }

  frame.viewsValid =
      XR_SUCCEEDED(r) && frame.viewCount > 0 &&
      (viewState.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) != 0 &&
      (viewState.viewStateFlags & XR_VIEW_STATE_POSITION_VALID_BIT) != 0;

  if (frame.viewsValid) {
    for (uint32_t i = 0; i < frame.viewCount; ++i) {
      ApplyFlips(frame.views[i].pose);
    }

    // HMD from xrLocateViews, matching the runtime's getAxes: the midpoint of
    // the two eye positions and the shared eye orientation. This is the
    // primary source; the VIEW space locate below is only a fallback.
    frame.hmd = frame.views[0].pose;
    if (frame.viewCount >= 2) {
      frame.hmd.position.x =
          (frame.views[0].pose.position.x + frame.views[1].pose.position.x) * 0.5f;
      frame.hmd.position.y =
          (frame.views[0].pose.position.y + frame.views[1].pose.position.y) * 0.5f;
      frame.hmd.position.z =
          (frame.views[0].pose.position.z + frame.views[1].pose.position.z) * 0.5f;
    }

    auto finite_pose = [](const XrPosef& p) {
      return std::isfinite(p.position.x) && std::isfinite(p.position.y) &&
             std::isfinite(p.position.z) && std::isfinite(p.orientation.x) &&
             std::isfinite(p.orientation.y) && std::isfinite(p.orientation.z) &&
             std::isfinite(p.orientation.w);
    };
    frame.hmdValid = finite_pose(frame.hmd);

    if (frame.hmdValid) {
      if (!g_lastHmd.valid) VLog("HMD: tracking acquired");
      g_lastHmd.pose = frame.hmd;
      g_lastHmd.valid = true;
    }

    const float fovX =
        (frame.views[0].fov.angleRight - frame.views[0].fov.angleLeft) *
        (180.0f / kPi);
    const float fovY =
        (frame.views[0].fov.angleDown - frame.views[0].fov.angleUp) *
        (180.0f / kPi);
    if (std::isfinite(fovX) && fovX > 1.0f && fovX < 179.0f) frame.fovX = fovX;
    if (std::isfinite(fovY) && fovY > 1.0f && fovY < 179.0f) frame.fovY = fovY;

    if (frame.viewCount >= 2) {
      const float dx = frame.views[0].pose.position.x - frame.views[1].pose.position.x;
      const float dy = frame.views[0].pose.position.y - frame.views[1].pose.position.y;
      const float dz = frame.views[0].pose.position.z - frame.views[1].pose.position.z;
      const float ipd = std::sqrt(dx * dx + dy * dy + dz * dz);
      if (std::isfinite(ipd) && ipd > 0.01f && ipd < 0.2f) frame.ipd = ipd;
    }
  } else if (time != 0) {
    RateLimitedLog("xrLocateViews failed (%s) - using FOV/IPD defaults",
                   XrResultText(r).c_str());
  }

  if (!frame.hmdValid) {
    frame.hmdValid = UpdatePose(g_xr.viewSpace, time, g_lastHmd, frame.hmd, "HMD");
  }

  // HMD_ALTITUDE is stage-space Y, or base-space Y when STAGE is unavailable.
  frame.altitude = frame.hmd.position.y;
  if (g_xr.stageSpace != XR_NULL_HANDLE && time != 0) {
    const float baseYPreFlip =
        g_cfg.flipY ? -frame.hmd.position.y : frame.hmd.position.y;
    RefreshStageOffset(time, baseYPreFlip);
    if (g_stageOffsetValid) {
      float altitude = baseYPreFlip + g_stageOffsetY;
      if (g_cfg.flipY) altitude = -altitude;
      frame.altitude = altitude;
    }
  }

  BuildHand(g_xr.left, true, time, actionsSynced, frame.left);
  BuildHand(g_xr.right, false, time, actionsSynced, frame.right);
  g_profile.frameFnUs += UsSince(fnStart);
}

void RequestRecenter(const FrameData& frame) {
  if (!frame.hmdValid && !g_lastHmd.valid) {
    Log("recenter: no HMD pose yet");
    return;
  }

  g_recenter.active = true;
  g_recenter.yaw = YawOf(frame.hmd.orientation);
  g_recenter.x = frame.hmd.position.x;
  g_recenter.z = frame.hmd.position.z;

  Log("recenter: yaw=%.1f deg, offset=(%.3f, %.3f)",
      g_recenter.yaw * (180.0f / kPi), g_recenter.x, g_recenter.z);
}

// ---------------------------------------------------------------------------
// Packet assembly
// ---------------------------------------------------------------------------

void BuildPacket(const FrameData& frame, uint32_t sync, wxr::Packet& packet) {
  XrPosef hmd = frame.hmd;
  XrPosef leftAim = frame.left.aim;
  XrPosef rightAim = frame.right.aim;
  XrPosef leftGrip = frame.left.gripValid ? frame.left.grip : frame.left.aim;
  XrPosef rightGrip = frame.right.gripValid ? frame.right.grip : frame.right.aim;

  ApplyRecenter(hmd);
  ApplyRecenter(leftAim);
  ApplyRecenter(rightAim);
  ApplyRecenter(leftGrip);
  ApplyRecenter(rightGrip);

  // SixDOFinator's Quest 2 / Quest Pro correction: 180 degrees of local Z
  // roll on both hands. Applied to the outgoing packet only, so markers and
  // panel gestures keep using the raw OpenXR orientation.
  if (g_cfg.flipHandZ) {
    const XrQuaternionf roll180 = {0.0f, 0.0f, 1.0f, 0.0f};
    leftAim.orientation = QuatMul(leftAim.orientation, roll180);
    rightAim.orientation = QuatMul(rightAim.orientation, roll180);
    leftGrip.orientation = QuatMul(leftGrip.orientation, roll180);
    rightGrip.orientation = QuatMul(rightGrip.orientation, roll180);
  }

  NormalizeQuat(hmd.orientation);
  NormalizeQuat(leftAim.orientation);
  NormalizeQuat(rightAim.orientation);
  NormalizeQuat(leftGrip.orientation);
  NormalizeQuat(rightGrip.orientation);

  // Section 1: 29 floats.
  packet.axes[wxr::AX_L_QX] = leftAim.orientation.x;
  packet.axes[wxr::AX_L_QY] = leftAim.orientation.y;
  packet.axes[wxr::AX_L_QZ] = leftAim.orientation.z;
  packet.axes[wxr::AX_L_QW] = leftAim.orientation.w;
  packet.axes[wxr::AX_L_STICK_X] = frame.left.stick[0];
  packet.axes[wxr::AX_L_STICK_Y] = frame.left.stick[1];
  packet.axes[wxr::AX_L_X] = leftAim.position.x;
  packet.axes[wxr::AX_L_Y] = leftAim.position.y;
  packet.axes[wxr::AX_L_Z] = leftAim.position.z;

  packet.axes[wxr::AX_R_QX] = rightAim.orientation.x;
  packet.axes[wxr::AX_R_QY] = rightAim.orientation.y;
  packet.axes[wxr::AX_R_QZ] = rightAim.orientation.z;
  packet.axes[wxr::AX_R_QW] = rightAim.orientation.w;
  packet.axes[wxr::AX_R_STICK_X] = frame.right.stick[0];
  packet.axes[wxr::AX_R_STICK_Y] = frame.right.stick[1];
  packet.axes[wxr::AX_R_X] = rightAim.position.x;
  packet.axes[wxr::AX_R_Y] = rightAim.position.y;
  packet.axes[wxr::AX_R_Z] = rightAim.position.z;

  packet.axes[wxr::AX_HMD_QX] = hmd.orientation.x;
  packet.axes[wxr::AX_HMD_QY] = hmd.orientation.y;
  packet.axes[wxr::AX_HMD_QZ] = hmd.orientation.z;
  packet.axes[wxr::AX_HMD_QW] = hmd.orientation.w;
  packet.axes[wxr::AX_HMD_X] = hmd.position.x;
  packet.axes[wxr::AX_HMD_Y] = hmd.position.y;
  packet.axes[wxr::AX_HMD_Z] = hmd.position.z;
  packet.axes[wxr::AX_HMD_IPD] = frame.ipd;
  packet.axes[wxr::AX_HMD_FOVX] = frame.fovX;
  packet.axes[wxr::AX_HMD_FOVY] = frame.fovY;
  packet.axes[wxr::AX_HMD_SYNC] = static_cast<float>(sync);

  // Section 2: 19 booleans, in wire order.
  packet.buttons[wxr::BTN_L_GRIP] = frame.left.squeezeClick && frame.left.tracked;
  packet.buttons[wxr::BTN_L_MENU] = frame.left.menuClick && frame.left.tracked;
  packet.buttons[wxr::BTN_L_THUMBSTICK_PRESS] =
      frame.left.stickClick && frame.left.tracked;
  packet.buttons[wxr::BTN_L_THUMBSTICK_LEFT] =
      frame.left.stick[0] < -kStickThreshold;
  packet.buttons[wxr::BTN_L_THUMBSTICK_RIGHT] =
      frame.left.stick[0] > kStickThreshold;
  packet.buttons[wxr::BTN_L_THUMBSTICK_UP] =
      frame.left.stick[1] > kStickThreshold;
  packet.buttons[wxr::BTN_L_THUMBSTICK_DOWN] =
      frame.left.stick[1] < -kStickThreshold;
  packet.buttons[wxr::BTN_L_TRIGGER] = frame.left.triggerClick && frame.left.tracked;
  packet.buttons[wxr::BTN_L_X] = frame.left.xClick && frame.left.tracked;
  packet.buttons[wxr::BTN_L_Y] = frame.left.yClick && frame.left.tracked;

  packet.buttons[wxr::BTN_R_A] = frame.right.aClick && frame.right.tracked;
  packet.buttons[wxr::BTN_R_B] = frame.right.bClick && frame.right.tracked;
  packet.buttons[wxr::BTN_R_GRIP] =
      frame.right.squeezeClick && frame.right.tracked;
  packet.buttons[wxr::BTN_R_THUMBSTICK_PRESS] =
      frame.right.stickClick && frame.right.tracked;
  packet.buttons[wxr::BTN_R_THUMBSTICK_LEFT] =
      frame.right.stick[0] < -kStickThreshold;
  packet.buttons[wxr::BTN_R_THUMBSTICK_RIGHT] =
      frame.right.stick[0] > kStickThreshold;
  packet.buttons[wxr::BTN_R_THUMBSTICK_UP] =
      frame.right.stick[1] > kStickThreshold;
  packet.buttons[wxr::BTN_R_THUMBSTICK_DOWN] =
      frame.right.stick[1] < -kStickThreshold;
  packet.buttons[wxr::BTN_R_TRIGGER] =
      frame.right.triggerClick && frame.right.tracked;

  // Section 3: immersive, SBS. Direct PC VR is F,F; the flags exist for
  // testing the runtime-owned presentation paths only.
  packet.immersive = g_cfg.immersive;
  packet.sbs = g_cfg.sbs;

  // Section 4 (0.5): HMD altitude, then grip quaternions only.
  packet.suffix[0] = frame.altitude;
  packet.suffix[1] = leftGrip.orientation.x;
  packet.suffix[2] = leftGrip.orientation.y;
  packet.suffix[3] = leftGrip.orientation.z;
  packet.suffix[4] = leftGrip.orientation.w;
  packet.suffix[5] = rightGrip.orientation.x;
  packet.suffix[6] = rightGrip.orientation.y;
  packet.suffix[7] = rightGrip.orientation.z;
  packet.suffix[8] = rightGrip.orientation.w;
}

void EndFrame(const XrFrameState& frameState, const FrameData& frame) {
  if (g_cfg.present && !g_xr.headless) {
    EndFramePresent(frameState, frame);
    return;
  }

  if (g_xr.headless) {
    XrFrameEndInfo end = {XR_TYPE_FRAME_END_INFO};
    end.displayTime = frameState.predictedDisplayTime;
    end.environmentBlendMode = ChooseEnvironmentBlendMode();
    end.layerCount = 0;
    end.layers = nullptr;
    const XrResult er = xrEndFrame(g_xr.session, &end);
    if (XR_FAILED(er)) {
      RateLimitedLog("xrEndFrame(headless) failed: %s",
                     XrResultText(er).c_str());
    }
    return;
  }

  if (!frameState.shouldRender) {
    XrFrameEndInfo end = {XR_TYPE_FRAME_END_INFO};
    end.displayTime = frameState.predictedDisplayTime;
    end.environmentBlendMode = ChooseEnvironmentBlendMode();
    end.layerCount = 0;
    end.layers = nullptr;
    const XrResult er = xrEndFrame(g_xr.session, &end);
    if (XR_FAILED(er)) {
      RateLimitedLog("xrEndFrame(no-render) failed: %s", XrResultText(er).c_str());
    }
    return;
  }

  bool haveImage = false;
  if (g_xr.swapchain != XR_NULL_HANDLE) {
    uint32_t imageIndex = 0;
    XrSwapchainImageAcquireInfo acquire = {XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    const XrResult ar =
        xrAcquireSwapchainImage(g_xr.swapchain, &acquire, &imageIndex);
    if (XR_SUCCEEDED(ar)) {
      XrSwapchainImageWaitInfo wait = {XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
      wait.timeout = XR_INFINITE_DURATION;
      const XrResult wr = xrWaitSwapchainImage(g_xr.swapchain, &wait);

      XrSwapchainImageReleaseInfo release = {
          XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
      xrReleaseSwapchainImage(g_xr.swapchain, &release);

      haveImage = XR_SUCCEEDED(wr);
      if (!haveImage) RateLimitedLog("xrWaitSwapchainImage failed");
    } else {
      RateLimitedLog("xrAcquireSwapchainImage failed: %s",
                     XrResultText(ar).c_str());
    }
  }

  if (!haveImage) {
    XrFrameEndInfo end = {XR_TYPE_FRAME_END_INFO};
    end.displayTime = frameState.predictedDisplayTime;
    end.environmentBlendMode = ChooseEnvironmentBlendMode();
    end.layerCount = 0;
    end.layers = nullptr;
    const XrResult er = xrEndFrame(g_xr.session, &end);
    if (XR_FAILED(er)) {
      RateLimitedLog("xrEndFrame(empty) failed: %s", XrResultText(er).c_str());
    }
    return;
  }

  const uint32_t viewCount = static_cast<uint32_t>(g_xr.viewConfigs.size());
  std::vector<XrCompositionLayerProjectionView> projViews(viewCount);
  for (uint32_t i = 0; i < viewCount; ++i) {
    projViews[i] = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};

    if (i < frame.viewCount) {
      projViews[i].pose = frame.views[i].pose;
      projViews[i].fov = frame.views[i].fov;
    } else {
      projViews[i].pose = frame.hmd;
      projViews[i].fov.angleLeft = -kPi / 4.0f;
      projViews[i].fov.angleRight = kPi / 4.0f;
      projViews[i].fov.angleUp = kPi / 4.0f;
      projViews[i].fov.angleDown = -kPi / 4.0f;
    }

    projViews[i].subImage.swapchain = g_xr.swapchain;
    projViews[i].subImage.imageRect.offset = {0, 0};
    projViews[i].subImage.imageRect.extent = {
        static_cast<int32_t>(g_xr.swapW), static_cast<int32_t>(g_xr.swapH)};
    projViews[i].subImage.imageArrayIndex = i;
  }

  XrCompositionLayerProjection projection = {
      XR_TYPE_COMPOSITION_LAYER_PROJECTION};
  projection.space = g_xr.baseSpace;
  projection.viewCount = viewCount;
  projection.views = projViews.data();

  const XrCompositionLayerBaseHeader* layers[] = {
      reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection)};

  XrFrameEndInfo end = {XR_TYPE_FRAME_END_INFO};
  end.displayTime = frameState.predictedDisplayTime;
  end.environmentBlendMode = ChooseEnvironmentBlendMode();
  end.layerCount = 1;
  end.layers = layers;
  const XrResult er = xrEndFrame(g_xr.session, &end);
  if (XR_FAILED(er)) {
    RateLimitedLog("xrEndFrame(dummy) failed: %s", XrResultText(er).c_str());
  }
}

// ---------------------------------------------------------------------------
// Receive side: 7278 HMD_STATE and 7728 InputAPI
// ---------------------------------------------------------------------------

struct PendingInput {
  std::string text;
  uint16_t port = 0;
  uint64_t tick = 0;
};

struct ReceiverEntry {
  wxr::UdpReceiver udp;
  uint16_t port = 0;
  bool isState = false;
  std::string label;
};

std::vector<std::unique_ptr<ReceiverEntry>> g_receivers;
std::mutex g_inputMutex;
std::deque<PendingInput> g_inputQueue;

int g_lastMode3d = 0;
float g_lastFovX = 0.0f;
float g_lastFovY = 0.0f;
float g_lastHapticsL = 0.0f;
float g_lastHapticsR = 0.0f;
uint64_t g_lastModeMs = 0;
bool g_firstStatePacket = true;
bool g_firstInputPacket = true;

std::string g_lastInputRaw;
uint16_t g_lastInputPort = 0;

// Matches WinlatorXR's XrInputProcessHaptics: the two HMD_STATE floats are a
// duration in MILLISECONDS (the runtime does ToXrTime(duration / 1000.0)),
// amplitude is clamped to 1 and the frequency is 150 Hz. A 40 ms "click" sent as
// frames/72 was the relay's own invention and did not match the device.
void ApplyHaptic(XrAction action, XrPath subaction, float milliseconds,
                 const char* name) {
  if (action == XR_NULL_HANDLE || milliseconds <= 0.0f) return;
  if (!g_xr.session || !IsRunningState(g_xr.state)) return;

  const float clamped = std::clamp(milliseconds, 1.0f, 1000.0f);
  XrHapticVibration vibration = {XR_TYPE_HAPTIC_VIBRATION};
  vibration.duration =
      static_cast<XrDuration>(clamped * 1000000.0f);  // ms -> ns
  vibration.frequency = 150.0f;
  vibration.amplitude = 1.0f;

  XrHapticActionInfo info = {XR_TYPE_HAPTIC_ACTION_INFO};
  info.action = action;
  info.subactionPath = subaction;

  const XrResult r = xrApplyHapticFeedback(
      g_xr.session, &info,
      reinterpret_cast<const XrHapticBaseHeader*>(&vibration));
  if (XR_FAILED(r)) {
    RateLimitedLog("xrApplyHapticFeedback(%s) failed: %s", name,
                   XrResultText(r).c_str());
  } else {
    VLog("haptic %s: %.1f ms", name, milliseconds);
  }
}

void ProcessStatePacket(const std::string& message, const std::string& from) {
  if (g_cfg.verbose) {
    // 90 Hz of raw state lines would drown the console and cost frame time;
    // one per second is enough to inspect, and mode changes still log normally.
    static uint64_t lastRawLog = 0;
    const uint64_t now = GetTickCount64();
    if (now - lastRawLog >= 1000) {
      lastRawLog = now;
      VLog("7278 raw from %s: %s", from.c_str(), message.c_str());
    }
  }

  float values[6] = {};
  const int count = ParseFloats(message, values, 6);
  if (count == 0) {
    RateLimitedLog("7278: could not parse any floats: %.120s", message.c_str());
    return;
  }

  bool anyFinite = false;
  for (int i = 0; i < count; ++i) {
    if (std::isfinite(values[i])) {
      anyFinite = true;
      break;
    }
  }
  if (!anyFinite) {
    RateLimitedLog("7278: no finite floats in: %.120s", message.c_str());
    return;
  }

  if (g_firstStatePacket) {
    g_firstStatePacket = false;
    Log("7278: first HMD_STATE packet from %s", from.c_str());
  }
  g_modSpoke = true;

  const int oldVr = g_lastModeVr;
  const int old3d = g_lastMode3d;

  if (count >= 1 && std::isfinite(values[0])) g_lastHapticsL = values[0];
  if (count >= 2 && std::isfinite(values[1])) g_lastHapticsR = values[1];
  if (count >= 3 && std::isfinite(values[2])) g_lastModeVr = static_cast<int>(values[2]);
  if (count >= 4 && std::isfinite(values[3])) g_lastMode3d = static_cast<int>(values[3]);
  if (count >= 5 && std::isfinite(values[4])) g_lastFovX = values[4];
  if (count >= 6 && std::isfinite(values[5])) g_lastFovY = values[5];
  g_lastModeMs = GetTickCount64();

  if (oldVr != g_lastModeVr || old3d != g_lastMode3d) {
    Log("7278: MODE_VR=%d MODE_3D=%d FOV=%.1f/%.1f", g_lastModeVr, g_lastMode3d,
        g_lastFovX, g_lastFovY);
  }

  if (g_cfg.haptics) {
    ApplyHaptic(g_xr.left.haptic, g_xr.left.subactionPath, g_lastHapticsL, "left");
    ApplyHaptic(g_xr.right.haptic, g_xr.right.subactionPath, g_lastHapticsR,
                "right");
  }
}

void EnqueueInput(const std::string& message, uint16_t port) {
  std::lock_guard<std::mutex> lock(g_inputMutex);
  if (g_inputQueue.size() >= kMaxInputQueue) {
    g_inputQueue.pop_front();
    RateLimitedLog("InputAPI queue full; dropped the oldest message");
  }
  PendingInput pending;
  pending.text = message;
  pending.port = port;
  pending.tick = GetTickCount64();
  g_inputQueue.push_back(std::move(pending));
}

void PollSockets() {
  for (auto& entry : g_receivers) {
    int drained = 0;
    for (;;) {
      std::string message;
      std::string from;
      if (!entry->udp.Poll(message, from)) break;

      if (entry->isState) {
        ProcessStatePacket(message, from);
      } else {
        EnqueueInput(message, entry->port);
      }

      if (++drained >= kMaxDatagramsPerFrame) break;
    }
  }
}

void ProcessInputApi(const PendingInput& pending) {
  const std::string message = Trim(pending.text);
  const std::string where =
      pending.port == g_cfg.portInput
          ? ("input " + std::to_string(pending.port))
          : ("extra " + std::to_string(pending.port));

  if (g_firstInputPacket) {
    g_firstInputPacket = false;
    Log("InputAPI: first message on %s", where.c_str());
  }
  g_modSpoke = true;

  // Control command for an agent or a script: sets the presentation mode
  // directly. FORCE_VDWXR_VR,1 = face-locked VR, FORCE_VDWXR_VR,0 = flat.
  if (message.rfind("FORCE_VDWXR_VR,", 0) == 0) {
    const std::string value = Trim(message.substr(15));
    const bool on = value == "1" || EqualsCI(value, "true") ||
                    EqualsCI(value, "on");
    SetVrMode(on);
    Log("control: FORCE_VDWXR_VR,%s -> %s", value.c_str(),
        on ? "VR mode (face-locked)" : "flat desktop");
    return;
  }

  if (g_cfg.verbose) {
    VLog("InputAPI raw on %s at %llu: %s", where.c_str(),
         static_cast<unsigned long long>(pending.tick), message.c_str());
  }

  if (message.size() >= 2 && (message[0] == 'K' || message[0] == 'k') &&
      message[1] == ',') {
    const std::vector<std::string> parts = Split(message, ',');
    std::vector<int> codes;
    std::string summary;

    for (size_t i = 1; i < parts.size(); ++i) {
      int code = 0;
      if (!ParseSignedByte(parts[i], code)) {
        if (!summary.empty()) summary += ", ";
        summary += Trim(parts[i]) + "(KEY_NONE)";
        continue;
      }
      codes.push_back(code);
      if (!summary.empty()) summary += ", ";
      summary += std::to_string(code) + "(" + wxr::XKeyName(code) + ")";
    }

    if (codes.empty()) {
      Log("InputAPI K on %s: no valid codes (%s)", where.c_str(),
          summary.c_str());
    } else {
      std::string forwarded;
      if (g_cfg.forwardInput) {
        wxr::ForwardKeyCodes(codes, forwarded);
      }
      Log("InputAPI K on %s: %s%s", where.c_str(), summary.c_str(),
          g_cfg.forwardInput ? (" -> " + forwarded).c_str() : " (not forwarded)");
    }

    g_lastInputRaw = message.substr(0, 72);
    g_lastInputPort = pending.port;
    return;
  }

  if (message.size() >= 2 && (message[0] == 'M' || message[0] == 'm') &&
      message[1] == ',') {
    const std::vector<std::string> parts = Split(message, ',');
    bool values[5] = {false, false, false, false, false};
    bool known[5] = {true, true, true, true, true};

    for (int i = 0; i < 5; ++i) {
      const size_t index = static_cast<size_t>(i + 1);
      if (index < parts.size()) {
        if (g_cfg.strictParse) {
          values[i] = ParseStrictBool(parts[index]);
        } else {
          known[i] = ParseTolerantBool(parts[index], values[i]);
        }
      } else {
        values[i] = false;
        known[i] = true;
      }
    }

    std::string parsed;
    const char* names[5] = {"L", "R", "M", "Up", "Down"};
    for (int i = 0; i < 5; ++i) {
      if (!parsed.empty()) parsed += ' ';
      parsed += names[i];
      parsed += '=';
      parsed += values[i] ? '1' : '0';
      if (!known[i]) parsed += '?';
    }

    std::string forwarded;
    if (g_cfg.forwardInput) {
      wxr::ForwardMouseButtons(values[0], values[1], values[2], values[3],
                               values[4], forwarded);
    }

    Log("InputAPI M on %s: raw='%s' parsed %s%s", where.c_str(),
        message.c_str(), parsed.c_str(),
        g_cfg.forwardInput ? (" -> " + forwarded).c_str() : " (not forwarded)");

    g_lastInputRaw = message.substr(0, 72);
    g_lastInputPort = pending.port;
    return;
  }

  Log("InputAPI on %s: unknown message '%.80s'", where.c_str(),
      message.c_str());
  g_lastInputRaw = message.substr(0, 72);
  g_lastInputPort = pending.port;
}

void ConsumeInputs() {
  std::deque<PendingInput> batch;
  {
    std::lock_guard<std::mutex> lock(g_inputMutex);
    batch.swap(g_inputQueue);
  }
  for (const auto& pending : batch) {
    ProcessInputApi(pending);
  }
}

// ---------------------------------------------------------------------------
// Status / console
// ---------------------------------------------------------------------------

std::string g_lastButton = "-";
XrVector3f g_statusHmd = {};
bool g_statusHmdValid = false;
uint32_t g_sync = 0;
bool g_sending = true;
std::atomic<bool> g_recenterRequest{false};
unsigned g_sentThisSecond = 0;
uint64_t g_lastStatsMs = 0;
uint64_t g_nextSendMs = 0;
XrTime g_lastDisplayTime = 0;
bool g_prevButtons[wxr::kButtonCount] = {};

void UpdateStatus(const FrameData& frame, const wxr::Packet& packet) {
  g_statusHmd.x = packet.axes[wxr::AX_HMD_X];
  g_statusHmd.y = packet.axes[wxr::AX_HMD_Y];
  g_statusHmd.z = packet.axes[wxr::AX_HMD_Z];
  g_statusHmdValid = frame.hmdValid || g_lastHmd.valid;

  for (int i = 0; i < wxr::kButtonCount; ++i) {
    if (packet.buttons[i] && !g_prevButtons[i]) {
      g_lastButton = wxr::GetButtonName(i);
      VLog("button pressed: %s", g_lastButton.c_str());
    }
    g_prevButtons[i] = packet.buttons[i];
  }
}

void PrintStatsIfDue() {
  const uint64_t now = GetTickCount64();
  if (now - g_lastStatsMs < kStatsIntervalMs) return;
  g_lastStatsMs = now;

  const unsigned pps = g_sentThisSecond;
  g_sentThisSecond = 0;

  char modes[192];
  if (g_lastModeMs == 0) {
    std::snprintf(modes, sizeof(modes), "modes=(none)");
  } else {
    std::snprintf(modes, sizeof(modes),
                  "modes vr=%d 3d=%d fov=%.1f/%.1f haptics=%.0f/%.0f",
                  g_lastModeVr, g_lastMode3d, g_lastFovX, g_lastFovY,
                  g_lastHapticsL, g_lastHapticsR);
  }

  std::string input = g_lastInputRaw.empty()
                          ? "(none)"
                          : (std::to_string(g_lastInputPort) + ":" + g_lastInputRaw);
  if (input.size() > 72) input = input.substr(0, 69) + "...";
  const char* stateText = g_cfg.noXr ? "NO-XR" : StateName(g_xr.state);
  const char* hmdSuffix =
      g_statusHmdValid ? "" : (g_lastHmd.valid ? " (last)" : " (none)");

  if (g_version && g_version->HasInputApi()) {
    Log("%u pps | hmd=(%.3f, %.3f, %.3f)%s | last=%s | %s | lastInput=%s | state=%s send=%s",
        pps, g_statusHmd.x, g_statusHmd.y, g_statusHmd.z, hmdSuffix,
        g_lastButton.c_str(), modes, input.c_str(), stateText,
        g_sending ? "on" : "off");
  } else {
    Log("%u pps | hmd=(%.3f, %.3f, %.3f)%s | last=%s | %s | state=%s send=%s",
        pps, g_statusHmd.x, g_statusHmd.y, g_statusHmd.z, hmdSuffix,
        g_lastButton.c_str(), modes, stateText, g_sending ? "on" : "off");
  }
}

// Main-thread CPU, so "the relay uses a core" can be attributed: inside the
// loop (a runtime spinning in xrWaitFrame) or elsewhere. Once every 5 s during
// -verbose.
void LogMainThreadCpuIfDue() {
  if (!g_cfg.verbose) return;
  static uint64_t lastMs = 0;
  static uint64_t lastKernel = 0;
  static uint64_t lastUser = 0;

  FILETIME create, exit, kernel, user;
  if (!GetThreadTimes(GetCurrentThread(), &create, &exit, &kernel, &user)) return;
  const uint64_t now = GetTickCount64();
  const uint64_t k = (static_cast<uint64_t>(kernel.dwHighDateTime) << 32) |
                     kernel.dwLowDateTime;
  const uint64_t u = (static_cast<uint64_t>(user.dwHighDateTime) << 32) |
                     user.dwLowDateTime;

  if (lastMs == 0) {
    lastMs = now;
    lastKernel = k;
    lastUser = u;
    return;
  }
  if (now - lastMs < 5000) return;

  const double seconds = (now - lastMs) / 1000.0;
  const double cpu = ((k - lastKernel) + (u - lastUser)) / 1e7;
  lastMs = now;
  lastKernel = k;
  lastUser = u;
  Log("main thread cpu: %.0f%% of one core over %.1f s", cpu / seconds * 100.0,
      seconds);
}

void LogLoopProfileIfDue() {
  if (!g_cfg.verbose || g_profile.frames == 0) return;
  static uint64_t last = 0;
  const uint64_t now = GetTickCount64();
  if (last != 0 && now - last < 1000) return;
  last = now;

  const double n = static_cast<double>(g_profile.frames);
  Log("loop us/frame: events=%.0f sockets=%.0f wait=%.0f begin=%.0f sync=%.0f "
      "build=%.0f end=%.0f send=%.0f frame=%.0f (%d frames)",
      g_profile.eventsUs / n, g_profile.socketsUs / n, g_profile.waitUs / n,
      g_profile.beginUs / n, g_profile.syncUs / n, g_profile.frameFnUs / n,
      g_profile.endUs / n, g_profile.sendUs / n, g_profile.frameUs / n,
      g_profile.frames);
  g_profile = LoopProfile{};
}

void HandleConsoleKeys() {
  if (g_cfg.noHotkeys) return;

  while (_kbhit()) {
    const int ch = _getch();
    if (ch == 0 || ch == 224) {
      if (_kbhit()) _getch();
      continue;
    }
    switch (std::tolower(ch)) {
      case 'q':
        Log("quit requested (Q)");
        g_exit.store(true);
        return;
      case 'r':
        if (g_cfg.noXr) {
          Log("recenter unavailable in -no-xr");
        } else {
          g_recenterRequest.store(true);
        }
        break;
      case 's':
        if (g_cfg.noXr) {
          Log("sending is disabled in -no-xr");
        } else {
          g_sending = !g_sending;
          g_nextSendMs = 0;
          Log("sending %s (S)", g_sending ? "on" : "off");
        }
        break;
      default:
        break;
    }
  }
}

BOOL WINAPI CtrlHandler(DWORD type) {
  switch (type) {
    case CTRL_C_EVENT:
    case CTRL_BREAK_EVENT:
    case CTRL_CLOSE_EVENT:
    case CTRL_SHUTDOWN_EVENT:
      g_exit.store(true);
      return TRUE;
    default:
      return FALSE;
  }
}

// ---------------------------------------------------------------------------
// OpenXR startup
// ---------------------------------------------------------------------------

bool InitOpenXR() {
  uint32_t extensionCount = 0;
  if (!CheckXr(xrEnumerateInstanceExtensionProperties(nullptr, 0,
                                                      &extensionCount, nullptr),
               "xrEnumerateInstanceExtensionProperties")) {
    return false;
  }

  std::vector<XrExtensionProperties> extensions(extensionCount);
  for (auto& extension : extensions) {
    extension.type = XR_TYPE_EXTENSION_PROPERTIES;
    extension.next = nullptr;
  }
  if (extensionCount > 0) {
    if (!CheckXr(xrEnumerateInstanceExtensionProperties(
                     nullptr, extensionCount, &extensionCount, extensions.data()),
                 "xrEnumerateInstanceExtensionProperties")) {
      return false;
    }
  }

  std::vector<const char*> enabled;
  for (const auto& extension : extensions) {
    VLog("OpenXR extension: %s", extension.extensionName);
    if (std::strcmp(extension.extensionName, XR_MND_HEADLESS_EXTENSION_NAME) == 0) {
      g_xr.headlessAvailable = true;
    }
    if (std::strcmp(extension.extensionName, XR_KHR_D3D11_ENABLE_EXTENSION_NAME) == 0) {
      g_xr.d3d11Available = true;
    }
  }

  if (g_xr.headlessAvailable) enabled.push_back(XR_MND_HEADLESS_EXTENSION_NAME);
  if (g_xr.d3d11Available) enabled.push_back(XR_KHR_D3D11_ENABLE_EXTENSION_NAME);

  Log("OpenXR extensions: headless=%s d3d11=%s",
      g_xr.headlessAvailable ? "yes" : "no",
      g_xr.d3d11Available ? "yes" : "no");

  if (g_cfg.forceGraphics == 1 && !g_xr.headlessAvailable) {
    Log("-headless requested but XR_MND_headless is not available");
    return false;
  }
  if (g_cfg.forceGraphics == 2 && !g_xr.d3d11Available) {
    Log("-d3d11 requested but XR_KHR_D3D11_enable is not available");
    return false;
  }
  if (g_cfg.present && !g_xr.d3d11Available) {
    Log("presentation needs XR_KHR_D3D11_enable; use -tracking-only for headless");
    return false;
  }

  XrInstanceCreateInfo create = {XR_TYPE_INSTANCE_CREATE_INFO};
  std::snprintf(create.applicationInfo.applicationName,
                sizeof(create.applicationInfo.applicationName), "VD2XrAPI05");
  create.applicationInfo.applicationVersion = 1;
  std::snprintf(create.applicationInfo.engineName,
                sizeof(create.applicationInfo.engineName), "none");
  create.applicationInfo.engineVersion = 0;
  create.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 1, 0);
  create.enabledExtensionCount = static_cast<uint32_t>(enabled.size());
  create.enabledExtensionNames = enabled.data();

  XrResult r = xrCreateInstance(&create, &g_xr.instance);
  if (r == XR_ERROR_API_VERSION_UNSUPPORTED) {
    create.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    r = xrCreateInstance(&create, &g_xr.instance);
  }
  if (!CheckXr(r, "xrCreateInstance")) {
    return false;
  }

  XrInstanceProperties properties = {XR_TYPE_INSTANCE_PROPERTIES};
  if (!CheckXr(xrGetInstanceProperties(g_xr.instance, &properties),
               "xrGetInstanceProperties")) {
    return false;
  }

  std::string normalized;
  for (const char* p = properties.runtimeName; *p; ++p) {
    if (std::isalnum(static_cast<unsigned char>(*p))) {
      normalized += static_cast<char>(std::tolower(static_cast<unsigned char>(*p)));
    }
  }

  const bool isVdxr = normalized.find("virtualdesktopxr") != std::string::npos ||
                      normalized.find("vdxr") != std::string::npos;

  Log("OpenXR runtime: \"%s\" version %u.%u.%u", properties.runtimeName,
      static_cast<unsigned>((properties.runtimeVersion >> 48) & 0xffff),
      static_cast<unsigned>((properties.runtimeVersion >> 32) & 0xffff),
      static_cast<unsigned>(properties.runtimeVersion & 0xffffffff));
  Log("VDXR detected: %s", isVdxr ? "yes" : "NO");

  if (!isVdxr) {
    Log("ERROR: the active OpenXR runtime is not Virtual Desktop's VDXR.");
    Log("In Virtual Desktop Streamer, set Options > OpenXR Runtime to VDXR,");
    Log("connect the headset, then start this relay again.");
    return false;
  }

  XrSystemGetInfo systemInfo = {XR_TYPE_SYSTEM_GET_INFO};
  systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
  r = xrGetSystem(g_xr.instance, &systemInfo, &g_xr.systemId);
  if (!CheckXr(r, "xrGetSystem")) {
    Log("Check Virtual Desktop is connected, VDXR is selected in Streamer,");
    Log("and the headset is on and awake.");
    return false;
  }

  XrSystemProperties systemProperties = {XR_TYPE_SYSTEM_PROPERTIES};
  if (XR_SUCCEEDED(xrGetSystemProperties(g_xr.instance, g_xr.systemId,
                                         &systemProperties))) {
    Log("system: \"%s\" vendor=%u", systemProperties.systemName,
        systemProperties.vendorId);
  }

  uint32_t viewCount = 0;
  if (!CheckXr(xrEnumerateViewConfigurationViews(
                   g_xr.instance, g_xr.systemId, g_xr.viewConfigType, 0,
                   &viewCount, nullptr),
               "xrEnumerateViewConfigurationViews")) {
    return false;
  }
  if (viewCount == 0) {
    Log("runtime reported no stereo views");
    return false;
  }

  g_xr.viewConfigs.assign(viewCount, {});
  for (auto& view : g_xr.viewConfigs) {
    view.type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
    view.next = nullptr;
  }
  if (!CheckXr(xrEnumerateViewConfigurationViews(
                   g_xr.instance, g_xr.systemId, g_xr.viewConfigType, viewCount,
                   &viewCount, g_xr.viewConfigs.data()),
               "xrEnumerateViewConfigurationViews")) {
    return false;
  }
  Log("views: %u", viewCount);

  if (g_xr.d3d11Available) {
    PFN_xrVoidFunction function = nullptr;
    if (XR_SUCCEEDED(xrGetInstanceProcAddr(
            g_xr.instance, "xrGetD3D11GraphicsRequirementsKHR", &function))) {
      g_xr.pfnD3D11Requirements =
          reinterpret_cast<PFN_xrGetD3D11GraphicsRequirementsKHR>(function);
    }
  }

  if (!CreateActions()) return false;
  if (!CreateSession()) return false;

  Log("waiting for session READY (headset awake, VDXR streaming)...");
  return true;
}

// ---------------------------------------------------------------------------
// Sockets / shutdown
// ---------------------------------------------------------------------------

wxr::UdpSender g_sender;

void OpenReceiver(uint16_t port, bool isState, const char* label) {
  auto entry = std::make_unique<ReceiverEntry>();
  entry->port = port;
  entry->isState = isState;
  entry->label = label;

  if (!entry->udp.Open(g_cfg.ip, port)) {
    Log("%s receive socket on %s:%u FAILED: %s", label, g_cfg.ip.c_str(),
        static_cast<unsigned>(port), wxr::UdpLastErrorText());
    return;
  }

  Log("%s listening on %s:%u", label, g_cfg.ip.c_str(),
      static_cast<unsigned>(port));
  g_receivers.push_back(std::move(entry));
}

void OpenReceivers() {
  OpenReceiver(g_cfg.portIn, true, "HMD_STATE");

  if (g_version->HasInputApi()) {
    OpenReceiver(g_cfg.portInput, false, "XSERVER_INPUT");
    for (uint16_t port : g_cfg.extraPorts) {
      if (port == g_cfg.portIn || port == g_cfg.portInput) {
        Log("extra port %u is already used; skipping", static_cast<unsigned>(port));
        continue;
      }
      OpenReceiver(port, false, "XSERVER_INPUT extra");
    }
  } else {
    Log("XSERVER_INPUT %u closed (XrAPI 0.4)", static_cast<unsigned>(g_cfg.portInput));
    if (!g_cfg.extraPorts.empty()) {
      Log("-extra-ports ignored in 0.4 mode");
    }
  }
}

void Shutdown() {
  if (g_xr.session != XR_NULL_HANDLE) {
    if (g_xr.sessionRunning) {
      CheckXr(xrEndSession(g_xr.session), "xrEndSession(shutdown)");
      g_xr.sessionRunning = false;
    }
    DestroySessionResources();
    xrDestroySession(g_xr.session);
    g_xr.session = XR_NULL_HANDLE;
  }

  if (g_xr.actionSet != XR_NULL_HANDLE) {
    xrDestroyActionSet(g_xr.actionSet);
    g_xr.actionSet = XR_NULL_HANDLE;
  }
  if (g_xr.instance != XR_NULL_HANDLE) {
    xrDestroyInstance(g_xr.instance);
    g_xr.instance = XR_NULL_HANDLE;
  }

  wxr::StopCapture(g_mainLayer.capture);
  wxr::StopCapture(g_panelLayer.capture);
  UnregisterHotKey(nullptr, kFocusHotkeyId);
  wxr::CaptureModuleShutdown();

  g_receivers.clear();
  g_sender.Close();
  wxr::UdpGlobalShutdown();
}

void HandleFocusHotkey() {
  MSG message;
  while (PeekMessageW(&message, nullptr, WM_HOTKEY, WM_HOTKEY, PM_REMOVE)) {
    if (message.wParam == kFocusHotkeyId && g_panelHwnd &&
        IsWindow(g_panelHwnd)) {
      if (IsIconic(g_panelHwnd)) ShowWindow(g_panelHwnd, SW_RESTORE);
      SetForegroundWindow(g_panelHwnd);
      Log("focus: panel window brought to front");
    } else if (message.wParam == kMenuHotkeyId) {
      OpenMenuWindow();
    }
  }
}

void MainLoop() {
  while (!g_exit.load()) {
    g_lastLoopTickMs = GetTickCount64();
    const auto loopStart = std::chrono::steady_clock::now();
    PollEvents();
    auto mark = std::chrono::steady_clock::now();
    g_profile.eventsUs += UsSince(loopStart);
    ++g_profile.frames;

    if (g_xr.recreateSession) {
      Log("recreating session after LOSS_PENDING");
      DestroySessionResources();
      if (g_xr.session != XR_NULL_HANDLE) {
        xrDestroySession(g_xr.session);
        g_xr.session = XR_NULL_HANDLE;
      }
      g_xr.recreateSession = false;
      g_nextSendMs = 0;
      if (!CreateSession()) {
        Log("session recreation failed");
        break;
      }
    }

    if (g_xr.exitRequested || g_xr.instanceLost) break;

    HandleConsoleKeys();
    HandleFocusHotkey();
    PollSockets();
    ConsumeInputs();
    PumpTrayMessages();
    g_profile.socketsUs += UsSince(mark);
    mark = std::chrono::steady_clock::now();

    if (!g_xr.sessionRunning) {
      Sleep(10);
      PrintStatsIfDue();
      continue;
    }

    XrFrameWaitInfo waitInfo = {XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState frameState = {XR_TYPE_FRAME_STATE};

    // VDXR busy-waits inside xrWaitFrame until its next display tick, which
    // costs a whole core. Sleeping most of the previous wait first leaves only
    // a short spin; oversleeping would miss the tick and halve the rate, so
    // keep a 3 ms margin.
    if (g_cfg.lowCpu && g_waitEmaUs > 4000.0) {
      const int sleepMs = static_cast<int>((g_waitEmaUs - 3000.0) / 1000.0);
      if (sleepMs > 0) Sleep(static_cast<DWORD>(sleepMs < 50 ? sleepMs : 50));
    }

    const XrResult waitResult = xrWaitFrame(g_xr.session, &waitInfo, &frameState);
    const double waitUs = UsSince(mark);
    g_profile.waitUs += waitUs;
    g_waitEmaUs = g_waitEmaUs == 0.0 ? waitUs : g_waitEmaUs * 0.9 + waitUs * 0.1;
    if (waitUs > 2.0e6) {
      // An idle headset (display asleep, stream paused) can hold xrWaitFrame
      // for a minute or more. Say so on resume, or a silent gap in the log
      // looks like a crash.
      Log("runtime held xrWaitFrame for %.1f s (headset idle/asleep or the "
          "Virtual Desktop stream paused); resuming",
          waitUs / 1.0e6);
    }
    mark = std::chrono::steady_clock::now();
    if (XR_FAILED(waitResult)) {
      RateLimitedLog("xrWaitFrame failed: %s", XrResultText(waitResult).c_str());
      if (waitResult == XR_ERROR_SESSION_NOT_RUNNING) {
        g_xr.sessionRunning = false;
      } else if (waitResult == XR_ERROR_SESSION_LOST) {
        g_xr.sessionRunning = false;
        g_xr.recreateSession = true;
      }
      Sleep(10);
      continue;
    }

    XrFrameBeginInfo beginInfo = {XR_TYPE_FRAME_BEGIN_INFO};
    const XrResult beginResult = xrBeginFrame(g_xr.session, &beginInfo);
    g_profile.beginUs += UsSince(mark);
    mark = std::chrono::steady_clock::now();
    if (XR_FAILED(beginResult)) {
      RateLimitedLog("xrBeginFrame failed: %s", XrResultText(beginResult).c_str());
      if (beginResult == XR_ERROR_SESSION_LOST) {
        g_xr.sessionRunning = false;
        g_xr.recreateSession = true;
      }
      Sleep(1);
      continue;
    }

    bool actionsSynced = false;
    {
      // Try in every running state, not only FOCUSED. VDXR may keep a session
      // VISIBLE while the desktop has focus, and some runtimes still allow the
      // sync; if it refuses with SESSION_NOT_FOCUSED the poses below are still
      // valid and the buttons simply read false.
      XrActionsSyncInfo syncInfo = {XR_TYPE_ACTIONS_SYNC_INFO};
      XrActiveActionSet active = {g_xr.actionSet, XR_NULL_PATH};
      syncInfo.countActiveActionSets = 1;
      syncInfo.activeActionSets = &active;
      const XrResult syncResult = xrSyncActions(g_xr.session, &syncInfo);
      actionsSynced = XR_SUCCEEDED(syncResult);
      if (!actionsSynced && syncResult != XR_SESSION_NOT_FOCUSED) {
        RateLimitedLog("xrSyncActions failed: %s",
                       XrResultText(syncResult).c_str());
      }
    }
    g_profile.syncUs += UsSince(mark);
    mark = std::chrono::steady_clock::now();

    XrTime displayTime = frameState.predictedDisplayTime;
    if (displayTime == 0) displayTime = g_lastDisplayTime;
    if (displayTime != 0) g_lastDisplayTime = displayTime;

    FrameData frame;
    frame.displayTime = displayTime;
    BuildFrameData(displayTime, actionsSynced, frame);
    if (frame.hmdValid) {
      g_currentHmdPose = frame.hmd;
      if (g_savedLayout.valid && !g_savedLayoutApplied) {
        ApplySavedLayout(frame.hmd);
      }
    }

    if (g_recenterRequest.exchange(false)) {
      RequestRecenter(frame);
    }

    // Verbose: one line whenever any raw button changes, per hand. If pressing
    // the physical right trigger shows up under "L", the bindings are crossed
    // and it is not a pointer-logic problem at all.
    if (g_cfg.verbose) {
      static bool prev[2][8] = {};
      const bool now[2][8] = {
          {frame.left.triggerClick, frame.left.squeezeClick,
           frame.left.stickClick, frame.left.menuClick, frame.left.xClick,
           frame.left.yClick, frame.left.aClick, frame.left.bClick},
          {frame.right.triggerClick, frame.right.squeezeClick,
           frame.right.stickClick, frame.right.menuClick, frame.right.xClick,
           frame.right.yClick, frame.right.aClick, frame.right.bClick}};
      bool changed = false;
      for (int hand = 0; hand < 2; ++hand) {
        for (int i = 0; i < 8; ++i) changed |= now[hand][i] != prev[hand][i];
      }
      if (changed) {
        Log("buttons: L trig=%d grip=%d stick=%d menu=%d x=%d y=%d | "
            "R trig=%d grip=%d stick=%d a=%d b=%d",
            now[0][0], now[0][1], now[0][2], now[0][3], now[0][4], now[0][5],
            now[1][0], now[1][1], now[1][2], now[1][6], now[1][7]);
        std::memcpy(prev, now, sizeof(now));
      }
    }

    // Controller chords run before any surface sees the input, so the press
    // that fires a chord cannot also click or start a grab, and the latch lasts
    // until the buttons are released.
    //   grips:    L+R grip + L+R stick click  -> toggle VR mode
    //   triggers: L+R trigger + L+R stick click, flat mode -> open/close menu
    {
      const uint64_t now = GetTickCount64();
      const bool bothHands = frame.left.tracked && frame.right.tracked;
      const bool bothSticks =
          frame.left.stickClick && frame.right.stickClick;

      static bool gripArmed = true;
      const bool gripChord =
          bothHands && bothSticks && frame.left.squeezeClick &&
          frame.right.squeezeClick;
      if (gripChord) {
        g_gripChordLatched = true;
        if (gripArmed) {
          gripArmed = false;
          Log("chord: VR toggle (grips + stick clicks)");
          SetVrMode(!g_vrMode);
          ShowTrayBalloon("VD2XrAPI05",
                          g_vrMode ? "VR mode: face-locked"
                                   : "VR mode: flat desktop");
        }
      } else {
        gripArmed = true;
        if (!(frame.left.squeezeClick || frame.right.squeezeClick)) {
          g_gripChordLatched = false;
        }
      }

      static bool triggerArmed = true;
      const bool triggerChord =
          !g_vrMode && bothHands && bothSticks && frame.left.triggerClick &&
          frame.right.triggerClick && !frame.left.squeezeClick &&
          !frame.right.squeezeClick;
      if (triggerChord) {
        g_triggerChordLatched = true;
        if (triggerArmed) {
          triggerArmed = false;
          Log("chord: menu toggle (triggers + stick clicks)");
          ToggleMenuWindow();
        }
      } else {
        triggerArmed = true;
        if (!(frame.left.triggerClick || frame.right.triggerClick)) {
          g_triggerChordLatched = false;
        }
      }
      (void)now;
    }

    if (g_cfg.present) {
      // Capture polling (and any swapchain rebuild it triggers) runs before the
      // frame begins: touching swapchains between xrBeginFrame and xrEndFrame
      // can wedge the compositor.
      PollPresentationCaptures();      // A hand that lets go releases whatever it was holding.
      if (!(frame.left.tracked && frame.left.squeezeClick)) {
        g_leftGrab = GrabSurface::None;
      }
      if (!(frame.right.tracked && frame.right.squeezeClick)) {
        g_rightGrab = GrabSurface::None;
      }
      unsigned menuHands = 0;
      unsigned panelHands = 0;
      unsigned planeHands = 0;
      auto routeHand = [&](const HandFrame& hand, unsigned bit,
                           const char* handName, int index) {
        if (!hand.tracked) return;
        float distance = 0.0f;
        const GSurface surface = NearestSurface(hand, distance, handName);
        if (surface != g_lastRoute[index]) {
          g_lastRoute[index] = surface;
          if (surface != GSurface::None) {
            ++g_hoverEnters[index];
            Log("hover: %s laser entered the %s (count %u)", handName,
                surface == GSurface::Menu
                    ? "menu"
                    : (surface == GSurface::Panel ? "panel" : "desktop"),
                g_hoverEnters[index]);
          }
        }
        switch (surface) {
          case GSurface::Menu: menuHands |= bit; break;
          case GSurface::Panel: panelHands |= bit; break;
          case GSurface::Plane: planeHands |= bit; break;
          default: break;
        }
      };
      routeHand(frame.left, 1u, "left", 0);
      routeHand(frame.right, 2u, "right", 1);

      // A surface that is already being grabbed owns its hands outright: the
      // ray no longer decides where they belong, and no other surface may see
      // them until the grab ends. The grab only owns them while the grip that
      // started it is still down, so a grab that ends off-surface cannot keep
      // masking the other surfaces for ever.
      auto forceGrab = [&](PanelInteraction& state, unsigned& mask) {
        auto gripDown = [&](int hand) {
          if (hand < 0) return false;
          const HandFrame& h = hand == 0 ? frame.left : frame.right;
          return h.tracked && h.squeezeClick;
        };
        if (state.twoHand && !(gripDown(0) && gripDown(1))) {
          state.twoHand = false;
        }
        if (state.dragging && !gripDown(state.dragHand)) {
          state.dragging = false;
          state.dragHand = -1;
        }

        unsigned forced = 0;
        if (state.twoHand) {
          forced = 3u;
        } else if (state.dragging) {
          forced = state.dragHand == 0 ? 1u : 2u;
        }
        mask |= forced;
        return forced;
      };
      const unsigned panelForced = forceGrab(g_panelInteraction, panelHands);
      const unsigned planeForced = forceGrab(g_planeInteraction, planeHands);
      const unsigned menuForced = forceGrab(g_menuInteraction, menuHands);
      if (panelForced) {
        planeHands &= ~panelForced;
        menuHands &= ~panelForced;
      }
      if (planeForced) {
        panelHands &= ~planeForced;
        menuHands &= ~planeForced;
      }
      if (menuForced) {
        panelHands &= ~menuForced;
        planeHands &= ~menuForced;
      }

      UpdatePanelInteraction(frame, panelHands);
      UpdatePlanePointer(frame, planeHands);
      if (g_menuLayer.active) {
        UpdateSurface(frame, g_menuLayer.pose, g_menuLayer.size,
                      g_menuInteraction, "menu", g_menuHwnd, false,
                      GrabSurface::Menu, true, menuHands);
      }
    }

    // Toggle VR from either mode: both grips + both thumbstick clicks, handled
    // above with the other chords.
    g_profile.frameUs += UsSince(mark);
    mark = std::chrono::steady_clock::now();

    EndFrame(frameState, frame);
    g_profile.endUs += UsSince(mark);
    mark = std::chrono::steady_clock::now();

    wxr::Packet packet;
    BuildPacket(frame, g_sync, packet);
    UpdateStatus(frame, packet);

    const uint64_t now = GetTickCount64();
    bool sendNow = false;
    if (g_sending) {
      if (g_nextSendMs == 0) {
        sendNow = true;
      } else if (now >= g_nextSendMs) {
        sendNow = true;
      }
    }

    if (sendNow) {
      const std::string wire = g_version->Encode(packet);
      if (g_sender.Send(wire)) {
        ++g_sentThisSecond;
        ++g_sync;
        if (g_sync >= kSyncWrap) g_sync = 0;

        if (g_nextSendMs == 0) {
          g_nextSendMs = now + kSendIntervalMs;
        } else {
          g_nextSendMs += kSendIntervalMs;
          if (g_nextSendMs < now) g_nextSendMs = now + kSendIntervalMs;
        }

        if (g_cfg.verbose) {
          static uint64_t lastWireLog = 0;
          if (now - lastWireLog >= 5000) {
            lastWireLog = now;
            VLog("wire: %s", wire.c_str());
          }
        }
      } else {
        RateLimitedLog("sendto failed: %s", wxr::UdpLastErrorText());
      }
    }

    g_profile.sendUs += UsSince(mark);
    mark = std::chrono::steady_clock::now();

    PrintStatsIfDue();
    LogLoopProfileIfDue();
    LogMainThreadCpuIfDue();

    // xrWaitFrame is supposed to pace this loop, but VDXR returns from it
    // immediately in some modes (headless especially), which turns the relay
    // into a spin loop that burns a whole core. Cap the iteration rate at the
    // fastest rate anything downstream would consume.
    const auto loopEnd = std::chrono::steady_clock::now();
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                               loopEnd - loopStart)
                               .count();
    if (elapsedMs < static_cast<long long>(kMinFrameMs)) {
      Sleep(static_cast<DWORD>(kMinFrameMs - elapsedMs));
    }
  }
}

// ---------------------------------------------------------------------------
// Command line
// ---------------------------------------------------------------------------

void PrintUsage() {
  std::printf(
      "VD2XrAPI05 - Virtual Desktop (VDXR) to XrAPI 0.4/0.5 relay\n"
      "\n"
      "Usage: VD2XrAPI05.exe [options]\n"
      "\n"
      "  -xrapi 0.4|0.5       Wire version (default 0.5). 0.4 sends the base\n"
      "                       packet and does NOT open 7728.\n"
      "  -ip 127.0.0.1        Bind/send address (default 127.0.0.1).\n"
      "  -port-out 7872       Tracking send port (default 7872).\n"
      "  -port-in 7278        HMD_STATE receive port (default 7278).\n"
      "  -port-input 7728     InputAPI receive port, 0.5 only (default 7728).\n"
      "  -extra-ports a,b     Extra InputAPI listeners, 0.5 only.\n"
      "  -forward-input       Forward InputAPI K/M to Windows with SendInput.\n"
      "  -strict-parse        Use Java Boolean.parseBoolean for M values.\n"
      "  -space LOCAL|STAGE   Base reference space (default LOCAL).\n"
      "  -immersive           Send Immersive=T instead of F.\n"
      "  -sbs                 Send SBS=T instead of F.\n"
      "  -flipX -flipY -flipZ Mirror the final poses (diagnostic only).\n"
      "  -haptics             Forward 7278 haptics to the controllers (default).\n"
      "  -no-haptics          Ignore 7278 haptics, for quiet desktop testing.\n"
      "  -present             Default: D3D11 session with a flat HMD presentation.\n"
      "  -tracking-only       Old headless relay: send tracking with no HMD image.\n"
      "  -game-window TITLE   Capture this game window at startup (title substring;\n"
      "                       'desktop', 'monitor', or 'none'). 'monitor' projects\n"
      "                       the whole primary monitor as the game view.\n"
      "  -game-hwnd 0x...     Capture this HWND instead of a title match.\n"
      "  -game-monitor        Project the full primary monitor as the game layer.\n"
      "  -no-picker           Skip the startup window picker; use desktop if no\n"
      "                       -game-window/-game-hwnd was given.\n"
      "  -monitor N           Desktop fallback monitor (default 0, primary).\n"
      "  -screen-distance M   Flat desktop plane distance (default 2.2 m).\n"
      "  -game-distance M     Head-locked game quad distance (default 0.40 m;\n"
      "                       below 0.019 m it renders black).\n"
      "  -game-scale S        Face-locked quad size multiplier (default 1.0;\n"
      "                       >1 overscans past the edges of the HMD view).\n"
      "                       0.019 m / 0.75 in is inside the near plane and clips).\n"
      "  -screen-fov DEG      Flat desktop plane width in degrees (default 58).\n"
      "  -panel auto|on|off   VS Code/OpenCode floating panel (default auto).\n"
      "  -panel-title TEXT    Window title substring for the panel.\n"
      "  -panel-distance M    Initial panel distance (default 2.0 m).\n"
      "  -panel-width M       Initial panel width (default 4.8 m).\n"
      "  -panel-ss N          Panel texels per capture pixel (default 1.5).\n"
      "  -panel-gap M         Gap between main view and panel (default 0.15 m).\n"
      "  -panel-side right|left|center  Initial panel side (default center).\n"
      "  -focus-panel         Focus the panel window at startup.\n"
      "  -list-windows        List visible top-level windows and exit.\n"
      "  -no-hand-flip-z      Do not apply the Quest 2-style 180 deg hand roll.\n"
      "                       Default is ON for VDXR/Quest 3 hand poses.\n"
      "  -low-cpu             Sleep away most of xrWaitFrame's busy wait. Lower\n"
      "                       CPU, slightly less fresh poses; off by default.\n"
      "  -no-markers          Hide the controllers' markers, lasers, cursor\n"
      "                       and grab spheres.\n"
      "  -log PATH            Also write the console log to PATH.\n"
      "  -dump-frame PATH     Write the first composited frame that has the\n"
      "                       cursor in it as a 32-bit BMP, then continue.\n"
      "  -outlines            Draw a white border around each captured panel\n"
      "                       (off by default).\n"
      "  -flags-before-suffix  Put the 0.5 flags before the 9-float suffix.\n"
      "                       Compatibility with the literal brief/older parsers;\n"
      "                       the default matches the runtime (suffix, then flags).\n"
      "  -no-xr               Diagnostic: skip OpenXR and send no tracking, but keep\n"
      "                       the 7278/7728 listeners for InputAPI testing.\n"
      "  -no-hotkeys          Disable the Q/R/S console hotkeys (Ctrl+C still quits).\n"
      "                       Useful with -forward-input when the relay console has\n"
      "                       focus and forwarded keys could trigger them.\n"
      "  -headless            Equivalent to -tracking-only; require XR_MND_headless.\n"
      "  -d3d11               Require a D3D11 session (presentation default).\n"
      "  -verbose             Raw packets, raw sticks, every OpenXR extension.\n"
      "  -selftest            Print sample 0.4/0.5 packets and token counts.\n"
      "  -help                This text.\n"
      "\n"
      "Console keys: Q quit, R recenter, S toggle sending.\n"
      "Do not run this and XrAPIUDPTester on port 7872 at the same time.\n");
}

bool ParseArgs(int argc, char** argv) {
  auto value = [&](int& index, std::string& out) {
    if (index + 1 >= argc) return false;
    out = argv[++index];
    return true;
  };

  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    std::string v;

    if (EqualsCI(arg, "-help") || EqualsCI(arg, "-h") || arg == "/?") {
      g_cfg.help = true;
    } else if (EqualsCI(arg, "-selftest")) {
      g_cfg.selftest = true;
    } else if (EqualsCI(arg, "-xrapi")) {
      if (!value(i, v)) return false;
      if (v == "0.4" || v == "4") {
        g_cfg.xrapi = "0.4";
      } else if (v == "0.5" || v == "5") {
        g_cfg.xrapi = "0.5";
      } else {
        Log("bad -xrapi value '%s' (use 0.4 or 0.5)", v.c_str());
        return false;
      }
    } else if (EqualsCI(arg, "-ip")) {
      if (!value(i, v)) return false;
      IN_ADDR addr = {};
      if (InetPtonA(AF_INET, v.c_str(), &addr) != 1) {
        Log("bad -ip value '%s'", v.c_str());
        return false;
      }
      g_cfg.ip = v;
    } else if (EqualsCI(arg, "-port-out")) {
      if (!value(i, v) || !ParseU16(v, g_cfg.portOut)) {
        Log("bad -port-out value '%s'", v.c_str());
        return false;
      }
    } else if (EqualsCI(arg, "-port-in")) {
      if (!value(i, v) || !ParseU16(v, g_cfg.portIn)) {
        Log("bad -port-in value '%s'", v.c_str());
        return false;
      }
    } else if (EqualsCI(arg, "-port-input")) {
      if (!value(i, v) || !ParseU16(v, g_cfg.portInput)) {
        Log("bad -port-input value '%s'", v.c_str());
        return false;
      }
    } else if (EqualsCI(arg, "-extra-ports")) {
      if (!value(i, v)) return false;
      g_cfg.extraPorts.clear();
      for (const std::string& part : Split(v, ',')) {
        if (Trim(part).empty()) continue;
        uint16_t port = 0;
        if (!ParseU16(part, port)) {
          Log("bad -extra-ports value '%s'", part.c_str());
          return false;
        }
        g_cfg.extraPorts.push_back(port);
      }
    } else if (EqualsCI(arg, "-forward-input")) {
      g_cfg.forwardInput = true;
    } else if (EqualsCI(arg, "-strict-parse")) {
      g_cfg.strictParse = true;
    } else if (EqualsCI(arg, "-space")) {
      if (!value(i, v)) return false;
      if (EqualsCI(v, "LOCAL")) {
        g_cfg.useStage = false;
      } else if (EqualsCI(v, "STAGE")) {
        g_cfg.useStage = true;
      } else {
        Log("bad -space value '%s' (use LOCAL or STAGE)", v.c_str());
        return false;
      }
    } else if (EqualsCI(arg, "-immersive")) {
      g_cfg.immersive = true;
    } else if (EqualsCI(arg, "-sbs")) {
      g_cfg.sbs = true;
    } else if (EqualsCI(arg, "-flipX")) {
      g_cfg.flipX = true;
    } else if (EqualsCI(arg, "-flipY")) {
      g_cfg.flipY = true;
    } else if (EqualsCI(arg, "-flipZ")) {
      g_cfg.flipZ = true;
    } else if (EqualsCI(arg, "-haptics")) {
      g_cfg.haptics = true;
    } else if (EqualsCI(arg, "-no-haptics")) {
      g_cfg.haptics = false;
    } else if (EqualsCI(arg, "-present")) {
      g_cfg.present = true;
      g_cfg.forceGraphics = 2;
    } else if (EqualsCI(arg, "-tracking-only")) {
      g_cfg.present = false;
    } else if (EqualsCI(arg, "-game-window")) {
      if (!value(i, v)) return false;
      g_cfg.gameWindow = v;
    } else if (EqualsCI(arg, "-game-hwnd")) {
      if (!value(i, v)) return false;
      g_cfg.gameHwndText = v;
    } else if (EqualsCI(arg, "-no-picker")) {
      g_cfg.noPicker = true;
    } else if (EqualsCI(arg, "-game-monitor")) {
      g_cfg.forceGameMonitor = true;
    } else if (EqualsCI(arg, "-monitor")) {
      if (!value(i, v) || !ParseIntValue(v, g_cfg.monitor) ||
          g_cfg.monitor < 0) {
        Log("bad -monitor value '%s'", v.c_str());
        return false;
      }
    } else if (EqualsCI(arg, "-screen-distance")) {
      if (!value(i, v) || !ParseFloatValue(v, g_cfg.screenDistance) ||
          g_cfg.screenDistance <= 0.05f) {
        Log("bad -screen-distance value '%s'", v.c_str());
        return false;
      }
      g_cfg.screenLayoutGiven = true;
    } else if (EqualsCI(arg, "-game-distance")) {
      if (!value(i, v) || !ParseFloatValue(v, g_cfg.gameDistance) ||
          g_cfg.gameDistance <= 0.005f) {
        Log("bad -game-distance value '%s'", v.c_str());
        return false;
      }
      g_cfg.gameScaleGiven = true;
    } else if (EqualsCI(arg, "-capture-gamma")) {
      if (!value(i, v) || !ParseFloatValue(v, g_cfg.captureGamma) ||
          g_cfg.captureGamma < 0.5f || g_cfg.captureGamma > 3.0f) {
        Log("bad -capture-gamma value '%s'", v.c_str());
        return false;
      }
    } else if (EqualsCI(arg, "-capture-scale")) {
      if (!value(i, v) || !ParseFloatValue(v, g_cfg.captureScale) ||
          g_cfg.captureScale < 0.3f || g_cfg.captureScale > 1.5f) {
        Log("bad -capture-scale value '%s'", v.c_str());
        return false;
      }
    } else if (EqualsCI(arg, "-game-scale")) {
      if (!value(i, v) || !ParseFloatValue(v, g_cfg.gameScale) ||
          g_cfg.gameScale < 0.5f || g_cfg.gameScale > 2.0f) {
        Log("bad -game-scale value '%s'", v.c_str());
        return false;
      }
      g_cfg.gameScaleGiven = true;
    } else if (EqualsCI(arg, "-screen-fov")) {
      if (!value(i, v) || !ParseFloatValue(v, g_cfg.screenFov) ||
          g_cfg.screenFov < 10.0f || g_cfg.screenFov > 170.0f) {
        Log("bad -screen-fov value '%s'", v.c_str());
        return false;
      }
      g_cfg.screenLayoutGiven = true;
    } else if (EqualsCI(arg, "-panel")) {
      if (!value(i, v)) return false;
      if (EqualsCI(v, "auto") || EqualsCI(v, "on") || EqualsCI(v, "off")) {
        g_cfg.panelMode = Lower(v);
      } else {
        Log("bad -panel value '%s' (use auto, on or off)", v.c_str());
        return false;
      }
    } else if (EqualsCI(arg, "-no-panel")) {
      g_cfg.panelMode = "off";
    } else if (EqualsCI(arg, "-panel-title")) {
      if (!value(i, v)) return false;
      g_cfg.panelTitle = v;
    } else if (EqualsCI(arg, "-panel-distance")) {
      if (!value(i, v) || !ParseFloatValue(v, g_cfg.panelDistance) ||
          g_cfg.panelDistance <= 0.05f) {
        Log("bad -panel-distance value '%s'", v.c_str());
        return false;
      }
      g_cfg.panelLayoutGiven = true;
    } else if (EqualsCI(arg, "-panel-width")) {
      if (!value(i, v) || !ParseFloatValue(v, g_cfg.panelWidth) ||
          g_cfg.panelWidth <= 0.05f) {
        Log("bad -panel-width value '%s'", v.c_str());
        return false;
      }
      g_cfg.panelLayoutGiven = true;
    } else if (EqualsCI(arg, "-panel-ss")) {
      if (!value(i, v) || !ParseFloatValue(v, g_cfg.panelSuperSample) ||
          g_cfg.panelSuperSample < 1.0f || g_cfg.panelSuperSample > 2.0f) {
        Log("bad -panel-ss value '%s' (1.0..2.0)", v.c_str());
        return false;
      }
    } else if (EqualsCI(arg, "-panel-gap")) {
      if (!value(i, v) || !ParseFloatValue(v, g_cfg.panelGap) ||
          g_cfg.panelGap < 0.0f) {
        Log("bad -panel-gap value '%s'", v.c_str());
        return false;
      }
      g_cfg.panelLayoutGiven = true;
    } else if (EqualsCI(arg, "-panel-side")) {
      if (!value(i, v)) return false;
      g_cfg.panelLayoutGiven = true;
      if (EqualsCI(v, "right")) {
        g_cfg.panelRight = true;
        g_cfg.panelCentered = false;
      } else if (EqualsCI(v, "left")) {
        g_cfg.panelRight = false;
        g_cfg.panelCentered = false;
      } else if (EqualsCI(v, "center") || EqualsCI(v, "centre")) {
        g_cfg.panelCentered = true;
      } else {
        Log("bad -panel-side value '%s' (use right, left or center)", v.c_str());
        return false;
      }
    } else if (EqualsCI(arg, "-focus-panel")) {
      g_cfg.focusPanel = true;
    } else if (EqualsCI(arg, "-list-windows")) {
      g_cfg.listWindows = true;
    } else if (EqualsCI(arg, "-no-markers")) {
      g_cfg.markers = false;
    } else if (EqualsCI(arg, "-log")) {
      if (!value(i, v)) return false;
      g_cfg.logPath = v;
    } else if (EqualsCI(arg, "-outlines")) {
      g_showOutlines = true;
    } else if (EqualsCI(arg, "-no-outlines")) {
      g_showOutlines = false;
    } else if (EqualsCI(arg, "-dump-frame")) {
      if (!value(i, v)) return false;
      g_dumpFramePath = v;
    } else if (EqualsCI(arg, "-no-hand-flip-z")) {
      g_cfg.flipHandZ = false;
    } else if (EqualsCI(arg, "-hand-flip-z")) {
      g_cfg.flipHandZ = true;
    } else if (EqualsCI(arg, "-low-cpu")) {
      g_cfg.lowCpu = true;
    } else if (EqualsCI(arg, "-flags-before-suffix")) {
      g_cfg.flagsBeforeSuffix = true;
    } else if (EqualsCI(arg, "-no-xr")) {
      g_cfg.noXr = true;
    } else if (EqualsCI(arg, "-no-hotkeys")) {
      g_cfg.noHotkeys = true;
    } else if (EqualsCI(arg, "-headless")) {
      g_cfg.forceGraphics = 1;
      g_cfg.present = false;
    } else if (EqualsCI(arg, "-d3d11")) {
      g_cfg.forceGraphics = 2;
    } else if (EqualsCI(arg, "-verbose")) {
      g_cfg.verbose = true;
    } else {
      Log("unknown argument '%s'", arg.c_str());
      return false;
    }
  }

  return true;
}

void PrintConfig() {
  Log("VD2XrAPI05 built %s %s", __DATE__, __TIME__);
  Log("XrAPI mode: %s", g_cfg.xrapi.c_str());
  Log("send: %s:%u", g_cfg.ip.c_str(), static_cast<unsigned>(g_cfg.portOut));
  Log("receive HMD_STATE: %s:%u", g_cfg.ip.c_str(),
      static_cast<unsigned>(g_cfg.portIn));
  if (g_cfg.xrapi == "0.5") {
    Log("receive XSERVER_INPUT: %s:%u", g_cfg.ip.c_str(),
        static_cast<unsigned>(g_cfg.portInput));
    if (!g_cfg.extraPorts.empty()) {
      std::string extras;
      for (uint16_t port : g_cfg.extraPorts) {
        if (!extras.empty()) extras += ",";
        extras += std::to_string(port);
      }
      Log("receive extra InputAPI: %s", extras.c_str());
    }
  } else {
    Log("receive XSERVER_INPUT: closed (0.4)");
  }
  Log("InputAPI forwarding: %s",
      g_cfg.forwardInput ? "ON (-forward-input)" : "off (default)");
  Log("InputAPI parse: %s",
      g_cfg.strictParse ? "strict (Boolean.parseBoolean)"
                        : "tolerant (1/T/true = true)");
  Log("base space: %s", g_cfg.useStage ? "STAGE" : "LOCAL");
  if (g_cfg.present) {
    Log("presentation: ON (game projection, desktop fallback monitor %d at %.2f m / %.0f deg)",
        g_cfg.monitor, g_cfg.screenDistance, g_cfg.screenFov);
    Log("presentation panel: %s%s", g_cfg.panelMode.c_str(),
        g_cfg.panelTitle.empty() ? "" : (" title=\"" + g_cfg.panelTitle + "\"").c_str());
    Log("controller markers: %s", g_cfg.markers ? "on" : "off");
    Log("hand quaternion roll: %s",
        g_cfg.flipHandZ ? "180 deg local Z (Quest 2 correction)" : "off");
  } else {
    Log("presentation: OFF (tracking-only)");
  }
  if (g_cfg.flipX || g_cfg.flipY || g_cfg.flipZ) {
    Log("mirror flags: flipX=%d flipY=%d flipZ=%d", g_cfg.flipX, g_cfg.flipY,
        g_cfg.flipZ);
  }
  if (g_cfg.haptics) Log("haptics forwarding: ON");
  if (g_cfg.noXr) {
    Log("OpenXR: DISABLED (-no-xr diagnostic; no tracking will be sent)");
  }
  if (g_cfg.noHotkeys) Log("console hotkeys: disabled (-no-hotkeys)");
  if (g_cfg.xrapi == "0.5") {
    if (g_cfg.flagsBeforeSuffix) {
      Log("V0.5 tail: flags BEFORE suffix (-flags-before-suffix)");
    } else {
      Log("V0.5 tail: suffix then flags (runtime order)");
    }
  }
}

int RunSelfTest() {
  wxr::Packet packet;
  for (int i = 0; i < wxr::kAxisCount; ++i) {
    packet.axes[i] = static_cast<float>(i - 10) * 0.125f;
  }
  packet.axes[wxr::AX_HMD_IPD] = 0.063f;
  packet.axes[wxr::AX_HMD_FOVX] = 104.5f;
  packet.axes[wxr::AX_HMD_FOVY] = 104.5f;
  packet.axes[wxr::AX_HMD_SYNC] = 0.0f;
  for (int i = 0; i < wxr::kButtonCount; ++i) {
    packet.buttons[i] = (i % 3) == 0;
  }
  for (int i = 0; i < wxr::kSuffixCount; ++i) {
    packet.suffix[i] = 1.5f + static_cast<float>(i);
  }

  wxr::XrVersion04 v4;
  wxr::XrVersion05 v5;
  const std::string wire4 = v4.Encode(packet);
  const std::string wire5 = v5.Encode(packet);

  std::printf("V0.4 (%d tokens):\n%s\n\n", CountTokens(wire4), wire4.c_str());
  std::printf("V0.5 (%d tokens):\n%s\n\n", CountTokens(wire5), wire5.c_str());
  std::printf("float format: -0.0 -> %s, nan -> %s, one-decimal -0.0 -> %s\n",
              wxr::FormatFloat(-0.0f).c_str(),
              wxr::FormatFloat(std::nanf("")).c_str(),
              wxr::FormatFloatPrecision(-0.0f, 1).c_str());

  const int tokens4 = CountTokens(wire4);
  const int tokens5 = CountTokens(wire5);
  const std::vector<std::string> t4 = Split(wire4, ' ');
  const std::vector<std::string> t5 = Split(wire5, ' ');
  const std::string wire5legacy = wxr::XrVersion05(true).Encode(packet);
  const std::vector<std::string> t5l = Split(wire5legacy, ' ');
  auto at = [](const std::vector<std::string>& v, size_t i) {
    return i < v.size() ? v[i] : std::string("?");
  };

  // -flags-before-suffix: 19 buttons, TF, then the 9-float suffix.
  const bool legacyOk =
      t5l.size() == 41 && at(t5l, 31) == "FF" &&
      at(t5l, 32) == "1.500" && at(t5l, 40) == "9.500";

  // XrVersion01/XrVersion05/XrInput order:
  //   0.4: client0 29 values 19 buttons TF
  //   0.5: client0 29 values 19 buttons 9 suffix TF
  // HMD_SYNC is token 29 and is an integer, not a float.
  const bool orderOk =
      t4.size() == 32 && t5.size() == 41 &&
      DecimalDigits(at(t4, 29)) == 0 && at(t4, 31) == "FF" &&
      at(t5, 30).size() == 19 && at(t5, 31) == "1.500" &&
      at(t5, 40) == "FF";

  const bool precisionOk =
      DecimalDigits(at(t4, 1)) == 3 &&   // L_QX
      DecimalDigits(at(t4, 5)) == 1 &&   // L_THUMBSTICK_X
      DecimalDigits(at(t4, 26)) == 4 &&  // HMD_IPD
      DecimalDigits(at(t4, 27)) == 2 &&  // HMD_FOVX
      DecimalDigits(at(t4, 28)) == 2 &&  // HMD_FOVY
      DecimalDigits(at(t4, 29)) == 0;    // HMD_SYNC

  std::printf("wire order: 0.4 sync=%s flags=%s; 0.5 buttons=%s suffix=%s..%s flags=%s\n",
              at(t4, 29).c_str(), at(t4, 31).c_str(), at(t5, 30).c_str(),
              at(t5, 31).c_str(), at(t5, 39).c_str(), at(t5, 40).c_str());
  std::printf("legacy tail: flags=%s suffix=%s..%s (%s)\n",
              at(t5l, 31).c_str(), at(t5l, 32).c_str(),
              at(t5l, 40).c_str(), legacyOk ? "PASS" : "FAIL");
  std::printf("precision: pose=%d stick=%d ipd=%d fov=%d sync=%d (%s/%s)\n",
              DecimalDigits(at(t4, 1)), DecimalDigits(at(t4, 5)),
              DecimalDigits(at(t4, 26)), DecimalDigits(at(t4, 27)),
              DecimalDigits(at(t4, 29)), orderOk ? "order PASS" : "order FAIL",
              precisionOk ? "precision PASS" : "precision FAIL");

  int code = 0;
  bool flag = false;
  bool parseOk = true;
  parseOk = parseOk && ParseSignedByte("50", code) && code == 50;
  parseOk = parseOk && !ParseSignedByte("999", code);
  parseOk = parseOk && !ParseSignedByte("abc", code);
  parseOk = parseOk && !ParseSignedByte(" 50", code);
  parseOk = parseOk && ParseTolerantBool("1", flag) && flag;
  parseOk = parseOk && ParseTolerantBool("T", flag) && flag;
  parseOk = parseOk && !ParseTolerantBool("nope", flag) && !flag;
  parseOk = parseOk && ParseStrictBool("true");
  parseOk = parseOk && ParseStrictBool("TRUE");
  parseOk = parseOk && !ParseStrictBool("1");
  parseOk = parseOk && !ParseStrictBool("T");
  parseOk = parseOk && !ParseStrictBool(" true");
  std::printf("input parsing: %s\n\n", parseOk ? "PASS" : "FAIL");

  // Exercise the message parser. Forwarding is off, so nothing reaches Windows.
  PendingInput pending;
  pending.port = 7728;
  pending.tick = 0;

  pending.text = "K,50,38";
  ProcessInputApi(pending);
  pending.text = "K,999";
  ProcessInputApi(pending);
  pending.text = "K,abc";
  ProcessInputApi(pending);
  pending.text = "M,1,0,0,0,0";
  ProcessInputApi(pending);
  pending.text = "M,true,false,false,false,false";
  ProcessInputApi(pending);
  pending.text = "M,1,0";
  ProcessInputApi(pending);

  g_cfg.strictParse = true;
  pending.text = "M,1,0,0,0,0";
  ProcessInputApi(pending);  // strict: L=0, per Boolean.parseBoolean
  g_cfg.strictParse = false;

  const bool ok = tokens4 == 32 && tokens5 == 41 && parseOk && orderOk &&
                  precisionOk && legacyOk &&
                  wxr::FormatFloat(-0.0f) == "0.000" &&
                  wxr::FormatFloat(std::nanf("")) == "0.000" &&
                  wxr::FormatFloatPrecision(-0.0f, 1) == "0.0";
  std::printf("\nselftest: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}

}  // namespace

bool ParseHwndValue(const std::string& text, HWND& out) {
  const std::string s = Trim(text);
  if (s.empty()) return false;
  char* end = nullptr;
  errno = 0;
  const unsigned long long value = std::strtoull(s.c_str(), &end, 0);
  if (errno != 0 || end == s.c_str() || *end != '\0' || value == 0) {
    return false;
  }
  const HWND hwnd = reinterpret_cast<HWND>(static_cast<UINT_PTR>(value));
  if (!IsWindow(hwnd)) return false;
  out = hwnd;
  return true;
}

bool ConsoleInputAvailable() {
  DWORD mode = 0;
  return GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &mode) != 0;
}

void PrintWindowInfoList(const std::vector<wxr::WindowInfo>& windows) {
  for (size_t i = 0; i < windows.size(); ++i) {
    Log("  %2zu. %s  [hwnd=0x%p]", i + 1, windows[i].title.c_str(),
        windows[i].hwnd);
  }
}

// Chooses the game window before the XR session starts. -game-hwnd and
// -game-window are the agentic path; without them, an interactive console
// gets a numbered picker. No match is never fatal: it falls back to desktop.
bool SelectGameWindow() {
  g_gameHwnd = nullptr;

  if (g_cfg.forceGameMonitor) {
    Log("game window: full primary monitor as game projection");
    return true;
  }

  if (!g_cfg.gameHwndText.empty()) {
    HWND hwnd = nullptr;
    if (ParseHwndValue(g_cfg.gameHwndText, hwnd)) {
      g_gameHwnd = hwnd;
      Log("game window: hwnd 0x%p \"%s\"", hwnd,
          wxr::WindowTitle(hwnd).c_str());
      return true;
    }
    Log("game window: bad -game-hwnd '%s'; trying -game-window/desktop",
        g_cfg.gameHwndText.c_str());
  }

  if (!g_cfg.gameWindow.empty()) {
    if (EqualsCI(g_cfg.gameWindow, "monitor") ||
        EqualsCI(g_cfg.gameWindow, "game-monitor")) {
      g_cfg.forceGameMonitor = true;
      Log("game window: full primary monitor as game projection");
      return true;
    }
    if (EqualsCI(g_cfg.gameWindow, "desktop") ||
        EqualsCI(g_cfg.gameWindow, "none") || g_cfg.gameWindow == "0") {
      Log("game window: desktop");
      return true;
    }

    const HWND hwnd = wxr::FindWindowByTitle(g_cfg.gameWindow);
    if (hwnd) {
      g_gameHwnd = hwnd;
      Log("game window: \"%s\" -> \"%s\"", g_cfg.gameWindow.c_str(),
          wxr::WindowTitle(hwnd).c_str());
      return true;
    }

    Log("game window: no match for '%s'; falling back to desktop",
        g_cfg.gameWindow.c_str());
    return true;
  }

  if (g_cfg.noPicker) {
    Log("game window: desktop (-no-picker)");
    return true;
  }

  if (!ConsoleInputAvailable()) {
    Log("game window: desktop (no console for the picker; use -game-window)");
    return true;
  }

  const std::vector<wxr::WindowInfo> windows = wxr::ListTopLevelWindowInfo();
  if (windows.empty()) {
    Log("game window: no visible windows; using desktop");
    return true;
  }

  Log("Select the game window (0 = desktop only, M = full monitor as game):");
  PrintWindowInfoList(windows);

  for (;;) {
    std::printf("Choice [0]: ");
    std::fflush(stdout);
    std::string line;
    if (!std::getline(std::cin, line)) {
      Log("game window: no input; using desktop");
      return true;
    }
    line = Trim(line);
    if (line.empty() || line == "0") {
      Log("game window: desktop");
      return true;
    }
    if (EqualsCI(line, "m") || EqualsCI(line, "monitor")) {
      g_cfg.forceGameMonitor = true;
      Log("game window: full primary monitor as game projection");
      return true;
    }

    int choice = 0;
    if (!ParseIntValue(line, choice) || choice < 1 ||
        choice > static_cast<int>(windows.size())) {
      Log("invalid choice '%s'", line.c_str());
      continue;
    }

    g_gameHwnd = windows[static_cast<size_t>(choice - 1)].hwnd;
    Log("game window: \"%s\"",
        windows[static_cast<size_t>(choice - 1)].title.c_str());
    return true;
  }
}

// Give the relay a console window of its own: a normal console app inherits the
// caller's window (so closing it can take the caller down with it), and a
// launcher can start it with no console at all. Either way the user needs a
// taskbar button to close the relay.
// The exe's icon resource is whatever MSBuild's ApplicationIcon generated:
// 32512 on most toolchains, 1 on some. Try both rather than shipping a generic
// tray icon because of an id mismatch.
HICON LoadAppIcon(int size) {
  HINSTANCE instance = GetModuleHandleW(nullptr);
  const int ids[] = {1, 32512, 101};
  for (int id : ids) {
    HICON icon = static_cast<HICON>(
        LoadImageW(instance, MAKEINTRESOURCEW(id), IMAGE_ICON, size, size,
                   size > 0 ? LR_DEFAULTCOLOR : LR_DEFAULTSIZE));
    if (icon) return icon;
  }
  return LoadIconA(nullptr, IDI_APPLICATION);
}

void EnsureVisibleConsole() {
  HWND console = GetConsoleWindow();
  if (!console) {
    if (!AllocConsole()) return;
    console = GetConsoleWindow();
    FILE* dummy = nullptr;
    freopen_s(&dummy, "CONOUT$", "w", stdout);
    freopen_s(&dummy, "CONOUT$", "w", stderr);
    freopen_s(&dummy, "CONIN$", "r", stdin);
  }
  if (!console) return;

  // QuickEdit lets a stray click select text, which blocks every write and
  // freezes the relay. Turn it off even when the window is shown.
  HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
  DWORD mode = 0;
  if (input && GetConsoleMode(input, &mode)) {
    mode |= ENABLE_EXTENDED_FLAGS;
    mode &= ~ENABLE_QUICK_EDIT_MODE;
    SetConsoleMode(input, mode);
  }

  // The console is debug-only: it is hidden unless the menu's debug box is on.
  ShowWindow(console, g_debugWindow ? SW_SHOWNORMAL : SW_HIDE);
  if (g_debugWindow) {
    SetWindowPos(console, HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
  }

  // The PC-on-wheels icon from assets/icon.ico.
  if (HICON icon = LoadAppIcon(0)) {
    SendMessageW(console, WM_SETICON, ICON_SMALL,
                 reinterpret_cast<LPARAM>(icon));
    SendMessageW(console, WM_SETICON, ICON_BIG,
                 reinterpret_cast<LPARAM>(icon));
  }
}

// ---------------------------------------------------------------------------
// Tray icon: right-click to switch which window is presented, or to quit.
// ---------------------------------------------------------------------------

constexpr UINT kTrayMessage = WM_APP + 1;
constexpr int kTrayCmdDesktop = 1001;
constexpr int kTrayCmdExit = 1002;
constexpr int kTrayCmdVr = 1003;
constexpr int kTrayCmdWindowBase = 2000;

HWND g_trayHwnd = nullptr;
HICON g_trayIcon = nullptr;

std::string TrayTitle(HWND hwnd) {
  std::string title = wxr::WindowTitle(hwnd);
  if (title.size() > 56) title = title.substr(0, 53) + "...";
  for (char& ch : title) {
    if (ch == '&') ch = ' ';
  }
  return title.empty() ? std::string("(untitled)") : title;
}

bool SwitchMainCapture(HWND hwnd) {
  if (!g_presentReady) {
    Log("tray: presentation is not ready");
    return false;
  }

  // Applying the same target must not restart the capture: a monitor capture
  // restart plus swapchain recreation cost about nine seconds, which reads as
  // a freeze in the headset.
  if (hwnd == g_gameHwnd && g_mainLayer.active) {
    g_manualCapture = true;
    Log("tray: already showing %s (no change)",
        hwnd ? wxr::WindowTitle(hwnd).c_str() : "the whole desktop");
    return true;
  }

  std::string error;
  const bool ok =
      hwnd ? wxr::StartWindowCapture(g_mainLayer.capture, hwnd,
                                     g_xr.d3dDevice, false, error)
           : wxr::StartMonitorCapture(g_mainLayer.capture, g_cfg.monitor,
                                      g_xr.d3dDevice, error);
  if (!ok) {
    Log("tray: capture failed: %s", error.c_str());
    return false;
  }

  // Only rebuild the swapchain when the pixel size actually changed; the
  // images are just render targets, the new capture is sampled into them.
  if (!g_mainLayer.active || g_mainLayer.width != g_mainLayer.capture.width ||
      g_mainLayer.height != g_mainLayer.capture.height) {
    if (!CreateLayerSwapchain(g_mainLayer, g_mainLayer.capture.width,
                              g_mainLayer.capture.height)) {
      Log("tray: swapchain failed");
      g_mainLayer.active = false;
      return false;
    }
  }

  g_gameHwnd = hwnd;
  g_gameMode = hwnd != nullptr;
  g_gameIsMonitor = hwnd == nullptr;
  g_mainLayer.isProjection = hwnd != nullptr;
  g_manualCapture = true;  // the owner chose this; stop auto-switching
  UpdatePresentationLayout();
  Log("tray: now showing %s",
      hwnd ? wxr::WindowTitle(hwnd).c_str() : "the whole desktop");
  return true;
}

void ShowTrayBalloon(const char* title, const char* text) {
  if (!g_trayHwnd) return;
  NOTIFYICONDATAW data = {};
  data.cbSize = sizeof(data);
  data.hWnd = g_trayHwnd;
  data.uID = 1;
  data.uFlags = NIF_INFO;
  data.dwInfoFlags = NIIF_INFO;
  MultiByteToWideChar(CP_UTF8, 0, title, -1, data.szInfoTitle, 64);
  MultiByteToWideChar(CP_UTF8, 0, text, -1, data.szInfo, 256);
  Shell_NotifyIconW(NIM_MODIFY, &data);
}

constexpr int kMenuVrId = 200;
constexpr int kMenuDesktopId = 201;
constexpr int kMenuWindowId = 202;
constexpr int kMenuListId = 203;
constexpr int kMenuApplyId = 204;
constexpr int kMenuExitId = 205;
constexpr int kMenuConfirmTextId = 206;
constexpr int kMenuConfirmYesId = 207;
constexpr int kMenuConfirmNoId = 208;
constexpr int kMenuDebugId = 209;
constexpr int kMenuFlipId = 213;
constexpr int kMenuCloseMenuId = 214;
constexpr int kMenuGrabFrameId = 215;
constexpr int kMenuScaleId = 216;
constexpr int kMenuScaleTextId = 217;
constexpr int kMenuDistId = 218;
constexpr int kMenuDistTextId = 219;

// Dark menu colours: a light list makes the selected row hard to see.
constexpr COLORREF kMenuDark = RGB(28, 30, 34);
constexpr COLORREF kMenuSelect = RGB(38, 110, 170);
HBRUSH g_menuDarkBrush = nullptr;
constexpr int kMenuSaveLayoutId = 210;
constexpr int kMenuResetLayoutId = 211;

HWND g_menuList = nullptr;
HWND g_menuVr = nullptr;
HWND g_menuRadioDesktop = nullptr;
HWND g_menuRadioWindow = nullptr;
HWND g_menuApply = nullptr;
HWND g_menuReset = nullptr;
HWND g_menuScale = nullptr;      // immersive quad scale, 0.90..1.25
HWND g_menuScaleText = nullptr;
HWND g_menuDist = nullptr;       // immersive quad distance, 0.25..1.00 m
HWND g_menuDistText = nullptr;

// Slider <-> value mapping for the two immersive-mode controls.
int ScaleToPos(float scale) {
  const float t = std::clamp((scale - 0.90f) / 0.35f, 0.0f, 1.0f);
  return static_cast<int>(std::lround(t * 100.0f));
}
float PosToScale(int pos) { return 0.90f + 0.35f * (pos / 100.0f); }
int DistanceToPos(float metres) {
  const float t = std::clamp((metres - 0.25f) / 0.75f, 0.0f, 1.0f);
  return static_cast<int>(std::lround(t * 100.0f));
}
float PosToDistance(int pos) { return 0.25f + 0.75f * (pos / 100.0f); }

void UpdateImmersiveLabels() {
  if (g_menuScaleText && g_menuScale) {
    const float scale =
        PosToScale(static_cast<int>(SendMessageW(g_menuScale, TBM_GETPOS, 0, 0)));
    wchar_t text[64] = {};
    swprintf_s(text, L"Immersive quad scale: %.2f", scale);
    SetWindowTextW(g_menuScaleText, text);
  }
  if (g_menuDistText && g_menuDist) {
    const float distance =
        PosToDistance(static_cast<int>(SendMessageW(g_menuDist, TBM_GETPOS, 0, 0)));
    wchar_t text[64] = {};
    swprintf_s(text, L"Immersive quad distance: %.2f m", distance);
    SetWindowTextW(g_menuDistText, text);
  }
}
// The laser cannot press-and-drag a slider, so a click sets the value from the
// click position: the same gesture as clicking a trackbar on the desktop.
bool MenuSliderClick(HWND child, POINT point) {
  if (!child || (child != g_menuScale && child != g_menuDist)) return false;

  RECT bar = {};
  if (!GetClientRect(child, &bar)) return false;
  POINT local = point;
  MapWindowPoints(g_menuHwnd, child, &local, 1);
  const int width = std::max<int>(1, bar.right - bar.left);
  const int pos = std::clamp(
      static_cast<int>(std::lround(100.0f * local.x / width)), 0, 100);
  SendMessageW(child, TBM_SETPOS, TRUE, pos);
  SendMessageW(g_menuHwnd, WM_HSCROLL,
               MAKEWPARAM(SB_THUMBPOSITION, pos),
               reinterpret_cast<LPARAM>(child));
  return true;
}

// Thumbstick nudge while the laser hovers a slider. Stick up increases, matching
// the value order on screen.
bool MenuSliderNudge(POINT point, float stickY) {
  if (!g_menuHwnd) return false;
  HWND child = ChildWindowFromPointEx(g_menuHwnd, point, CWP_SKIPINVISIBLE);
  if (!child || (child != g_menuScale && child != g_menuDist)) return false;
  if (std::fabs(stickY) < 0.5f) return false;

  const int step = stickY > 0.0f ? 2 : -2;
  const int pos = static_cast<int>(SendMessageW(child, TBM_GETPOS, 0, 0));
  const int next = std::clamp(pos + step, 0, 100);
  if (next == pos) return false;
  SendMessageW(child, TBM_SETPOS, TRUE, next);
  SendMessageW(g_menuHwnd, WM_HSCROLL, MAKEWPARAM(SB_THUMBPOSITION, next),
               reinterpret_cast<LPARAM>(child));
  return true;
}

HWND g_menuSave = nullptr;
HWND g_menuConfirmText = nullptr;
HWND g_menuConfirmYes = nullptr;
HWND g_menuConfirmNo = nullptr;

struct WindowChoice {
  HWND hwnd = nullptr;
  std::wstring label;
};
std::vector<WindowChoice> g_menuChoices;
bool g_menuDirty = false;
bool g_menuConfirmingExit = false;

std::wstring WideOf(const std::string& text) {
  if (text.empty()) return std::wstring();
  const int length =
      MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, nullptr, 0);
  if (length <= 1) return std::wstring();
  std::wstring out(static_cast<size_t>(length - 1), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.c_str(), -1, &out[0], length);
  return out;
}

std::wstring ExeFileName(HWND hwnd) {
  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid == 0) return std::wstring();

  HANDLE process =
      OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
  if (!process) return std::wstring();

  wchar_t path[MAX_PATH] = {};
  DWORD size = MAX_PATH;
  std::wstring name;
  if (QueryFullProcessImageNameW(process, 0, path, &size)) {
    std::wstring full(path, size);
    const size_t slash = full.find_last_of(L"\\/");
    name = slash == std::wstring::npos ? full : full.substr(slash + 1);
  }
  CloseHandle(process);
  return name;
}

// Only windows a user could pick from the taskbar: visible, unowned, not a
// tool window, not cloaked, not the shell itself, not this process.
bool IsTaskbarProgram(HWND hwnd) {
  if (!hwnd || !IsWindowVisible(hwnd)) return false;
  if (GetWindow(hwnd, GW_OWNER) != nullptr) return false;

  const LONG exStyle = GetWindowLongW(hwnd, GWL_EXSTYLE);
  if ((exStyle & WS_EX_TOOLWINDOW) && !(exStyle & WS_EX_APPWINDOW)) {
    return false;
  }

  wchar_t className[64] = {};
  GetClassNameW(hwnd, className, 64);
  if (wcscmp(className, L"Progman") == 0 ||
      wcscmp(className, L"WorkerW") == 0 ||
      wcscmp(className, L"Shell_TrayWnd") == 0) {
    return false;
  }

  // Store apps leave cloaked windows around; they are not on screen.
  int cloaked = 0;
  if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked,
                                      sizeof(cloaked))) &&
      cloaked != 0) {
    return false;
  }

  DWORD pid = 0;
  GetWindowThreadProcessId(hwnd, &pid);
  if (pid == GetCurrentProcessId()) return false;
  return true;
}

void PopulateChoices() {
  g_menuChoices.clear();
  for (const auto& info : wxr::ListTopLevelWindowInfo()) {
    if (!IsTaskbarProgram(info.hwnd)) continue;
    if (g_menuChoices.size() >= 60) break;
    WindowChoice choice;
    choice.hwnd = info.hwnd;
    choice.label = WideOf(TrayTitle(info.hwnd)) + L" | " + ExeFileName(info.hwnd);
    g_menuChoices.push_back(std::move(choice));
  }
}

void SetWindowListEnabled(bool enabled) {
  if (!g_menuList) return;
  EnableWindow(g_menuList, enabled ? TRUE : FALSE);
  ShowWindow(g_menuList, enabled ? SW_SHOW : SW_HIDE);
}

// Apply only exists while there is something to apply.
void SetMenuDirty(bool dirty) {
  g_menuDirty = dirty;
  if (g_menuApply) ShowWindow(g_menuApply, dirty ? SW_SHOW : SW_HIDE);
}

bool PoseNear(const XrPosef& a, const XrPosef& b) {
  if (VecLength(VecSub(a.position, b.position)) > 0.01f) return false;
  const float dot = a.orientation.x * b.orientation.x +
                    a.orientation.y * b.orientation.y +
                    a.orientation.z * b.orientation.z +
                    a.orientation.w * b.orientation.w;
  return std::fabs(dot) > 0.9995f;
}

bool SizeNear(const XrExtent2Df& a, const XrExtent2Df& b) {
  return std::fabs(a.width - b.width) < 0.01f &&
         std::fabs(a.height - b.height) < 0.01f;
}

// Reset is only useful away from the built-in default; Save only when the
// current rig differs from the preset it would overwrite.
void UpdateLayoutButtons() {
  if (!g_menuReset) return;

  const bool panelDefault =
      PoseNear(g_panelLayer.pose, kDefaultPanelPose) &&
      SizeNear(g_panelLayer.size, kDefaultPanelSize);
  const bool planeDefault = PoseNear(g_mainLayer.pose, kDefaultPlanePose) &&
                            SizeNear(g_mainLayer.size, kDefaultPlaneSize);
  // Reset is also meaningful when a VR placement has been saved and would be
  // cleared: "defaults" includes the immersive panel.
  EnableWindow(g_menuReset, (panelDefault && planeDefault &&
                             !g_savedLayout.haveVr)
                                ? FALSE
                                : TRUE);

  bool modified = !(panelDefault && planeDefault);
  if (g_savedLayout.valid) {
    if (g_vrMode && g_savedLayout.haveVr) {
      modified = !(PoseNear(g_panelLayer.pose, g_savedLayout.panelVrPose) &&
                   SizeNear(g_panelLayer.size, g_savedLayout.panelVrSize));
    } else if (!g_vrMode) {
      modified = !(PoseNear(g_panelLayer.pose, g_savedLayout.panelPose) &&
                   SizeNear(g_panelLayer.size, g_savedLayout.panelSize) &&
                   PoseNear(g_mainLayer.pose, g_savedLayout.planePose) &&
                   SizeNear(g_mainLayer.size, g_savedLayout.planeSize));
    }
  }
  // Presentation preferences count as part of "the layout": the sliders and the
  // grab-frame toggle are saved with it.
  const float savedScale = g_savedLayout.havePrefs ? g_savedLayout.gameScale
                                                   : 1.0f;
  const float savedDistance = g_savedLayout.havePrefs
                                  ? g_savedLayout.gameDistance
                                  : 0.40f;
  const bool savedFrame =
      g_savedLayout.havePrefs ? g_savedLayout.showGrabFrame : true;
  if (std::fabs(g_cfg.gameScale - savedScale) > 0.001f ||
      std::fabs(g_cfg.gameDistance - savedDistance) > 0.005f ||
      g_showGrabFrame != savedFrame) {
    modified = true;
  }

  EnableWindow(g_menuSave, modified ? TRUE : FALSE);
}

void RefreshMenuControls() {
  if (!g_menuVr) return;

  SendMessageW(g_menuVr, BM_SETCHECK,
               g_vrMode ? BST_CHECKED : BST_UNCHECKED, 0);
  if (HWND debug = GetDlgItem(g_menuHwnd, kMenuDebugId)) {
    SendMessageW(debug, BM_SETCHECK,
                 g_debugWindow ? BST_CHECKED : BST_UNCHECKED, 0);
  }
  if (HWND flip = GetDlgItem(g_menuHwnd, kMenuFlipId)) {
    SendMessageW(flip, BM_SETCHECK,
                 g_cfg.panelFlip180 ? BST_CHECKED : BST_UNCHECKED, 0);
  }
  if (HWND frame = GetDlgItem(g_menuHwnd, kMenuGrabFrameId)) {
    SendMessageW(frame, BM_SETCHECK,
                 g_showGrabFrame ? BST_CHECKED : BST_UNCHECKED, 0);
  }

  const bool windowMode = g_gameHwnd != nullptr && IsWindow(g_gameHwnd);
  SendMessageW(g_menuRadioDesktop, BM_SETCHECK,
               windowMode ? BST_UNCHECKED : BST_CHECKED, 0);
  SendMessageW(g_menuRadioWindow, BM_SETCHECK,
               windowMode ? BST_CHECKED : BST_UNCHECKED, 0);

  PopulateChoices();
  SendMessageW(g_menuList, LB_RESETCONTENT, 0, 0);
  int selected = -1;
  for (size_t i = 0; i < g_menuChoices.size(); ++i) {
    SendMessageW(g_menuList, LB_ADDSTRING, 0,
                 reinterpret_cast<LPARAM>(g_menuChoices[i].label.c_str()));
    if (g_menuChoices[i].hwnd == g_gameHwnd) {
      selected = static_cast<int>(i);
    }
  }
  if (selected >= 0) SendMessageW(g_menuList, LB_SETCURSEL, selected, 0);

  SetWindowListEnabled(windowMode);
  SetMenuDirty(false);

  if (g_menuScale) {
    SendMessageW(g_menuScale, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(g_menuScale, TBM_SETPOS, TRUE, ScaleToPos(g_cfg.gameScale));
  }
  if (g_menuDist) {
    SendMessageW(g_menuDist, TBM_SETRANGE, TRUE, MAKELPARAM(0, 100));
    SendMessageW(g_menuDist, TBM_SETPOS, TRUE,
                 DistanceToPos(g_cfg.gameDistance));
  }
  UpdateImmersiveLabels();

  UpdateLayoutButtons();
}

void ApplyMenuChanges() {
  if (!g_menuVr) return;

  const bool wantVr =
      SendMessageW(g_menuVr, BM_GETCHECK, 0, 0) == BST_CHECKED;
  const bool windowMode =
      SendMessageW(g_menuRadioWindow, BM_GETCHECK, 0, 0) == BST_CHECKED;

  // Nothing in the menu takes effect until Apply: this is the only place that
  // writes any of it.
  if (HWND flip = GetDlgItem(g_menuHwnd, kMenuFlipId)) {
    g_cfg.panelFlip180 =
        SendMessageW(flip, BM_GETCHECK, 0, 0) == BST_CHECKED;
  }
  if (HWND frame = GetDlgItem(g_menuHwnd, kMenuGrabFrameId)) {
    g_showGrabFrame =
        SendMessageW(frame, BM_GETCHECK, 0, 0) == BST_CHECKED;
  }
  if (g_menuScale) {
    g_cfg.gameScale =
        PosToScale(static_cast<int>(SendMessageW(g_menuScale, TBM_GETPOS, 0, 0)));
  }
  if (g_menuDist) {
    g_cfg.gameDistance = PosToDistance(
        static_cast<int>(SendMessageW(g_menuDist, TBM_GETPOS, 0, 0)));
  }
  if (HWND debug = GetDlgItem(g_menuHwnd, kMenuDebugId)) {
    g_debugWindow =
        SendMessageW(debug, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (HWND console = GetConsoleWindow()) {
      ShowWindow(console, g_debugWindow ? SW_SHOW : SW_HIDE);
      if (g_debugWindow) SetForegroundWindow(console);
    }
  }

  if (windowMode) {
    const int selected =
        static_cast<int>(SendMessageW(g_menuList, LB_GETCURSEL, 0, 0));
    if (selected >= 0 &&
        static_cast<size_t>(selected) < g_menuChoices.size()) {
      SwitchMainCapture(g_menuChoices[static_cast<size_t>(selected)].hwnd);
    }
  } else {
    SwitchMainCapture(nullptr);
  }

  SetVrMode(wantVr);

  SetMenuDirty(false);
  Log("menu: applied (VR %s, %s, flip %s, debug %s, grab frame %s, "
      "immersive scale %.2f at %.2f m)",
      g_vrMode ? "on" : "off", windowMode ? "one window" : "whole desktop",
      g_cfg.panelFlip180 ? "on" : "off", g_debugWindow ? "on" : "off",
      g_showGrabFrame ? "on" : "off", g_cfg.gameScale, g_cfg.gameDistance);
}

void ShowMenuConfirm(bool exitConfirm) {
  if (!g_menuConfirmText) return;
  g_menuConfirmingExit = exitConfirm;
  SetWindowTextW(g_menuConfirmText,
                 exitConfirm ? L"Exit VD2XrAPI05?"
                             : L"Apply the changes before closing?");
  ShowWindow(g_menuConfirmText, SW_SHOW);
  ShowWindow(g_menuConfirmYes, SW_SHOW);
  ShowWindow(g_menuConfirmNo, SW_SHOW);
}

void HideMenuConfirm() {
  if (!g_menuConfirmText) return;
  ShowWindow(g_menuConfirmText, SW_HIDE);
  ShowWindow(g_menuConfirmYes, SW_HIDE);
  ShowWindow(g_menuConfirmNo, SW_HIDE);
  g_menuConfirmingExit = false;
}

LRESULT CALLBACK MenuWndProc(HWND hwnd, UINT msg, WPARAM wParam,
                             LPARAM lParam) {
  switch (msg) {
    case WM_HSCROLL: {
      const HWND bar = reinterpret_cast<HWND>(lParam);
      if (bar == g_menuScale || bar == g_menuDist) {
        SetMenuDirty(true);
        UpdateImmersiveLabels();
      }
      return 0;
    }
    case WM_COMMAND: {
      const int id = LOWORD(wParam);
      const int code = HIWORD(wParam);
      switch (id) {
        case kMenuVrId:
          if (code == BN_CLICKED) SetMenuDirty(true);
          return 0;
        case kMenuDebugId:
          if (code == BN_CLICKED) SetMenuDirty(true);
          return 0;
        case kMenuFlipId:
          if (code == BN_CLICKED) SetMenuDirty(true);
          return 0;
        case kMenuGrabFrameId:
          if (code == BN_CLICKED) SetMenuDirty(true);
          return 0;
        case kMenuDesktopId:
          if (code == BN_CLICKED) {
            SetMenuDirty(true);
            SendMessageW(g_menuRadioDesktop, BM_SETCHECK, BST_CHECKED, 0);
            SendMessageW(g_menuRadioWindow, BM_SETCHECK, BST_UNCHECKED, 0);
            SetWindowListEnabled(false);
          }
          return 0;
        case kMenuWindowId:
          if (code == BN_CLICKED) {
            SetMenuDirty(true);
            SendMessageW(g_menuRadioDesktop, BM_SETCHECK, BST_UNCHECKED, 0);
            SendMessageW(g_menuRadioWindow, BM_SETCHECK, BST_CHECKED, 0);
            SetWindowListEnabled(true);
          }
          return 0;
        case kMenuListId:
          if (code == LBN_SELCHANGE) SetMenuDirty(true);
          return 0;
        case kMenuApplyId:
          ApplyMenuChanges();
          RefreshMenuControls();
          return 0;
        case kMenuExitId:
          ShowMenuConfirm(true);
          return 0;
        case kMenuSaveLayoutId:
          if (code == BN_CLICKED) {
            SaveCurrentLayoutToFile();
            UpdateLayoutButtons();
            ShowTrayBalloon("VD2XrAPI05",
                            "Layout saved as the default for that mode.");
          }
          return 0;
        case kMenuResetLayoutId:
          if (code == BN_CLICKED) {
            ResetLayoutToDefault();
            RefreshMenuControls();
          }
          return 0;
        case kMenuCloseMenuId:
          if (code == BN_CLICKED) SendMessageW(hwnd, WM_CLOSE, 0, 0);
          return 0;
        case kMenuConfirmYesId:
          if (g_menuConfirmingExit) {
            g_exit = true;
          } else {
            ApplyMenuChanges();
            ShowWindow(hwnd, SW_HIDE);
          }
          HideMenuConfirm();
          return 0;
        case kMenuConfirmNoId:
          if (!g_menuConfirmingExit) ShowWindow(hwnd, SW_HIDE);
          HideMenuConfirm();
          return 0;
        default:
          return 0;
      }
    }
    case WM_DRAWITEM: {
      const DRAWITEMSTRUCT* item = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
      if (!item || item->CtlID != kMenuListId) return FALSE;
      if (item->itemID == static_cast<UINT>(-1)) return TRUE;

      const bool selected = (item->itemState & ODS_SELECTED) != 0;
      HBRUSH background =
          CreateSolidBrush(selected ? kMenuSelect : kMenuDark);
      FillRect(item->hDC, &item->rcItem, background);
      DeleteObject(background);

      wchar_t text[256] = {};
      SendMessageW(item->hwndItem, LB_GETTEXT, item->itemID,
                   reinterpret_cast<LPARAM>(text));
      SetBkMode(item->hDC, TRANSPARENT);
      SetTextColor(item->hDC, RGB(235, 238, 242));
      RECT textRect = item->rcItem;
      textRect.left += 6;
      DrawTextW(item->hDC, text, -1, &textRect,
                DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
      return TRUE;
    }
    case WM_CTLCOLORSTATIC: {
      HDC dc = reinterpret_cast<HDC>(wParam);
      SetTextColor(dc, RGB(225, 228, 232));
      SetBkColor(dc, kMenuDark);
      return reinterpret_cast<LRESULT>(g_menuDarkBrush);
    }
    case WM_ERASEBKGND: {
      RECT client = {};
      GetClientRect(hwnd, &client);
      FillRect(reinterpret_cast<HDC>(wParam), &client, g_menuDarkBrush);
      return 1;
    }
    case WM_CLOSE:
      Log("menu: X pressed (dirty %d)", g_menuDirty ? 1 : 0);
      if (g_menuDirty) {
        ShowMenuConfirm(false);
        return 0;
      }
      StopMenuPanel();
      ShowWindow(hwnd, SW_HIDE);
      Log("menu: window hidden");
      return 0;
    case WM_KEYDOWN:
      if (wParam == VK_ESCAPE) {
        Log("menu: Escape pressed");
        SendMessageW(hwnd, WM_CLOSE, 0, 0);
        return 0;
      }
      break;
    default:
      break;
  }
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void CreateMenuWindow() {
  if (g_menuHwnd) return;

  WNDCLASSEXW cls = {};
  cls.cbSize = sizeof(cls);
  cls.lpfnWndProc = MenuWndProc;
  cls.hInstance = GetModuleHandleW(nullptr);
  cls.lpszClassName = L"VD2XrAPI05Menu";
  cls.hCursor = LoadCursorA(nullptr, IDC_ARROW);
  cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
  cls.hIcon = LoadAppIcon(GetSystemMetrics(SM_CXICON));
  cls.hIconSm = LoadAppIcon(GetSystemMetrics(SM_CXSMICON));
  RegisterClassExW(&cls);

  // Not WS_EX_TOOLWINDOW: that style hides the caption icon (and the taskbar
  // entry). This is the app's own window, so it should look and behave like
  // one.
  g_menuHwnd = CreateWindowExW(
      WS_EX_TOPMOST, cls.lpszClassName,
      L"VirtualDesktop to WinlatorXR XrAPI V0.5",
      WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, CW_USEDEFAULT,
      CW_USEDEFAULT, 580, 650, nullptr, nullptr, cls.hInstance, nullptr);
  if (!g_menuHwnd) {
    Log("menu: window creation failed");
    return;
  }

  // Same PC-on-wheels icon as the tray and console.
  if (HICON icon = LoadAppIcon(GetSystemMetrics(SM_CXSMICON))) {
    SendMessageW(g_menuHwnd, WM_SETICON, ICON_SMALL,
                 reinterpret_cast<LPARAM>(icon));
  }
  if (HICON icon = LoadAppIcon(GetSystemMetrics(SM_CXICON))) {
    SendMessageW(g_menuHwnd, WM_SETICON, ICON_BIG,
                 reinterpret_cast<LPARAM>(icon));
  }

  HINSTANCE instance = cls.hInstance;
  g_menuVr = CreateWindowW(L"BUTTON", L"VR mode (face-locked)",
                           WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 14, 12,
                           240, 24, g_menuHwnd,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuVrId)),
                           instance, nullptr);
  CreateWindowW(L"BUTTON", L"Debug logging window",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 320, 12, 240, 24,
                g_menuHwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuDebugId)),
                instance, nullptr);
  CreateWindowW(L"BUTTON", L"Hand rotation fix",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 320, 62, 240, 24,
                g_menuHwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuFlipId)),
                instance, nullptr);
  CreateWindowW(L"BUTTON", L"Show grab debug frame",
                WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 14, 62, 290, 24,
                g_menuHwnd,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuGrabFrameId)),
                instance, nullptr);
  CreateWindowW(L"STATIC",
                L"VR mode: L+R grip + stick click    "
                L"Menu: L+R trigger + stick click",
                WS_CHILD | WS_VISIBLE, 14, 36, 540, 22, g_menuHwnd, nullptr,
                instance, nullptr);

  g_menuRadioDesktop = CreateWindowW(
      L"BUTTON", L"Show whole desktop",
      WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTORADIOBUTTON, 14, 92, 300, 24,
      g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuDesktopId)), instance,
      nullptr);
  g_menuRadioWindow = CreateWindowW(
      L"BUTTON", L"Show one window",
      WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON, 14, 120, 300, 24, g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuWindowId)), instance,
      nullptr);

  // Immersive-mode quad controls, staged until Apply like everything else.
  g_menuScaleText = CreateWindowW(
      L"STATIC", L"Immersive quad scale: 1.00", WS_CHILD | WS_VISIBLE, 320, 92,
      240, 18, g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuScaleTextId)), instance,
      nullptr);
  g_menuScale = CreateWindowW(
      L"msctls_trackbar32", L"", WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
      320, 110, 240, 30, g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuScaleId)), instance,
      nullptr);
  g_menuDistText = CreateWindowW(
      L"STATIC", L"Immersive quad distance: 0.40 m", WS_CHILD | WS_VISIBLE, 320,
      146, 240, 18, g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuDistTextId)), instance,
      nullptr);
  g_menuDist = CreateWindowW(
      L"msctls_trackbar32", L"", WS_CHILD | WS_VISIBLE | TBS_HORZ | TBS_NOTICKS,
      320, 164, 240, 30, g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuDistId)), instance,
      nullptr);

  g_menuList = CreateWindowExW(
      WS_EX_CLIENTEDGE, L"LISTBOX", nullptr,
      WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_BORDER | WS_TABSTOP | LBS_NOTIFY |
          LBS_OWNERDRAWFIXED | LBS_HASSTRINGS,
      34, 210, 496, 214, g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuListId)), instance,
      nullptr);
  if (g_menuList) {
    SendMessageW(g_menuList, LB_SETITEMHEIGHT, 0, 22);
  }
  if (!g_menuDarkBrush) g_menuDarkBrush = CreateSolidBrush(kMenuDark);
  {
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(g_menuHwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/,
                          &dark, sizeof(dark));
  }

  g_menuConfirmText = CreateWindowW(
      L"STATIC", L"Apply the changes before closing?", WS_CHILD, 34, 432, 496,
      22, g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuConfirmTextId)),
      instance, nullptr);
  g_menuConfirmYes = CreateWindowW(
      L"BUTTON", L"Yes", WS_CHILD | BS_DEFPUSHBUTTON, 300, 458, 100, 32,
      g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuConfirmYesId)), instance,
      nullptr);
  g_menuConfirmNo = CreateWindowW(
      L"BUTTON", L"No", WS_CHILD, 410, 458, 100, 32, g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuConfirmNoId)), instance,
      nullptr);

  g_menuApply = CreateWindowW(
      L"BUTTON", L"Apply", WS_CHILD | BS_DEFPUSHBUTTON, 14, 500, 120, 34,
      g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuApplyId)), instance,
      nullptr);
  CreateWindowW(
      L"BUTTON", L"Exit VD2XrAPI05", WS_CHILD | WS_VISIBLE, 14, 542, 270, 34,
      g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuExitId)), instance,
      nullptr);
  CreateWindowW(L"BUTTON", L"Close menu", WS_CHILD | WS_VISIBLE, 292, 542,
                258, 34, g_menuHwnd,
                reinterpret_cast<HMENU>(
                    static_cast<INT_PTR>(kMenuCloseMenuId)),
                instance, nullptr);
  CreateWindowW(L"BUTTON", L"Reset layout", WS_CHILD | WS_VISIBLE, 142, 500,
                120, 34, g_menuHwnd,
                reinterpret_cast<HMENU>(
                    static_cast<INT_PTR>(kMenuResetLayoutId)),
                instance, nullptr);
  g_menuReset = GetDlgItem(g_menuHwnd, kMenuResetLayoutId);
  g_menuSave = CreateWindowW(
      L"BUTTON", L"Save layout as default", WS_CHILD | WS_VISIBLE, 270, 500,
      260, 34, g_menuHwnd,
      reinterpret_cast<HMENU>(static_cast<INT_PTR>(kMenuSaveLayoutId)),
      instance, nullptr);
  SetWindowTextW(g_menuApply, L"Apply");
  UpdateLayoutButtons();

  Log("menu: window created (double-click the tray icon or Ctrl+Alt+M)");
}

void OpenMenuWindow() {
  // The menu only exists in flat mode: opening it from immersive mode drops out of
  // immersive first, so the menu and the game are never competing for the laser.
  if (g_vrMode) {
    Log("menu: opened from VR mode, leaving immersive");
    SetVrMode(false);
  }
  CreateMenuWindow();
  if (!g_menuHwnd) return;
  HideMenuConfirm();
  RefreshMenuControls();

  // Place it on the monitor the relay console is on - that is the desktop the
  // owner is looking at, which is not necessarily the Windows "primary"
  // (Virtual Desktop can inject one), nor wherever the laser cursor sits.
  POINT cursor = {};
  GetCursorPos(&cursor);
  MONITORINFO info = {};
  info.cbSize = sizeof(info);
  HWND console = GetConsoleWindow();
  HMONITOR monitor =
      console ? MonitorFromWindow(console, MONITOR_DEFAULTTOPRIMARY)
              : MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
  if (GetMonitorInfo(monitor, &info)) {
    RECT windowRect = {};
    GetWindowRect(g_menuHwnd, &windowRect);
    const int width = windowRect.right - windowRect.left;
    const int height = windowRect.bottom - windowRect.top;
    int x = static_cast<int>(info.rcWork.left) + 60;
    int y = static_cast<int>(info.rcWork.top) + 40;
    x = std::clamp<int>(x, static_cast<int>(info.rcWork.left),
                        static_cast<int>(info.rcWork.right) - width);
    y = std::clamp<int>(y, static_cast<int>(info.rcWork.top),
                        static_cast<int>(info.rcWork.bottom) - height);
    SetWindowPos(g_menuHwnd, HWND_TOPMOST, x, y, 0, 0,
                 SWP_NOSIZE | SWP_SHOWWINDOW);
  }
  ShowWindow(g_menuHwnd, SW_SHOWNOACTIVATE);
  // Do not take focus: activating a desktop window can drop the OpenXR session
  // to SYNCHRONIZED and stop the runtime presenting.
  SetWindowPos(g_menuHwnd, HWND_TOPMOST, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
  StartMenuPanel();
}

// Chord entry point: opens the menu window, or closes it the same way the
// caption X does (including the unsaved-changes confirmation).
void ToggleMenuWindow() {
  // The chord is pressed while the grips may still be dragging something: the
  // menu is a mode change, so end any manipulation first.
  CancelManipulation();
  if (!g_menuHwnd || !IsWindow(g_menuHwnd) || !IsWindowVisible(g_menuHwnd)) {
    OpenMenuWindow();
    return;
  }
  SendMessageW(g_menuHwnd, WM_CLOSE, 0, 0);
  Log("menu: closed by chord");
}


// The menu as a captured quad: scaled and readable in the headset, and
// clickable with the laser because it is the same window underneath.
Microsoft::WRL::ComPtr<ID3D11Texture2D> g_menuGdiTexture;
Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> g_menuGdiSrv;
uint32_t g_menuGdiWidth = 0;
uint32_t g_menuGdiHeight = 0;
uint64_t g_menuGdiLastMs = 0;

// Windows Graphics Capture refuses a window owned by the calling process
// (CreateForWindow returns E_INVALIDARG), and the menu is ours. PrintWindow
// into a D3D11 texture is enough for a small, mostly static window.
bool UpdateMenuGdi() {
  if (!g_menuGdiMode || !g_menuHwnd || !IsWindow(g_menuHwnd)) return false;
  if (!g_xr.d3dDevice || !g_xr.d3dContext) return false;

  // The menu changes rarely: ten copies a second is plenty and keeps the
  // PrintWindow cost invisible.
  const uint64_t now = GetTickCount64();
  if (g_menuGdiLastMs != 0 && now - g_menuGdiLastMs < 100) return true;
  g_menuGdiLastMs = now;

  RECT client = {};
  if (!GetClientRect(g_menuHwnd, &client)) return false;
  const int width = client.right - client.left;
  const int height = client.bottom - client.top;
  if (width <= 0 || height <= 0) return false;

  HDC screen = GetDC(nullptr);
  if (!screen) return false;
  HDC memory = CreateCompatibleDC(screen);
  HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
  if (!memory || !bitmap) {
    if (memory) DeleteDC(memory);
    if (bitmap) DeleteObject(bitmap);
    ReleaseDC(nullptr, screen);
    return false;
  }

  HGDIOBJ old = SelectObject(memory, bitmap);
  // 3 = PW_CLIENTONLY | PW_RENDERFULLCONTENT: without PW_CLIENTONLY the title
  // bar is in the image, so every click lands lower than the point you aimed at.
  PrintWindow(g_menuHwnd, memory, 3);
  SelectObject(memory, old);

  BITMAPINFO info = {};
  info.bmiHeader.biSize = sizeof(info.bmiHeader);
  info.bmiHeader.biWidth = width;
  info.bmiHeader.biHeight = -height;  // top-down
  info.bmiHeader.biPlanes = 1;
  info.bmiHeader.biBitCount = 32;
  info.bmiHeader.biCompression = BI_RGB;

  std::vector<uint32_t> pixels(static_cast<size_t>(width) * height);
  const int rows =
      GetDIBits(memory, bitmap, 0, height, pixels.data(), &info, DIB_RGB_COLORS);
  DeleteObject(bitmap);
  DeleteDC(memory);
  ReleaseDC(nullptr, screen);
  if (rows == 0) return false;

  if (!g_menuGdiTexture || g_menuGdiWidth != static_cast<uint32_t>(width) ||
      g_menuGdiHeight != static_cast<uint32_t>(height)) {
    g_menuGdiTexture.Reset();
    g_menuGdiSrv.Reset();

    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(g_xr.d3dDevice->CreateTexture2D(
            &desc, nullptr, g_menuGdiTexture.GetAddressOf()))) {
      return false;
    }
    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = desc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;
    if (FAILED(g_xr.d3dDevice->CreateShaderResourceView(
            g_menuGdiTexture.Get(), &srvDesc, g_menuGdiSrv.GetAddressOf()))) {
      return false;
    }
    g_menuGdiWidth = static_cast<uint32_t>(width);
    g_menuGdiHeight = static_cast<uint32_t>(height);
    g_menuLayer.staticSrv = g_menuGdiSrv;
  }

  g_xr.d3dContext->UpdateSubresource(g_menuGdiTexture.Get(), 0, nullptr,
                                     pixels.data(), width * 4, 0);
  return true;
}

bool StartMenuPanel() {
  if (!g_presentReady || !g_menuHwnd) return false;
  if (g_menuLayer.active) return true;

  RECT client = {};
  if (!GetClientRect(g_menuHwnd, &client)) return false;
  const uint32_t clientWidth = static_cast<uint32_t>(client.right - client.left);
  const uint32_t clientHeight =
      static_cast<uint32_t>(client.bottom - client.top);
  if (clientWidth == 0 || clientHeight == 0) return false;

  std::string error;
  g_menuGdiMode = true;
  uint32_t width = clientWidth;
  uint32_t height = clientHeight;

  if (g_menuLayer.swapchain != XR_NULL_HANDLE && g_menuLayer.width == width &&
      g_menuLayer.height == height) {
    // Reuse the images from last time.
    g_menuLayer.active = true;
    if (g_menuGdiSrv) g_menuLayer.staticSrv = g_menuGdiSrv;
    g_menuGdiLastMs = 0;  // do not let the throttle skip the first refresh
    Log("menu panel: reusing the existing quad");
    return true;
  }

  // Our own window is always copied with PrintWindow: Windows Graphics Capture
  // refuses it while it initialises, and stopping a WGC session on close has
  // wedged the compositor. The menu is small and nearly static.
  g_menuGdiMode = true;

  if (!CreateLayerSwapchain(g_menuLayer, width, height)) {
    Log("menu panel: swapchain failed");
    wxr::StopCapture(g_menuLayer.capture);
    return false;
  }

  if (g_menuGdiMode && !UpdateMenuGdi()) {
    Log("menu panel: PrintWindow copy failed");
    wxr::StopCapture(g_menuLayer.capture);
    DestroyLayerSwapchain(g_menuLayer);
    g_menuLayer.active = false;
    return false;
  }

  g_menuLayer.isPanel = true;
  const float aspect =
      static_cast<float>(width) / static_cast<float>(height);
  g_menuLayer.size = {1.4f, 1.4f / aspect};
  g_menuLayer.pose = IdentityPose();
  g_menuLayer.pose.position = {0.0f, -0.05f, -1.5f};
  Log("menu panel: showing the menu as a quad (%s)",
      g_menuGdiMode ? "PrintWindow" : "WGC");
  return true;
}

void StopMenuPanel() {
  if (!g_menuLayer.active && !g_menuLayer.capture.active) return;
  wxr::StopCapture(g_menuLayer.capture);
  // Hide, do not destroy: destroying a swapchain that the compositor may still
  // reference wedges the runtime's compositor even though the loop keeps
  // running. The images are small and get reused when the menu reopens.
  g_menuLayer.active = false;
  g_menuGdiMode = false;
  Log("menu panel: hidden");
}

LRESULT CALLBACK TrayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
  if (msg == kTrayMessage) {
    const UINT event = LOWORD(lParam);
    if (event == WM_LBUTTONDBLCLK || event == WM_RBUTTONUP ||
        event == WM_CONTEXTMENU) {
      // A real window, not TrackPopupMenu: a modal menu stalls the frame loop
      // and freezes the stream while it is open.
      OpenMenuWindow();
      return 0;
    }
  }
  (void)wParam;
  return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool InitTrayIcon() {
  WNDCLASSEXW cls = {};
  cls.cbSize = sizeof(cls);
  cls.lpfnWndProc = TrayWndProc;
  cls.hInstance = GetModuleHandleW(nullptr);
  cls.lpszClassName = L"VD2XrAPI05Tray";
  RegisterClassExW(&cls);

  g_trayHwnd = CreateWindowExW(0, cls.lpszClassName, L"VD2XrAPI05", WS_OVERLAPPED,
                               0, 0, 0, 0, nullptr, nullptr, cls.hInstance,
                               nullptr);
  if (!g_trayHwnd) {
    Log("tray: window creation failed");
    return false;
  }

  const int iconSize = GetSystemMetrics(SM_CXSMICON);
  g_trayIcon = LoadAppIcon(iconSize);

  NOTIFYICONDATAW data = {};
  data.cbSize = sizeof(data);
  data.hWnd = g_trayHwnd;
  data.uID = 1;
  data.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  data.uCallbackMessage = kTrayMessage;
  data.hIcon = g_trayIcon;
  wcscpy_s(data.szTip, L"VD2XrAPI05 - right-click to switch the presented window");
  if (!Shell_NotifyIconW(NIM_ADD, &data)) {
    Log("tray: Shell_NotifyIcon(NIM_ADD) failed");
    return false;
  }

  Log("tray: icon added (double-click: mode/window menu)");
  // Ctrl+Alt+M is often already taken; try a couple of alternatives and report
  // which one actually registered.
  struct HotkeyCandidate {
    UINT modifiers;
    UINT key;
    const char* name;
  };
  const HotkeyCandidate candidates[] = {
      {MOD_CONTROL | MOD_ALT, 'M', "Ctrl+Alt+M"},
      {MOD_CONTROL | MOD_ALT, 'N', "Ctrl+Alt+N"},
      {MOD_CONTROL | MOD_SHIFT, 'M', "Ctrl+Shift+M"},
  };
  for (const auto& candidate : candidates) {
    if (RegisterHotKey(nullptr, kMenuHotkeyId, candidate.modifiers,
                       candidate.key)) {
      Log("hotkey: %s opens the mode/window menu", candidate.name);
      break;
    }
    Log("hotkey: %s is already taken", candidate.name);
  }
  return true;
}

void ShutdownTrayIcon() {
  UnregisterHotKey(nullptr, kMenuHotkeyId);
  if (g_trayHwnd) {
    NOTIFYICONDATAW data = {};
    data.cbSize = sizeof(data);
    data.hWnd = g_trayHwnd;
    data.uID = 1;
    Shell_NotifyIconW(NIM_DELETE, &data);
    DestroyWindow(g_trayHwnd);
    g_trayHwnd = nullptr;
  }
  if (g_trayIcon) {
    DestroyIcon(g_trayIcon);
    g_trayIcon = nullptr;
  }
}

void PumpTrayMessages() {
  if (!g_trayHwnd) return;
  MSG msg;
  while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&msg);
    DispatchMessageW(&msg);
  }
}

int main(int argc, char** argv) {
  std::setlocale(LC_ALL, "C");

  // Per-monitor DPI awareness, before any window exists. Without it GetWindowRect
  // and ClientToScreen return virtualised pixels while SetCursorPos takes
  // physical ones, so on a 125% display every click lands at 1/1.25 of the
  // intended point - a large offset that grows with distance from the origin.
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  if (!ParseArgs(argc, argv)) {
    PrintUsage();
    return 2;
  }
  if (g_cfg.help) {
    PrintUsage();
    return 0;
  }
  if (g_cfg.selftest) {
    return RunSelfTest();
  }

  if (g_cfg.listWindows || EqualsCI(g_cfg.gameWindow, "list")) {
    const std::vector<wxr::WindowInfo> windows =
        wxr::ListTopLevelWindowInfo();
    std::printf("Visible top-level windows:\n");
    for (size_t i = 0; i < windows.size(); ++i) {
      std::printf("  %3zu  0x%p  %s\n", i + 1, windows[i].hwnd,
                  windows[i].title.c_str());
    }
    return 0;
  }

  SetConsoleTitleA("VD2XrAPI05 - XrAPI VD Relay");
  SetConsoleCtrlHandler(CtrlHandler, TRUE);

  if (!g_cfg.logPath.empty()) {
    // _SH_DENYWR so an agent or a tail can read the log while the relay runs.
    g_logFile = _fsopen(g_cfg.logPath.c_str(), "w", _SH_DENYWR);
    if (!g_logFile) {
      std::printf("could not open log file '%s'\n", g_cfg.logPath.c_str());
    }
  }

  EnsureVisibleConsole();
  InitTrayIcon();

  // A saved rig layout (if any) overrides the built-in defaults.
  LoadLayout(LayoutFilePath().c_str(), g_savedLayout);

  // Presentation preferences saved with the rig. Command-line flags win, so a
  // scripted run is not silently overridden by an old file.
  if (g_savedLayout.havePrefs) {
    if (!g_cfg.gameScaleGiven) {
      g_cfg.gameScale = g_savedLayout.gameScale;
      g_cfg.gameDistance = g_savedLayout.gameDistance;
    }
    g_showGrabFrame = g_savedLayout.showGrabFrame;
    Log("layout: prefs scale %.2f, distance %.2f m, grab frame %s",
        g_cfg.gameScale, g_cfg.gameDistance, g_showGrabFrame ? "on" : "off");
  }

  // -low-cpu needs 1 ms sleep granularity, or every sleep rounds up to a
  // display tick and the loop drops to half rate.
  if (g_cfg.lowCpu) timeBeginPeriod(1);

  PrintConfig();

  if (!wxr::UdpGlobalInit()) {
    Log("WSAStartup failed");
    return 1;
  }

  if (!g_sender.Open(g_cfg.ip, g_cfg.portOut)) {
    Log("could not open the send socket: %s", wxr::UdpLastErrorText());
    wxr::UdpGlobalShutdown();
    return 1;
  }
  Log("send socket open -> %s:%u", g_cfg.ip.c_str(),
      static_cast<unsigned>(g_cfg.portOut));

  g_version = std::make_unique<wxr::XrVersion05>(g_cfg.flagsBeforeSuffix);
  if (g_cfg.xrapi == "0.4") {
    g_version = std::make_unique<wxr::XrVersion04>();
  }

  OpenReceivers();

  if (g_cfg.present && !g_cfg.noXr) {
    SelectGameWindow();
  }

  if (g_cfg.noXr) {
    Log("OpenXR disabled (-no-xr): receive-only diagnostic; no tracking is sent");
    g_sending = false;
  } else if (!InitOpenXR()) {
    Log("startup failed");
    Shutdown();
    return 1;
  }

  // Watchdog: the frame loop can block inside xrWaitFrame when VDXR stops
  // delivering frames (headset asleep or stream paused) - which looks like a
  // freeze with a silent log. A separate thread reports it.
  std::thread([] {
    uint64_t lastReport = 0;
    while (!g_exit.load()) {
      Sleep(5000);
      const uint64_t last = g_lastLoopTickMs.load();
      if (last == 0) continue;
      const uint64_t now = GetTickCount64();
      const uint64_t stalled = now - last;
      if (stalled > 8000 && (lastReport == 0 || now - lastReport > 15000)) {
        lastReport = now;
        Log("watchdog: no frame progress for %.0f s - the runtime is holding "
            "xrWaitFrame (headset idle/asleep or the Virtual Desktop stream "
            "paused)",
            stalled / 1000.0);
      }
    }
  }).detach();

  MainLoop();
  Log("shutting down");
  Shutdown();
  ShutdownTrayIcon();
  Log("exit 0");
  if (g_cfg.lowCpu) timeEndPeriod(1);
  if (g_logFile) {
    std::fclose(g_logFile);
    g_logFile = nullptr;
  }
  return 0;
}





