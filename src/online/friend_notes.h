// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

// Friends with no server: a player's identity, friend codes and the encrypted presence notes that
// friends' games read from the BitTorrent DHT (BEP 44). Pure functions, no network: dht_client does that.
//
// - Identity: an ed25519 key pair from a 32-byte seed kept in the player's config folder.
// - Friend code: XXXX-XXXX-XXXX (Crockford base32) = 50 bits of BLAKE2b-256(public key) + 10 check bits.
//   The owner keeps a POINTER note under a key pair derived from the code, holding the full key; a key is
//   accepted for a code only if its hash starts with the code's bits (faking one takes ~2^50 tries).
//   A full key can also be shared as a link: fm4friend:<52 base32 characters>.
// - Notes: the payload (key=value lines) sealed once with a random content key (XChaCha20-Poly1305), that
//   key wrapped for each friend with the key only the two players can compute (X25519 of their keys).
//   Any number of friends: a main note (P2) and extra notes (18 friends each), with an index so a reader
//   fetches at most one extra. Every note fits BEP 44's 1000 bytes.
// The unit tests check these functions byte for byte against fixed vectors from an independent implementation
// (tests/online_friends_vectors.inc).

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fm4_static_recomp::online {

using Key32 = std::array<uint8_t, 32>;
using Bytes = std::vector<uint8_t>;

// Player ids made up from a key (friends and board authors): the online-XUID prefix and the key's first six
// bytes, never a real XUID. The game shows these players by the name that comes with them.
constexpr uint64_t kMadeUpIdPrefix = 0x0009000000000000ull;
inline uint64_t PlayerIdFromKey(const Key32& key) {
  uint64_t id = kMadeUpIdPrefix;
  for (int i = 0; i < 6; ++i) id |= uint64_t(key[size_t(i)]) << (8 * (5 - i));
  return id;
}
inline bool IsMadeUpPlayerId(uint64_t id) { return (id >> 48) == (kMadeUpIdPrefix >> 48); }

using Payload = std::vector<std::pair<std::string, std::string>>;  // in order

struct Identity {
  Key32 seed{};
  Key32 public_key{};
  std::array<uint8_t, 64> secret{};  // ed25519 secret key (seed + public)
};

Identity MakeIdentity(const Key32& seed);
std::array<uint8_t, 64> Sign(const Identity& me, const uint8_t* message, size_t size);
bool Verify(const Key32& public_key, const std::array<uint8_t, 64>& signature, const uint8_t* message, size_t size);

Key32 Blake2b256(const uint8_t* data, size_t size);

// Bytes from the operating system's secure random generator (keys, salts, nonces).
void SecureRandom(uint8_t* out, size_t size);

std::string FriendCode(const Key32& public_key);
// The code's 50 bits, or nothing when it is mistyped (length, character or check).
std::optional<uint64_t> ReadFriendCode(std::string_view text);
uint64_t FriendCodeBits(const Key32& public_key);
bool FriendCodeMatches(uint64_t code_bits, const Key32& public_key);
Key32 PointerSeed(uint64_t code_bits);
std::string FriendLink(const Key32& public_key);
std::optional<Key32> ReadFriendLink(std::string_view text);

std::array<uint8_t, 4> FriendTag(const Key32& public_key);
Key32 PairKey(const Identity& me, const Key32& their_public_key);

// XChaCha20-Poly1305 with a 32-byte key (ciphertext then 16-byte tag), for the envelopes.
Bytes SealWith(const Key32& key, const std::array<uint8_t, 24>& nonce, const Bytes& text);
std::optional<Bytes> OpenWith(const Key32& key, const std::array<uint8_t, 24>& nonce, const Bytes& sealed);
// A key pair made from a label and data (both sides of a pair, or every friend, can make the same one).
Identity DerivedIdentity(std::string_view label, const Bytes& data);

Bytes EncodePayload(const Payload& payload);  // empty if a field holds a newline or a key holds '='
Payload DecodePayload(const Bytes& data);

inline constexpr size_t kNoteLimit = 1000;
// Main note first, then the extra notes (stored under the salts fm4-presence, fm4-presence-1, ...).
std::vector<Bytes> BuildNotes(const Identity& me, const std::vector<Key32>& friends, const Payload& payload,
                              const Key32& content_key, const std::array<uint8_t, 24>& nonce);
// The payload if I am one of the author's friends; fetch_extra(i) gives extra note i (1-based) or nothing.
std::optional<Payload> ReadNotes(const Identity& me, const Key32& author, const Bytes& main,
                                 const std::function<std::optional<Bytes>(int)>& fetch_extra);

// The doorbell's packets: 'F' 'D', type, sender's tag (4), nonce (24), then the text sealed with the pair key.
// OpenRing finds the sender among my friends by the tag and opens it; anything else (a stranger, a forged or
// damaged packet, over 512 bytes) is nothing.
struct Ring {
  Key32 from{};
  uint8_t type = 0;
  std::string text;
};
Bytes RingPacket(const Identity& me, const Key32& to, uint8_t type, const std::string& text);
std::optional<Ring> OpenRing(const Identity& me, const std::vector<Key32>& friends, const Bytes& packet);

}  // namespace fm4_static_recomp::online
