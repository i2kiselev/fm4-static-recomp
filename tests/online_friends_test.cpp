// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <cctype>
#include <string>
#include <vector>

#include "online/friend_notes.h"

namespace {

#include "online_friends_vectors.inc"

namespace online = fm4_static_recomp::online;
using online::Bytes;
using online::Key32;

Bytes Hex(const char* text) {
  Bytes out;
  for (const char* p = text; p[0] && p[1]; p += 2) out.push_back(uint8_t(std::stoi(std::string(p, 2), nullptr, 16)));
  return out;
}

Key32 Key(const char* text) {
  const Bytes b = Hex(text);
  Key32 k{};
  std::copy(b.begin(), b.end(), k.begin());
  return k;
}

Key32 Seed(int n) {  // the prototype's seed(n)
  Key32 s{};
  for (int i = 0; i < 32; ++i) s[size_t(i)] = uint8_t((n * 7 + i) % 256);
  return s;
}

const online::Payload kTestPayload = {
    {"v", "1"}, {"st", "hosting"}, {"name", "player1"}, {"a4", "203.0.113.7:47624"}, {"rk", "0000F4D4"}};

std::array<uint8_t, 24> NonceOf() {
  const Bytes b = Hex(kNonce);
  std::array<uint8_t, 24> n{};
  std::copy(b.begin(), b.end(), n.begin());
  return n;
}

}  // namespace

TEST_CASE("Friends: identity, friend code and link match the prototype", "[online_friends]") {
  const auto me = online::MakeIdentity(Key(kAuthorSeed));
  CHECK(me.public_key == Key(kAuthorPublic));
  CHECK(online::FriendCode(me.public_key) == kAuthorCode);
  const auto bits = online::ReadFriendCode(kAuthorCode);
  REQUIRE(bits);
  CHECK(online::FriendCodeMatches(*bits, me.public_key));
  std::string typed = kAuthorCode;  // lower case, spaces, look-alike letters
  for (char& c : typed) c = c == '-' ? ' ' : char(std::tolower(static_cast<unsigned char>(c)));
  CHECK(online::ReadFriendCode(typed) == bits);
  std::string wrong = kAuthorCode;
  wrong[0] = wrong[0] == 'A' ? 'B' : 'A';
  CHECK_FALSE(online::ReadFriendCode(wrong));
  CHECK_FALSE(online::ReadFriendCode("ABCD-EFGH"));
  CHECK(online::PointerSeed(*bits) == Key(kAuthorPointerSeed));
  CHECK(online::FriendLink(me.public_key) == kAuthorLink);
  CHECK(online::ReadFriendLink(kAuthorLink) == me.public_key);
  CHECK_FALSE(online::ReadFriendLink("fm4friend:0123"));
}

TEST_CASE("Friends: tags, pair keys and signatures", "[online_friends]") {
  const auto me = online::MakeIdentity(Key(kAuthorSeed));
  const auto friend_ = online::MakeIdentity(Key(kFriendSeed));
  const auto tag = online::FriendTag(me.public_key);
  CHECK(Bytes(tag.begin(), tag.end()) == Hex(kAuthorTag));
  CHECK(online::PairKey(me, friend_.public_key) == Key(kPairKey));
  CHECK(online::PairKey(friend_, me.public_key) == Key(kPairKey));  // both sides compute the same key
  const Bytes message = {'h', 'i'};
  const auto sig = online::Sign(me, message.data(), message.size());
  CHECK(online::Verify(me.public_key, sig, message.data(), message.size()));
  CHECK_FALSE(online::Verify(friend_.public_key, sig, message.data(), message.size()));
}

