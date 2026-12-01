// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "online/doorbell.h"

#include <chrono>
#include <cstring>
#include <random>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using SockT = SOCKET;
constexpr SockT kBad = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SockT = int;
constexpr SockT kBad = -1;
#endif

namespace fm4_static_recomp::online {
namespace {

bool Parse(const std::string& address_port, sockaddr_in* out) {
  const size_t colon = address_port.rfind(':');
  if (colon == std::string::npos) return false;
  *out = {};
  out->sin_family = AF_INET;
  out->sin_port = htons(uint16_t(std::atoi(address_port.c_str() + colon + 1)));
  return out->sin_port && inet_pton(AF_INET, address_port.substr(0, colon).c_str(), &out->sin_addr) == 1;
}

std::string Show(const sockaddr_in& a) {
  char ip[INET_ADDRSTRLEN] = {};
  inet_ntop(AF_INET, &a.sin_addr, ip, sizeof(ip));
  return std::string(ip) + ":" + std::to_string(ntohs(a.sin_port));
}

void SetTimeout(SockT s, int ms) {
#ifdef _WIN32
  DWORD v = DWORD(ms);
#else
  timeval v{ms / 1000, (ms % 1000) * 1000};
#endif
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&v), sizeof(v));
}

}  // namespace

Doorbell::Doorbell() {
#ifdef _WIN32
  static const bool ready = [] {
    WSADATA d;
    return WSAStartup(MAKEWORD(2, 2), &d) == 0;
  }();
  (void)ready;
#endif
  SockT s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  sock_ = uintptr_t(s);
  if (s == kBad) return;
  sockaddr_in any{};
  any.sin_family = AF_INET;
  bind(s, reinterpret_cast<sockaddr*>(&any), sizeof(any));
  sockaddr_in at{};
  socklen_t len = sizeof(at);
  if (getsockname(s, reinterpret_cast<sockaddr*>(&at), &len) == 0) port_ = ntohs(at.sin_port);
}

Doorbell::~Doorbell() {
  if (SockT(sock_) == kBad) return;
#ifdef _WIN32
  closesocket(SockT(sock_));
#else
  close(SockT(sock_));
#endif
}

bool Doorbell::ok() const { return SockT(sock_) != kBad && port_ != 0; }
uint16_t Doorbell::port() const { return port_; }

std::string Doorbell::Stun(const std::string& server_host, uint16_t server_port) {
  if (!ok()) return {};
  addrinfo hints{}, *res = nullptr;
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_DGRAM;
  if (getaddrinfo(server_host.c_str(), std::to_string(server_port).c_str(), &hints, &res) != 0 || !res) return {};
  sockaddr_in server = *reinterpret_cast<sockaddr_in*>(res->ai_addr);
  freeaddrinfo(res);
  // RFC 5389 Binding Request: type 0x0001, length 0, magic cookie, 12-byte transaction id
  uint8_t req[20] = {0x00, 0x01, 0x00, 0x00, 0x21, 0x12, 0xA4, 0x42};
  std::random_device random;
  for (int i = 8; i < 20; ++i) req[i] = uint8_t(random());
  SetTimeout(SockT(sock_), 500);
  for (int attempt = 0; attempt < 4; ++attempt) {
    sendto(SockT(sock_), reinterpret_cast<const char*>(req), sizeof(req), 0, reinterpret_cast<sockaddr*>(&server),
           sizeof(server));
    uint8_t buf[512];
    sockaddr_in from{};
    socklen_t len = sizeof(from);
    const int n = int(recvfrom(SockT(sock_), reinterpret_cast<char*>(buf), sizeof(buf), 0,
                               reinterpret_cast<sockaddr*>(&from), &len));
    if (n < 20 || buf[0] != 0x01 || buf[1] != 0x01 || std::memcmp(buf + 8, req + 8, 12) != 0) continue;
    for (int at = 20; at + 4 <= n;) {  // attributes: XOR-MAPPED-ADDRESS (0x0020), else MAPPED-ADDRESS (0x0001)
      const int type = buf[at] << 8 | buf[at + 1], size = buf[at + 2] << 8 | buf[at + 3];
      if (at + 4 + size > n) break;
      const uint8_t* v = buf + at + 4;
      if ((type == 0x0020 || type == 0x0001) && size >= 8 && v[1] == 0x01) {
        sockaddr_in mapped{};
        mapped.sin_family = AF_INET;
        uint16_t port = uint16_t(v[2] << 8 | v[3]);
        uint32_t ip;
        std::memcpy(&ip, v + 4, 4);
        if (type == 0x0020) {
          port ^= 0x2112;
          ip ^= htonl(0x2112A442);
        }
        mapped.sin_port = htons(port);
        mapped.sin_addr.s_addr = ip;
        return Show(mapped);
      }
      at += 4 + ((size + 3) & ~3);
    }
  }
  return {};
}

void Doorbell::Send(const std::string& address_port, const Bytes& packet) {
  sockaddr_in to{};
  if (!ok() || !Parse(address_port, &to)) return;
  sendto(SockT(sock_), reinterpret_cast<const char*>(packet.data()), int(packet.size()), 0,
         reinterpret_cast<sockaddr*>(&to), sizeof(to));
}

std::optional<std::pair<std::string, Bytes>> Doorbell::Receive(int timeout_ms) {
  if (!ok()) return std::nullopt;
  SetTimeout(SockT(sock_), timeout_ms);
  uint8_t buf[1500];
  sockaddr_in from{};
  socklen_t len = sizeof(from);
  const int n = int(recvfrom(SockT(sock_), reinterpret_cast<char*>(buf), sizeof(buf), 0,
                             reinterpret_cast<sockaddr*>(&from), &len));
  if (n <= 0) return std::nullopt;
  return std::make_pair(Show(from), Bytes(buf, buf + n));
}

PeerLink& DefaultPeerLink() {
  switch (ChosenBackend()) {
    case BackendKind::kDht:
      break;  // a hosted backend's link (a mailbox per friend key, say) is returned here
  }
  static Doorbell doorbell;
  return doorbell;
}

}  // namespace fm4_static_recomp::online
