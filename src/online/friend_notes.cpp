// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "online/friend_notes.h"

#include <algorithm>
#include <cctype>
#include <cstring>

extern "C" {
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt")
#else
#include <sys/random.h>
#endif

#include <monocypher-ed25519.h>
#include <monocypher.h>
}

namespace fm4_static_recomp::online {
namespace {

constexpr std::string_view kAlphabet = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";  // Crockford base32
constexpr int kCodeBits = 50;
constexpr int kCheckBits = 10;
constexpr size_t kWrap = 52;  // tag (4) + wrapped content key (32) + mac (16)
constexpr size_t kExtraRoom = (kNoteLimit - 27) / kWrap;

Bytes Concat(std::initializer_list<std::pair<const uint8_t*, size_t>> parts) {
  Bytes out;
  for (const auto& [p, n] : parts) out.insert(out.end(), p, p + n);
  return out;
}

const uint8_t* Str(std::string_view s) { return reinterpret_cast<const uint8_t*>(s.data()); }

std::array<uint8_t, 7> Be7(uint64_t v) {
  std::array<uint8_t, 7> out{};
  for (int i = 6; i >= 0; --i, v >>= 8) out[size_t(i)] = uint8_t(v);
  return out;
}

uint64_t CheckOf(uint64_t bits) {
  const auto be = Be7(bits);
  constexpr std::string_view kLabel = "fm4-friend-check";
  const Bytes msg = Concat({{Str(kLabel), kLabel.size()}, {be.data(), be.size()}});
  const Key32 h = Blake2b256(msg.data(), msg.size());
  return ((uint64_t(h[0]) << 8) | h[1]) >> 6;
}

std::string Base32(const uint8_t* value_be, size_t bytes, size_t chars) {
  // value as a big-endian integer, written as `chars` base32 digits (most significant first)
  std::string out(chars, '0');
  std::vector<uint8_t> v(value_be, value_be + bytes);
  for (size_t c = 0; c < chars; ++c) {
    unsigned rem = 0;
    for (uint8_t& b : v) {  // divide by 32
      const unsigned cur = (rem << 8) | b;
      b = uint8_t(cur / 32);
      rem = cur % 32;
    }
    out[chars - 1 - c] = kAlphabet[rem];
  }
  return out;
}

std::optional<std::string> Clean(std::string_view text) {
  std::string out;
  for (char c : text) {
    if (c == ' ' || c == '-' || c == '_') continue;
    if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    if (c == 'I' || c == 'L') c = '1';
    if (c == 'O') c = '0';
    if (c == 'U') c = 'V';
    if (kAlphabet.find(c) == std::string_view::npos) return std::nullopt;
    out += c;
  }
  return out;
}

Bytes Seal(const Key32& key, const std::array<uint8_t, 24>& nonce, const uint8_t* text, size_t size) {
  Bytes out(size + 16);
  crypto_aead_lock(out.data(), out.data() + size, key.data(), nonce.data(), nullptr, 0, text, size);
  return out;  // ciphertext then mac (libsodium's xchacha20poly1305_ietf layout)
}

std::optional<Bytes> Open(const Key32& key, const std::array<uint8_t, 24>& nonce, const uint8_t* sealed, size_t size) {
  if (size < 16) return std::nullopt;
  Bytes out(size - 16);
  if (crypto_aead_unlock(out.data(), sealed + size - 16, key.data(), nonce.data(), nullptr, 0, sealed, size - 16) != 0) {
    return std::nullopt;
  }
  return out;
}

std::optional<Key32> Unwrap(const Identity& me, const Key32& author, const std::array<uint8_t, 24>& nonce,
                            const uint8_t* entries, size_t count, const std::array<uint8_t, 4>& my_tag) {
  for (size_t k = 0; k < count; ++k) {
    const uint8_t* e = entries + k * kWrap;
    if (std::memcmp(e, my_tag.data(), 4) != 0) continue;
    const auto key = Open(PairKey(me, author), nonce, e + 4, 48);
    if (!key || key->size() != 32) return std::nullopt;
    Key32 out{};
    std::copy(key->begin(), key->end(), out.begin());
    return out;
  }
  return std::nullopt;
}

}  // namespace

Bytes SealWith(const Key32& key, const std::array<uint8_t, 24>& nonce, const Bytes& text) {
  return Seal(key, nonce, text.data(), text.size());
}

std::optional<Bytes> OpenWith(const Key32& key, const std::array<uint8_t, 24>& nonce, const Bytes& sealed) {
  return Open(key, nonce, sealed.data(), sealed.size());
}

Identity DerivedIdentity(std::string_view label, const Bytes& data) {
  Bytes m(label.begin(), label.end());
  m.insert(m.end(), data.begin(), data.end());
  return MakeIdentity(Blake2b256(m.data(), m.size()));
}

void SecureRandom(uint8_t* out, size_t size) {
#ifdef _WIN32
  if (BCryptGenRandom(nullptr, out, ULONG(size), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) std::abort();
#else
  for (size_t got = 0; got < size;) {
    const ssize_t n = getrandom(out + got, size - got, 0);
    if (n <= 0) std::abort();
    got += size_t(n);
  }
#endif
}

Key32 Blake2b256(const uint8_t* data, size_t size) {
  Key32 out{};
  crypto_blake2b(out.data(), out.size(), data, size);
  return out;
}

Identity MakeIdentity(const Key32& seed) {
  Identity me;
  me.seed = seed;
  Key32 scratch = seed;  // crypto_ed25519_key_pair wipes the seed it is given
  crypto_ed25519_key_pair(me.secret.data(), me.public_key.data(), scratch.data());
  return me;
}

std::array<uint8_t, 64> Sign(const Identity& me, const uint8_t* message, size_t size) {
  std::array<uint8_t, 64> sig{};
  crypto_ed25519_sign(sig.data(), me.secret.data(), message, size);
  return sig;
}

bool Verify(const Key32& public_key, const std::array<uint8_t, 64>& signature, const uint8_t* message, size_t size) {
  return crypto_ed25519_check(signature.data(), public_key.data(), message, size) == 0;
}

uint64_t FriendCodeBits(const Key32& public_key) {
  const Key32 h = Blake2b256(public_key.data(), public_key.size());
  uint64_t v = 0;
  for (int i = 0; i < 7; ++i) v = (v << 8) | h[size_t(i)];
  return v >> (56 - kCodeBits);
}

std::string FriendCode(const Key32& public_key) {
  const uint64_t bits = FriendCodeBits(public_key);
  const uint64_t value = (bits << kCheckBits) | CheckOf(bits);
  std::array<uint8_t, 8> be{};
  for (int i = 7; i >= 0; --i) be[size_t(i)] = uint8_t(value >> (8 * (7 - i)));
  const std::string t = Base32(be.data(), be.size(), 12);
  return t.substr(0, 4) + "-" + t.substr(4, 4) + "-" + t.substr(8, 4);
}

std::optional<uint64_t> ReadFriendCode(std::string_view text) {
  const auto t = Clean(text);
  if (!t || t->size() != 12) return std::nullopt;
  uint64_t value = 0;
  for (char c : *t) value = value * 32 + kAlphabet.find(c);
  const uint64_t bits = value >> kCheckBits;
  if (CheckOf(bits) != (value & ((1u << kCheckBits) - 1))) return std::nullopt;
  return bits;
}

bool FriendCodeMatches(uint64_t code_bits, const Key32& public_key) { return FriendCodeBits(public_key) == code_bits; }

Key32 PointerSeed(uint64_t code_bits) {
  constexpr std::string_view kLabel = "fm4-friend-pointer";
  const auto be = Be7(code_bits);
  const Bytes msg = Concat({{Str(kLabel), kLabel.size()}, {be.data(), be.size()}});
  return Blake2b256(msg.data(), msg.size());
}

std::string FriendLink(const Key32& public_key) {
  return "fm4friend:" + Base32(public_key.data(), public_key.size(), 52);
}

std::optional<Key32> ReadFriendLink(std::string_view text) {
  while (!text.empty() && (text.front() == ' ')) text.remove_prefix(1);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\r' || text.back() == '\n')) text.remove_suffix(1);
  constexpr std::string_view kPrefix = "fm4friend:";
  if (text.size() < kPrefix.size()) return std::nullopt;
  for (size_t i = 0; i < kPrefix.size(); ++i) {
    if (char(std::tolower(static_cast<unsigned char>(text[i]))) != kPrefix[i]) return std::nullopt;
  }
  const auto t = Clean(text.substr(kPrefix.size()));
  if (!t || t->size() != 52) return std::nullopt;
  // 52 base32 digits = 260 bits: the top 4 must be zero
  std::array<uint8_t, 33> v{};
  for (char c : *t) {
    unsigned carry = unsigned(kAlphabet.find(c));
    for (int i = 32; i >= 0; --i) {
      const unsigned cur = unsigned(v[size_t(i)]) * 32 + carry;
      v[size_t(i)] = uint8_t(cur);
      carry = cur >> 8;
    }
  }
  if (v[0] != 0) return std::nullopt;
  Key32 out{};
  std::copy(v.begin() + 1, v.end(), out.begin());
  return out;
}

std::array<uint8_t, 4> FriendTag(const Key32& public_key) {
  constexpr std::string_view kLabel = "fm4-friend-tag";
  const Bytes msg = Concat({{Str(kLabel), kLabel.size()}, {public_key.data(), public_key.size()}});
  const Key32 h = Blake2b256(msg.data(), msg.size());
  return {h[0], h[1], h[2], h[3]};
}

Key32 PairKey(const Identity& me, const Key32& their_public_key) {
  // X25519 from the ed25519 keys: my scalar = SHA-512(seed)[0..32] (crypto_x25519 clamps it), their point
  // converted from Edwards to Montgomery form.
  uint8_t h[64];
  crypto_sha512(h, me.seed.data(), me.seed.size());
  Key32 their_x{};
  crypto_eddsa_to_x25519(their_x.data(), their_public_key.data());
  Key32 shared{};
  crypto_x25519(shared.data(), h, their_x.data());
  crypto_wipe(h, sizeof(h));
  const Key32& a = std::min(me.public_key, their_public_key);
  const Key32& b = std::max(me.public_key, their_public_key);
  constexpr std::string_view kLabel = "fm4-pair";
  const Bytes msg = Concat({{Str(kLabel), kLabel.size()}, {shared.data(), 32}, {a.data(), 32}, {b.data(), 32}});
  crypto_wipe(shared.data(), shared.size());
  return Blake2b256(msg.data(), msg.size());
}

Bytes EncodePayload(const Payload& payload) {
  std::string out;
  for (const auto& [k, v] : payload) {
    if (k.find('\n') != std::string::npos || k.find('=') != std::string::npos || v.find('\n') != std::string::npos) {
      return {};
    }
    if (!out.empty()) out += '\n';
    out += k + "=" + v;
  }
  return Bytes(out.begin(), out.end());
}

Payload DecodePayload(const Bytes& data) {
  Payload out;
  std::string text(data.begin(), data.end());
  size_t start = 0;
  while (start <= text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    const std::string line = text.substr(start, end - start);
    const size_t eq = line.find('=');
    if (eq != std::string::npos) out.emplace_back(line.substr(0, eq), line.substr(eq + 1));
    start = end + 1;
  }
  return out;
}

std::vector<Bytes> BuildNotes(const Identity& me, const std::vector<Key32>& friends, const Payload& payload,
                              const Key32& content_key, const std::array<uint8_t, 24>& nonce) {
  const Bytes text = EncodePayload(payload);
  const Bytes body = Seal(content_key, nonce, text.data(), text.size());
  std::vector<std::pair<std::array<uint8_t, 4>, Bytes>> wraps;
  wraps.reserve(friends.size());
  for (const Key32& f : friends) wraps.emplace_back(FriendTag(f), Seal(PairKey(me, f), nonce, content_key.data(), 32));
  std::sort(wraps.begin(), wraps.end());
  // as many as fit in the main note, given the index the rest need
  size_t in_main = wraps.size();
  for (;; --in_main) {
    const size_t rest = wraps.size() - in_main;
    const size_t extras = (rest + kExtraRoom - 1) / kExtraRoom;
    const size_t size = 2 + 24 + 1 + 4 * extras + 1 + kWrap * in_main + body.size();
    if (size <= kNoteLimit && extras < 256 && in_main < 256) break;
    if (in_main == 0) return {};  // the payload alone does not fit
  }
  std::vector<std::vector<size_t>> chunks;
  for (size_t i = in_main; i < wraps.size(); i += kExtraRoom) {
    std::vector<size_t> c;
    for (size_t j = i; j < std::min(wraps.size(), i + kExtraRoom); ++j) c.push_back(j);
    chunks.push_back(std::move(c));
  }
  Bytes main = {'P', '2'};
  main.insert(main.end(), nonce.begin(), nonce.end());
  main.push_back(uint8_t(chunks.size()));
  for (const auto& c : chunks) main.insert(main.end(), wraps[c[0]].first.begin(), wraps[c[0]].first.end());
  main.push_back(uint8_t(in_main));
  for (size_t i = 0; i < in_main; ++i) {
    main.insert(main.end(), wraps[i].first.begin(), wraps[i].first.end());
    main.insert(main.end(), wraps[i].second.begin(), wraps[i].second.end());
  }
  main.insert(main.end(), body.begin(), body.end());
  std::vector<Bytes> notes = {std::move(main)};
  for (const auto& c : chunks) {
    Bytes extra = {'E', '1'};
    extra.insert(extra.end(), nonce.begin(), nonce.end());
    extra.push_back(uint8_t(c.size()));
    for (size_t j : c) {
      extra.insert(extra.end(), wraps[j].first.begin(), wraps[j].first.end());
      extra.insert(extra.end(), wraps[j].second.begin(), wraps[j].second.end());
    }
    notes.push_back(std::move(extra));
  }
  return notes;
}

std::optional<Payload> ReadNotes(const Identity& me, const Key32& author, const Bytes& main,
                                 const std::function<std::optional<Bytes>(int)>& fetch_extra) {
  if (main.size() < 28 || main[0] != 'P' || main[1] != '2') return std::nullopt;
  std::array<uint8_t, 24> nonce{};
  std::copy(main.begin() + 2, main.begin() + 26, nonce.begin());
  const size_t extras = main[26];
  size_t pos = 27 + 4 * extras;
  if (main.size() < pos + 1) return std::nullopt;
  const size_t count = main[pos];
  if (main.size() < pos + 1 + kWrap * count) return std::nullopt;
  const uint8_t* entries = main.data() + pos + 1;
  const size_t body_at = pos + 1 + kWrap * count;
  const auto my_tag = FriendTag(me.public_key);
  auto key = Unwrap(me, author, nonce, entries, count, my_tag);
  if (!key && extras) {
    int idx = -1;
    for (size_t i = 0; i < extras; ++i) {
      if (std::memcmp(main.data() + 27 + 4 * i, my_tag.data(), 4) <= 0) idx = int(i);
    }
    if (idx >= 0) {
      if (const auto extra = fetch_extra(idx + 1);
          extra && extra->size() >= 27 && (*extra)[0] == 'E' && (*extra)[1] == '1' &&
          std::equal(nonce.begin(), nonce.end(), extra->begin() + 2) && extra->size() >= 27 + kWrap * (*extra)[26]) {
        key = Unwrap(me, author, nonce, extra->data() + 27, (*extra)[26], my_tag);
      }
    }
  }
  if (!key) return std::nullopt;
  const auto text = Open(*key, nonce, main.data() + body_at, main.size() - body_at);
  if (!text) return std::nullopt;
  return DecodePayload(*text);
}

Bytes RingPacket(const Identity& me, const Key32& to, uint8_t type, const std::string& text) {
  Bytes p = {'F', 'D', type};
  const auto tag = FriendTag(me.public_key);
  p.insert(p.end(), tag.begin(), tag.end());
  std::array<uint8_t, 24> n{};
  SecureRandom(n.data(), n.size());
  p.insert(p.end(), n.begin(), n.end());
  Bytes inner = {type};  // the type sealed too: the open copy alone could be changed on the way
  inner.insert(inner.end(), text.begin(), text.end());
  const Bytes sealed = SealWith(PairKey(me, to), n, inner);
  p.insert(p.end(), sealed.begin(), sealed.end());
  return p;
}

std::optional<Ring> OpenRing(const Identity& me, const std::vector<Key32>& friends, const Bytes& p) {
  if (p.size() < 3 + 4 + 24 + 16 + 1 || p.size() > 512 || p[0] != 'F' || p[1] != 'D') return std::nullopt;
  for (const Key32& k : friends) {
    const auto t = FriendTag(k);
    if (!std::equal(t.begin(), t.end(), p.begin() + 3)) continue;
    std::array<uint8_t, 24> n{};
    std::copy(p.begin() + 7, p.begin() + 31, n.begin());
    const auto text = OpenWith(PairKey(me, k), n, Bytes(p.begin() + 31, p.end()));
    if (!text) continue;  // a tag can be shared by two friends (4 bytes): try the next
    if (text->empty() || (*text)[0] != p[2]) return std::nullopt;  // the open type was changed
    return Ring{k, p[2], std::string(text->begin() + 1, text->end())};
  }
  return std::nullopt;
}

}  // namespace fm4_static_recomp::online
