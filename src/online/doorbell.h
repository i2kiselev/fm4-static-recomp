// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

// The doorbell: a small UDP socket per game for instant messages between friends (an invite arrives in well under
// a second instead of on the next reading of a note). Its addresses (public, from a STUN check, and LAN) travel in
// the encrypted presence note, so only friends learn them; friends' games send each other a sealed keepalive now and
// then, which keeps a way open through both routers. Packets are sealed by the caller (presence_service).

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include "online/backend.h"
#include "online/friend_notes.h"

namespace fm4_static_recomp::online {

// The default PeerLink (and a plain UDP socket for meeting points).
class Doorbell final : public PeerLink {
 public:
  Doorbell();
  ~Doorbell();
  Doorbell(const Doorbell&) = delete;
  Doorbell& operator=(const Doorbell&) = delete;

  bool ok() const override;
  uint16_t port() const override;
  // This socket's public address as a STUN server sees it ("1.2.3.4:5678"), or empty (blocked, no internet).
  std::string Stun(const std::string& server_host, uint16_t server_port) override;
  void Send(const std::string& address_port, const Bytes& packet) override;
  // A packet and where it came from, or nothing after timeout_ms.
  std::optional<std::pair<std::string, Bytes>> Receive(int timeout_ms) override;

 private:
  uintptr_t sock_;
  uint16_t port_ = 0;
};

}  // namespace fm4_static_recomp::online
