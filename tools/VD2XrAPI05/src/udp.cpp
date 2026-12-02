#include "udp.h"

#include <ws2tcpip.h>

#include <cstdio>
#include <cstring>

namespace wxr {
namespace {

constexpr int kSocketBuffer = 1 << 20;
constexpr int kMaxDatagram = 4096;

void DisableUdpConnReset(SOCKET sock) {
  // SIO_UDP_CONNRESET = _WSAIOW(IOC_VENDOR, 12). Using the literal avoids a
  // dependency on mstcpip.h's include order.
  BOOL disable = FALSE;
  DWORD bytes = 0;
  WSAIoctl(sock, _WSAIOW(IOC_VENDOR, 12), &disable, sizeof(disable), nullptr, 0,
           &bytes, nullptr, nullptr);
}

}  // namespace

bool UdpGlobalInit() {
  WSADATA data;
  return WSAStartup(MAKEWORD(2, 2), &data) == 0;
}

void UdpGlobalShutdown() { WSACleanup(); }

const char* UdpLastErrorText() {
  static char buf[64];
  std::snprintf(buf, sizeof(buf), "WSA error %d", WSAGetLastError());
  return buf;
}

UdpSender::~UdpSender() { Close(); }

bool UdpSender::Open(const std::string& ip, uint16_t port) {
  Close();
  sock_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (sock_ == INVALID_SOCKET) return false;

  DisableUdpConnReset(sock_);
  int buf = kSocketBuffer;
  setsockopt(sock_, SOL_SOCKET, SO_SNDBUF, reinterpret_cast<const char*>(&buf),
             sizeof(buf));

  std::memset(&to_, 0, sizeof(to_));
  to_.sin_family = AF_INET;
  to_.sin_port = htons(port);
  if (InetPtonA(AF_INET, ip.c_str(), &to_.sin_addr) != 1) {
    Close();
    return false;
  }

  // Never block the frame loop on a full send buffer.
  u_long one = 1;
  if (ioctlsocket(sock_, FIONBIO, &one) == SOCKET_ERROR) {
    Close();
    return false;
  }
  return true;
}

void UdpSender::Close() {
  if (sock_ != INVALID_SOCKET) {
    closesocket(sock_);
    sock_ = INVALID_SOCKET;
  }
}

bool UdpSender::Send(const std::string& payload) {
  if (sock_ == INVALID_SOCKET) return false;
  if (payload.empty() || payload.size() > 65507) return false;

  const int n = sendto(sock_, payload.data(), static_cast<int>(payload.size()),
                       0, reinterpret_cast<const sockaddr*>(&to_),
                       sizeof(to_));
  if (n == SOCKET_ERROR) return false;
  ++sent_;
  return true;
}

UdpReceiver::~UdpReceiver() { Close(); }

bool UdpReceiver::Open(const std::string& ip, uint16_t port) {
  Close();
  port_ = port;

  sock_ = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (sock_ == INVALID_SOCKET) return false;

  DisableUdpConnReset(sock_);
  int buf = kSocketBuffer;
  setsockopt(sock_, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&buf),
             sizeof(buf));

  sockaddr_in addr = {};
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  if (InetPtonA(AF_INET, ip.c_str(), &addr.sin_addr) != 1) {
    Close();
    return false;
  }

  // Deliberately no SO_REUSEADDR: a second instance binding the same receive
  // port is a configuration error, not something to paper over. Use
  // -port-in / -port-input for the second instance.
  if (bind(sock_, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) ==
      SOCKET_ERROR) {
    Close();
    return false;
  }

  u_long one = 1;
  if (ioctlsocket(sock_, FIONBIO, &one) == SOCKET_ERROR) {
    Close();
    return false;
  }
  return true;
}

void UdpReceiver::Close() {
  if (sock_ != INVALID_SOCKET) {
    closesocket(sock_);
    sock_ = INVALID_SOCKET;
  }
}

bool UdpReceiver::Poll(std::string& out, std::string& from) {
  if (sock_ == INVALID_SOCKET) return false;

  char buf[kMaxDatagram + 1];
  sockaddr_in peer = {};
  int peerLen = sizeof(peer);
  const int n = recvfrom(sock_, buf, kMaxDatagram, 0,
                         reinterpret_cast<sockaddr*>(&peer), &peerLen);
  if (n == SOCKET_ERROR) return false;

  buf[n] = '\0';
  out.assign(buf, static_cast<size_t>(n));

  char ip[INET_ADDRSTRLEN] = {};
  InetNtopA(AF_INET, &peer.sin_addr, ip, sizeof(ip));
  from = std::string(ip) + ":" + std::to_string(ntohs(peer.sin_port));
  return true;
}

}  // namespace wxr