TEST_CASE("Friends: notes are byte for byte the prototype's, and friends read them", "[online_friends]") {
  const auto me = online::MakeIdentity(Key(kAuthorSeed));
  const Bytes encoded = online::EncodePayload(kTestPayload);
  CHECK(std::string(encoded.begin(), encoded.end()) == kPayload);
  CHECK(online::DecodePayload(encoded) == kTestPayload);
  for (const int n : {kFriends3, kFriends40}) {
    std::vector<online::Identity> friends;
    std::vector<Key32> keys;
    for (int i = 0; i < n; ++i) {
      friends.push_back(online::MakeIdentity(Seed(10 + i)));
      keys.push_back(friends.back().public_key);
    }
    const auto notes = online::BuildNotes(me, keys, kTestPayload, Key(kContentKey), NonceOf());
    const auto* expected = n == kFriends3 ? kNotes3 : kNotes40;
    const size_t expected_count = n == kFriends3 ? std::size(kNotes3) : std::size(kNotes40);
    REQUIRE(notes.size() == expected_count);
    for (size_t i = 0; i < notes.size(); ++i) {
      CHECK(notes[i] == Hex(expected[i]));
      CHECK(notes[i].size() <= online::kNoteLimit);
    }
    int fetches = 0;
    const auto fetch = [&](int i) -> std::optional<Bytes> {
      ++fetches;
      if (i < 1 || size_t(i) >= notes.size()) return std::nullopt;
      return notes[size_t(i)];
    };
    for (const auto& f : friends) {
      fetches = 0;
      CHECK(online::ReadNotes(f, me.public_key, notes[0], fetch) == kTestPayload);
      CHECK(fetches <= 1);
    }
    const auto stranger = online::MakeIdentity(Seed(250));
    CHECK_FALSE(online::ReadNotes(stranger, me.public_key, notes[0], fetch));
    Bytes changed = notes[0];
    changed.back() ^= 1;
    CHECK_FALSE(online::ReadNotes(friends[0], me.public_key, changed, fetch));
    CHECK_FALSE(online::ReadNotes(friends[0], stranger.public_key, notes[0], fetch));  // wrong author
  }
}

#include "online/dht_client.h"

TEST_CASE("DHT: bencode, SHA-1 and the BEP 44 test vector", "[online_friends]") {
  CHECK(online::BEncode(online::BValue::Dict({{"b", online::BValue::Int(-3)}, {"a", online::BValue::Str("xy")}})) ==
        "d1:a2:xy1:bi-3ee");
  const auto d = online::BDecode("d1:ad1:xli1ei2eee1:b3:abce");
  REQUIRE(d);
  CHECK(d->Get("b")->s == "abc");
  CHECK(d->Get("a")->Get("x")->list.size() == 2);
  CHECK_FALSE(online::BDecode("d1:a"));
  CHECK_FALSE(online::BDecode("i12"));
  const std::string abc = "abc";
  const auto h = online::Sha1(reinterpret_cast<const uint8_t*>(abc.data()), abc.size());
  CHECK(Bytes(h.begin(), h.end()) == Hex("a9993e364706816aba3e25717850c26c9cd0d89d"));
  // BEP 44 "test vector 2" (mutable, with salt): signed part, signature and target from the spec
  const Key32 pub = Key("77ff84905a91936367c01360803104f92432fcd904a43511876df5cdf3e7e548");
  const std::string part = online::MutableSignedPart("foobar", 1, "Hello World!");
  CHECK(part == "4:salt6:foobar3:seqi1e1:v12:Hello World!");
  const Bytes sig_bytes = Hex("6834284b6b24c3204eb2fea824d82f88883a3d95e8b4a21b8c0ded553d17d17ddf9a8a7104b1258f30bed3787e6cb896fca78c58f8e03b5f18f14951a87d9a08");
  std::array<uint8_t, 64> sig{};
  std::copy(sig_bytes.begin(), sig_bytes.end(), sig.begin());
  CHECK(online::Verify(pub, sig, reinterpret_cast<const uint8_t*>(part.data()), part.size()));
  const auto target = online::MutableTarget(pub, "foobar");
  CHECK(Bytes(target.begin(), target.end()) == Hex("411eba73b6f087ca51a3795d9c8c938d365e32c1"));
}

// Live, on the real DHT (not in the normal run): fm4_unit_tests "[.online_live]"
TEST_CASE("DHT live: post a note and read it back", "[.online_live]") {
  const auto me = online::MakeIdentity(Seed(77));
  const auto table = std::filesystem::temp_directory_path() / "fm4-dht-test" / "dhtnodes.txt";
  const std::string value = "fm4 C++ DHT test " + std::to_string(std::time(nullptr));
  {
    online::DhtClient dht(table);
    REQUIRE(dht.ok());
    CHECK(dht.Put(me, "fm4-test", value) >= 4);
  }
  online::DhtClient reader(table);
  const auto got = reader.Get(me.public_key, "fm4-test");
  REQUIRE(got);
  CHECK(got->value == value);
}

