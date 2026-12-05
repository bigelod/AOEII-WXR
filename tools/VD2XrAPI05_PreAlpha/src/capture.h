// Windows Graphics Capture -> D3D11 texture, for the flat OpenXR quad presenter.
//
// WGC is used instead of DXGI Desktop Duplication because Virtual Desktop's
// streamer is already capturing the desktop; a second Desktop Duplication on
// the same output can fail. WGC allows multiple capturers and can capture a
// monitor or a specific window (the VS Code / OpenCode panel).

#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <d3d11.h>
#include <windows.h>
#include <wrl/client.h>

#include <memory>
#include <string>
#include <vector>

namespace wxr {

struct CaptureSource {
  CaptureSource();
  ~CaptureSource();
  CaptureSource(const CaptureSource&) = delete;
  CaptureSource& operator=(const CaptureSource&) = delete;

  bool active = false;
  bool isWindow = false;
  HWND hwnd = nullptr;
  HMONITOR monitor = nullptr;
  uint32_t width = 0;
  uint32_t height = 0;
  DXGI_FORMAT format = DXGI_FORMAT_B8G8R8A8_UNORM;
  bool hasFrame = false;
  std::string label;

  Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
  Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;

  struct Impl;
  std::unique_ptr<Impl> impl;
};

// Initialises the WinRT apartment once. Returns false with a message on
// failure; a second call is a no-op.
bool CaptureModuleInit(std::string& error);
void CaptureModuleShutdown();

// monitorIndex 0 prefers the primary monitor, then falls back to enumeration
// order. The capture is the whole monitor.
bool StartMonitorCapture(CaptureSource& source, int monitorIndex,
                         Microsoft::WRL::ComPtr<ID3D11Device> device,
                         std::string& error);

// Captures one top-level window (VS Code / OpenCode). WGC keeps capturing it
// while it is occluded, but not reliably while it is minimized.
bool StartWindowCapture(CaptureSource& source, HWND hwnd,
                        Microsoft::WRL::ComPtr<ID3D11Device> device,
                        bool captureCursor, std::string& error);

// Polls for a new frame. Reuses the previous capture texture when no new frame
// has arrived. Handles window size changes by recreating the texture.
bool PollCapture(CaptureSource& source, ID3D11DeviceContext* context,
                 std::string& error);

void StopCapture(CaptureSource& source);

// Case-insensitive title substring. Prefers a non-minimized match, then any
// match. Returns nullptr when nothing matches.
HWND FindWindowByTitle(const std::string& needle);
std::vector<HWND> FindWindowsByTitle(const std::string& needle);

// Visible top-level windows with a non-empty title.
struct WindowInfo {
  HWND hwnd = nullptr;
  std::string title;
};
std::vector<WindowInfo> ListTopLevelWindowInfo();

// Visible top-level window titles, as UTF-8 strings.
std::vector<std::string> ListTopLevelWindows();

// Window caption as UTF-8, empty on failure.
std::string WindowTitle(HWND hwnd);

}  // namespace wxr
