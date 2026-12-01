// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "online/dht_client.h"

#include <algorithm>
#include <chrono>
#include <deque>
#include <cstring>
#include <limits>
#include <ctime>
#include <fstream>
#include <random>
#include <set>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using SocketHandle = SOCKET;
constexpr SocketHandle kNoSocket = INVALID_SOCKET;
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SocketHandle = int;
constexpr SocketHandle kNoSocket = -1;
#endif

namespace fm4_static_recomp::online {

// --- bencode ------------------------------------------------------------------------------------
BValue BValue::Int(int64_t v) {
  BValue b;
  b.type = Type::kInt;
  b.i = v;
  return b;
}
BValue BValue::Str(std::string v) {
  BValue b;
  b.s = std::move(v);
  return b;
}
BValue BValue::Dict(std::map<std::string, BValue> d) {
  BValue b;
  b.type = Type::kDict;
  b.dict = std::move(d);
  return b;
}
const BValue* BValue::Get(const std::string& key) const {
  if (type != Type::kDict) return nullptr;
  const auto it = dict.find(key);
  return it == dict.end() ? nullptr : &it->second;
}

std::string BEncode(const BValue& v) {
  switch (v.type) {
    case BValue::Type::kInt:
      return "i" + std::to_string(v.i) + "e";
    case BValue::Type::kBytes:
      return std::to_string(v.s.size()) + ":" + v.s;
    case BValue::Type::kList: {
      std::string out = "l";
      for (const auto& x : v.list) out += BEncode(x);
      return out + "e";
    }
    case BValue::Type::kDict: {
      std::string out = "d";
      for (const auto& [k, x] : v.dict) out += BEncode(BValue::Str(k)) + BEncode(x);
      return out + "e";
    }
  }
  return {};
}

namespace {

std::optional<BValue> Parse(const std::string& d, size_t& i, int depth) {
  if (i >= d.size() || depth > 32) return std::nullopt;
  const char c = d[i];
  if (c == 'i') {
    const size_t e = d.find('e', i);
    if (e == std::string::npos || e == i + 1 || e - i > 21) return std::nullopt;
    BValue b;
    b.type = BValue::Type::kInt;
    try {
      b.i = std::stoll(d.substr(i + 1, e - i - 1));
    } catch (...) {
      return std::nullopt;
    }
    i = e + 1;
    return b;
  }
  if (c == 'l' || c == 'd') {
    BValue b;
    b.type = c == 'l' ? BValue::Type::kList : BValue::Type::kDict;
    ++i;
    while (i < d.size() && d[i] != 'e') {
      if (c == 'l') {
        auto x = Parse(d, i, depth + 1);
        if (!x) return std::nullopt;
        b.list.push_back(std::move(*x));
      } else {
        auto k = Parse(d, i, depth + 1);
        if (!k || k->type != BValue::Type::kBytes) return std::nullopt;
        auto x = Parse(d, i, depth + 1);
        if (!x) return std::nullopt;
        b.dict[k->s] = std::move(*x);
      }
    }
    if (i >= d.size()) return std::nullopt;
    ++i;
    return b;
  }
  if (c >= '0' && c <= '9') {
    const size_t colon = d.find(':', i);
    if (colon == std::string::npos || colon - i > 7) return std::nullopt;
    const size_t n = std::stoul(d.substr(i, colon - i));
    if (colon + 1 + n > d.size()) return std::nullopt;
    BValue b = BValue::Str(d.substr(colon + 1, n));
    i = colon + 1 + n;
    return b;
  }
  return std::nullopt;
}

}  // namespace

std::optional<BValue> BDecode(const std::string& data) {
  size_t i = 0;
  auto v = Parse(data, i, 0);
  if (!v || i != data.size()) return std::nullopt;
  return v;
}

// --- SHA-1 (BEP 44 targets only) -------------------------------------------------------------
std::array<uint8_t, 20> Sha1(const uint8_t* data, size_t size) {
  uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
  std::vector<uint8_t> m(data, data + size);
  const uint64_t bits = uint64_t(size) * 8;
  m.push_back(0x80);
  while (m.size() % 64 != 56) m.push_back(0);
  for (int i = 7; i >= 0; --i) m.push_back(uint8_t(bits >> (8 * i)));
  const auto rol = [](uint32_t x, int n) { return (x << n) | (x >> (32 - n)); };
  for (size_t off = 0; off < m.size(); off += 64) {
    uint32_t w[80];
    for (int t = 0; t < 16; ++t) {
      w[t] = uint32_t(m[off + 4 * t]) << 24 | uint32_t(m[off + 4 * t + 1]) << 16 | uint32_t(m[off + 4 * t + 2]) << 8 |
             m[off + 4 * t + 3];
    }
    for (int t = 16; t < 80; ++t) w[t] = rol(w[t - 3] ^ w[t - 8] ^ w[t - 14] ^ w[t - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int t = 0; t < 80; ++t) {
      uint32_t f, k;
      if (t < 20) f = (b & c) | (~b & d), k = 0x5A827999;
      else if (t < 40) f = b ^ c ^ d, k = 0x6ED9EBA1;
      else if (t < 60) f = (b & c) | (b & d) | (c & d), k = 0x8F1BBCDC;
      else f = b ^ c ^ d, k = 0xCA62C1D6;
      const uint32_t temp = rol(a, 5) + f + e + k + w[t];
      e = d, d = c, c = rol(b, 30), b = a, a = temp;
    }
    h[0] += a, h[1] += b, h[2] += c, h[3] += d, h[4] += e;
  }
  std::array<uint8_t, 20> out{};
  for (int i = 0; i < 5; ++i)
    for (int j = 0; j < 4; ++j) out[size_t(4 * i + j)] = uint8_t(h[i] >> (24 - 8 * j));
  return out;
}

std::string MutableSignedPart(const std::string& salt, int64_t seq, const std::string& value) {
  std::string out;
  if (!salt.empty()) out += "4:salt" + BEncode(BValue::Str(salt));
  return out + "3:seqi" + std::to_string(seq) + "e1:v" + BEncode(BValue::Str(value));
}

std::array<uint8_t, 20> MutableTarget(const Key32& public_key, const std::string& salt) {
  std::string m(public_key.begin(), public_key.end());
  m += salt;
  return Sha1(reinterpret_cast<const uint8_t*>(m.data()), m.size());
}

// --- the client ------------------------------------------------------------------------------
namespace {

struct Endpoint {
  uint32_t ip = 0;  // network order
  uint16_t port = 0;
  bool operator<(const Endpoint& o) const { return std::tie(ip, port) < std::tie(o.ip, o.port); }
  bool operator==(const Endpoint& o) const { return ip == o.ip && port == o.port; }
};
using NodeId = std::array<uint8_t, 20>;

constexpr const char* kBootstrap[][2] = {
    {"router.bittorrent.com", "6881"}, {"dht.transmissionbt.com", "6881"}, {"router.utorrent.com", "6881"}};
constexpr size_t kK = 8;

std::string Hex(const uint8_t* p, size_t n) {
  static const char* d = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; ++i) s += d[p[i] >> 4], s += d[p[i] & 15];
  return s;
}
bool FromHex(const std::string& s, uint8_t* out, size_t n) {
  if (s.size() != 2 * n) return false;
  for (size_t i = 0; i < n; ++i) {
    const auto v = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    const int hi = v(s[2 * i]), lo = v(s[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = uint8_t(hi * 16 + lo);
  }
  return true;
}

// XOR distance compare: is a closer to target than b?
bool Closer(const NodeId& a, const NodeId& b, const NodeId& t) {
  for (size_t i = 0; i < 20; ++i) {
    const uint8_t x = a[i] ^ t[i], y = b[i] ^ t[i];
    if (x != y) return x < y;
  }
  return false;
}

double Now() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

}  // namespace

struct DhtClient::Impl {
  std::filesystem::path file;
  SocketHandle sock = kNoSocket;
  NodeId id{};
  std::map<Endpoint, NodeId> table;
  std::map<Endpoint, NodeId> alive;
  std::map<std::string, std::vector<std::pair<Endpoint, NodeId>>> key_holders;  // target hex -> holders
  std::deque<std::string> holder_order;  // key_holders' targets, oldest first (at most kMaxHolderTargets kept)
  std::chrono::steady_clock::time_point saved{};
  bool dirty = false;
  std::mt19937_64 rng{std::random_device{}()};

  static constexpr size_t kMaxHolderTargets = 64;  // the recent targets whose holders a quick read can ask
  static constexpr size_t kMaxAlive = 2000;       // nodes heard from (a warm table needs far fewer)

  // The node file is written at most once a minute (and when the client goes): each lookup only marks it.
  void SaveSoon(DhtClient& client) {
    dirty = true;
    const auto now = std::chrono::steady_clock::now();
    if (now - saved >= std::chrono::seconds(60)) client.Save();
  }
  void RememberHolders(const std::string& target) {
    if (std::find(holder_order.begin(), holder_order.end(), target) == holder_order.end()) holder_order.push_back(target);
    while (holder_order.size() > kMaxHolderTargets) {
      key_holders.erase(holder_order.front());
      holder_order.pop_front();
    }
  }

  void Load() {
    for (auto& b : id) b = uint8_t(rng());
    std::ifstream in(file);
    std::string kind;
    while (in >> kind) {
      if (kind == "id") {
        std::string h;
        in >> h;
        FromHex(h, id.data(), 20);
      } else if (kind == "node" || kind == "near") {
        std::string target, ip, idh;
        unsigned port = 0;
        if (kind == "near") in >> target;
        in >> ip >> port >> idh;
        Endpoint e;
        NodeId nid{};
        if (inet_pton(AF_INET, ip.c_str(), &e.ip) != 1 || !FromHex(idh, nid.data(), 20)) continue;
        e.port = uint16_t(port);
        if (kind == "node") table[e] = nid;
        else {
          key_holders[target].emplace_back(e, nid);
          RememberHolders(target);
        }
      } else {
        std::string rest;
        std::getline(in, rest);
      }
    }
  }

  // One request per (endpoint, args); answers by endpoint. A round ends 0.3 s after the last answer.
  std::map<Endpoint, BValue> Query(const std::vector<std::pair<Endpoint, std::map<std::string, BValue>>>& asks,
                                   const std::string& q, double wait = 0.9) {
    std::map<std::string, Endpoint> tids;
    for (const auto& [e, args] : asks) {
      std::string t(4, '\0');  // a transaction id per ask (4 random bytes: two in one batch all but never match)
      for (char& c : t) c = char(rng());
      tids[t] = e;
      auto a = args;
      a["id"] = BValue::Str(std::string(id.begin(), id.end()));
      const std::string msg = BEncode(BValue::Dict(
          {{"t", BValue::Str(t)}, {"y", BValue::Str("q")}, {"q", BValue::Str(q)}, {"a", BValue::Dict(a)}}));
      sockaddr_in to{};
      to.sin_family = AF_INET;
      to.sin_addr.s_addr = e.ip;
      to.sin_port = htons(e.port);
      sendto(sock, msg.data(), int(msg.size()), 0, reinterpret_cast<sockaddr*>(&to), sizeof(to));
    }
    std::map<Endpoint, BValue> out;
    const double end = Now() + wait;
    double last = 0;
    char buf[4096];
    while (Now() < end && out.size() < tids.size()) {
      if (last && Now() - last > 0.3) break;
      sockaddr_in from{};
      socklen_t len = sizeof(from);
      const int n = int(recvfrom(sock, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&from), &len));
      if (n <= 0) continue;
      const auto d = BDecode(std::string(buf, size_t(n)));
      if (!d) continue;  // strangers on the DHT send all sorts: only well-formed answers count
      const BValue* t = d->Get("t");
      const BValue* y = d->Get("y");
      const BValue* r = d->Get("r");
      if (!t || !y || y->s != "r" || !r || r->type != BValue::Type::kDict) continue;
      const auto it = tids.find(t->s);
      // the answer must come from the node asked (anyone can echo a transaction id they overheard)
      if (it == tids.end() || from.sin_addr.s_addr != it->second.ip || ntohs(from.sin_port) != it->second.port) continue;
      out[it->second] = *r;
      last = Now();
      if (const BValue* rid = r->Get("id"); rid && rid->s.size() == 20) {
        if (alive.size() < kMaxAlive || alive.count(it->second))
          std::copy(rid->s.begin(), rid->s.end(), alive[it->second].begin());
      }
    }
    return out;
  }

  std::map<Endpoint, BValue> QueryAll(const std::vector<Endpoint>& to, const std::string& q,
                                      const std::map<std::string, BValue>& args, double wait = 0.9) {
    std::vector<std::pair<Endpoint, std::map<std::string, BValue>>> asks;
    for (const auto& e : to) asks.emplace_back(e, args);
    return Query(asks, q, wait);
  }

  // A node address worth asking: not this machine, a private network, link-local, multicast or broadcast (a
  // node list naming those would turn lookups against the player's own network).
  static bool PublicIpv4(const uint8_t* a) {
    return !(a[0] == 0 || a[0] == 10 || a[0] == 127 || a[0] >= 224 || (a[0] == 169 && a[1] == 254) ||
             (a[0] == 172 && (a[1] & 0xF0) == 16) || (a[0] == 192 && a[1] == 168) ||
             (a[0] == 100 && (a[1] & 0xC0) == 64));
  }

  static void AddNodes(const BValue& r, std::map<Endpoint, NodeId>& known) {
    const BValue* nodes = r.Get("nodes");
    if (!nodes) return;
    for (size_t i = 0; i + 26 <= nodes->s.size(); i += 26) {
      NodeId nid{};
      std::memcpy(nid.data(), nodes->s.data() + i, 20);
      Endpoint e;
      std::memcpy(&e.ip, nodes->s.data() + i + 20, 4);
      e.port = uint16_t((uint8_t(nodes->s[i + 24]) << 8) | uint8_t(nodes->s[i + 25]));
      if (e.port && PublicIpv4(reinterpret_cast<const uint8_t*>(&e.ip))) known.emplace(e, nid);
    }
  }

  // Iterative get towards target: the closest nodes that answered with a token, and their answers.
  // shortcut (posting only): stop early when last time's holders answer. A read always goes on to today's closest
  // nodes: old holders keep stale copies that would otherwise hide a fresh note for good.
  // shortcut: last time's holders are enough when half of them answer with a value (a put); quick: even with
  // none (a board slot nobody has written: its read comes again in minutes).
  std::vector<std::pair<Endpoint, BValue>> Lookup(const NodeId& target, bool shortcut = false, bool quick = false) {
    std::map<Endpoint, NodeId> known = table;
    std::set<Endpoint> asked;
    std::map<Endpoint, BValue> answered;
    const std::string th = Hex(target.data(), 20);
    const std::map<std::string, BValue> args = {{"target", BValue::Str(std::string(target.begin(), target.end()))}};
    const auto with_token = [&](const Endpoint& e) {
      const auto it = answered.find(e);
      return it != answered.end() && it->second.Get("token") && !it->second.Get("_find_node");
    };
    // last time's holders of this key first: often all a repeat lookup needs
    if (const auto held = key_holders.find(th); held != key_holders.end()) {
      std::vector<Endpoint> to;
      for (const auto& [e, nid] : held->second) to.push_back(e), known.emplace(e, nid);
      for (auto& [e, r] : QueryAll(to, "get", args)) {
        asked.insert(e);
        answered[e] = std::move(r);
      }
      std::vector<std::pair<Endpoint, BValue>> done;
      bool has_value = false;
      for (const auto& [e, r] : answered) {
        if (r.Get("token")) done.emplace_back(e, r), has_value = has_value || r.Get("v");
      }
      if ((shortcut || quick) && done.size() >= kK / 2 && (has_value || quick)) return done;
    }
    if (known.size() < 32) {  // a cold table: the entry points (they answer find_node only)
      std::vector<Endpoint> boot;
      for (const auto& b : kBootstrap) {
        addrinfo hints{}, *res = nullptr;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(b[0], b[1], &hints, &res) == 0 && res) {
          Endpoint e;
          e.ip = reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr.s_addr;
          e.port = uint16_t(std::stoi(b[1]));
          boot.push_back(e);
          freeaddrinfo(res);
        }
      }
      for (const auto& [e, r] : QueryAll(boot, "find_node", args, 2.0)) AddNodes(r, known);
    }
    const auto closest = [&](const auto& pred, size_t n) {
      std::vector<Endpoint> v;
      for (const auto& [e, nid] : known)
        if (pred(e)) v.push_back(e);
      std::sort(v.begin(), v.end(), [&](const Endpoint& a, const Endpoint& b) { return Closer(known[a], known[b], target); });
      if (v.size() > n) v.resize(n);
      return v;
    };
    for (int round = 0; round < 14; ++round) {
      const auto todo = closest([&](const Endpoint& e) { return !asked.count(e); }, 24);
      const auto have = closest(with_token, kK);
      if (todo.empty() || (have.size() >= kK && Closer(known[have.back()], known[todo.front()], target))) break;
      asked.insert(todo.begin(), todo.end());
      auto got = QueryAll(todo, "get", args);
      std::vector<Endpoint> silent;
      for (const auto& e : todo)
        if (!got.count(e)) silent.push_back(e);
      for (auto& [e, r] : QueryAll(silent, "find_node", args, 0.6)) {
        r.dict["_find_node"] = BValue::Int(1);
        got[e] = std::move(r);
      }
      for (auto& [e, r] : got) {
        if (const BValue* rid = r.Get("id"); rid && rid->s.size() == 20) std::copy(rid->s.begin(), rid->s.end(), known[e].begin());
        AddNodes(r, known);
        answered[e] = std::move(r);
      }
    }
    std::vector<std::pair<Endpoint, BValue>> best;
    auto& holders = key_holders[th];
    holders.clear();
    RememberHolders(th);
    for (const auto& e : closest(with_token, kK)) {
      best.emplace_back(e, answered[e]);
      holders.emplace_back(e, known[e]);
    }
    return best;
  }
};

DhtClient::DhtClient(std::filesystem::path table_file) : impl_(std::make_unique<Impl>()) {
  impl_->file = std::move(table_file);
#ifdef _WIN32
  static const bool winsock_ready = [] {
    WSADATA data;
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
  }();
  (void)winsock_ready;
#endif
  impl_->sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
  if (impl_->sock != kNoSocket) {
    sockaddr_in any{};
    any.sin_family = AF_INET;
    bind(impl_->sock, reinterpret_cast<sockaddr*>(&any), sizeof(any));
#ifdef _WIN32
    DWORD ms = 100;
    setsockopt(impl_->sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&ms), sizeof(ms));
#else
    timeval tv{0, 100000};
    setsockopt(impl_->sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
  }
  impl_->Load();
}

DhtClient::~DhtClient() {
  if (impl_->dirty) Save();
  if (impl_->sock != kNoSocket) {
#ifdef _WIN32
    closesocket(impl_->sock);
#else
    close(impl_->sock);
#endif
  }
}

bool DhtClient::ok() const { return impl_->sock != kNoSocket; }

std::optional<Record> DhtClient::Get(const Key32& public_key, const std::string& salt, bool quick) {
  const auto target = MutableTarget(public_key, salt);
  std::optional<Record> best;
  for (const auto& [e, r] : impl_->Lookup(target, false, quick)) {
    const BValue* v = r.Get("v");
    const BValue* sig = r.Get("sig");
    const BValue* seq = r.Get("seq");
    if (!v || !sig || !seq || sig->s.size() != 64 || seq->type != BValue::Type::kInt) continue;
    std::array<uint8_t, 64> s{};
    std::copy(sig->s.begin(), sig->s.end(), s.begin());
    const std::string part = MutableSignedPart(salt, seq->i, v->s);
    if (!Verify(public_key, s, reinterpret_cast<const uint8_t*>(part.data()), part.size())) continue;
    if (!best || seq->i > best->seq) best = Record{seq->i, v->s};
  }
  impl_->SaveSoon(*this);
  return best;
}

int DhtClient::PutFixed(const Identity& me, const std::string& salt, const std::string& value) {
  return PutVersion(me, salt, value, 1);
}

int DhtClient::Put(const Identity& me, const std::string& salt, const std::string& value) {
  return PutVersion(me, salt, value, 0);
}

int DhtClient::PutVersion(const Identity& me, const std::string& salt, const std::string& value, int64_t fixed) {
  if (value.size() > kNoteLimit) return 0;
  const auto nodes = impl_->Lookup(MutableTarget(me.public_key, salt), true);
  // the newest version stored so far, from copies whose signature holds (a node can claim any number)
  int64_t seq = 0;
  for (const auto& [e, r] : nodes) {
    const BValue* v = r.Get("v");
    const BValue* sig = r.Get("sig");
    const BValue* s = r.Get("seq");
    if (!v || !sig || !s || sig->s.size() != 64 || s->type != BValue::Type::kInt || s->i <= seq) continue;
    std::array<uint8_t, 64> signature{};
    std::copy(sig->s.begin(), sig->s.end(), signature.begin());
    const std::string signed_part = MutableSignedPart(salt, s->i, v->s);
    if (Verify(me.public_key, signature, reinterpret_cast<const uint8_t*>(signed_part.data()), signed_part.size()))
      seq = s->i;
  }
  // pinned at the top (a shared key, such as a board slot's, written with the largest number): nothing can follow
  if (seq >= std::numeric_limits<int64_t>::max() - 1) return 0;
  // the version: the time (seconds), so it keeps rising across runs: a stale copy with a higher number left on
  // other nodes by an earlier run must never beat a fresh one
  seq = fixed ? fixed : std::max<int64_t>(seq + 1, int64_t(std::time(nullptr)));
  const std::string part = MutableSignedPart(salt, seq, value);
  const auto sig = Sign(me, reinterpret_cast<const uint8_t*>(part.data()), part.size());
  std::vector<std::pair<Endpoint, std::map<std::string, BValue>>> asks;
  for (const auto& [e, r] : nodes) {
    std::map<std::string, BValue> a = {{"token", *r.Get("token")},
                                       {"k", BValue::Str(std::string(me.public_key.begin(), me.public_key.end()))},
                                       {"v", BValue::Str(value)},
                                       {"seq", BValue::Int(seq)},
                                       {"sig", BValue::Str(std::string(sig.begin(), sig.end()))}};
    if (!salt.empty()) a["salt"] = BValue::Str(salt);
    asks.emplace_back(e, std::move(a));
  }
  const int stored = int(impl_->Query(asks, "put", 1.5).size());  // every put at once, each with its own token
  impl_->SaveSoon(*this);
  return stored;
}

std::optional<std::string> DhtClient::GetChunk(const ChunkId& target) {
  for (const auto& [e, r] : impl_->Lookup(target)) {
    const BValue* v = r.Get("v");
    if (!v) continue;
    const std::string encoded = BEncode(*v);
    if (Sha1(reinterpret_cast<const uint8_t*>(encoded.data()), encoded.size()) != target) continue;  // not it
    if (v->type != BValue::Type::kBytes) continue;
    impl_->SaveSoon(*this);
    return v->s;
  }
  impl_->SaveSoon(*this);
  return std::nullopt;
}

ChunkId DhtClient::PutChunk(const std::string& value, int* stored) {
  const std::string encoded = BEncode(BValue::Str(value));
  const auto target = Sha1(reinterpret_cast<const uint8_t*>(encoded.data()), encoded.size());
  if (stored) *stored = 0;
  if (value.size() > kNoteLimit) return target;
  const auto nodes = impl_->Lookup(target, true);
  std::vector<std::pair<Endpoint, std::map<std::string, BValue>>> asks;
  for (const auto& [e, r] : nodes) {
    const BValue* token = r.Get("token");
    if (!token) continue;
    asks.emplace_back(e, std::map<std::string, BValue>{{"token", *token}, {"v", BValue::Str(value)}});
  }
  const int n = int(impl_->Query(asks, "put", 1.5).size());
  if (stored) *stored = n;
  impl_->SaveSoon(*this);
  return target;
}

void DhtClient::Save() {
  impl_->saved = std::chrono::steady_clock::now();
  impl_->dirty = false;
  if (impl_->file.empty()) return;
  std::error_code ec;
  std::filesystem::create_directories(impl_->file.parent_path(), ec);
  std::ofstream out(impl_->file, std::ios::trunc);
  out << "id " << Hex(impl_->id.data(), 20) << "\n";
  char ip[INET_ADDRSTRLEN];
  size_t n = 0;
  const auto write_node = [&](const char* kind, const std::string& prefix, const Endpoint& e, const NodeId& nid) {
    in_addr a{};
    a.s_addr = e.ip;
    inet_ntop(AF_INET, &a, ip, sizeof(ip));
    out << kind << " " << prefix << ip << " " << e.port << " " << Hex(nid.data(), 20) << "\n";
  };
  for (const auto& [e, nid] : impl_->alive)
    if (n++ < 400) write_node("node", "", e, nid);
  for (const auto& [e, nid] : impl_->table)
    if (!impl_->alive.count(e) && n++ < 400) write_node("node", "", e, nid);
  for (const auto& [t, holders] : impl_->key_holders)
    for (const auto& [e, nid] : holders) write_node("near", t + " ", e, nid);
}

std::unique_ptr<RecordStore> MakeRecordStore(const std::filesystem::path& state_file) {
  switch (ChosenBackend()) {
    case BackendKind::kDht:
      break;  // a hosted backend's store is made here
  }
  return std::make_unique<DhtClient>(state_file);
}

}  // namespace fm4_static_recomp::online
