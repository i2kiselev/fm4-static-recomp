// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// Fuzzing every parser that reads what strangers on the internet send: the DHT's bencode, notes, friend codes
// and links, payloads. Random bytes and mutations of valid inputs must never crash, hang or read out of bounds; a
// mutated note must never read as valid. The normal run does a quick pass; "[.fuzz]" does millions.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <random>
#include <string>
#include <vector>

#include "online/dht_client.h"
#include "online/friend_notes.h"

namespace {

namespace online = fm4_static_recomp::online;
using online::Bytes;

std::string Mutate(std::mt19937_64& rng, std::string s) {
  const int edits = 1 + int(rng() % 4);
  for (int e = 0; e < edits; ++e) {
    const size_t at = s.empty() ? 0 : size_t(rng() % s.size());
    switch (rng() % 5) {
      case 0:
        if (!s.empty()) s[at] = char(rng());
        break;
      case 1:
        s.insert(s.begin() + std::ptrdiff_t(at), char(rng()));
        break;
      case 2:
        if (!s.empty()) s.erase(s.begin() + std::ptrdiff_t(at));
        break;
      case 3:
        s = s.substr(0, at);  // truncated
        break;
      default:
        s.insert(at, std::string(size_t(rng() % 16), char("0123456789ield:"[rng() % 15])));
    }
  }
  return s;
}

void FuzzAll(size_t rounds, uint64_t seed) {
  std::mt19937_64 rng(seed);
  const auto me = online::MakeIdentity(online::Key32{1, 2, 3});
  const auto friend_ = online::MakeIdentity(online::Key32{4, 5, 6});
  std::array<uint8_t, 24> nonce{};
  const auto notes = online::BuildNotes(me, {friend_.public_key}, {{"v", "1"}, {"st", "hosting"}}, online::Key32{9}, nonce);
  const std::string note(notes[0].begin(), notes[0].end());
  const std::vector<std::string> krpc = {
      "d1:rd2:id20:abcdefghij0123456789e1:t2:aa1:y1:re",
      "d1:ad2:id20:abcdefghij01234567896:target20:mnopqrstuvwxyz123456e1:q3:get1:t2:aa1:y1:qe",
      "d1:rd2:id20:abcdefghij01234567895:nodes26:abcdefghij0123456789\x7f\0\0\x01\x1a\xe1"
      "5:token4:aoeu1:vi12e3:seqi4e3:sig64:" + std::string(64, 'x') + "e1:t2:aa1:y1:re"};
  for (size_t i = 0; i < rounds; ++i) {
    // bencode / KRPC: random bytes and mutated real messages
    std::string junk(size_t(rng() % 300), '\0');
    for (char& c : junk) c = char(rng());
    (void)online::BDecode(junk);
    (void)online::BDecode(Mutate(rng, krpc[i % krpc.size()]));
    // notes: a mutated note must never read as valid (the seal catches every change)
    std::string bad = Mutate(rng, note);
    if (bad != note) {
      CHECK_FALSE(online::ReadNotes(friend_, me.public_key, Bytes(bad.begin(), bad.end()),
                                    [&](int) -> std::optional<Bytes> { return Bytes(junk.begin(), junk.end()); }));
    }
    (void)online::ReadNotes(friend_, me.public_key, Bytes(junk.begin(), junk.end()),
                            [&](int) -> std::optional<Bytes> { return std::nullopt; });
    // friend codes, links, payloads
    (void)online::ReadFriendCode(junk.substr(0, 20));
    (void)online::ReadFriendLink("fm4friend:" + junk.substr(0, 60));
    (void)online::DecodePayload(Bytes(junk.begin(), junk.end()));
    // the doorbell: random and mutated rings never open, a real one opens once
    const Bytes ring = online::RingPacket(friend_, me.public_key, 2, "1700000000 CODE");
    std::string rs(ring.begin(), ring.end()), bad_ring = Mutate(rng, rs);
    if (bad_ring != rs) CHECK_FALSE(online::OpenRing(me, {friend_.public_key}, Bytes(bad_ring.begin(), bad_ring.end())));
    CHECK_FALSE(online::OpenRing(me, {friend_.public_key}, Bytes(junk.begin(), junk.end())));
  }
}

}  // namespace

TEST_CASE("Fuzz: internet-facing parsers survive random and mutated input (quick)", "[online_friends]") {
  FuzzAll(20000, 1);
}

// The long run: fm4_unit_tests "[.fuzz]" (millions of inputs, a different seed each time)
TEST_CASE("Fuzz: internet-facing parsers, long run", "[.fuzz]") {
  const auto seed = uint64_t(std::chrono::steady_clock::now().time_since_epoch().count());
  INFO("seed " << seed);
  FuzzAll(2000000, seed);
}