#include "online/key_store.h"

TEST_CASE("Keys: kept protected; a bare key file is upgraded and keeps its secret", "[online_friends]") {
  const auto dir = std::filesystem::temp_directory_path() / "fm4_key_store_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const auto file = dir / "identity.key";
  const Key32 bare = Seed(42);
  {
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bare.data()), 32);
  }
  const auto first = online::LoadOrMakeSecret(file);
  REQUIRE(first);
  CHECK(*first == bare);  // the same secret: the friend code doesn't change
  std::ifstream in(file, std::ios::binary);
  const std::string stored((std::istreambuf_iterator<char>(in)), {});
  in.close();
#ifdef _WIN32
  CHECK(stored.substr(0, 4) == "FM4K");  // protected now
  CHECK(stored.find(std::string(bare.begin(), bare.end())) == std::string::npos);
#endif
  CHECK(online::LoadOrMakeSecret(file) == first);  // and read back
  const auto made = online::LoadOrMakeSecret(dir / "new.key");
  REQUIRE(made);
  CHECK(online::LoadOrMakeSecret(dir / "new.key") == made);
  {
    std::ofstream out(dir / "bad.key", std::ios::binary);
    out << "FM4Kgarbage";
  }
  CHECK_FALSE(online::LoadOrMakeSecret(dir / "bad.key"));  // never replaced silently
}

TEST_CASE("Keys: a password backup restores the same friend code on another PC", "[online_friends]") {
  const auto dir = std::filesystem::temp_directory_path() / "fm4_key_backup_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir / "old");
  std::filesystem::create_directories(dir / "new");
  const auto id = online::LoadOrMakeSecret(dir / "old" / "identity.key");
  REQUIRE(id);
  REQUIRE(online::WriteKeyBackup(dir / "old", "correct horse", dir / "backup.fm4key"));
  CHECK_FALSE(online::WriteKeyBackup(dir / "old", "short", dir / "x.fm4key"));      // too short
  CHECK_FALSE(online::RestoreKeyBackup(dir / "new", "wrong password", dir / "backup.fm4key"));
  REQUIRE(online::RestoreKeyBackup(dir / "new", "correct horse", dir / "backup.fm4key"));
  CHECK(online::LoadOrMakeSecret(dir / "new" / "identity.key") == id);  // the same friend code
  CHECK(online::LoadOrMakeSecret(dir / "new" / "circle.key") == online::LoadOrMakeSecret(dir / "old" / "circle.key"));
}

TEST_CASE("Doorbell: a ring opens only for the friend it was sealed for", "[online_friends]") {
  const auto a = online::MakeIdentity(online::Key32{11});
  const auto b = online::MakeIdentity(online::Key32{22});
  const auto stranger = online::MakeIdentity(online::Key32{33});
  const auto p = online::RingPacket(a, b.public_key, 2, "1700000000 R2M022");
  const auto got = online::OpenRing(b, {stranger.public_key, a.public_key}, p);
  REQUIRE(got);
  CHECK(got->from == a.public_key);
  CHECK(got->type == 2);
  CHECK(got->text == "1700000000 R2M022");
  CHECK_FALSE(online::OpenRing(b, {stranger.public_key}, p));                       // not a friend
  CHECK_FALSE(online::OpenRing(stranger, {a.public_key}, p));                       // not for me
  const auto forged = online::RingPacket(stranger, b.public_key, 2, "1700000000 X");  // a stranger posing as a
  auto posing = forged;                                                             // friend by copying their tag
  const auto tag = online::FriendTag(a.public_key);
  std::copy(tag.begin(), tag.end(), posing.begin() + 3);
  CHECK_FALSE(online::OpenRing(b, {a.public_key}, posing));
}

TEST_CASE("Doorbell: a ring's type can't be changed on the way", "[online_friends]") {
  const auto a = online::MakeIdentity(online::Key32{11});
  const auto b = online::MakeIdentity(online::Key32{22});
  auto p = online::RingPacket(a, b.public_key, 1, "");
  REQUIRE(online::OpenRing(b, {a.public_key}, p));
  p[2] = 2;  // a keepalive turned into an invite
  CHECK_FALSE(online::OpenRing(b, {a.public_key}, p));
}
