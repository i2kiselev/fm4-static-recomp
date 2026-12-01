// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

// A small BitTorrent DHT client (BEP 5 KRPC over UDP, BEP 44 mutable and immutable items) for the friends notes:
// no server of ours. The public entry points answer find_node only; ordinary nodes answer get/put.
// A warm table of nodes that answered before (and which nodes held each key) is kept in a file, so a
// repeat lookup takes well under a second. Blocking calls: run them off the game's threads.

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "online/backend.h"
#include "online/bencode.h"
#include "online/friend_notes.h"

namespace fm4_static_recomp::online {

std::array<uint8_t, 20> Sha1(const uint8_t* data, size_t size);

// BEP 44: the bytes a mutable item's signature covers, and where it is stored.
std::string MutableSignedPart(const std::string& salt, int64_t seq, const std::string& value);
std::array<uint8_t, 20> MutableTarget(const Key32& public_key, const std::string& salt);

// The default RecordStore: the public BitTorrent DHT (BEP 44 items), no server.
class DhtClient final : public RecordStore {
 public:
  // table_file keeps the warm node table between runs (may be empty: no file).
  explicit DhtClient(std::filesystem::path table_file);
  ~DhtClient();
  DhtClient(const DhtClient&) = delete;
  DhtClient& operator=(const DhtClient&) = delete;

  bool ok() const override;  // the UDP socket is up
  // The newest validly signed item under public_key + salt, or nothing. quick: the nodes that held the key last time
  // answer it when half of them reply, value or not (a board slot, read again in minutes); else a full lookup.
  std::optional<Record> Get(const Key32& public_key, const std::string& salt, bool quick = false) override;
  // Store value (at most 1000 bytes) under my key + salt with the next sequence number; how many of the
  // closest nodes took it.
  int Put(const Identity& me, const std::string& salt, const std::string& value) override;
  int PutFixed(const Identity& me, const std::string& salt, const std::string& value) override;
  // BEP 44 immutable items (the public board's content chunks): stored under SHA-1 of the bencoded value, so
  // anyone can check what they got. Put returns the target (and how many nodes took it via stored).
  std::optional<std::string> GetChunk(const ChunkId& target) override;
  ChunkId PutChunk(const std::string& value, int* stored = nullptr) override;
  void Save() override;  // the warm table, to table_file

 private:
  int PutVersion(const Identity& me, const std::string& salt, const std::string& value, int64_t fixed);
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace fm4_static_recomp::online
