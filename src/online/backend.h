// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

// What online play needs from the outside world, as two interfaces. The defaults use no server: the public
// BitTorrent DHT (dht_client) and direct UDP between friends (doorbell). A hosted service can replace either by
// implementing the same class and returning it from MakeRecordStore / DefaultPeerLink; nothing above them changes
// (presence_service, board, and the Turn 10 stand-in behind them). See src/online/README.md.

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "online/friend_notes.h"  // Key32, Identity, Bytes

namespace fm4_static_recomp::online {

// A signed record: the newest value an author stored under a name (salt), and its sequence number.
struct Record {
  int64_t seq = 0;
  std::string value;
};

// A content chunk's id: SHA-1 of its stored form, so whoever fetches it can check what they got.
using ChunkId = std::array<uint8_t, 20>;

// Where notes, envelopes and the public board live: records signed by their author (so a store can't forge them,
// only withhold them), and content chunks addressed by their hash. Every method may block for seconds; a store is
// used from one thread at a time (open one per thread that needs it).
class RecordStore {
 public:
  virtual ~RecordStore() = default;
  virtual bool ok() const = 0;
  // The newest validly signed record by author under salt, or nothing. quick: a cheaper read, for a record read
  // again within minutes (a board slot).
  virtual std::optional<Record> Get(const Key32& author, const std::string& salt, bool quick = false) = 0;
  // Stores value (at most 1000 bytes) under my key + salt with the next sequence number; how many copies were
  // stored (0: failed).
  virtual int Put(const Identity& me, const std::string& salt, const std::string& value) = 0;
  // The same, always as version 1: for a record that never changes (the friend-code pointer), so re-posting it
  // says nothing about when its owner is online (a rising version would).
  virtual int PutFixed(const Identity& me, const std::string& salt, const std::string& value) {
    return Put(me, salt, value);
  }
  // Content chunks (the board's files, ghosts and thumbnails, split by board.cpp).
  virtual std::optional<std::string> GetChunk(const ChunkId& id) = 0;
  virtual ChunkId PutChunk(const std::string& value, int* stored = nullptr) = 0;
  // Keeps whatever lets the next start be quick (the DHT: its warm node table).
  virtual void Save() {}
};

// Packets straight to friends' games (invites, messages, ghosts, files, punch requests), by the addresses their
// notes give. Every packet is already sealed for its one recipient (friend_notes RingPacket), so a link only carries
// bytes; one that relays them through a server sees nothing but sizes.
class PeerLink {
 public:
  virtual ~PeerLink() = default;
  virtual bool ok() const = 0;
  virtual uint16_t port() const = 0;  // where friends reach me (0: not reachable directly)
  virtual void Send(const std::string& address_port, const Bytes& packet) = 0;
  // The next packet and where it came from, or nothing after timeout_ms.
  virtual std::optional<std::pair<std::string, Bytes>> Receive(int timeout_ms) = 0;
  // My address as the internet sees it, asked of a STUN server ("" if the link has no such idea).
  virtual std::string Stun(const std::string& /*server_host*/, uint16_t /*server_port*/) { return {}; }
};

// Which backend online play uses: the setting fm4_online_backend (a launch option, or a line in online.toml).
// Today there is one, "dht": records on the public BitTorrent DHT (dht_client) and packets straight to friends over
// UDP (doorbell). A hosted service is added as a new kind here, a name in ParseBackend, and a case in
// MakeRecordStore and DefaultPeerLink (see src/online/README.md, "Swapping the DHT for a server").
enum class BackendKind { kDht };

// A backend's setting name (spaces and case ignored; empty is the default), or nothing for a name this build
// doesn't have.
inline std::optional<BackendKind> ParseBackend(std::string_view name) {
  std::string clean;
  for (const char c : name) {
    if (c != ' ' && c != '\t') clean += char(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
  }
  if (clean.empty() || clean == "dht") return BackendKind::kDht;
  return std::nullopt;
}

// What a backend is, for the log and the docs.
inline const char* BackendDescription(BackendKind kind) {
  switch (kind) {
    case BackendKind::kDht:
      return "dht (records: the public BitTorrent DHT; packets: straight to friends over UDP)";
  }
  return "?";
}

// The backend the setting names (online_play.cpp); a name this build doesn't have is logged once and the DHT used.
BackendKind ChosenBackend();

// The chosen backend's store and link. state_file: where the store may keep its state between runs (the DHT's node
// table).
std::unique_ptr<RecordStore> MakeRecordStore(const std::filesystem::path& state_file);
PeerLink& DefaultPeerLink();  // one for the whole game (its port goes in my note)

}  // namespace fm4_static_recomp::online
