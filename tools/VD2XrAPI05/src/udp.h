// Minimal, non-blocking UDP helpers for the localhost relay.
//
// Both sockets are intentionally one-way: the sender never receives (so an
// absent mod cannot deliver an ICMP reset into the receive path), and each
// receiver only receives. SIO_UDP_CONNRESET is disabled so a dead peer cannot
// turn sendto()/recvfrom() into WSAECONNRESET.

#pragma once

#include <winsock2.h>

#include <cstdint>
#include <string>

namespace wxr {

bool UdpGlobalInit();
void UdpGlobalShutdown();
const char* UdpLastErrorText();

class UdpSender {
 public:
  UdpSender() = default;
  ~UdpSender();
  UdpSender(const UdpSender&) = delete;
  UdpSender& operator=(const UdpSender&) = delete;

  bool Open(const std::string& ip, uint16_t port);
  void Close();
  bool IsOpen() const { return sock_ != INVALID_SOCKET; }
  bool Send(const std::string& payload);
  uint64_t SentCount() const { return sent_; }

 private:
  SOCKET sock_ = INVALID_SOCKET;
  sockaddr_in to_ = {};
  uint64_t sent_ = 0;
};

class UdpReceiver {
 public:
  UdpReceiver() = default;
  ~UdpReceiver();
  UdpReceiver(const UdpReceiver&) = delete;
  UdpReceiver& operator=(const UdpReceiver&) = delete;

  bool Open(const std::string& ip, uint16_t port);
  void Close();
  bool IsOpen() const { return sock_ != INVALID_SOCKET; }
  uint16_t Port() const { return port_; }

  // Returns true with one datagram. Returns false when the socket would block
  // or when a malformed/oversized datagram was dropped.
  bool Poll(std::string& out, std::string& from);

 private:
  SOCKET sock_ = INVALID_SOCKET;
  uint16_t port_ = 0;
};

}  // namespace wxr
