// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

// The public community board on the BitTorrent DHT: no server. A category (lap/<event>, file/<kind>, ...) has
// SlotsFor(category) slots; slot n is a BEP 44 mutable item under a key pair made from a public seed
// (blake2b("fm4-board-v2|<category>|<n>")), so any game can write it. Trust is inside each entry: it is signed by
// its author's own key over (author, category, time, data); readers keep only entries that verify, are for the
// category, not from the future, at most 7 days old, the newest per author. Writers read a slot, keep the others'
// valid entries, put theirs in and write it back.

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "online/backend.h"
#include "online/bencode.h"
#include "online/friend_notes.h"

namespace fm4_static_recomp::online::board {

// Slots per category: room for about 4 entries each. lap/<event>: 16 (the latest ~64 drivers of an event); files: 64
// (one entry per seller: their index is content); auctions: 64 (likewise); buys/<seller>: 8 (one entry per buyer of that seller's files).
int SlotsFor(const std::string& category);
inline constexpr int64_t kMaxAge = 7 * 86400;

struct Entry {
  Key32 author{};
  std::string category;
  int64_t time = 0;
  std::string data;
};

// The slot key pair (anyone can make it) and one signed entry, as bencoded bytes.
Identity SlotIdentity(const std::string& category, int n);
BValue MakeEntry(const Identity& me, const std::string& category, int64_t time, const std::string& data);
// A bencoded slot value's valid entries for category (signature, category, time).
std::vector<Entry> ValidEntries(const std::string& slot_value, const std::string& category, int64_t now);

// Network (blocking: run off the game's threads). Post returns the slot used, or -1.
int Post(RecordStore& store, const Identity& me, const std::string& category, const std::string& data);
std::vector<Entry> Read(RecordStore& store, const std::string& category);
// The same with several clients (each its own socket): the slots are split between them and read at once.
std::vector<Entry> Read(const std::vector<RecordStore*>& clients, const std::string& category);

// Content of any size as immutable DHT items: chunks of up to kChunk bytes ('D' + bytes), and index chunks
// ('I' + 20-byte hashes of the level below) until one root is left. The reference is "<root hex>:<size>"; Get checks
// every chunk's hash (the DHT client does) and the total size, and refuses more than max_size. Re-put to keep alive.
inline constexpr size_t kChunk = 990;
std::string PutContent(RecordStore& store, const std::string& bytes);  // the reference, or empty if a chunk wasn't stored
// The same with several clients: each level's chunks are put by all of them at once.
std::string PutContent(const std::vector<RecordStore*>& clients, const std::string& bytes);
std::optional<std::string> GetContent(RecordStore& store, const std::string& reference, size_t max_size);
// The same with several clients: each level's chunks fetched by all of them at once.
std::optional<std::string> GetContent(const std::vector<RecordStore*>& clients, const std::string& reference,
                                      size_t max_size);

// Players hidden from my game (VIEW GAMER CARD > HIDE): by their key's player id; kept in hidden-players.txt.
// Their entries are skipped (laps, ghosts, files, auctions) until shown again.
void Hide(uint64_t player_id, const std::string& name);
size_t HiddenCount();
void ShowAllHidden();
bool IsHidden(uint64_t player_id);

// The board service (a thread started by the presence service): posts my best laps (re-posted every 30 min) and
// reads the categories the game shows (laps of the events it asked about) into the stand-in. Off when
// fm4_online_public_board is false.
void Run(const std::filesystem::path& dir, const Identity& me);

}  // namespace fm4_static_recomp::online::board
