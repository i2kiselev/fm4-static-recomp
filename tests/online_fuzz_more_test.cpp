// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// More fuzzing (S3), next to online_fuzz_test.cpp: every other parser that takes what another game, the public board,
// a meeting point or a file sends. Random bytes and mutated valid samples (bit flips, truncation, extension, length
// fields set huge, repeated separators, embedded NULs, newlines and tabs) must never crash, and the invariants hold:
// a refused input changes nothing, names come out printable, sizes stay bounded, a tampered signed or sealed record
// never reads as valid. Fixed seeds, bounded rounds: the whole file runs in a few seconds.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "online/backend.h"
#include "online/board.h"
#include "online/dht_client.h"
#include "online/friend_notes.h"
#include "online/key_store.h"
#include "online/meeting_points.h"
#include "online/presence_service.h"
#include "online/thumbnail.h"
#include "online/turn10_internal.h"
#include "online/turn10_standin.h"
#include "online_play.h"

namespace {

namespace fs = std::filesystem;
namespace online = fm4_static_recomp::online;
namespace t10 = fm4_static_recomp::online::turn10;
namespace brd = fm4_static_recomp::online::board;
using online::Bytes;
using online::Key32;
using Rng = std::mt19937_64;

// A check that costs nothing while it passes (fuzz loops run it thousands of times).
#define FCHECK(...)          \
  do {                       \
    if (!(__VA_ARGS__)) {    \
      CHECK((__VA_ARGS__));  \
    }                        \
  } while (0)

constexpr uint64_t kMe = 0x0009000000001234ull;

uint64_t Pick(Rng& rng, uint64_t n) { return n ? rng() % n : 0; }

std::string RandomBytes(Rng& rng, size_t max) {
  std::string s(size_t(Pick(rng, max + 1)), '\0');
  for (char& c : s) c = char(rng());
  return s;
}

std::string RandomText(Rng& rng, std::string_view alphabet, size_t max) {
  std::string s(size_t(Pick(rng, max + 1)), ' ');
  for (char& c : s) c = alphabet[size_t(Pick(rng, alphabet.size()))];
  return s;
}

bool IsPrintable(const std::string& s) {
  return std::all_of(s.begin(), s.end(), [](char c) { return c >= 0x20 && c < 0x7F; });
}

void PutBE32(std::string& s, uint32_t v) {
  s += char(uint8_t(v >> 24)), s += char(uint8_t(v >> 16)), s += char(uint8_t(v >> 8)), s += char(uint8_t(v));
}

uint32_t BE32(const std::string& s, size_t at) {
  return uint32_t(uint8_t(s[at])) << 24 | uint32_t(uint8_t(s[at + 1])) << 16 | uint32_t(uint8_t(s[at + 2])) << 8 |
         uint32_t(uint8_t(s[at + 3]));
}

// Mutations of a valid sample: what a damaged or hostile sender makes of it.
std::string Mutate(Rng& rng, std::string s) {
  static const char kSpecial[] = {'\0', '\n', '\r', '\t', ' ', ':', ';', '|', '-', '=', ',',
                                  '{',  '}',  'e',  'i',  'l', 'd', '0', '9', '\x7f', '\xff'};
  const int edits = 1 + int(rng() % 4);
  for (int e = 0; e < edits; ++e) {
    const size_t at = size_t(Pick(rng, s.size() + 1));  // 0..size
    switch (rng() % 10) {
      case 0:  // a bit flipped
        if (!s.empty()) s[at % s.size()] = char(s[at % s.size()] ^ char(1u << (rng() % 8)));
        break;
      case 1:  // a byte replaced
        if (!s.empty()) s[at % s.size()] = char(rng());
        break;
      case 2:  // a separator, NUL, newline or tab put in
        s.insert(at, 1, kSpecial[rng() % sizeof(kSpecial)]);
        break;
      case 3:  // bytes taken out
        if (!s.empty()) s.erase(at % s.size(), size_t(1 + Pick(rng, 8)));
        break;
      case 4:  // truncated
        s.resize(at);
        break;
      case 5:  // extended
        s += RandomBytes(rng, 64);
        break;
      case 6:  // a run of one separator
        s.insert(at, size_t(1 + Pick(rng, 24)), kSpecial[rng() % sizeof(kSpecial)]);
        break;
      case 7:  // a 4-byte big-endian length field set huge
        if (s.size() >= 4) {
          const uint32_t huge[] = {0xFFFFFFFFu, 0x7FFFFFFFu, 0x80000000u, 0x00FFFFFFu, uint32_t(s.size()),
                                   uint32_t(s.size() + 1), 0u};
          const size_t p = size_t(Pick(rng, s.size() - 3));
          std::string be;
          PutBE32(be, huge[rng() % std::size(huge)]);
          s.replace(p, 4, be);
        }
        break;
      case 8:  // a slice repeated
        if (!s.empty()) {
          const std::string slice = s.substr(at % s.size(), size_t(1 + Pick(rng, 32)));
          s.insert(size_t(Pick(rng, s.size() + 1)), slice);
        }
        break;
      default:  // a number put in (text fields)
        s.insert(at, std::to_string(rng() % 3 == 0 ? rng() : rng() % 100));
    }
  }
  return s;
}

Bytes MutateBytes(Rng& rng, const Bytes& b) {
  const std::string s = Mutate(rng, std::string(b.begin(), b.end()));
  return Bytes(s.begin(), s.end());
}

std::string ReadBytes(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void WriteBytes(const fs::path& p, const std::string& s) {
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(s.data(), std::streamsize(s.size()));
}

// A fresh folder under the system temp folder, removed afterwards.
struct TempDir {
  fs::path path;
  explicit TempDir(const std::string& name) : path(fs::temp_directory_path() / ("fm4_fuzz_more_" + name)) {
    std::error_code ec;
    fs::remove_all(path, ec);
    fs::create_directories(path, ec);
  }
  ~TempDir() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

// The Turn 10 stand-in's state pointed at a temp folder (and everything it holds in memory forgotten); put back to
// nothing afterwards.
void ResetTurn10(const fs::path& root) {
  const auto under = [&](const char* name) { return root.empty() ? fs::path() : root / name; };
  {
    std::lock_guard<std::mutex> lock(t10::g_scores_lock);
    t10::g_scores.clear();
    t10::g_scores_loaded = false;
    t10::g_friend_now.clear();
    t10::g_scores_dir = under("turn10-scores");
  }
  {
    std::lock_guard<std::mutex> lock(t10::g_files_lock);
    t10::g_files.clear();
    t10::g_friend_files.clear();
    t10::g_purchases.clear();
    t10::g_friend_lists.clear();
    t10::g_files_loaded = false;
    t10::g_files_dir = under("turn10-files");
  }
  {
    std::lock_guard<std::mutex> lock(t10::g_auctions_lock);
    t10::g_auctions.clear();
    t10::g_auctions_loaded = false;
  }
  {
    std::lock_guard<std::mutex> lock(t10::g_club_lock);
    t10::g_club_dir = under("turn10-club");
  }
  {
    std::lock_guard<std::mutex> lock(t10::g_inbox_lock);
    t10::g_inbox.clear();
    t10::g_outbox.clear();
    t10::g_inbox_loaded = false;
    t10::g_inbox_file = under("turn10-inbox.txt");
  }
  {
    std::lock_guard<std::mutex> lock(t10::g_player_lock);
    t10::g_player = root.empty() ? t10::Player{} : t10::Player{kMe, "Me"};
  }
  {
    std::lock_guard<std::mutex> lock(t10::g_friends_lock);
    t10::g_friend_ids.clear();
  }
  online::Turn10SetMyFriendId(0);
}

struct Turn10Sandbox {
  TempDir dir;
  explicit Turn10Sandbox(const std::string& name) : dir("t10_" + name) { ResetTurn10(dir.path); }
  ~Turn10Sandbox() { ResetTurn10({}); }
};

// --- valid samples ---------------------------------------------------------------------------------------------

// Raw deflate: one final stored block (at most 65535 bytes).
std::string StoredDeflate(const std::string& data) {
  const uint16_t len = uint16_t(data.size()), nlen = uint16_t(~len);
  std::string out(1, '\x01');
  out += char(uint8_t(len)), out += char(uint8_t(len >> 8)), out += char(uint8_t(nlen)), out += char(uint8_t(nlen >> 8));
  return out + data;
}

uint32_t Crc32(const std::string& s) {
  uint32_t c = 0xFFFFFFFFu;
  for (const unsigned char b : s) {
    c ^= b;
    for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}

std::string PngChunk(const std::string& type, const std::string& data) {
  std::string out;
  PutBE32(out, uint32_t(data.size()));
  out += type + data;
  PutBE32(out, Crc32(type + data));
  return out;
}

// A w x h RGBA PNG with its pixels stored (not compressed): a thumbnail the shrinker makes smaller.
std::string SamplePng(int w, int h) {
  std::string raw;
  for (int y = 0; y < h; ++y) {
    raw += '\0';  // filter: none
    for (int x = 0; x < w; ++x)
      raw += char(uint8_t(x * 4)), raw += char(uint8_t(y * 8)), raw += char(uint8_t((x + y) * 2)), raw += char(255);
  }
  std::string z = "\x78\x01" + StoredDeflate(raw);
  uint32_t a = 1, b = 0;
  for (const unsigned char c : raw) a = (a + c) % 65521, b = (b + a) % 65521;
  PutBE32(z, b << 16 | a);
  std::string ihdr;
  PutBE32(ihdr, uint32_t(w)), PutBE32(ihdr, uint32_t(h));
  ihdr += char(8), ihdr += char(6), ihdr += '\0', ihdr += '\0', ihdr += '\0';
  return std::string("\x89PNG\r\n\x1a\n", 8) + PngChunk("IHDR", ihdr) + PngChunk("IDAT", z) + PngChunk("IEND", "");
}

// A ghost: header (frames, section 2 bytes, section 1 deflated / inflated), section 1, section 2's blocks.
std::string SampleGhost() {
  std::string s1(100, 'a');
  for (size_t i = 0; i < s1.size(); ++i) s1[i] = char('a' + i % 26);
  const std::string d1 = StoredDeflate(s1);
  std::string sec2;
  for (int b = 0; b < 2; ++b) {
    const std::string block(size_t(60 + 10 * b), char('k' + b));
    const std::string d = StoredDeflate(block);
    PutBE32(sec2, uint32_t(d.size())), PutBE32(sec2, uint32_t(block.size()));
    sec2 += d;
  }
  std::string g;
  PutBE32(g, 3), PutBE32(g, uint32_t(sec2.size())), PutBE32(g, uint32_t(d1.size())), PutBE32(g, uint32_t(s1.size()));
  return g + d1 + sec2;
}

// A Storefront file's Create (as the game sends it) for a kind, and its payload size.
std::string SampleStoreCreate(const std::string& kind, uint32_t price, uint32_t payload_size, const std::string& title) {
  t10::Xtsw w;
  w.Bytes(title), w.Bytes("A description");
  w.U32(price), w.U32(1), w.U32(0);  // price, quantity, downloads
  w.Bytes("2026-11-27T10:00:00");
  w.U32(0), w.U32(3), w.U32(payload_size);  // rating, type, payload
  w.U8(1), w.U8(2);                         // keywords
  if (kind == "LayerGroup") w.U16(4), w.U8(1);
  else if (kind == "Livery") w.U16(12), w.U16(345), w.U32(9), w.U8(1);
  else w.U16(12), w.U16(345), w.U16(3), w.U16(0), w.U16(7), w.U8(1);
  w.U32(payload_size);
  w.Bytes("preview-bytes");
  return w.out;
}

// An auction's Create: prices, duration, the car record, textures, creator, guid, livery..tuning, history, lock.
std::string SampleAuctionCreate(uint32_t open, uint32_t buyout) {
  t10::Xtsw w;
  w.U32(open), w.U32(buyout), w.U32(50), w.U64(24ull * 3600 * 1000);
  w.U16(12), w.U16(345), w.U32(7), w.U16(0), w.U8(1), w.U32(300), w.U32(400), w.U32(0x42C80000u);
  w.U16(500), w.U8(3), w.U16(2008), w.U32(1), w.U32(2), w.U32(3), w.U32(4);
  for (int i = 0; i < 6; ++i) w.U8(0);
  for (int i = 0; i < 5; ++i) w.U32(uint32_t(i));
  w.U32(0);  // texturesId
  w.U64(0x0009000000005678ull);
  w.Bytes(std::string(16, 'g')), w.U32(0);
  w.Bytes("livery"), w.Bytes("parts"), w.Bytes("trunk"), w.Bytes("tuning");
  for (int i = 0; i < 13; ++i) w.U32(uint32_t(i));
  w.Bytes("Owner");
  w.U8(0);
  return w.out;
}

// A car shared to the club garage (SharedCar.Create).
std::string SampleSharedCar() {
  t10::Xtsw w;
  for (int i = 0; i < 16; ++i) w.U8(uint8_t(i));
  w.Bytes("profile");
  w.U16(345), w.U16(2), w.U32(0xFF0000), w.U8(1), w.U16(0);
  w.U32(500), w.U32(300), w.U32(1400);
  for (int i = 0; i < 5; ++i) w.U8(uint8_t(i));
  w.U32(3000), w.U8(1);
  for (int i = 0; i < 7; ++i) w.U32(uint32_t(50 + i));
  w.U32(1);  // texturesId
  w.Bytes("livery"), w.Bytes("tuning");
  return w.out;
}

std::string TexturesBlob(const std::string& thumbnail) {
  t10::Xtsw w;
  w.Bytes("livery-texture"), w.Bytes(thumbnail);
  return w.out;
}

// Random xtsw-looking parameters: fields of every size, with small numbers (ids that exist) and huge ones.
std::string RandomXtsw(Rng& rng) {
  t10::Xtsw w;
  const int fields = int(Pick(rng, 24));
  for (int f = 0; f < fields; ++f) {
    const uint64_t v = rng() % 3 == 0 ? Pick(rng, 8) : rng() % 4 == 0 ? ~0ull : rng();
    switch (rng() % 5) {
      case 0: w.U8(uint8_t(v)); break;
      case 1: w.U16(uint16_t(v)); break;
      case 2: w.U32(uint32_t(v)); break;
      case 3: w.U64(v); break;
      default: w.Bytes(RandomBytes(rng, 48));
    }
  }
  return w.out;
}

bool WellFormedTextures(const std::string& t) {
  t10::XtswReader in{t};
  in.Bytes(), in.Bytes();
  return in.ok && in.pos == t.size();
}

bool LooksLikeIpv4(const std::string& a) {
  int dots = 0;
  size_t part = 0;
  unsigned value = 0;
  for (const char c : a) {
    if (c == '.') {
      if (!part) return false;
      ++dots, part = 0, value = 0;
    } else if (c >= '0' && c <= '9') {
      ++part, value = value * 10 + unsigned(c - '0');
      if (value > 255) return false;
    } else {
      return false;
    }
  }
  return dots == 3 && part > 0;
}

std::string HexOf(const uint8_t* p, size_t n) {
  static const char* d = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; ++i) s += d[p[i] >> 4], s += d[p[i] & 15];
  return s;
}

// A record store that holds everything in memory and checks nothing: the board's own checks are all there is.
class FakeStore final : public online::RecordStore {
 public:
  std::map<std::pair<Key32, std::string>, online::Record> records;
  std::map<online::ChunkId, std::string> chunks;

  bool ok() const override { return true; }
  std::optional<online::Record> Get(const Key32& author, const std::string& salt, bool) override {
    const auto it = records.find({author, salt});
    if (it == records.end()) return std::nullopt;
    return it->second;
  }
  int Put(const online::Identity& me, const std::string& salt, const std::string& value) override {
    online::Record& r = records[{me.public_key, salt}];
    ++r.seq;
    r.value = value;
    return 1;
  }
  std::optional<std::string> GetChunk(const online::ChunkId& id) override {
    const auto it = chunks.find(id);
    if (it == chunks.end()) return std::nullopt;
    return it->second;
  }
  online::ChunkId PutChunk(const std::string& value, int* stored) override {
    const std::string encoded = online::BEncode(online::BValue::Str(value));
    const online::ChunkId id = online::Sha1(reinterpret_cast<const uint8_t*>(encoded.data()), encoded.size());
    chunks[id] = value;
    if (stored) *stored = 1;
    return id;
  }
};

bool Turn10Handle(const std::string& method, const std::string& service, const std::string& params, t10::Answer& answer) {
  const t10::Call call{method, service, params};
  return t10::HandleCore(call, answer) || t10::HandleScores(call, answer) || t10::HandleStorefront(call, answer) ||
         t10::HandleAuctions(call, answer) || t10::HandleClubs(call, answer) || t10::HandleMessages(call, answer);
}

}  // namespace

// --- online play: join codes, addresses, the friends setting -----------------------------------------------------

TEST_CASE("Fuzz more: join codes, addresses and the friends setting", "[online_friends]") {
  Rng rng(101);
  const std::vector<std::string> codes = {
      online::MakeJoinCode("203.0.113.7", 47624, "CAFE1234DEADBEEF0042"),
      online::MakeJoinCode("198.51.100.2", 3074, "0123456789ABCDEF0123", "2001:db8::42"),
      online::MakeJoinCode("0.0.0.0", 1, "FFFFFFFFFFFFFFFFFFFF", "2001:db8::1")};
  for (const std::string& c : codes) REQUIRE(online::ReadJoinCode(c));
  const std::string letters = "0123456789ABCDEFGHJKMNPQRSTVWXYZabxyzoOiIlLuU- \t";
  for (int i = 0; i < 6000; ++i) {
    const std::string text = i % 3 == 0   ? RandomBytes(rng, 70)
                             : i % 3 == 1 ? RandomText(rng, letters, 60)
                                          : Mutate(rng, codes[size_t(i) % codes.size()]);
    const auto t = online::ReadJoinCode(text);
    if (!t) continue;
    FCHECK(t->port != 0);
    FCHECK(t->secret.size() == 20);
    FCHECK(std::all_of(t->secret.begin(), t->secret.end(), [](char c) { return std::isxdigit(uint8_t(c)) && !std::islower(uint8_t(c)); }));
    FCHECK((!t->addresses.empty() && t->addresses.size() <= 2));
    if (t->addresses.empty()) continue;
    // a code that reads is exactly the code its host would make: made again, it reads the same
    const bool v6 = t->addresses[0].find(':') != std::string::npos;
    const std::string v4 = v6 ? (t->addresses.size() == 2 ? t->addresses[1] : std::string("0.0.0.0")) : t->addresses[0];
    const auto back = online::ReadJoinCode(online::MakeJoinCode(v4, t->port, t->secret, v6 ? t->addresses[0] : ""));
    FCHECK((back && back->addresses == t->addresses && back->port == t->port && back->secret == t->secret));
  }

  const std::string addr_chars = "0123456789. \t\r\n:abcdef";
  const std::vector<std::string> addresses = {"25.1.2.3", " 203.0.113.7\n", "2001:db8::1", "192.168.1.2"};
  for (int i = 0; i < 4000; ++i) {
    const std::string text = i % 3 == 0   ? RandomBytes(rng, 40)
                             : i % 3 == 1 ? RandomText(rng, addr_chars, 30)
                                          : Mutate(rng, addresses[size_t(i) % addresses.size()]);
    const std::string a = online::ParseAddress(text);
    if (!a.empty()) {
      FCHECK(LooksLikeIpv4(a));  // digits and three dots, each part at most 255, trimmed
      FCHECK(text.find(a) != std::string::npos);
    }
    const std::string p = online::ParsePublicAddress(text);
    if (!p.empty()) {
      FCHECK(text.find(p) != std::string::npos);
      FCHECK((p.front() != ' ' && p.back() != ' ' && p.back() != '\n' && p.back() != '\t' && p.back() != '\r'));
      if (p.find(':') == std::string::npos) FCHECK(LooksLikeIpv4(p));
    }
  }

  const std::string setting_chars = "Sam=25.1.2.3, \t.=0123456789ab,=";
  for (int i = 0; i < 3000; ++i) {
    const std::string setting = i % 3 == 0   ? RandomBytes(rng, 80)
                                : i % 3 == 1 ? RandomText(rng, setting_chars, 80)
                                             : Mutate(rng, "Sam=25.1.1.1, 25.2.2.2,Bad=nope,Al=10.0.0.4");
    const auto friends = online::ParseFriends(setting);
    for (const auto& f : friends) {
      FCHECK((!f.address.empty() && online::ParseAddress(f.address) == f.address));
      FCHECK(!f.name.empty());
      FCHECK((f.name.find(',') == std::string::npos && f.name.find('=') == std::string::npos));
    }
    // what is saved back reads back the same
    const auto again = online::ParseFriends(online::FriendsSetting(friends));
    FCHECK(again.size() == friends.size());
    for (size_t k = 0; k < std::min(again.size(), friends.size()); ++k)
      FCHECK((again[k].address == friends[k].address && again[k].name == friends[k].name));
  }
}

// --- meeting points ---------------------------------------------------------------------------------------------

TEST_CASE("Fuzz more: meeting point answers, the setting and listings", "[online_friends]") {
  Rng rng(202);
  const std::string code = online::MakeJoinCode("203.0.113.7", 47624, "12345678123456781234");
  const std::string answer = "MP1 RACES\n203.0.113.7:47624 Sam|3|16|" + code + "\n198.51.100.9:1 Al|1|8|" + code + "\n";
  REQUIRE(online::ParseRaces(answer).size() == 2);
  for (int i = 0; i < 3000; ++i) {
    std::string text;
    if (i % 4 == 0) text = RandomBytes(rng, 200);
    else if (i % 4 == 1) text = "MP1 RACES\n" + RandomBytes(rng, 200);
    else if (i % 4 == 2) {  // many lines, some valid
      text = "MP1 RACES\n";
      for (int k = int(Pick(rng, 30)); k > 0; --k) text += (rng() % 2 ? Mutate(rng, "1.2.3.4:5 Bo|2|16|" + code) : "1.2.3.4:5 Bo|2|16|" + code) + "\n";
    } else {
      text = Mutate(rng, answer);
    }
    const auto races = online::ParseRaces(text);
    FCHECK(races.size() <= 10);
    for (const auto& r : races) {
      FCHECK(online::ReadJoinCode(r.code).has_value());
      FCHECK(r.max_players >= 1);
      FCHECK((!r.name.empty() && r.name.find('|') == std::string::npos && r.name.find('\n') == std::string::npos));
      FCHECK(r.host.find(' ') == std::string::npos);
    }
  }
  const std::string allowed = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:[]";
  for (int i = 0; i < 3000; ++i) {
    const std::string setting = i % 3 == 0   ? RandomBytes(rng, 80)
                                : i % 3 == 1 ? RandomText(rng, "ab.:19, \t[]x!", 60)
                                             : Mutate(rng, " meet.example.org:47700, 203.0.113.5:1 ,[2001:db8::1]:47700");
    const auto points = online::ReadMeetingPoints(setting);
    FCHECK(points.size() <= 4);
    std::set<std::string> unique(points.begin(), points.end());
    FCHECK(unique.size() == points.size());
    for (const std::string& p : points) {
      FCHECK(p.find_first_not_of(allowed) == std::string::npos);
      const size_t colon = p.rfind(':');
      FCHECK((colon != std::string::npos && colon > 0 && colon + 1 < p.size()));
      if (colon == std::string::npos || colon + 1 >= p.size()) continue;
      const long port = std::strtol(p.c_str() + colon + 1, nullptr, 10);
      FCHECK((port >= 1 && port <= 65535));
    }
  }
  // a listing (name made safe) is read back as it was made
  for (int i = 0; i < 1500; ++i) {
    const std::string name = i % 2 ? RandomBytes(rng, 40) : Mutate(rng, "Sam Smith|x");
    const int players = int(int32_t(rng())) % 200, max_players = int(int32_t(rng())) % 200;
    const std::string listing = online::MakeListing(name, players, max_players, code);
    const auto races = online::ParseRaces("MP1 RACES\n1.2.3.4:5 " + listing + "\n");
    FCHECK(races.size() == 1);
    if (races.size() != 1) continue;
    FCHECK((IsPrintable(races[0].name) && races[0].name.find(' ') == std::string::npos && races[0].name.size() <= 24));
    FCHECK(races[0].players == std::clamp(players, 0, 99));
    FCHECK(races[0].max_players == std::clamp(max_players, 1, 99));
    FCHECK(races[0].code == code);
  }
}

// --- notes, payloads, bencode -----------------------------------------------------------------------------------

TEST_CASE("Fuzz more: notes with extra notes never read as another payload", "[online_friends]") {
  Rng rng(303);
  const auto me = online::MakeIdentity(Key32{200, 1});
  std::vector<online::Identity> friends;
  std::vector<Key32> keys;
  for (uint8_t i = 0; i < 40; ++i) {
    friends.push_back(online::MakeIdentity(Key32{uint8_t(i + 1), 77}));
    keys.push_back(friends.back().public_key);
  }
  const online::Payload payload = {{"v", "1"}, {"st", "hosting"}, {"jc", "CODE-1234"}};
  const std::array<uint8_t, 24> nonce{3, 1, 4};
  const auto notes = online::BuildNotes(me, keys, payload, Key32{7}, nonce);
  REQUIRE(notes.size() >= 2);  // 40 friends: extra notes too
  const auto read = [&](const online::Identity& reader, const Key32& author, const std::vector<Bytes>& set) {
    return online::ReadNotes(reader, author, set[0], [&](int i) -> std::optional<Bytes> {
      if (i >= 1 && size_t(i) < set.size()) return set[size_t(i)];
      return std::nullopt;
    });
  };
  for (const auto& f : friends) REQUIRE(read(f, me.public_key, notes) == payload);
  for (int k = 0; k < 4; ++k) CHECK_FALSE(read(friends[size_t(k)], friends[39].public_key, notes));  // not the author
  for (int i = 0; i < 1500; ++i) {
    std::vector<Bytes> set = notes;
    const size_t which = size_t(Pick(rng, set.size()));
    set[which] = i % 5 == 0 ? Bytes(size_t(Pick(rng, 1000)), uint8_t(rng())) : MutateBytes(rng, set[which]);
    const auto got = read(friends[size_t(Pick(rng, friends.size()))], me.public_key, set);
    if (got) FCHECK(*got == payload);  // the seal: whatever reads, reads as what was sealed
  }

  // payloads: keys never hold '=' or a newline, values no newline; decoding what was encoded changes nothing
  for (int i = 0; i < 4000; ++i) {
    const std::string text = i % 2 ? RandomBytes(rng, 120) : Mutate(rng, "v=1\nst=hosting\njc=ABC=DEF\n=x\n");
    const online::Payload p = online::DecodePayload(Bytes(text.begin(), text.end()));
    for (const auto& [k, v] : p) {
      FCHECK((k.find('=') == std::string::npos && k.find('\n') == std::string::npos));
      FCHECK(v.find('\n') == std::string::npos);
    }
    FCHECK(online::DecodePayload(online::EncodePayload(p)) == p);
  }
}

TEST_CASE("Fuzz more: bencode nesting, width and re-encoding", "[online_friends]") {
  Rng rng(404);
  for (int n = 0; n <= 32; ++n) FCHECK(online::BDecode(std::string(size_t(n), 'l') + std::string(size_t(n), 'e')).has_value() == (n > 0));
  for (int n = 40; n <= 5000; n *= 5) {
    CHECK_FALSE(online::BDecode(std::string(size_t(n), 'l') + std::string(size_t(n), 'e')));  // too deep: refused
    std::string dicts;
    for (int k = 0; k < n; ++k) dicts += "d1:a";
    CHECK_FALSE(online::BDecode(dicts + "i1e" + std::string(size_t(n), 'e')));
  }
  std::string wide = "l";
  for (int k = 0; k < 10000; ++k) wide += "i1e";
  const auto w = online::BDecode(wide + "e");
  REQUIRE(w);
  CHECK(w->list.size() == 10000);
  const std::vector<std::string> samples = {
      "d1:ad2:id20:abcdefghij01234567896:target20:mnopqrstuvwxyz123456e1:q3:get1:t2:aa1:y1:qe",
      "ld1:a32:" + std::string(32, 'a') + "1:c3:lap1:d4:data1:s64:" + std::string(64, 's') + "1:ti1700000000eee",  // list( dict( ... ) )
      "li-0ei007e3:abcd0:1:xe1:yi-9223372036854775808ee"};
  for (const std::string& s : samples) REQUIRE(online::BDecode(s));
  for (int i = 0; i < 5000; ++i) {
    const std::string text = i % 3 == 0 ? RandomText(rng, "ldie0123456789:-x", 80) : Mutate(rng, samples[size_t(i) % samples.size()]);
    const auto v = online::BDecode(text);
    if (!v) continue;
    const std::string once = online::BEncode(*v);  // canonical form: decodes, and re-encodes the same
    const auto again = online::BDecode(once);
    FCHECK((again && online::BEncode(*again) == once));
  }
}

// --- the public board -------------------------------------------------------------------------------------------

TEST_CASE("Fuzz more: board entries: a tampered signed entry never reads as valid", "[online_friends]") {
  Rng rng(505);
  const int64_t now = 1800000000;
  const std::string category = "lap/1234";
  std::vector<online::Identity> authors;
  online::BValue list;
  list.type = online::BValue::Type::kList;
  std::set<std::tuple<Key32, int64_t, std::string>> originals;
  for (uint8_t k = 0; k < 3; ++k) {
    authors.push_back(online::MakeIdentity(Key32{uint8_t(30 + k)}));
    const std::string data = "600000:123:5:1:1700000000::TAG:Driver " + std::to_string(k);
    list.list.push_back(brd::MakeEntry(authors.back(), category, now - 100 * k, data));
    originals.insert({authors.back().public_key, now - 100 * k, data});
  }
  const std::string slot = online::BEncode(list);
  REQUIRE(brd::ValidEntries(slot, category, now).size() == 3);

  // every signed field changed: refused
  const auto one = [](const online::BValue& e) {
    online::BValue l;
    l.type = online::BValue::Type::kList;
    l.list.push_back(e);
    return online::BEncode(l);
  };
  for (const online::BValue& entry : list.list) {
    REQUIRE(brd::ValidEntries(one(entry), category, now).size() == 1);
    online::BValue e = entry;
    e.dict["d"].s += "x";
    CHECK(brd::ValidEntries(one(e), category, now).empty());
    e = entry;
    e.dict["t"].i += 1;
    CHECK(brd::ValidEntries(one(e), category, now).empty());
    e = entry;
    e.dict["a"].s[0] = char(e.dict["a"].s[0] ^ 1);
    CHECK(brd::ValidEntries(one(e), category, now).empty());
    e = entry;
    e.dict["s"].s[5] = char(e.dict["s"].s[5] ^ 1);
    CHECK(brd::ValidEntries(one(e), category, now).empty());
    e = entry;
    e.dict["c"].s = "lap/9999";
    CHECK(brd::ValidEntries(one(e), "lap/9999", now).empty());
    CHECK(brd::ValidEntries(one(entry), "lap/9999", now).empty());  // another category's slot
  }
  // signed, but from the future or too old: refused
  CHECK(brd::ValidEntries(one(brd::MakeEntry(authors[0], category, now + 1000, "x")), category, now).empty());
  CHECK(brd::ValidEntries(one(brd::MakeEntry(authors[0], category, now - brd::kMaxAge - 1, "x")), category, now).empty());

  // damaged slots: whatever reads is one of the signed originals, for this category
  for (int i = 0; i < 800; ++i) {
    const std::string s = i % 4 == 0 ? RandomBytes(rng, 400) : Mutate(rng, slot);
    for (const brd::Entry& e : brd::ValidEntries(s, category, now)) {
      FCHECK(originals.count({e.author, e.time, e.data}) == 1);
      FCHECK(e.category == category);
    }
  }
  // wrong shapes: entries that are not dicts, fields of the wrong type
  const std::vector<std::string> shapes = {"le", "li1ee", "ll1:aee", "ld1:ai1e1:ci1e1:di1e1:si1e1:ti1eee",
                                           "ld1:a32:" + std::string(32, 'a') + "1:cle1:d0:1:s64:" + std::string(64, 's') + "1:t0:ee"};
  for (const std::string& s : shapes) CHECK(brd::ValidEntries(s, category, now).empty());
}

TEST_CASE("Fuzz more: board content from a store that lies", "[online_friends]") {
  Rng rng(606);
  FakeStore store;
  const auto ref_of = [](const online::ChunkId& id, size_t size) { return HexOf(id.data(), id.size()) + ":" + std::to_string(size); };
  // real content of every shape reads back whole; never past max_size
  std::vector<std::pair<std::string, std::string>> stored;  // reference, content
  for (const size_t size : {size_t(0), size_t(1), size_t(989), size_t(990), size_t(991), size_t(5000), size_t(60000)}) {
    std::string content(size, '\0');
    for (char& c : content) c = char(rng());
    const std::string ref = brd::PutContent(store, content);
    REQUIRE(!ref.empty());
    REQUIRE(brd::GetContent(store, ref, size) == content);
    if (size) CHECK_FALSE(brd::GetContent(store, ref, size - 1));
    stored.emplace_back(ref, content);
  }
  // a chunk changed on the way (a store that doesn't check hashes): nothing, or exactly the size the reference says
  for (int i = 0; i < 300; ++i) {
    auto it = store.chunks.begin();
    std::advance(it, long(Pick(rng, store.chunks.size())));
    const std::string saved = it->second;
    it->second = Mutate(rng, saved);
    const auto& [ref, content] = stored[size_t(Pick(rng, stored.size()))];
    const auto got = brd::GetContent(store, ref, 1 << 20);
    if (got) FCHECK(got->size() == content.size());
    it->second = saved;
  }
  // hostile shapes: an index naming itself, a fan-out bomb, levels mixing data and index, too deep, empty chunks
  online::ChunkId loop{}, fan{}, mixed{}, empty{}, odd{}, big{};
  for (size_t k = 0; k < 20; ++k) loop[k] = uint8_t(k + 1), fan[k] = uint8_t(k + 50), mixed[k] = uint8_t(k + 90),
                                  empty[k] = uint8_t(k + 130), odd[k] = uint8_t(k + 170), big[k] = uint8_t(k + 200);
  store.chunks[loop] = "I" + std::string(loop.begin(), loop.end());
  std::string bomb = "I";
  for (int k = 0; k < 49; ++k) bomb += std::string(fan.begin(), fan.end());
  store.chunks[fan] = bomb;
  online::ChunkId data_id{};
  data_id[0] = 0xDD;
  store.chunks[data_id] = "D" + std::string(100, 'x');
  store.chunks[mixed] = "I" + std::string(data_id.begin(), data_id.end()) + std::string(loop.begin(), loop.end());
  store.chunks[empty] = "";
  store.chunks[odd] = "I" + std::string(19, 'z');
  store.chunks[big] = "D" + std::string(2000, 'y');
  std::vector<online::ChunkId> chain(8);  // root -> I -> ... -> D, 8 levels
  for (size_t k = 0; k < chain.size(); ++k) chain[k].fill(uint8_t(0x10 + k)), chain[k][19] = 0xC4;
  for (size_t k = 0; k + 1 < chain.size(); ++k) store.chunks[chain[k]] = "I" + std::string(chain[k + 1].begin(), chain[k + 1].end());
  store.chunks[chain.back()] = "D" + std::string(10, 'c');
  CHECK_FALSE(brd::GetContent(store, ref_of(loop, 5000), 1 << 20));
  CHECK_FALSE(brd::GetContent(store, ref_of(fan, 1 << 20), 1 << 20));
  CHECK_FALSE(brd::GetContent(store, ref_of(mixed, 100), 1 << 20));
  CHECK_FALSE(brd::GetContent(store, ref_of(empty, 0), 1 << 20));
  CHECK_FALSE(brd::GetContent(store, ref_of(odd, 10), 1 << 20));
  CHECK_FALSE(brd::GetContent(store, ref_of(big, 100), 1 << 20));    // more data than the reference says
  CHECK_FALSE(brd::GetContent(store, ref_of(big, 3000), 1 << 20));   // less
  CHECK_FALSE(brd::GetContent(store, ref_of(chain[0], 10), 1 << 20));  // too deep
  CHECK(brd::GetContent(store, ref_of(data_id, 100), 100) == std::string(100, 'x'));
  // references: random, mutated, sizes past any limit
  for (int i = 0; i < 1500; ++i) {
    std::string ref;
    if (i % 3 == 0) ref = RandomText(rng, "0123456789abcdefABCDEF:", 60);
    else if (i % 3 == 1) ref = Mutate(rng, stored[size_t(Pick(rng, stored.size()))].first);
    else ref = HexOf(loop.data(), 20) + ":" + std::to_string(rng()) + std::to_string(rng());
    const size_t max_size = size_t(Pick(rng, 100000));
    const auto got = brd::GetContent(store, ref, max_size);
    if (!got) continue;
    FCHECK(got->size() <= max_size);
    FCHECK((ref.size() > 41 && ref[40] == ':'));
    if (ref.size() > 41) FCHECK(std::strtoull(ref.c_str() + 41, nullptr, 10) == got->size());  // the size it names
  }
}

TEST_CASE("Fuzz more: posting to a board slot full of junk keeps the slot valid", "[online_friends]") {
  Rng rng(707);
  const std::string category = "fuzz/x";
  REQUIRE(brd::SlotsFor(category) == 8);
  std::vector<Key32> slot_keys;
  for (int n = 0; n < 8; ++n) slot_keys.push_back(brd::SlotIdentity(category, n).public_key);
  const auto me = online::MakeIdentity(Key32{55, 5});
  const int64_t now = int64_t(std::time(nullptr));
  std::vector<online::BValue> others;
  for (uint8_t k = 0; k < 6; ++k)
    others.push_back(brd::MakeEntry(online::MakeIdentity(Key32{uint8_t(60 + k)}), category, now - 50 * k,
                                    std::string(size_t(40 + 60 * k), char('a' + k))));
  for (int round = 0; round < 12; ++round) {
    FakeStore store;
    for (int n = 0; n < 8; ++n) {
      online::BValue l;
      l.type = online::BValue::Type::kList;
      for (int k = int(Pick(rng, 6)); k > 0; --k) l.list.push_back(others[size_t(Pick(rng, others.size()))]);
      std::string value;
      switch (rng() % 4) {
        case 0: continue;  // empty slot
        case 1: value = RandomBytes(rng, 1000); break;
        case 2: value = Mutate(rng, online::BEncode(l)); break;
        default: value = online::BEncode(l);
      }
      store.records[{slot_keys[size_t(n)], "fm4-board"}] = {1, value};
    }
    const std::string mine = "my lap " + std::to_string(round);
    const int n = brd::Post(store, me, category, mine);
    FCHECK((n >= -1 && n < 8));
    if (n < 0) continue;
    const std::string value = store.records[{slot_keys[size_t(n)], "fm4-board"}].value;
    FCHECK(value.size() <= 1000);
    const auto entries = brd::ValidEntries(value, category, int64_t(std::time(nullptr)));
    FCHECK(std::any_of(entries.begin(), entries.end(), [&](const brd::Entry& e) { return e.author == me.public_key && e.data == mine; }));
    const auto read = brd::Read(store, category);
    FCHECK(std::any_of(read.begin(), read.end(), [&](const brd::Entry& e) { return e.author == me.public_key && e.data == mine; }));
  }
}

// --- key files, key backups, friends.txt ------------------------------------------------------------------------

TEST_CASE("Fuzz more: key files and key backups refuse what they can't read and leave it alone", "[online_friends]") {
  Rng rng(808);
  TempDir dir("keys");
  const auto real = online::LoadOrMakeSecret(dir.path / "real.key");
  REQUIRE(real);
  const std::string real_bytes = ReadBytes(dir.path / "real.key");
  const fs::path file = dir.path / "fuzz.key";
  for (int i = 0; i < 120; ++i) {
    std::string content;
    switch (i % 5) {
      case 0: content = RandomBytes(rng, 100); break;
      case 1: content = "FM4K" + RandomBytes(rng, 300); break;
      case 2: content = RandomBytes(rng, 0) + std::string(32, char(rng())); break;
      case 3: content = Mutate(rng, real_bytes); break;
      default: content = std::string();
    }
    if (content == real_bytes) continue;
    WriteBytes(file, content);
    const auto got = online::LoadOrMakeSecret(file);
#ifdef _WIN32
    const bool magic = content.size() > 4 && content.compare(0, 4, "FM4K") == 0;
#else
    const bool magic = false;
#endif
    if (content.empty()) {
      FCHECK(got.has_value());  // a new secret
    } else if (magic) {
      FCHECK((!got || *got == *real));  // another PC's or a damaged protected key: refused (never another secret)
      FCHECK(ReadBytes(file) == content);
    } else if (content.size() == 32) {
      FCHECK((got && std::equal(got->begin(), got->end(), content.begin(), [](uint8_t a, char b) { return a == uint8_t(b); })));
    } else {
      FCHECK(!got);
      FCHECK(ReadBytes(file) == content);
    }
  }
  // backups: anything but a whole "FM4B1" file is refused before the slow password key; nothing is written
  const fs::path config = dir.path / "restore";
  const fs::path backup = dir.path / "backup.fm4key";
  const auto nothing_written = [&] {
    return !fs::exists(config / "identity.key") && !fs::exists(config / "circle.key");
  };
  for (int i = 0; i < 60; ++i) {
    std::string content = i % 3 == 0 ? RandomBytes(rng, 300) : i % 3 == 1 ? "FM4B1" + RandomBytes(rng, 200) : RandomBytes(rng, 0) + std::string(109, char(rng() | 1));
    if (i % 3 != 2 && content.size() == 109) content += 'x';
    if (i % 3 == 2) content[0] = 'X';  // the right size, not a backup
    WriteBytes(backup, content);
    FCHECK(!online::RestoreKeyBackup(config, "correct horse", backup));
    FCHECK(nothing_written());
  }
  // the right size and magic, the rest damaged: the seal refuses it (one slow password key)
  WriteBytes(backup, "FM4B1" + std::string(104, '\x5A'));
  CHECK_FALSE(online::RestoreKeyBackup(config, "correct horse", backup));
  CHECK(nothing_written());
}

TEST_CASE("Fuzz more: friends.txt survives anything written into it", "[online_friends]") {
  Rng rng(909);
  TempDir dir("friends_file");
  const fs::path file = dir.path / "friends.txt", again_file = dir.path / "friends2.txt";
  const std::string valid_line = HexOf(online::MakeIdentity(Key32{9}).public_key.data(), 32) + " Sam Smith";
  for (int i = 0; i < 300; ++i) {
    std::string content;
    for (int k = int(Pick(rng, 8)); k > 0; --k) {
      switch (rng() % 4) {
        case 0: content += valid_line; break;
        case 1: content += Mutate(rng, valid_line); break;
        case 2: content += "# " + RandomBytes(rng, 20); break;
        default: content += RandomBytes(rng, 90);
      }
      content += rng() % 2 ? "\r\n" : "\n";
    }
    WriteBytes(file, content);
    const auto got = online::ReadFriendsFile(file);
    bool all_printable = true;
    for (const auto& [key, name] : got) {
      FCHECK((!name.empty() && name.find('\n') == std::string::npos));
      all_printable = all_printable && IsPrintable(name);
    }
    if (!all_printable) continue;
    REQUIRE(online::WriteFriendsFile(again_file, got));
    FCHECK(online::ReadFriendsFile(again_file) == got);  // saved back, read back the same
  }
}

// --- thumbnails, ghosts, Storefront files, auction and shared cars ----------------------------------------------

TEST_CASE("Fuzz more: thumbnails from other games", "[online_friends]") {
  Rng rng(1010);
  const std::string png = SamplePng(64, 32);
  const std::string shrunk = online::ShrinkThumbnail(png);
  REQUIRE(shrunk.size() < png.size());  // the stored sample is read and made smaller
  REQUIRE(shrunk.compare(0, 8, png.substr(0, 8)) == 0);
  for (int i = 0; i < 300; ++i) {
    const std::string in = i % 4 == 0 ? RandomBytes(rng, 2000) : Mutate(rng, png);
    const std::string out = online::ShrinkThumbnail(in);
    // the original back, or a smaller PNG
    FCHECK((out == in || (out.size() < in.size() && out.compare(0, 8, png.substr(0, 8)) == 0)));
  }
}

TEST_CASE("Fuzz more: ghosts from other games", "[online_friends]") {
  Rng rng(1111);
  const std::string ghost = SampleGhost();
  REQUIRE(online::Turn10GhostLooksValid(ghost));
  for (int i = 0; i < 4000; ++i) {
    std::string g = i % 5 == 0 ? RandomBytes(rng, 300) : Mutate(rng, ghost);
    if (i % 7 == 0 && g.size() >= 16) {  // a header size set huge
      std::string be;
      PutBE32(be, rng() % 2 ? 0xFFFFFFFFu : (4u << 20));
      g.replace(size_t(4 * Pick(rng, 4)), 4, be);
    }
    if (!online::Turn10GhostLooksValid(g)) continue;
    // what passes adds up: header sizes, limits
    FCHECK((g.size() >= 16 && g.size() <= 512 * 1024));
    if (g.size() < 16) continue;
    FCHECK(uint64_t(16) + BE32(g, 4) + BE32(g, 8) == g.size());
    FCHECK((BE32(g, 0) >= 1 && BE32(g, 0) <= 1000000));
    FCHECK((BE32(g, 12) >= 1 && BE32(g, 12) <= (4u << 20)));
  }
}

TEST_CASE("Fuzz more: Storefront files, auction cars and shared cars from other games", "[online_friends]") {
  Rng rng(1212);
  for (const std::string kind : {"LayerGroup", "Livery", "Tuning"}) {
    const std::string payload(300, 'p');
    const std::string create = SampleStoreCreate(kind, 700, uint32_t(payload.size()), "Cool " + kind);
    REQUIRE(online::Turn10StoreFileLooksValid(kind, 700, create, payload));
    CHECK_FALSE(online::Turn10StoreFileLooksValid(kind, 701, create, payload));          // not the listed price
    CHECK_FALSE(online::Turn10StoreFileLooksValid(kind, 700, create, payload + "x"));    // not its payload
    CHECK_FALSE(online::Turn10StoreFileLooksValid("Photo", 700, create, payload));       // a kind not known
    for (int i = 0; i < 1500; ++i) {
      const std::string c = i % 5 == 0 ? RandomBytes(rng, 200) : Mutate(rng, create);
      const std::string p = i % 3 == 0 ? Mutate(rng, payload) : payload;
      if (!online::Turn10StoreFileLooksValid(kind, 700, c, p)) continue;
      FCHECK(!online::Turn10StoreFileLooksValid(kind, 700 ^ 1, c, p));
      FCHECK(!online::Turn10StoreFileLooksValid(kind, 700, c, p + "x"));
    }
  }
  const std::string auction = SampleAuctionCreate(1000, 5000);
  const t10::AuctionCar car = t10::ReadAuctionCar(auction);
  REQUIRE(car.ok);
  CHECK_FALSE(t10::ReadAuctionCar(auction + "x").ok);  // read exactly to its end
  for (int i = 0; i < 3000; ++i) {
    const std::string c = i % 5 == 0 ? RandomBytes(rng, 300) : Mutate(rng, auction);
    const t10::AuctionCar got = t10::ReadAuctionCar(c);
    if (!got.ok) continue;
    FCHECK(got.car.size() == car.car.size());
    FCHECK(got.car.size() + got.livery.size() + got.parts.size() + got.trunk.size() + got.tuning.size() + got.history.size() <= c.size());
  }
  const std::string shared = SampleSharedCar();
  t10::SharedCar sc;
  REQUIRE(t10::ReadSharedCar(shared, sc));
  for (int i = 0; i < 3000; ++i) {
    const std::string c = i % 5 == 0 ? RandomBytes(rng, 300) : Mutate(rng, shared);
    t10::SharedCar got;
    if (t10::ReadSharedCar(c, got)) FCHECK(got.livery.size() + got.tuning.size() <= c.size());
    std::string probe = c;
    t10::XtswReader in{probe};
    uint32_t model = 0;
    (void)t10::SkipKindPart(in, i % 2 ? "Livery" : "Tuning", &model);
    FCHECK(in.pos <= probe.size());
  }
}

TEST_CASE("Fuzz more: xtsw reads, names, headers and hex", "[online_friends]") {
  Rng rng(1313);
  Turn10Sandbox sandbox("xtsw");  // LogonResult signs a player in
  for (int i = 0; i < 4000; ++i) {
    const std::string data = i % 2 ? RandomBytes(rng, 64) : RandomXtsw(rng);
    t10::XtswReader in{data};
    bool failed = false;
    for (int k = int(Pick(rng, 20)); k > 0; --k) {
      if (rng() % 3 == 0) {
        const std::string b = in.Bytes();
        FCHECK(b.size() <= data.size());
      } else {
        in.Read(size_t(1) << Pick(rng, 4));
      }
      FCHECK(in.pos <= data.size());
      if (failed) FCHECK(!in.ok);  // a failed read stays failed
      failed = failed || !in.ok;
    }
    // names other games send: printable, at most 15, no markup braces or '|', never empty, trimmed
    const std::string raw = i % 3 == 0 ? data : Mutate(rng, " {Sam}|Smith\tthe third ");
    const std::string name = t10::CleanName(raw);
    FCHECK((!name.empty() && name.size() <= 15 && IsPrintable(name)));
    FCHECK(name.find_first_of("{}|") == std::string::npos);
    FCHECK((name.front() != ' ' && name.back() != ' '));
    // headers: never past the line
    const std::string request = i % 2 ? data : Mutate(rng, "POST /x HTTP/1.1\r\nX-Method: Logon\r\nX-ClassName: Forza.WebServices.User, F\r\n\r\n");
    const std::string method = t10::Header(request, "X-Method");
    FCHECK(method.find("\r\n") == std::string::npos);
    FCHECK((method.empty() || request.find(method) != std::string::npos));
    // hex: what is written reads back; anything reads without crashing, at most half its size
    FCHECK(t10::Unhex(t10::Hex(data)) == data);
    FCHECK(t10::Unhex(raw).size() <= raw.size() / 2);
    (void)t10::LogonResult(data);
  }
}

// --- the Turn 10 stand-in: what friends' games and the board hand it ---------------------------------------------

TEST_CASE("Fuzz more: friends' laps and ghosts", "[online_friends]") {
  Rng rng(1414);
  Turn10Sandbox sandbox("laps");
  const auto events = t10::RivalsEvents();
  const auto open = std::find_if(events.begin(), events.end(), [](const t10::RivalsEvent& e) { return e.category == t10::kOpenTimeAttack; });
  REQUIRE(open != events.end());
  const uint32_t event = open->id;
  const uint64_t friend_id = 0x0009AABBCCDDEE01ull;
  const std::string lap = std::to_string(event) + ":600000:123:5:1:1700000000";
  online::Turn10FriendLaps(friend_id, "Bob", "tg", lap);
  const auto missing = [&] {
    const auto m = online::Turn10MissingGhosts(friend_id);
    return std::find(m.begin(), m.end(), std::make_pair(event, int64_t(600000))) != m.end();
  };
  REQUIRE(missing());

  // ghosts: kept only when well formed
  const std::string ghost = SampleGhost();
  bool any_valid = false;
  for (int i = 0; i < 400; ++i) {
    const std::string g = i % 6 == 0 ? RandomBytes(rng, 300) : i == 399 ? ghost : Mutate(rng, ghost);
    any_valid = any_valid || online::Turn10GhostLooksValid(g);
    online::Turn10FriendGhost(friend_id, event, 600000, g);
    FCHECK(missing() == !any_valid);
  }
  CHECK_FALSE(missing());

  // laps: whatever a note or the board says, only laps the game could have set are kept, under clean names
  const std::string laps_sample = lap + ";" + std::to_string(event) + ":90000:7:2:1:1700000100;10003:120000:1:4:1:5";
  for (int i = 0; i < 400; ++i) {
    const uint64_t who = friend_id + 1 + Pick(rng, 3);
    const std::string laps = i % 4 == 0 ? RandomText(rng, "0123456789:;-", 80) : i % 4 == 1 ? RandomBytes(rng, 80) : Mutate(rng, laps_sample);
    const std::string name = i % 2 ? RandomBytes(rng, 40) : Mutate(rng, "Bob {the} | builder");
    online::Turn10FriendLaps(who, name, RandomBytes(rng, 10), laps);
    const std::string shown = online::Turn10PlayerName(who);
    FCHECK(IsPrintable(shown));
  }
  std::lock_guard<std::mutex> lock(t10::g_scores_lock);
  for (const t10::Score& s : t10::g_scores) {
    if (!t10::IsFriendLap(s)) continue;
    t10::RivalsEvent e;
    FCHECK(t10::FindEvent(s.board, e));
    FCHECK(s.clean);
    FCHECK((s.Seconds() > 0.0f && s.Seconds() < 3600.0f));
    FCHECK((IsPrintable(s.player.gamertag) && !s.player.gamertag.empty() && s.player.gamertag.size() <= 15));
    if (t10::FindEvent(s.board, e)) FCHECK(s.track == e.track->id);
  }
  for (const auto& [id, name_tag] : t10::g_friend_now) {
    FCHECK((IsPrintable(name_tag.first) && name_tag.first.size() <= 15));
    FCHECK(name_tag.second.size() <= 4);
    FCHECK(std::all_of(name_tag.second.begin(), name_tag.second.end(), [](char c) { return std::isdigit(uint8_t(c)) || std::isupper(uint8_t(c)); }));
  }
}

TEST_CASE("Fuzz more: friends' storefront lists, files, shared cars and club rosters", "[online_friends]") {
  Rng rng(1515);
  Turn10Sandbox sandbox("blobs");
  const uint64_t friend_id = 0x0009AABBCCDDEE02ull;
  const std::string payload(300, 'q');
  const std::string create = SampleStoreCreate("LayerGroup", 700, uint32_t(payload.size()), "Cool vinyl");
  const std::string list = "5 3 LayerGroup 700 1 4 300 1700000000 Cool vinyl\n";
  REQUIRE(online::Turn10FriendBlob(friend_id, "Bob", "files", list) == std::vector<std::string>{"file:5"});
  std::string blob;
  PutBE32(blob, uint32_t(create.size()));
  blob += create + payload;
  const auto kept_count = [] {
    std::lock_guard<std::mutex> lock(t10::g_files_lock);
    return t10::g_friend_files.size();
  };
  // a file is kept exactly when it is well formed for its listing, and only once (a second copy is ignored)
  for (int i = 0; i < 400; ++i) {
    const std::string b = i % 6 == 0 ? RandomBytes(rng, 80) : i == 399 ? blob : Mutate(rng, blob);
    bool valid = false;
    if (b.size() >= 4) {
      const uint32_t cs = BE32(b, 0);
      valid = cs <= b.size() - 4 && online::Turn10StoreFileLooksValid("LayerGroup", 700, b.substr(4, cs), b.substr(4 + cs));
    }
    const size_t before = kept_count();
    (void)online::Turn10FriendBlob(friend_id, RandomBytes(rng, 30), "file:5", b);
    FCHECK(kept_count() == before + (valid && before == 0 ? 1 : 0));
  }
  (void)online::Turn10FriendBlob(friend_id, "Bob", "file:5", blob);  // the same file again: still one
  CHECK(kept_count() == 1);
  {
    std::lock_guard<std::mutex> lock(t10::g_files_lock);
    REQUIRE(!t10::g_friend_files.empty());
    for (const t10::FriendFile& f : t10::g_friend_files) FCHECK((IsPrintable(f.owner.gamertag) && f.owner.gamertag.size() <= 15));
  }
  // lists: at most 36 asked for, each "file:<id>"
  for (int i = 0; i < 400; ++i) {
    std::string l = i % 3 == 0 ? RandomBytes(rng, 200) : Mutate(rng, list + list + "7 3 Tuning 1 1 0 0 0 x\n");
    if (i % 5 == 0)
      for (int k = 0; k < 60; ++k) l += std::to_string(100 + k) + " 3 LayerGroup 1 1 1 1 1 t\n";
    const auto next = online::Turn10FriendBlob(friend_id, "Bob", "files", l);
    FCHECK(next.size() <= 36);
    for (const std::string& n : next) FCHECK((n.rfind("file:", 0) == 0 && n.size() > 5 && n.find_first_not_of("0123456789", 5) == std::string::npos));
  }
  // shared cars: the list asks for at most 12; a car blob is written only when its size field fits
  const fs::path cars = sandbox.dir.path / "turn10-club" / "cars" / "friends";
  const std::string car_blob = [&] {
    const std::string c = SampleSharedCar();
    std::string out;
    PutBE32(out, uint32_t(c.size()));
    return out + c + TexturesBlob("thumb");
  }();
  for (int i = 0; i < 200; ++i) {
    const auto next = online::Turn10FriendBlob(friend_id, "Bob", "cars", i % 2 ? RandomBytes(rng, 200) : Mutate(rng, "1 1700000000\n2 1700000001\n3 1700000002\n"));
    FCHECK(next.size() <= 12);
    for (const std::string& n : next) FCHECK((n.rfind("car:", 0) == 0 && n.size() > 4 && n.find_first_not_of("0123456789", 4) == std::string::npos));
    const uint32_t theirs = uint32_t(1000 + i);
    const std::string b = i % 5 == 0 ? RandomBytes(rng, 6) : Mutate(rng, car_blob);
    (void)online::Turn10FriendBlob(friend_id, RandomBytes(rng, 20), "car:" + std::to_string(theirs), b);
    char stem[64];
    std::snprintf(stem, sizeof(stem), "%016llx-%u", static_cast<unsigned long long>(friend_id), theirs);
    const bool fits = b.size() >= 4 && BE32(b, 0) <= b.size() - 4;
    FCHECK(fs::exists(cars / (std::string(stem) + ".create")) == fits);
  }
  // the club roster from its leader: never another club, never without me, names clean, sizes bounded; a roster for
  // another club changes nothing
  const uint64_t my_friend_id = 0x0009000000ABCDEFull;
  online::Turn10SetMyFriendId(my_friend_id);
  {
    std::lock_guard<std::mutex> lock(t10::g_club_lock);
    t10::Club c;
    c.id = 4242, c.created = 1700000000, c.tag = "TAG", c.name = "Club", c.description = "Ours";
    c.members = {{kMe, 3, "Me"}, {friend_id, 1, "Bob"}};
    t10::SaveClub(c);
  }
  const std::string roster = "4242\tTAG\tBetter name\tA description\nself 1 Bob\n" + std::to_string(my_friend_id) + " 3 Me\n77 3 Al\n";
  const fs::path club_dir = sandbox.dir.path / "turn10-club";
  for (int i = 0; i < 250; ++i) {
    const std::string data = i % 5 == 0 ? RandomBytes(rng, 120) : Mutate(rng, roster);
    const std::string head = data.substr(0, data.find('\n'));
    const bool other_club = head.substr(0, head.find('\t')) != "4242";
    const std::string club_before = ReadBytes(club_dir / "club.txt"), members_before = ReadBytes(club_dir / "members.txt");
    (void)online::Turn10FriendBlob(friend_id, "Bob", "club", data);
    if (other_club) {
      FCHECK(ReadBytes(club_dir / "club.txt") == club_before);
      FCHECK(ReadBytes(club_dir / "members.txt") == members_before);
    }
    t10::Club c;
    {
      std::lock_guard<std::mutex> lock(t10::g_club_lock);
      c = t10::LoadClub();
    }
    FCHECK((c.id == 4242 && c.tag == "TAG"));
    FCHECK((c.name.size() <= 64 && c.description.size() <= 512));
    FCHECK(std::any_of(c.members.begin(), c.members.end(), [](const t10::ClubMember& m) { return m.xuid == kMe; }));
    for (const t10::ClubMember& m : c.members) FCHECK((IsPrintable(m.name) && !m.name.empty() && m.name.size() <= 15));
  }
  // what a friend asks of me: anything is answered without crashing
  for (int i = 0; i < 300; ++i) {
    const std::string what = i % 3 == 0 ? RandomBytes(rng, 20) : i % 3 == 1 ? "file:" + std::to_string(rng() % 10) : "car:" + RandomText(rng, "0123456789x-", 12);
    (void)online::Turn10Blob(what);
  }
}

TEST_CASE("Fuzz more: friends' purchases and messages", "[online_friends]") {
  Rng rng(1616);
  Turn10Sandbox sandbox("sales");
  {
    std::lock_guard<std::mutex> lock(t10::g_files_lock);
    t10::LoadFiles();
    t10::StoreFile f;
    f.id = 1, f.type = 3, f.price = 500, f.quantity = 1, f.kind = "LayerGroup", f.title = "Mine";
    t10::g_files.push_back(f);
  }
  const uint64_t my_id = 0x0009112233445566ull;
  char hex[32];
  std::snprintf(hex, sizeof(hex), "%llx", static_cast<unsigned long long>(my_id));
  const std::string now = std::to_string(static_cast<long long>(std::time(nullptr)) - 60);  // a sale a minute ago
  const std::string valid = std::string(hex) + ":1:500:" + now + ";" + hex + ":1:500:" + now + "1;" + hex + ":2:500:" + now;
  const fs::path files = sandbox.dir.path / "turn10-files";
  for (int i = 0; i < 200; ++i) {
    const std::string text = i % 4 == 0 ? RandomBytes(rng, 100) : i % 4 == 1 ? RandomText(rng, "0123456789abcdef:;x", 80) : Mutate(rng, valid);
    online::Turn10FriendPurchases(0x0009000000000F00ull + Pick(rng, 3), RandomBytes(rng, 30), text, my_id);
    // only my file, at my price, one sale per buyer and file: the credits are exactly the sales
    std::ifstream sales(files / "sales.txt");
    std::set<std::pair<uint64_t, uint32_t>> unique;
    uint32_t lines = 0;
    for (std::string line; std::getline(sales, line);) {
      std::istringstream cols(line);
      uint64_t buyer = 0;
      long long when = 0;
      uint32_t price = 0, file = 0;
      FCHECK(static_cast<bool>(cols >> buyer >> when >> price >> file));
      ++lines;
      unique.insert({buyer, file});
      FCHECK((price == 500 && file == 1));
    }
    FCHECK(unique.size() == lines);
    uint32_t credit = 0;
    std::ifstream(files / "credit.txt") >> credit;
    FCHECK(credit == 500 * lines);
  }
  {  // a real sale is credited once: a new buyer's two purchases of file 1 count one; file 2 isn't mine
    uint32_t before = 0;
    std::ifstream(files / "credit.txt") >> before;
    const uint64_t new_buyer = 0x0009000000000FA0ull;
    online::Turn10FriendPurchases(new_buyer, "Bob", valid, my_id);
    online::Turn10FriendPurchases(new_buyer, "Bob", valid, my_id);  // the same list again (a resend)
    uint32_t after = 0;
    std::ifstream(files / "credit.txt") >> after;
    CHECK(after == before + 500);
  }
  // messages: whatever a friend sends is kept as sent (saved and read back)
  for (int i = 0; i < 120; ++i) {
    const uint32_t types[] = {256u, 1281u, 1283u, 1286u, 1287u, 0x8308u, uint32_t(rng())};
    const uint32_t type = types[rng() % std::size(types)];
    const uint64_t from = rng();
    const std::string params = RandomBytes(rng, 200);
    online::Turn10Deliver(from, RandomBytes(rng, 30), type, params);
    std::lock_guard<std::mutex> lock(t10::g_inbox_lock);
    t10::g_inbox.clear();
    t10::g_inbox_loaded = false;
    t10::LoadInbox();
    FCHECK(!t10::g_inbox.empty());
    if (t10::g_inbox.empty()) continue;
    const t10::InboxItem& last = t10::g_inbox.back();
    FCHECK((last.params == params && last.type == type && last.from == from));
  }
}

TEST_CASE("Fuzz more: public auctions, their textures and bids", "[online_friends]") {
  Rng rng(1717);
  Turn10Sandbox sandbox("auctions");
  const uint64_t seller = 0x0009CAFE00000001ull;
  const std::string create = SampleAuctionCreate(1000, 5000);
  const int64_t now = int64_t(std::time(nullptr));
  const std::string line = "7 1000 5000 " + std::to_string(now + 86400) + " 345 3 2008 1120403456 0 0";
  const std::string textures = TexturesBlob(SamplePng(64, 32));
  REQUIRE(online::Turn10PublicAuction(seller, "Seller", line, create, ""));
  for (int i = 0; i < 300; ++i) {
    std::string l = line, c = create, t, name = "Seller";
    switch (i % 5) {
      case 0: l = Mutate(rng, line); break;
      case 1: c = i % 2 ? RandomBytes(rng, 200) : Mutate(rng, create); break;
      case 2: t = Mutate(rng, textures); break;
      case 3: name = RandomBytes(rng, 40); t = textures; break;
      default: l = RandomText(rng, "0123456789 -", 80);
    }
    const int64_t before = int64_t(std::time(nullptr));
    if (!online::Turn10PublicAuction(seller, name, l, c, t)) continue;
    const int64_t after = int64_t(std::time(nullptr));
    FCHECK(t10::ReadAuctionCar(c).ok);
    FCHECK((t.empty() || (WellFormedTextures(t) && t.size() <= 1024 * 1024)));
    std::lock_guard<std::mutex> lock(t10::g_auctions_lock);
    REQUIRE(!t10::g_auctions.empty());
    const t10::AuctionRec& a = t10::g_auctions.back();
    FCHECK((IsPrintable(a.seller_name) && a.seller_name.size() <= 15 && a.seller_name.find('|') == std::string::npos));
    FCHECK((a.closing > before - 1 && a.closing <= after + 8 * 86400));
    FCHECK((a.buyout == 0 || a.buyout >= a.open));
  }
  // a seller's index: the ids asked for are listed, open, unique and never 0
  const std::string index = line + " 0 0 0\n8 1 2 " + std::to_string(now + 100) + " 1 1 1 1 0 0 1 900 abc\n";
  for (int i = 0; i < 300; ++i) {
    const std::string text = i % 4 == 0 ? RandomBytes(rng, 200) : i % 4 == 1 ? RandomText(rng, "0123456789 \nabcdef", 120) : Mutate(rng, index);
    const auto want = online::Turn10PublicAuctions(seller + Pick(rng, 2), text);
    std::set<uint32_t> unique(want.begin(), want.end());
    FCHECK(unique.size() == want.size());
    FCHECK(unique.count(0) == 0);
    FCHECK(want.size() <= size_t(std::count(text.begin(), text.end(), '\n')) + 1);
  }
  // textures fetched later: only well-formed ones are taken
  for (int i = 0; i < 200; ++i) {
    const std::string t = i % 4 == 0 ? RandomBytes(rng, 100) : Mutate(rng, textures);
    if (online::Turn10PublicAuctionTextures(seller, 7, t)) FCHECK((WellFormedTextures(t) && t.size() <= 1024 * 1024));
  }
  // bids from the board: the top bid is always one the auction allows, under a clean name
  REQUIRE(online::Turn10PublicAuction(seller, "Seller", "9 1000 5000 " + std::to_string(now + 86400) + " 345 3 2008 1 0 0", create, ""));
  for (int i = 0; i < 300; ++i) {
    std::vector<std::tuple<uint64_t, std::string, uint32_t, int64_t>> bids;
    for (int k = int(Pick(rng, 7)); k > 0; --k) {
      const uint32_t amount = rng() % 3 == 0 ? uint32_t(rng()) : uint32_t(900 + Pick(rng, 4500));
      bids.emplace_back(rng() % 4 == 0 ? 0 : rng(), RandomBytes(rng, 30), amount, now - 1000 + int64_t(Pick(rng, 200000)));
    }
    online::Turn10AuctionBids(seller, 9, bids);
    std::lock_guard<std::mutex> lock(t10::g_auctions_lock);
    const auto a = std::find_if(t10::g_auctions.begin(), t10::g_auctions.end(),
                                [&](const t10::AuctionRec& x) { return x.seller == seller && x.their_id == 9; });
    REQUIRE(a != t10::g_auctions.end());
    if (a->bids == 0) continue;
    FCHECK((a->top >= a->open && (a->buyout == 0 || a->top <= a->buyout)));
    FCHECK((IsPrintable(a->top_name) && a->top_name.size() <= 15));
  }
}

TEST_CASE("Fuzz more: every Turn 10 stand-in request takes random parameters", "[online_friends]") {
  Rng rng(1818);
  Turn10Sandbox sandbox("requests");
  const std::string user = "Forza.WebServices.User, Forza.WebServices";
  const std::string scores = "Forza.WebServices.Leaderboards, Forza.WebServices";
  const std::string store = "Forza.WebServices.StorefrontLayerGroup, Forza.WebServices";
  const std::string auction = "Forza.WebServices.Auction, Forza.WebServices";
  const std::string clan = "Forza.WebServices.Clan, Forza.WebServices";
  const std::string car = "Forza.WebServices.SharedCar, Forza.WebServices";
  const std::string notes = "Forza.WebServices.Notification, Forza.WebServices";
  const std::vector<std::pair<std::string, std::string>> methods = {
      {"Logon", user}, {"Logon2", user}, {"GetStringTableInfo", user}, {"GetUserData", user},
      {"GetPermissionsTable", user}, {"StartNewSession", notes}, {"GetPayout", user}, {"Write", user},
      {"WriteRaceStats", user}, {"UpdateProfileCheckpoint", user}, {"ValidateProfileCheckpoint", user},
      {"Anything", "Forza.WebServices.OnlineProfile, Forza.WebServices"},
      {"GetTimeTrials", scores}, {"GetGameOptions", scores}, {"SubmitScore", scores}, {"UploadFile", scores},
      {"DownloadFile", scores}, {"GetBestScores", scores}, {"GetRival", scores}, {"GetRows", scores},
      {"GetRollupRows", scores}, {"NotifyRival", scores},
      {"DownloadContent", store}, {"GetFeaturedFiles", store}, {"GetMostDownloadedFiles", store},
      {"GetTopRatedFiles", store}, {"Create", store}, {"Create", "Forza.WebServices.StorefrontLivery, F"},
      {"Create", "Forza.WebServices.StorefrontTuning, F"}, {"UploadContent", store}, {"GetPageList", store},
      {"GetFileListForPage", store}, {"GetStorefrontFavorites", store}, {"AddFavoriteUser", store},
      {"RemoveFavoriteUser", store}, {"GetStats", store}, {"GetTotalSales", store}, {"QueryOnlineCredit", store},
      {"RetrieveOnlineCredit", store}, {"SetDefaultPage", store}, {"IncrementViews", store},
      {"SearchLayergroupFiles", store}, {"SearchLiveryFiles", "Forza.WebServices.StorefrontLivery, F"},
      {"SearchTuningFiles", "Forza.WebServices.StorefrontTuning, F"}, {"SearchPhotoFiles", "Forza.WebServices.StorefrontPhoto, F"},
      {"SearchReplayFiles", "Forza.WebServices.StorefrontReplay, F"}, {"GetFileHeavyWeightData", store},
      {"Purchase", store}, {"GetFriendsPopulatedStorefrontXUIDs", store},
      {"UploadAuctionTextures", auction}, {"SearchForAuction", auction}, {"GetAuctions", auction},
      {"GetDetails", auction}, {"Create", auction}, {"GetMyAuctions", auction}, {"PlaceBid", auction},
      {"RetrieveCarForAuction", auction}, {"RetrievePaymentForAuctionSold", auction},
      {"RetrievePaymentsForAuctionLost", auction}, {"Cancel", auction}, {"Restart", auction}, {"GetMyBids", auction},
      {"GetGlobalConfig", auction},
      {"CreateClan", clan}, {"GetClanStatus", clan}, {"GetClanMembers", clan}, {"GetClanDetails", clan},
      {"GetClanFullInfo", clan}, {"UploadCarTextures", car}, {"Create", car}, {"GetClubCars", car},
      {"GetCarDetails", car}, {"DownloadSharedCar", car}, {"GetClanHistory", clan}, {"GetUsersToInvite", clan},
      {"InviteToClan", clan}, {"AcceptClanInvite", clan}, {"ChangeClanDetails", clan}, {"ChangeMemberRole", clan},
      {"RemoveFromClan", clan}, {"LeaveClan", clan},
      {"RetrieveForUser", notes}, {"MarkRead", notes}, {"Clear", notes}, {"GetCategories", notes},
      {"SendTextNotification", notes}};

  // valid samples (a few requests made for real first, so the state has files, an auction, a club, laps)
  std::map<std::string, std::string> samples;
  const auto key = [](const std::string& m, const std::string& s) { return m + "|" + s; };
  {
    t10::Xtsw w;
    w.U64(kMe), w.Bytes("Me");
    samples[key("Logon", user)] = samples[key("Logon2", user)] = w.out;
  }
  samples[key("Create", store)] = SampleStoreCreate("LayerGroup", 700, 300, "Mine");
  {
    t10::Xtsw w;
    w.U32(1), w.U32(0), w.U32(300), w.Bytes(std::string(300, 'z'));
    samples[key("UploadContent", store)] = w.out;
  }
  samples[key("UploadAuctionTextures", auction)] = TexturesBlob(SamplePng(64, 32));
  samples[key("Create", auction)] = SampleAuctionCreate(1000, 5000);
  {
    t10::Xtsw w;
    w.U32(1), w.U32(1500);
    samples[key("PlaceBid", auction)] = w.out;
  }
  samples[key("UploadCarTextures", car)] = TexturesBlob("thumb");
  samples[key("Create", car)] = SampleSharedCar();
  {
    t10::Xtsw w;
    w.Bytes("TAG"), w.Bytes("Club name");
    samples[key("CreateClan", clan)] = w.out;
  }
  {
    t10::Xtsw w;
    w.U32(0), w.U32(1001), w.U32(0x42F00000u), w.U16(1), w.U16(345), w.U32(0), w.U8(0), w.U32(0), w.U32(0), w.U32(0);
    w.U8(3), w.U32(500), w.U8(1);
    samples[key("SubmitScore", scores)] = w.out;
  }
  {
    t10::Xtsw w;
    w.U32(0), w.U32(0), w.U32(1001), w.U32(0), w.U32(0), w.U8(0), w.U32(1), w.U32(10);
    samples[key("GetRows", scores)] = w.out;
  }
  {
    t10::Xtsw w;
    w.U64(0x0009000000000F00ull), w.Bytes(std::string("hello\nthere\t\0x", 14));
    samples[key("SendTextNotification", notes)] = w.out;
  }
  {
    t10::Xtsw w;
    w.Bytes("New name"), w.Bytes("New description"), w.U8(1);
    samples[key("ChangeClanDetails", clan)] = w.out;
  }
  for (const auto& [method, service] : methods) {
    const auto it = samples.find(key(method, service));
    if (it == samples.end()) continue;
    t10::Answer answer;
    REQUIRE(Turn10Handle(method, service, it->second, answer));
  }

  for (const auto& [method, service] : methods) {
    const auto sample = samples.find(key(method, service));
    for (int i = 0; i < 10; ++i) {
      std::string params;
      if (i < 4) params = RandomXtsw(rng);
      else if (i < 9) params = Mutate(rng, sample != samples.end() ? sample->second : RandomXtsw(rng));
      else params = RandomBytes(rng, 120);
      t10::Answer answer;
      const bool handled = Turn10Handle(method, service, params, answer);
      FCHECK(handled);
      FCHECK((answer.fail_code == 0 || !answer.fail_message.empty()));
      FCHECK(answer.body.size() < (64u << 20));
      std::lock_guard<std::mutex> lock(t10::g_player_lock);
      t10::g_player = t10::Player{kMe, "Me"};  // a Logon with junk signs in someone else: back to me
    }
  }
  t10::Answer answer;
  CHECK_FALSE(Turn10Handle("NoSuchMethod", "Forza.WebServices.Nothing, F", RandomXtsw(rng), answer));
}

// Bids read from the board: in time order, each beating the last by the step; a read that misses some never lowers
// the top bid; a closed auction never changes; a bid over the cap counts for nothing.
TEST_CASE("Auction bids from the board only ever raise the top", "[online_friends]") {
  Turn10Sandbox sandbox("bids");
  const int64_t now = static_cast<int64_t>(std::time(nullptr));
  {
    std::lock_guard<std::mutex> lock(t10::g_auctions_lock);
    t10::LoadAuctions();
    t10::AuctionRec a;
    a.id = 7, a.open = 1000, a.closing = now + 3600, a.created = now;
    t10::g_auctions.push_back(a);
  }
  using Bid = std::tuple<uint64_t, std::string, uint32_t, int64_t>;
  const auto top = [] {
    std::lock_guard<std::mutex> lock(t10::g_auctions_lock);
    for (const t10::AuctionRec& a : t10::g_auctions)
      if (a.id == 7) return std::make_pair(a.top, a.bids);
    return std::make_pair(0u, 0u);
  };
  const uint64_t b1 = 0x0009000000000B01ull, b2 = 0x0009000000000B02ull;
  online::Turn10AuctionBids(0, 7, {Bid{b1, "One", 1000, now - 30}, Bid{b2, "Two", 1100, now - 20}});
  CHECK(top() == std::make_pair(1100u, 2u));
  online::Turn10AuctionBids(0, 7, {Bid{b1, "One", 1000, now - 30}});  // a read that missed the second bid
  CHECK(top() == std::make_pair(1100u, 2u));
  online::Turn10AuctionBids(0, 7, {Bid{b1, "One", 1000, now - 30}, Bid{b2, "Two", 1100, now - 20},
                                   Bid{b1, "One", t10::kMaxBid + 1u, now - 10}});  // over the cap: ignored
  CHECK(top() == std::make_pair(1100u, 2u));
  {
    std::lock_guard<std::mutex> lock(t10::g_auctions_lock);
    for (t10::AuctionRec& a : t10::g_auctions)
      if (a.id == 7) a.state = 1;  // closed: sold
  }
  online::Turn10AuctionBids(0, 7, {Bid{b1, "One", 1000, now - 30}, Bid{b2, "Two", 1100, now - 20},
                                   Bid{b1, "One", 5000, now - 5}});
  CHECK(top() == std::make_pair(1100u, 2u));
}

// Public players can't fill the disk: one lap per player and event, the fastest kMaxPublicLapsPerEvent kept.
TEST_CASE("Public laps are capped per event", "[online_friends]") {
  Turn10Sandbox sandbox("lapcap");
  const auto events = t10::RivalsEvents();
  const auto open = std::find_if(events.begin(), events.end(), [](const t10::RivalsEvent& e) { return e.category == t10::kOpenTimeAttack; });
  REQUIRE(open != events.end());
  const uint32_t event = open->id;
  const auto lap_ms = [](int k) { return 600000 + k * 1000; };  // player k: 600 s + k
  for (int k = 0; k < int(t10::kMaxPublicLapsPerEvent) + 5; ++k)
    online::Turn10FriendLaps(0x0009000000100000ull + uint64_t(k), "P" + std::to_string(k), "",
                             std::to_string(event) + ":" + std::to_string(lap_ms(k)) + ":123:5:1:1700000000");
  // player 0 again, faster: still one lap of theirs
  online::Turn10FriendLaps(0x0009000000100000ull, "P0", "", std::to_string(event) + ":590000:123:5:1:1700000001");
  std::lock_guard<std::mutex> lock(t10::g_scores_lock);
  size_t on_event = 0, of_player0 = 0;
  float slowest = 0;
  for (const t10::Score& sc : t10::g_scores) {
    if (sc.board != event) continue;
    ++on_event;
    of_player0 += sc.player.xuid == 0x0009000000100000ull;
    slowest = std::max(slowest, sc.Seconds());
  }
  CHECK(on_event == t10::kMaxPublicLapsPerEvent);
  CHECK(of_player0 == 1);
  CHECK(slowest <= float(lap_ms(int(t10::kMaxPublicLapsPerEvent) - 1)) / 1000.0f + 0.01f);  // the slowest 5 went
}

// Text from another game or a meeting point reaches the game's screens and files cleaned (no control characters,
// none of the game's markup braces).
TEST_CASE("Fuzz more: text from others is cleaned", "[online_friends]") {
  const std::string code = online::MakeJoinCode("203.0.113.7", 47624, "12345678123456781234");
  // a meeting point's race list: the host's name
  const auto races = online::ParseRaces("MP1 RACES\n1.2.3.4:5 Sa\x01m{x}\x1b[31m|1|16|" + code + "\n");
  REQUIRE(races.size() == 1);
  CHECK(IsPrintable(races[0].name));
  Turn10Sandbox sandbox("findings");
  const uint64_t friend_id = 0x0009AABBCCDDEE03ull;
  // a friend's storefront list: a file's title
  (void)online::Turn10FriendBlob(friend_id, "Bob", "files", "5 3 LayerGroup 700 1 4 300 1700000000 Ti\x01tle\x1b[31m{x}\n");
  {
    std::lock_guard<std::mutex> lock(t10::g_files_lock);
    REQUIRE(t10::g_friend_lists[friend_id].size() == 1);
    CHECK(IsPrintable(t10::g_friend_lists[friend_id][0].file.title));
  }
  // a club leader's roster: the club's name and description
  online::Turn10SetMyFriendId(0x0009000000ABCDEFull);
  {
    std::lock_guard<std::mutex> lock(t10::g_club_lock);
    t10::Club c;
    c.id = 4242, c.tag = "TAG", c.name = "Club";
    c.members = {{kMe, 3, "Me"}, {friend_id, 1, "Bob"}};
    t10::SaveClub(c);
  }
  (void)online::Turn10FriendBlob(friend_id, "Bob", "club",
                                 "4242\tTAG\tNa\x01me\r\tDe\x1bsc\nself 1 Bob\n" + std::to_string(0x0009000000ABCDEFull) + " 3 Me\n");
  std::lock_guard<std::mutex> lock(t10::g_club_lock);
  const t10::Club c = t10::LoadClub();
  CHECK(IsPrintable(c.name));
  CHECK(IsPrintable(c.description));
}
