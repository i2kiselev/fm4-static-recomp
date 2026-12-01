// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "online/presence_service.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <chrono>
#include <fstream>
#include <map>
#include <set>
#include <mutex>
#include <sstream>
#include <thread>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <fmt/format.h>

#include "online/backend.h"
#include "online/key_store.h"
#include "online/turn10_standin.h"
#include "online/board.h"
#include <rex/system/xnet_tunnel.h>
#include "online_play.h"

REXCVAR_DEFINE_BOOL(fm4_online_test_files, false, "Forza Motorsport 4",
                    "Debug: read config/add-friend.txt, remove-friend.txt and invite.txt (the online test tools)");

namespace fm4_static_recomp::online {
namespace {

constexpr const char* kSalt = "fm4-presence";
constexpr const char* kPointerSalt = "fm4-friend-pointer";
constexpr const char* kEnvelopeSalt = "fm4-envelope";
constexpr auto kEnvelopeRepost = std::chrono::minutes(60);

// IP privacy: my notes are NOT stored under my public key (anyone with my friend code could find them and
// sit next to them on the DHT to see who posts). They are signed by a key made from my CIRCLE secret and the day:
// only friends hold the circle secret, so nobody else can even find the notes. Each friend gets the circle secret
// in an ENVELOPE: a small note under a key made from our pair key and the day (only the two of us can make it),
// the secret sealed inside. Who wrote a note is still proven by its content: the per-friend wraps need my real key.
int64_t Day() { return int64_t(std::time(nullptr)) / 86400; }

Bytes DayBytes(int64_t day) {
  Bytes b(8);
  for (int i = 0; i < 8; ++i) b[size_t(i)] = uint8_t(uint64_t(day) >> (56 - 8 * i));
  return b;
}

Identity PresenceKey(const Key32& circle, int64_t day) {
  Bytes d(circle.begin(), circle.end());
  const Bytes db = DayBytes(day);
  d.insert(d.end(), db.begin(), db.end());
  return DerivedIdentity("fm4-presence-key", d);
}

// From the pair key, the SENDER's key and the day: the pair key is the same both ways, so without the sender my
// envelope for a friend and theirs for me would land on the same spot and overwrite each other.
Identity EnvelopeKey(const Key32& pair, const Key32& sender, int64_t day) {
  Bytes d(pair.begin(), pair.end());
  d.insert(d.end(), sender.begin(), sender.end());
  const Bytes db = DayBytes(day);
  d.insert(d.end(), db.begin(), db.end());
  return DerivedIdentity("fm4-envelope-key", d);
}
constexpr auto kRepost = std::chrono::minutes(10);
// A note older than this is a game that closed (DHT notes stay up about 2 hours): shown OFFLINE.
constexpr int64_t kFreshSeconds = 20 * 60;
constexpr auto kPoll = std::chrono::seconds(4);  // a friend's note: an invite shows within a few seconds
constexpr int kReadsPerPass = 4;                 // friends read per pass (each read ~0.3-0.8 s warm)

std::mutex g_mutex;
std::string g_code;
std::vector<FriendState> g_friends;
std::atomic<bool> g_started{false};
std::function<void(const std::string&, const std::string&)> g_invite_handler;  // under g_mutex
std::function<void(const std::string&, std::function<void(bool)>)> g_cant_connect_handler;  // under g_mutex
std::function<bool()> g_cant_connect_cancel;                                                 // under g_mutex
constexpr auto kCantConnectAfter = std::chrono::seconds(30), kCantConnectAgain = std::chrono::seconds(60);
// The doorbell (instant invites): my addresses for the note, friends' addresses from theirs, invites to ring.
std::string g_db_public, g_db_lan;                  // under g_mutex
std::map<Key32, std::vector<std::string>> g_db_addresses;  // under g_mutex
std::vector<Key32> g_db_invites;                     // under g_mutex: rung by the presence thread
std::set<std::string> g_invites_asked;               // under g_mutex: "<friend code>|<join code>", asked once
constexpr uint8_t kRingKeepalive = 1, kRingInvite = 2, kRingPunch = 3, kRingRelayAsk = 4, kRingRelayAt = 5;
// "<time> <event> <ms>" asks a friend for their ghost of that lap; the answer comes in parts:
// "<time> <event> <ms> <part> <parts> <base64 of up to kGhostPart bytes>", kGhostRate a second
constexpr uint8_t kRingGhostAsk = 6, kRingGhostPart = 7;
// "<time> <what>" asks a friend for a blob of their storefront ("files" = their list, "file:<id>" = one file);
// it comes back in parts like a ghost: "<time> <what> <part> <parts> <base64>"
constexpr uint8_t kRingBlobAsk = 8, kRingBlobPart = 9;
// "<time> <notification type> <base64 parameters>": a message (or club notice) for the friend's MESSAGE CENTER
constexpr uint8_t kRingNotice = 10;
constexpr size_t kGhostPart = 300, kGhostMax = 512 * 1024;
constexpr int kGhostRate = 10;  // punch: "<time> <my race address>"
constexpr int64_t kRingLifeSeconds = 120;  // an older (or replayed) invite is refused
constexpr int kRingBudget = 20;            // packets a second from one address; more are dropped unopened

ConnectionCheck g_check;  // under g_mutex
std::atomic<bool> g_checked{false};  // the doorbell's receive thread waits for the check (its STUN answers)

bool InstantInvites() { return rex::cvar::GetFlagByName("fm4_online_instant_invites") != "false"; }

// HIDE MY ADDRESS: only TRUSTED friends (trusted.txt) get my address (doorbell and join code, in their own
// envelope); the others get a join code pointing at a trusted player in my race who carries them (the friend relay).
bool HideAddress() { return rex::cvar::GetFlagByName("fm4_online_hide_address") == "true"; }
std::set<Key32> g_trusted;     // under g_mutex
std::filesystem::path g_dir;   // the config folder (trusted.txt), set once by Run
std::string g_via_code;        // under g_mutex: hiding and hosting: the join code through a trusted helper

std::set<Key32> ReadTrustedFile(const std::filesystem::path& path) {
  std::set<Key32> out;
  std::ifstream in(path);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.size() != 64) continue;
    Key32 k{};
    bool ok = true;
    for (size_t i = 0; i < 32 && ok; ++i) {
      char* end = nullptr;
      const std::string two = line.substr(2 * i, 2);
      k[i] = uint8_t(std::strtoul(two.c_str(), &end, 16));
      ok = end == two.c_str() + 2;
    }
    if (ok) out.insert(k);
  }
  return out;
}

// What only trusted friends get while my address is hidden: my doorbell and my race's direct join code.
Payload TrustedExtras();
// The version of what only trusted friends get ("hv" in my note, which every friend reads): a random token, new
// whenever that changes. A hash of it would let any friend try addresses until one matched. Trusted friends get the
// token inside their sealed envelope, beside what it versions.
std::string ExtrasVersion(const Bytes& encoded) {
  static std::mutex mutex;
  static Bytes basis;
  static std::string token;
  std::lock_guard lock(mutex);
  if (token.empty() || encoded != basis) {
    basis = encoded;
    uint8_t r[8];
    SecureRandom(r, sizeof(r));
    token = fmt::format("{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}{:02x}", r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
  }
  return token;
}

// The doorbell's public address from the STUN server in fm4_online_stun ("host:port"; empty: none), or from a
// second server (the default's twin) to compare: one address and port from both = a router that keeps it.
std::string StunAddress(PeerLink& doorbell, bool second = false) {
  std::string server = rex::cvar::GetFlagByName("fm4_online_stun");
  if (second) {
    if (server != "stun.l.google.com:19302") return {};  // a custom server: no twin known
    server = "stun1.l.google.com:19302";
  }
  const size_t colon = server.rfind(':');
  if (server.empty() || colon == std::string::npos) return {};
  return doorbell.Stun(server.substr(0, colon), uint16_t(std::atoi(server.c_str() + colon + 1)));
}

// The host part of "ip:port" or "[ipv6]:port".
std::string HostOf(const std::string& address_port) {
  const size_t colon = address_port.rfind(':');
  std::string host = colon == std::string::npos ? address_port : address_port.substr(0, colon);
  if (host.size() >= 2 && host.front() == '[' && host.back() == ']') host = host.substr(1, host.size() - 2);
  return host;
}

// A big answer (a blob or ghost, many packets) goes only to an address the friend's own note gives (the host part:
// a strict router may change the port). A copied ask resent from a forged address can't aim it at someone else.
// A friend who hides their address from me gives none: their ask is answered where it came from (once per 30 s).
bool FromFriendsAddress(const Key32& from, const std::string& reply_to) {
  std::lock_guard lock(g_mutex);
  const auto it = g_db_addresses.find(from);
  if (it == g_db_addresses.end() || it->second.empty()) return true;
  const std::string host = HostOf(reply_to);
  return std::any_of(it->second.begin(), it->second.end(), [&](const std::string& a) { return HostOf(a) == host; });
}

// Ask about an invite once, whichever way it came (the doorbell or the note).
void AskInvite(const Key32& from, const std::string& name, const std::string& code, const char* how) {
  if (!ReadJoinCode(code)) {  // only a real join code reaches the box (and, on YES, the settings file)
    REXLOG_WARN("Presence: an invite from {} refused: not a join code", name);
    return;
  }
  std::function<void(const std::string&, const std::string&)> handler;
  {
    std::lock_guard lock(g_mutex);
    if (g_invites_asked.size() > 1000) g_invites_asked.clear();  // (an invite lives 2 minutes: old ones can go)
    if (!g_invites_asked.insert(FriendCode(from) + "|" + code).second) return;
    handler = g_invite_handler;
  }
  REXLOG_INFO("Presence: {} invited me {} (join code {})", name, how, HiddenForLog(code));
  if (handler) handler(name, code);
}
std::optional<Identity> g_identity;               // under g_mutex: signs this player's joins
std::vector<Key32> g_friend_keys;                 // under g_mutex: who may join my race (WHO CAN JOIN: FRIENDS)
struct Request {
  bool add = true;
  std::string text;  // code or link (add)
  std::string name;
  Key32 key{};       // remove
};
std::vector<Request> g_requests;  // under g_mutex
std::map<Key32, std::chrono::steady_clock::time_point> g_invites;  // friends I invited, until when (under g_mutex)
constexpr auto kInviteLife = std::chrono::minutes(5);

// A friend code or link -> the player's key (a code is looked up over the DHT and checked against it).
std::optional<Key32> Resolve(RecordStore& store, const std::string& text) {
  if (const auto link = ReadFriendLink(text)) return link;
  const auto bits = ReadFriendCode(text);
  if (!bits) return std::nullopt;
  const Identity holder = MakeIdentity(PointerSeed(*bits));
  const auto got = store.Get(holder.public_key, "fm4-friend-pointer");
  if (!got || got->value.size() != 32) return std::nullopt;
  Key32 k{};
  std::copy(got->value.begin(), got->value.end(), k.begin());
  if (!FriendCodeMatches(*bits, k)) return std::nullopt;  // a vandal's pointer: not this code's player
  return k;
}

std::string HexOf(const uint8_t* p, size_t n) {
  static const char* d = "0123456789abcdef";
  std::string s;
  for (size_t i = 0; i < n; ++i) s += d[p[i] >> 4], s += d[p[i] & 15];
  return s;
}

bool KeyFromHex(const std::string& s, Key32& out) {
  if (s.size() != 64) return false;
  for (size_t i = 0; i < 32; ++i) {
    const auto v = [](char c) {
      return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    };
    const int hi = v(s[2 * i]), lo = v(s[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = uint8_t(hi * 16 + lo);
  }
  return true;
}

// identity.key / circle.key: made once, kept for good (a friend code never changes), DPAPI-protected (key_store).
std::optional<Identity> LoadIdentity(const std::filesystem::path& file) {
  const auto seed = LoadOrMakeSecret(file);
  if (!seed) return std::nullopt;
  return MakeIdentity(*seed);
}

// ghosts travel as text in sealed doorbell packets
std::string Base64(const std::string& in) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  size_t i = 0;
  for (; i + 2 < in.size(); i += 3) {
    const uint32_t v = uint8_t(in[i]) << 16 | uint8_t(in[i + 1]) << 8 | uint8_t(in[i + 2]);
    out += t[v >> 18], out += t[(v >> 12) & 63], out += t[(v >> 6) & 63], out += t[v & 63];
  }
  if (i + 1 == in.size()) {
    const uint32_t v = uint8_t(in[i]) << 16;
    out += t[v >> 18], out += t[(v >> 12) & 63], out += "==";
  } else if (i + 2 == in.size()) {
    const uint32_t v = uint8_t(in[i]) << 16 | uint8_t(in[i + 1]) << 8;
    out += t[v >> 18], out += t[(v >> 12) & 63], out += t[(v >> 6) & 63], out += '=';
  }
  return out;
}
std::optional<std::string> FromBase64(const std::string& in) {
  std::string out;
  uint32_t v = 0;
  int bits = 0;
  for (const char c : in) {
    int d;
    if (c >= 'A' && c <= 'Z') d = c - 'A';
    else if (c >= 'a' && c <= 'z') d = c - 'a' + 26;
    else if (c >= '0' && c <= '9') d = c - '0' + 52;
    else if (c == '+') d = 62;
    else if (c == '/') d = 63;
    else if (c == '=') break;
    else return std::nullopt;
    v = v << 6 | uint32_t(d), bits += 6;
    if (bits >= 8) bits -= 8, out += char((v >> bits) & 0xFF);
  }
  return out;
}
struct GhostParts {
  int parts = 0;
  std::map<int, std::string> got;
};
std::map<std::string, GhostParts> g_ghost_parts;  // "<friend id> <event> <ms>" -> parts so far (doorbell thread)
std::map<std::string, GhostParts> g_blob_parts;  // "<friend id> <what>" -> parts so far (doorbell thread)
std::set<std::string> g_blobs_received;          // "<friend code> <what>": blobs that came in whole (g_mutex)

// ask a friend for blobs (their storefront list, files) at the addresses their note gave
void AskBlobs(PeerLink& doorbell, const Identity& me, const Key32& to, const std::vector<std::string>& addresses,
              const std::vector<std::string>& what) {
  for (const auto& w : what)
    for (const auto& a : addresses)
      doorbell.Send(a, RingPacket(me, to, kRingBlobAsk, std::to_string(std::time(nullptr)) + " " + w));
}

Payload MyPayload() {
  Payload p = {{"v", "1"}, {"name", rex::cvar::GetFlagByName("user_name")}};
  p.emplace_back("t", std::to_string(std::time(nullptr)));
  // my latest personal bests (friends keep every one they see: their boards fill up over time)
  if (const std::string laps = Turn10MyBestLaps(8); !laps.empty()) p.emplace_back("lp", laps);
  if (const std::string tag = rex::cvar::GetFlagByName("fm4_online_tag"); !tag.empty()) p.emplace_back("tg", tag);
  if (const std::string files = Turn10FilesVersion(); !files.empty()) p.emplace_back("sf", files);
  if (const std::string club = Turn10ClubVersion(); !club.empty()) p.emplace_back("cv", club);  // a club I lead
  if (const std::string cars = Turn10GarageVersion(); !cars.empty()) p.emplace_back("gc", cars);  // club garage
  if (const std::string bought = Turn10MyPurchases(); !bought.empty()) p.emplace_back("pb", bought);  // sales
  const bool hide = HideAddress();
  if (!hide) {
    std::lock_guard lock(g_mutex);
    if (InstantInvites() && !g_db_public.empty()) p.emplace_back("db", g_db_public);
    if (InstantInvites() && !g_db_lan.empty()) p.emplace_back("dl", g_db_lan);
  } else {
    // hidden: the doorbell and direct code go in trusted friends' envelopes; "hv" tells them when to fetch it again
    p.emplace_back("hid", "1");
    p.emplace_back("hv", ExtrasVersion(EncodePayload(TrustedExtras())));
  }
  const HostInfo host = CurrentHostInfo();
  if (!host.code.empty()) {
    p.emplace_back("st", "hosting");
    if (!hide) {
      p.emplace_back("jc", host.friends_code.empty() ? host.code : host.friends_code);
    } else {
      std::lock_guard lock(g_mutex);
      if (!g_via_code.empty()) p.emplace_back("jc", g_via_code);  // none yet: no trusted friend in my race
    }
    // invites: the tags of the friends I invited, while they last
    std::string inv;
    std::lock_guard lock(g_mutex);
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(g_invites, [&](const auto& i) { return i.second < now; });
    for (const auto& [k, until] : g_invites) {
      const auto t = FriendTag(k);
      inv += (inv.empty() ? "" : ",") + HexOf(t.data(), t.size());
    }
    if (!inv.empty()) p.emplace_back("inv", inv);
  } else {
    p.emplace_back("st", "online");
  }
  return p;
}

Payload TrustedExtras() {
  Payload e;
  {
    std::lock_guard lock(g_mutex);
    if (InstantInvites() && !g_db_public.empty()) e.emplace_back("db", g_db_public);
    if (InstantInvites() && !g_db_lan.empty()) e.emplace_back("dl", g_db_lan);
  }
  const HostInfo host = CurrentHostInfo();
  if (!host.code.empty()) e.emplace_back("jc", host.friends_code.empty() ? host.code : host.friends_code);
  return e;
}

std::string Field(const Payload& p, const std::string& key) {
  for (const auto& [k, v] : p)
    if (k == key) return v;
  return {};
}

// on their own thread (the presence loop can spend seconds on DHT lookups; a join can't wait): the race
// socket's address as the internet sees it (host: for the friends' join code; joiner: for the punch request), asked
// every 5 s until known (the address stays out of the log); a joiner that hasn't reached its host asks it to punch
// (every 2 s) and, after 6 s, for a friend relay (every 4 s; with no internet answer, without an address).
void JoinHelp(const Identity me, PeerLink& doorbell) {
  namespace tunnel = rex::system::tunnel;
  auto next_race_stun = std::chrono::steady_clock::now();
  auto next_punch_ask = next_race_stun, next_relay_ask = next_race_stun, joining_since = next_race_stun;
  bool was_joining = false, punch_logged = false, relay_logged = false, home_routes_added = false;
  auto next_cant_connect = next_race_stun, next_via = next_race_stun;
  int via_state = -1;  // logged: -1 nothing yet, 0 waiting for a trusted friend, 1 through one
  std::atomic<bool>* asking = new std::atomic<bool>(false);  // the box is up (lives as long as this thread)
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    if (rex::cvar::GetFlagByName("fm4_online_play") != "true") continue;
    const auto now = std::chrono::steady_clock::now();
    const bool hosting = !CurrentHostInfo().code.empty();
    const bool joining = !hosting && tunnel::Status() == tunnel::Link::kConnecting &&
                         rex::cvar::GetFlagByName("fm4_online_mode") == "join";
    if (joining && !was_joining) joining_since = now, next_cant_connect = now + kCantConnectAfter;
    was_joining = joining;
    if (!joining) punch_logged = relay_logged = false;
    // hiding and hosting: keep a trusted player in my race ready to carry the others; my note's join code
    // points at them (renewed every 20 s; the helper's order lasts 10 minutes)
    if (!hosting || !HideAddress()) {
      std::lock_guard lock(g_mutex);
      g_via_code.clear();
      via_state = -1;
    } else if (now >= next_via) {
      next_via = now + std::chrono::seconds(20);
      std::set<Key32> trusted;
      {
        std::lock_guard lock(g_mutex);
        trusted = g_trusted;
      }
      const auto helper = tunnel::OrderRelayTo(
          [trusted](const uint8_t key[32]) {
            Key32 k{};
            std::copy(key, key + 32, k.begin());
            return trusted.count(k) > 0;
          },
          "");
      std::string code;
      if (const auto me_race = ReadJoinCode(CurrentHostInfo().code)) {
        // a join code holds one port, an IPv4 address and maybe an IPv6 one: the helper as I reach it over IPv6
        // (its own port) when that's how, with its internet IPv4 if known; else its internet IPv4 (it may share my
        // home network), else its address as I see it
        std::string v4, v6;
        uint16_t port = 0;
        for (const std::string& a : helper) {
          const size_t colon = a.rfind(':');
          if (colon == std::string::npos) continue;
          const std::string ip = a.substr(0, colon);
          const auto p = uint16_t(std::atoi(a.c_str() + colon + 1));
          if (ip.find(':') != std::string::npos) {
            if (v6.empty()) v6 = ip, port = p;
          } else if (&a != &helper.front() || v4.empty()) {
            v4 = ip;  // the internet's view (listed second) wins over the home network's
            if (v6.empty()) port = p;
          }
        }
        if (port && (!v4.empty() || !v6.empty()))
          code = MakeJoinCode(v4.empty() ? "0.0.0.0" : v4, port, me_race->secret, v6);
      }
      {
        std::lock_guard lock(g_mutex);
        g_via_code = code;
      }
      if (code.empty()) next_via = now + std::chrono::seconds(3);  // waiting for a trusted friend: look again soon
      if (int(!code.empty()) != via_state) {
        via_state = int(!code.empty());
        REXLOG_INFO("Presence: address hidden: {}", code.empty() ? "no trusted friend in my race yet (others wait)"
                                                                 : "other friends join through a trusted friend");
      }
    }
    const std::string stun = rex::cvar::GetFlagByName("fm4_online_stun");
    // a player in a race who may help (HELP FRIENDS CONNECT) learns its internet address too: a hiding host's join
    // code points at it
    const bool helping = !hosting && tunnel::Status() == tunnel::Link::kConnected &&
                         rex::cvar::GetFlagByName("xnet_help_relay") != "false";
    if ((hosting || joining || helping) && tunnel::MappedAddress().empty() && !stun.empty() && now >= next_race_stun) {
      next_race_stun = now + std::chrono::seconds(5);
      tunnel::AskPublicAddress(stun);
    }
    if (!joining && asking->load()) {
      // through (or stopped) before the player saw the question: take it back
      std::function<bool()> cancel;
      {
        std::lock_guard lock(g_mutex);
        cancel = g_cant_connect_cancel;
      }
      if (cancel && cancel()) asking->store(false);
    }
    if (!joining) {
      home_routes_added = false;
      continue;
    }
    // a friend on my home network: their join code holds their internet address, which many routers won't loop
    // back to a PC behind them; their note's doorbell addresses (home network first) give the same PC's own
    // addresses, so the join tries those too, at the race's port (once per join)
    // (a test's xnet_sim_no_direct means "can't reach the host": it must not be handed the host's home address)
    if (!home_routes_added && rex::cvar::GetFlagByName("xnet_sim_no_direct") != "true") {
      const std::string target = rex::cvar::GetFlagByName("fm4_online_join_code");
      const auto race = ReadJoinCode(target);
      std::vector<FriendState> friends;
      std::map<Key32, std::vector<std::string>> addresses;
      {
        std::lock_guard lock(g_mutex);
        friends = g_friends;
        addresses = g_db_addresses;
      }
      for (const FriendState& f : friends) {
        if (!race || f.join_code.empty() || f.join_code != target) continue;
        for (const std::string& a : addresses[f.public_key]) {
          const size_t colon = a.rfind(':');
          if (colon != std::string::npos) tunnel::AddHostRoute(a.substr(0, colon) + ":" + std::to_string(race->port));
        }
        home_routes_added = true;
      }
    }
    // still not through: the game's own box says why and what to do (YES keeps trying, NO stops)
    if (now >= next_cant_connect && !asking->load()) {
      next_cant_connect = now + kCantConnectAgain;
      const std::string target = rex::cvar::GetFlagByName("fm4_online_join_code");
      std::string host;
      std::function<void(const std::string&, std::function<void(bool)>)> handler;
      {
        std::lock_guard lock(g_mutex);
        handler = g_cant_connect_handler;
        for (const auto& f : g_friends)
          if (!f.join_code.empty() && f.join_code == target) host = f.name;
      }
      if (handler) {
        asking->store(true);
        REXLOG_WARN("Presence: a join is not through after {} s: asked the player", int(std::chrono::duration_cast<std::chrono::seconds>(now - joining_since).count()));
        handler(host, [asking](bool) { asking->store(false); });
      }
    }
    const std::string mine = tunnel::MappedAddress();
    const bool punch = !mine.empty() && now >= next_punch_ask;
    const bool relay = now - joining_since >= std::chrono::seconds(6) && now >= next_relay_ask;
    if (!punch && !relay) continue;
    if (punch) next_punch_ask = now + std::chrono::seconds(2);
    if (relay) next_relay_ask = now + std::chrono::seconds(4);
    const std::string target = rex::cvar::GetFlagByName("fm4_online_join_code");
    std::vector<FriendState> friends;
    std::map<Key32, std::vector<std::string>> addresses;
    {
      std::lock_guard lock(g_mutex);
      friends = g_friends;
      addresses = g_db_addresses;
    }
    for (const FriendState& f : friends) {
      if (f.join_code.empty() || f.join_code != target) continue;
      const std::string text = std::to_string(std::time(nullptr)) + " " + mine;
      const auto& to = addresses[f.public_key];
      if (to.empty()) continue;  // no doorbell for them (their address is hidden from me): nothing to ask
      if (punch) {
        for (const auto& a : to) doorbell.Send(a, RingPacket(me, f.public_key, kRingPunch, text));
        if (!punch_logged) REXLOG_INFO("Presence: asked {} to punch toward this game", f.name);
        punch_logged = true;
      }
      if (relay) {
        for (const auto& a : to) doorbell.Send(a, RingPacket(me, f.public_key, kRingRelayAsk, text));
        if (!relay_logged) REXLOG_INFO("Presence: still can't reach {}: asked for a friend relay", f.name);
        relay_logged = true;
      }
    }
  }
}

// The online test tools' request files (fm4_online_test_files): config\add-friend.txt (code and name per line),
// remove-friend.txt and invite.txt (one friend name per line), each read once and deleted.
void ReadTestRequests(const std::filesystem::path& dir, std::vector<Request>& todo) {
  if (std::ifstream in; (in.open(dir / "add-friend.txt"), in)) {
    std::string line;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      std::istringstream f(line);
      Request r;
      f >> r.text;
      std::getline(f >> std::ws, r.name);
      if (!r.text.empty()) todo.push_back(r);
    }
    in.close();
    std::error_code rm;
    std::filesystem::remove(dir / "add-friend.txt", rm);
  }
  // config\remove-friend.txt (tests): one friend name per line, removed as the ONLINE tab's X does
  if (std::ifstream in; (in.open(dir / "remove-friend.txt"), in)) {
    std::string line;
    std::vector<std::string> names;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (!line.empty()) names.push_back(line);
    }
    in.close();
    std::error_code rm;
    std::filesystem::remove(dir / "remove-friend.txt", rm);
    for (const auto& [k, name] : ReadFriendsFile(dir / "friends.txt"))
      if (std::find(names.begin(), names.end(), name) != names.end()) todo.push_back(Request{false, {}, {}, k});
  }
  // config\invite.txt (tests): one friend name per line, invited as the ONLINE tab's A does
  if (std::ifstream in; (in.open(dir / "invite.txt"), in)) {
    std::string line;
    std::vector<std::string> names;
    while (std::getline(in, line)) {
      if (!line.empty() && line.back() == '\r') line.pop_back();
      if (!line.empty()) names.push_back(line);
    }
    in.close();
    std::error_code rm;
    std::filesystem::remove(dir / "invite.txt", rm);
    for (const auto& [k, name] : ReadFriendsFile(dir / "friends.txt")) {
      if (std::find(names.begin(), names.end(), name) == names.end()) continue;
      RequestInvite(k);
      REXLOG_INFO("Presence: invited {}", name);
    }
  }
}

// The doorbell's receive thread: rings from friends (invites, messages and club notices, blob and ghost asks and
// their parts, relay and punch requests), each checked (budget, seal, age) before anything is done with it.
void ServeDoorbell(const Identity me_copy) {
  static PeerLink& doorbell = DefaultPeerLink();
  // a budget per sender and in total, checked before any lookup or decryption
  std::map<std::string, int> counts;
  int total = 0;
  auto window = std::chrono::steady_clock::now();
  for (;;) {
    if (!g_checked) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      continue;
    }
    const auto got = doorbell.Receive(1000);
    if (!got) continue;
    const auto at = std::chrono::steady_clock::now();
    if (at - window >= std::chrono::seconds(1)) {
      counts.clear();
      total = 0;
      window = at;
    }
    if (++total > 50 * kRingBudget || ++counts[got->first] > kRingBudget) continue;
    std::vector<Key32> keys;
    std::vector<FriendState> named;
    {
      std::lock_guard lock(g_mutex);
      keys = g_friend_keys;
      named = g_friends;
    }
    const auto ring = OpenRing(me_copy, keys, got->second);
    if (!ring) continue;  // not from a friend, or not sealed by them: ignored
    const Key32 from = ring->from;
    if (HideAddress()) {
      // hidden: only trusted friends talk to my doorbell (any answer would show them my address)
      std::lock_guard lock(g_mutex);
      if (!g_trusted.count(from)) continue;
    }
    std::string name = FriendCode(from);
    for (const auto& f : named)
      if (f.public_key == from) name = f.name;
    const std::string* text = &ring->text;
    const uint8_t type = ring->type;
    // the body: "<unix time> <join code>"; an old or replayed ring is refused
    const std::string& body = *text;
    const size_t space = body.find(' ');
    if (type < kRingInvite || type > kRingNotice || space == std::string::npos) continue;
    const int64_t sent = std::atoll(body.substr(0, space).c_str());
    if (std::llabs(int64_t(std::time(nullptr)) - sent) > kRingLifeSeconds) {
      REXLOG_WARN("Presence: an old ring from {} was refused", name);
      continue;
    }
    if (type == kRingNotice) {
      // a friend's message or club notice: to my MESSAGE CENTER (once: the same packet comes to each of
      // my addresses)
      unsigned ntype = 0;
      int used = 0;
      if (std::sscanf(body.c_str() + space + 1, "%u %n", &ntype, &used) != 1) continue;
      // (kept as long as a ring is valid: an older copy is refused above anyway)
      static std::map<std::string, int64_t> seen;
      const int64_t heard = int64_t(std::time(nullptr));
      if (seen.size() > 256)
        std::erase_if(seen, [&](const auto& e) { return e.second < heard - kRingLifeSeconds; });
      if (!seen.emplace(FriendCode(from) + body, heard).second) continue;
      const auto params = FromBase64(body.substr(space + 1 + size_t(used)));
      // what one game sends another: a message, club invitation / removal / leaving / joining
      const bool known = ntype == 256 || ntype == 1281 || ntype == 1283 || ntype == 1286 || ntype == 1287;
      if (params && params->size() <= 400 && known) Turn10Deliver(PlayerIdFromKey(from), name, ntype, *params);
      continue;
    }
    if (type == kRingBlobAsk) {
      // a friend wants a blob of my storefront: sent once (per 30 s) in parts
      const std::string what = body.substr(space + 1);
      if (what.empty() || what.size() > 40 || what.find(' ') != std::string::npos) continue;
      if (!FromFriendsAddress(from, got->first)) continue;  // only to where their note says they are
      static std::map<std::string, std::chrono::steady_clock::time_point> sending;
      if (sending.size() > 256)  // only the last minute's sends matter (the 30 s rule)
        std::erase_if(sending, [&](const auto& e) { return at - e.second > std::chrono::minutes(1); });
      static std::set<std::string> deferred;  // asked again inside the 30 s: sent once when it ends (not dropped)
      static std::mutex deferred_mutex;        // the sender threads take their key out
      const std::string key = FriendCode(from) + " " + what;
      auto& last = sending[key];
      std::chrono::milliseconds wait{0};
      if (last != std::chrono::steady_clock::time_point{} && at - last < std::chrono::seconds(30)) {
        {
          std::lock_guard lock(deferred_mutex);
          if (!deferred.insert(key).second) continue;  // one send pending already
        }
        wait = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::seconds(30) - (at - last));
        last = at + wait;
      } else {
        last = at;
      }
      const std::string reply_to = got->first;
      const Identity me_send = me_copy;
      std::thread([me_send, from, reply_to, what, name, wait, key] {  // doorbell: a static
        if (wait.count()) {
          std::this_thread::sleep_for(wait);
          std::lock_guard lock(deferred_mutex);
          deferred.erase(key);
        }
        const std::string blob = Turn10Blob(what);  // as it is when sent (a change made meanwhile goes too)
        if (blob.empty() || blob.size() > kGhostMax) return;
        const int parts = int((blob.size() + kGhostPart - 1) / kGhostPart);
        for (int i = 0; i < parts; ++i) {
          const std::string text = fmt::format("{} {} {} {} {}", std::time(nullptr), what, i, parts,
                                               Base64(blob.substr(size_t(i) * kGhostPart, kGhostPart)));
          doorbell.Send(reply_to, RingPacket(me_send, from, kRingBlobPart, text));
          std::this_thread::sleep_for(std::chrono::milliseconds(1000 / kGhostRate));
        }
        REXLOG_INFO("Presence: sent {} my {} ({} parts)", name, what, parts);
      }).detach();
      continue;
    }
    if (type == kRingBlobPart) {
      // a part of a friend's blob; complete: to the stand-in, then ask for what it wants next
      char what_buf[48] = {};
      int part = 0, parts = 0, used = 0;
      if (std::sscanf(body.c_str() + space + 1, "%40s %d %d %n", what_buf, &part, &parts, &used) != 3 || parts <= 0 ||
          part < 0 || part >= parts || size_t(parts) * kGhostPart > kGhostMax)
        continue;
      const auto data = FromBase64(body.substr(space + 1 + size_t(used)));
      if (!data || data->size() > kGhostPart) continue;
      const uint64_t id = PlayerIdFromKey(from);
      const std::string what = what_buf;
      const std::string slot = fmt::format("{} {}", id, what);
      GhostParts& g = g_blob_parts[slot];
      if (g.parts != parts) g = GhostParts{parts, {}};
      g.got[part] = *data;
      if (int(g.got.size()) == parts) {
        std::string blob;
        for (const auto& [i, d] : g.got) blob += d;
        g_blob_parts.erase(slot);
        {
          std::lock_guard lock(g_mutex);
          g_blobs_received.insert(FriendCode(from) + " " + what);  // asked for no more (until its version moves)
        }
        const std::vector<std::string> next = Turn10FriendBlob(id, name, what, blob);
        std::vector<std::string> to{got->first};
        AskBlobs(doorbell, me_copy, from, to, next);
      }
      continue;
    }
    if (type == kRingGhostAsk) {
      // a friend wants the ghost of one of my noted laps: sent in parts, at kGhostRate a second
      unsigned event = 0;
      long long ms = 0;
      if (std::sscanf(body.c_str() + space + 1, "%u %lld", &event, &ms) != 2) continue;
      if (!FromFriendsAddress(from, got->first)) continue;  // only to where their note says they are
      // the ask comes to each of my addresses (public, LAN): answer it once
      static std::map<std::string, std::chrono::steady_clock::time_point> sending;
      if (sending.size() > 256)
        std::erase_if(sending, [&](const auto& e) { return at - e.second > std::chrono::minutes(1); });
      auto& last = sending[fmt::format("{} {} {}", FriendCode(from), event, ms)];
      if (last != std::chrono::steady_clock::time_point{} && at - last < std::chrono::seconds(30)) continue;
      last = at;
      const std::string ghost = Turn10MyGhost(event, ms);
      if (ghost.empty() || ghost.size() > kGhostMax) continue;
      const std::string reply_to = got->first;
      const Identity me_send = me_copy;
      std::thread([me_send, from, reply_to, event, ms, ghost, name] {  // doorbell: a static
        const int parts = int((ghost.size() + kGhostPart - 1) / kGhostPart);
        for (int i = 0; i < parts; ++i) {
          const std::string text = fmt::format("{} {} {} {} {} {}", std::time(nullptr), event, ms, i, parts,
                                               Base64(ghost.substr(size_t(i) * kGhostPart, kGhostPart)));
          doorbell.Send(reply_to, RingPacket(me_send, from, kRingGhostPart, text));
          std::this_thread::sleep_for(std::chrono::milliseconds(1000 / kGhostRate));
        }
        REXLOG_INFO("Presence: sent {} my ghost for event {} ({} parts)", name, event, parts);
      }).detach();
      continue;
    }
    if (type == kRingGhostPart) {
      // a part of a friend's ghost (for a lap of theirs I asked about)
      unsigned event = 0;
      long long ms = 0;
      int part = 0, parts = 0, used = 0;
      if (std::sscanf(body.c_str() + space + 1, "%u %lld %d %d %n", &event, &ms, &part, &parts, &used) != 4 ||
          parts <= 0 || part < 0 || part >= parts || size_t(parts) * kGhostPart > kGhostMax)
        continue;
      const auto data = FromBase64(body.substr(space + 1 + size_t(used)));
      if (!data || data->size() > kGhostPart) continue;
      const uint64_t id = PlayerIdFromKey(from);
      const std::string slot = fmt::format("{} {} {}", id, event, ms);
      GhostParts& g = g_ghost_parts[slot];
      if (g.parts != parts) g = GhostParts{parts, {}};
      g.got[part] = *data;
      if (int(g.got.size()) == parts) {
        std::string ghost;
        for (const auto& [i, d] : g.got) ghost += d;
        g_ghost_parts.erase(slot);
        Turn10FriendGhost(id, event, ms, ghost);
      }
      continue;
    }
    if (type == kRingRelayAsk) {
      // a friend still can't reach my race: a player already in it carries them (if one can); the
      // friend is told where that player is
      if (CurrentHostInfo().code.empty()) continue;
      const std::string helper = rex::system::tunnel::OrderRelay(body.substr(space + 1));
      if (helper.empty()) continue;
      // to where the ask came from (the friend's doorbell, sealed by them), then any address their note gave
      std::vector<std::string> to{got->first};
      {
        std::lock_guard lock(g_mutex);
        for (const auto& a : g_db_addresses[from])
          if (a != got->first) to.push_back(a);
      }
      const std::string reply = std::to_string(std::time(nullptr)) + " " + helper;
      for (const auto& a : to) doorbell.Send(a, RingPacket(me_copy, from, kRingRelayAt, reply));
      static std::atomic<int> logged{0};
      if (logged++ < 5) REXLOG_INFO("Presence: asked a player in my race to carry {}", name);
      continue;
    }
    if (type == kRingRelayAt) {
      // my host says another player in its race will carry me: try the host through them too
      if (rex::system::tunnel::Status() != rex::system::tunnel::Link::kConnecting) continue;
      rex::system::tunnel::AddHostRoute(body.substr(space + 1));
      static std::atomic<int> logged{0};
      if (logged++ < 5) REXLOG_INFO("Presence: {}'s race will carry this game through another player", name);
      continue;
    }
    if (type == kRingPunch) {
      // a friend joining my race from behind a router: packets from my race socket to theirs open my
      // router for their join (only friends can ask, and only while I host)
      if (CurrentHostInfo().code.empty()) continue;
      for (int i = 0; i < 3; ++i) rex::system::tunnel::Punch(body.substr(space + 1));
      static std::atomic<int> logged{0};
      if (logged++ < 5) REXLOG_INFO("Presence: punched toward {}'s race socket", name);
      continue;
    }
    AskInvite(from, name, body.substr(space + 1), "by doorbell");
  }
}

void Run(std::filesystem::path dir) {
  {
    std::lock_guard lock(g_mutex);
    g_dir = dir;
    g_trusted = ReadTrustedFile(dir / "trusted.txt");
  }
  const auto me = LoadIdentity(dir / "identity.key");
  if (!me) {
    REXLOG_ERROR("Presence: cannot keep {}", (dir / "identity.key").string());
    return;
  }
  {
    std::lock_guard lock(g_mutex);
    g_code = FriendCode(me->public_key);
    g_identity = *me;
  }
  Turn10SetMyFriendId(PlayerIdFromKey(me->public_key));  // the id friends and the public board know me by
  REXLOG_INFO("Presence: my friend code {} (link {})", FriendCode(me->public_key), FriendLink(me->public_key));  // both public: what a player shares
  // circle.key: made once (like identity.key); friends get it in envelopes
  Key32 circle{};
  {
    const auto c = LoadIdentity(dir / "circle.key");
    if (!c) {
      REXLOG_ERROR("Presence: cannot keep {}", (dir / "circle.key").string());
      return;
    }
    circle = c->seed;
  }
  std::map<Key32, std::pair<int64_t, Key32>> circles;
  Bytes last_extras;                         // my trusted extras, as last put in envelopes
  std::set<Key32> last_trusted;
  std::map<Key32, Payload> their_extras;     // what a hiding friend's envelope gave me (I'm trusted)
  std::map<Key32, std::string> extras_seen;  // its version ("hv"), and the version last fetched for
  std::map<Key32, std::string> extras_tried;  // a friend's circle secret, by the day it was read for
  std::map<Key32, std::chrono::steady_clock::time_point> next_envelope;
  std::map<Key32, std::chrono::steady_clock::time_point> envelope_read;
  int64_t posted_day = 0;
  // nothing goes on the network (no socket, no DHT, no board) until ONLINE PLAY is first turned on
  while (rex::cvar::GetFlagByName("fm4_online_play") != "true") std::this_thread::sleep_for(std::chrono::seconds(1));
  const std::unique_ptr<RecordStore> owned = MakeRecordStore(dir / "dhtnodes.txt");
  RecordStore& store = *owned;
  {
    const Identity board_me = *me;
    std::thread([dir, board_me] { board::Run(dir, board_me); }).detach();  // the public board
  }
  // the doorbell: its public address (STUN) and LAN address go in my note; a thread answers rings
  static PeerLink& doorbell = DefaultPeerLink();  // static: the receive and send threads use it too
  bool doorbell_checked = false;  // the STUN check: once, when instant invites are on
  if (doorbell.ok()) {
    const auto adapters = NetworkAdapters();
    const std::string lan = adapters.empty() ? std::string() : adapters.front().address + ":" + std::to_string(doorbell.port());
    {
      std::lock_guard lock(g_mutex);
      g_db_lan = lan;
    }
    const Identity me_copy = *me;
    std::thread([me_copy] { ServeDoorbell(me_copy); }).detach();
  }
  if (doorbell.ok()) {
    const Identity me_copy = *me;
    std::thread([me_copy] { JoinHelp(me_copy, doorbell); }).detach();
  }
  auto next_keepalive = std::chrono::steady_clock::now();
  std::filesystem::file_time_type friends_time{};
  std::vector<std::pair<Key32, std::string>> friends;
  std::map<Key32, FriendState> states;
  std::map<Key32, std::chrono::steady_clock::time_point> next_read;
  Bytes last_payload;
  std::vector<Key32> last_friend_keys;  // my note is re-posted when the list itself changes
  auto next_post = std::chrono::steady_clock::now();
  auto next_pointer = std::chrono::steady_clock::now();
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
    if (rex::cvar::GetFlagByName("fm4_online_play") != "true" || !store.ok()) continue;
    const auto now = std::chrono::steady_clock::now();
    // requests: from the UI, or config\add-friend.txt (tests, with fm4_online_test_files)
    std::vector<Request> todo;
    {
      std::lock_guard lock(g_mutex);
      todo.swap(g_requests);
    }
    if (REXCVAR_GET(fm4_online_test_files)) ReadTestRequests(dir, todo);
    for (const Request& r : todo) {
      auto list = ReadFriendsFile(dir / "friends.txt");
      if (r.add) {
        const auto k = Resolve(store, r.text);
        if (!k) {
          REXLOG_WARN("Presence: no player found for {}", r.text);
          continue;
        }
        if (*k == me->public_key) {
          REXLOG_WARN("Presence: {} is this player's own code", r.text);
          continue;
        }
        const std::string name = r.name.empty() ? FriendCode(*k) : r.name;
        bool known = false;
        for (auto& [fk, fname] : list)
          if (fk == *k) fname = name, known = true;
        if (!known) list.emplace_back(*k, name);
        WriteFriendsFile(dir / "friends.txt", list);
        REXLOG_INFO("Presence: added {} ({})", name, FriendCode(*k));
      } else {
        std::erase_if(list, [&](const auto& f) { return f.first == r.key; });
        WriteFriendsFile(dir / "friends.txt", list);
        states.erase(r.key);
        next_read.erase(r.key);
        REXLOG_INFO("Presence: removed {}", FriendCode(r.key));
        // a last note under the OLD key, sealed only to the friends kept and marked "moved": the removed friend
        // can't open it (they see me offline at once, not for the 20 minutes my last note stays fresh), the others
        // fetch their new envelope straight away
        {
          std::vector<Key32> kept;
          for (const auto& [fk, fname] : list) kept.push_back(fk);
          Payload moved = MyPayload();
          moved.emplace_back("mv", "1");
          Key32 content_key{};
          std::array<uint8_t, 24> nonce{};
          SecureRandom(content_key.data(), content_key.size());
          SecureRandom(nonce.data(), nonce.size());
          const auto notes = BuildNotes(*me, kept, moved, content_key, nonce);
          const Identity old_key = PresenceKey(circle, Day());
          for (size_t i = 0; i < notes.size(); ++i) {
            const std::string salt = i == 0 ? kSalt : std::string(kSalt) + "-" + std::to_string(i);
            store.Put(old_key, salt, std::string(notes[i].begin(), notes[i].end()));
          }
        }
        // a new circle secret: the removed friend's copy finds nothing from now on; the others get new envelopes
        std::error_code rm;
        std::filesystem::remove(dir / "circle.key", rm);
        if (const auto c = LoadIdentity(dir / "circle.key")) {
          circle = c->seed;
          next_envelope.clear();
          posted_day = 0;  // re-post my note under the new key at once
          REXLOG_INFO("Presence: made a new circle secret (a friend was removed)");
        }
      }
    }
    // friends.txt, re-read when it changes
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(dir / "friends.txt", ec);
    if (!ec && t != friends_time) {
      friends_time = t;
      friends = ReadFriendsFile(dir / "friends.txt");
      {
        std::lock_guard lock(g_mutex);
        g_trusted = ReadTrustedFile(dir / "trusted.txt");
      }
      REXLOG_INFO("Presence: {} friend{} in friends.txt", friends.size(), friends.size() == 1 ? "" : "s");
      for (const auto& [k, name] : friends) {
        states[k].public_key = k;
        states[k].name = name;
        next_read.emplace(k, now);
      }
    }
    // my note: when it changes, or every 30 minutes
    const Payload payload = MyPayload();
    Payload without_time;
    for (const auto& f : payload)
      if (f.first != "t") without_time.push_back(f);
    const Bytes encoded = EncodePayload(without_time);
    const int64_t day = Day();
    // what trusted friends get while my address is hidden; a change goes out to them at once
    Bytes extras;
    if (HideAddress()) {
      Payload e = TrustedExtras();
      e.emplace_back("hv", ExtrasVersion(EncodePayload(e)));  // the version my note shows, for trusted friends to match
      extras = EncodePayload(e);
    }
    std::set<Key32> trusted;
    {
      std::lock_guard lock(g_mutex);
      trusted = g_trusted;
    }
    if (extras != last_extras || trusted != last_trusted) {
      last_extras = extras;
      last_trusted = trusted;
      for (const auto& [k, name] : friends) next_envelope[k] = now;
    }
    // envelopes: each friend's copy of my circle secret, when the day or the list changes, and hourly
    for (const auto& [k, name] : friends) {
      auto& when = next_envelope[k];
      if (now < when && posted_day == day) continue;
      when = now + kEnvelopeRepost;
      const Key32 pair = PairKey(*me, k);
      std::array<uint8_t, 24> n{};
      SecureRandom(n.data(), n.size());
      Bytes value(n.begin(), n.end());
      // the envelope holds today's note PUBLIC key: friends can find and check my note, never sign one
      const Key32 note_public = PresenceKey(circle, day).public_key;
      Bytes inside(note_public.begin(), note_public.end());
      if (trusted.count(k)) inside.insert(inside.end(), extras.begin(), extras.end());  // hidden from the others
      const Bytes sealed = SealWith(pair, n, inside);
      value.insert(value.end(), sealed.begin(), sealed.end());
      store.Put(EnvelopeKey(pair, me->public_key, day), kEnvelopeSalt, std::string(value.begin(), value.end()));
    }
    const bool new_day = posted_day != day;  // (or a new circle secret)
    posted_day = day;
    std::vector<Key32> friend_keys;
    for (const auto& [k, name] : friends) friend_keys.push_back(k);
    if (encoded != last_payload || friend_keys != last_friend_keys || now >= next_post || new_day) {
      std::vector<Key32> keys;
      for (const auto& [k, name] : friends) keys.push_back(k);
      Key32 content_key{};
      std::array<uint8_t, 24> nonce{};
      SecureRandom(content_key.data(), content_key.size());
      SecureRandom(nonce.data(), nonce.size());
      const auto notes = BuildNotes(*me, keys, payload, content_key, nonce);
      int stored = 0;
      for (size_t i = 0; i < notes.size(); ++i) {
        const std::string salt = i == 0 ? kSalt : std::string(kSalt) + "-" + std::to_string(i);
        stored += store.Put(PresenceKey(circle, day), salt, std::string(notes[i].begin(), notes[i].end())) > 0;
      }
      REXLOG_INFO("Presence: posted my note ({}, {} friend{}, {} of {} parts stored)", Field(payload, "st"),
                  keys.size(), keys.size() == 1 ? "" : "s", stored, notes.size());
      last_payload = encoded;
      last_friend_keys = friend_keys;
      next_post = now + kRepost;
    }
    // the friend-code pointer (code -> my key), whenever online play is on, so a friend can add me by my short
    // code straight away. Always version 1 (it never changes), so someone holding my code learns nothing from
    // watching it: it says nothing about when I'm online. Links need no pointer.
    if (now >= next_pointer) {
      const Identity holder = MakeIdentity(PointerSeed(FriendCodeBits(me->public_key)));
      const int n = store.PutFixed(holder, kPointerSalt, std::string(me->public_key.begin(), me->public_key.end()));
      REXLOG_INFO("Presence: friend code pointer stored by {} nodes", n);
      next_pointer = now + kRepost;
    }
    // the doorbell: invites rung at once (twice, in case one is lost), keepalives every 15 s to friends I know;
    // nothing at all with instant invites off (my address then stays out of my note)
    if (doorbell.ok() && !doorbell_checked) {
      // the connection check: once, with online play on; the address stays out of the log
      doorbell_checked = true;
      const std::string pub = StunAddress(doorbell);
      const std::string twin = pub.empty() ? std::string() : StunAddress(doorbell, true);
      ConnectionCheck c;
      c.done = true;
      c.reached = !pub.empty();
      c.compared = !twin.empty();
      c.stable = c.compared && twin == pub;
      c.ipv6 = !GlobalIpv6().empty();  // this PC has a public IPv6 address
      {
        std::lock_guard lock(g_mutex);
        g_db_public = pub;
        g_check = c;
      }
      g_checked = true;
      REXLOG_INFO("Presence: connection check: internet {}, router {}, IPv6 {}", c.reached ? "reached" : "not reached",
                  !c.compared ? "not compared" : c.stable ? "keeps one address (friends can reach this game)"
                                                          : "changes the address per player (strict)",
                  c.ipv6 ? "yes" : "no");
    }
    if (InstantInvites()) {
      std::vector<Key32> ring;
      std::map<Key32, std::vector<std::string>> addresses;
      {
        std::lock_guard lock(g_mutex);
        ring.swap(g_db_invites);
        addresses = g_db_addresses;
      }
      const HostInfo my_host = CurrentHostInfo();
      const std::string my_code = my_host.friends_code.empty() ? my_host.code : my_host.friends_code;
      // hidden: my doorbell talks only to trusted friends (the others' invites go by my note)
      std::set<Key32> may_ring;
      const bool hide = HideAddress();
      {
        std::lock_guard lock(g_mutex);
        may_ring = g_trusted;
      }
      for (const Key32& k : ring) {
        if (my_code.empty()) break;
        if (hide && !may_ring.count(k)) continue;
        for (const auto& a : addresses[k]) {
          const std::string text = std::to_string(std::time(nullptr)) + " " + my_code;
          for (int copy = 0; copy < 2; ++copy) doorbell.Send(a, RingPacket(*me, k, kRingInvite, text));
        }
        REXLOG_INFO("Presence: rang {} address{} with an invite", addresses[k].size(), addresses[k].size() == 1 ? "" : "es");
      }
      if (now >= next_keepalive) {
        next_keepalive = now + std::chrono::seconds(15);
        for (const auto& [k, list] : addresses)
          if (!hide || may_ring.count(k))
            for (const auto& a : list) doorbell.Send(a, RingPacket(*me, k, kRingKeepalive, ""));
      }
    } else {
      std::lock_guard lock(g_mutex);
      g_db_invites.clear();  // the note carries the invite instead
    }
    // friends' notes, each every 4 seconds (a few per pass)
    int reads = 0;
    for (auto& [k, when] : next_read) {
      if (now < when) continue;
      when = now + kPoll;
      FriendState& state = states[k];
      std::optional<Payload> got;
      // their circle secret for today (or yesterday, just after midnight), from our envelope, then their note
      // yesterday's keys only in the first two hours of a day (a friend's game may not have moved on yet)
      const bool early = (int64_t(std::time(nullptr)) % 86400) < 2 * 3600;
      for (const int64_t d : {day, day - 1}) {
        if (d != day && !early) break;
        auto c = circles.find(k);
        if (c == circles.end() || c->second.first != d) {
          envelope_read[k] = now;
          const auto env = store.Get(EnvelopeKey(PairKey(*me, k), k, d).public_key, kEnvelopeSalt);
          if (!env || env->value.size() < 24 + 32 + 16) continue;
          std::array<uint8_t, 24> n{};
          std::copy(env->value.begin(), env->value.begin() + 24, n.begin());
          const auto secret = OpenWith(PairKey(*me, k), n, Bytes(env->value.begin() + 24, env->value.end()));
          if (!secret || secret->size() < 32) continue;
          Key32 cs{};
          std::copy(secret->begin(), secret->begin() + 32, cs.begin());
          // a hiding friend who trusts me adds their doorbell and direct join code
          const Bytes rest(secret->begin() + 32, secret->end());
          their_extras[k] = rest.empty() ? Payload{} : DecodePayload(rest);
          extras_seen[k] = Field(their_extras[k], "hv");  // the version it carries (my note's "hv" names it)
          c = circles.insert_or_assign(k, std::make_pair(d, cs)).first;
          REXLOG_INFO("Presence: {}'s envelope opened (day {})", states[k].name, d);
        }
        const Key32 note_key = c->second.second;  // the note's public key, from their envelope
        const auto main = store.Get(note_key, kSalt);
        if (main) {
          got = ReadNotes(*me, k, Bytes(main->value.begin(), main->value.end()), [&](int i) -> std::optional<Bytes> {
            const auto extra = store.Get(note_key, std::string(kSalt) + "-" + std::to_string(i));
            if (!extra) return std::nullopt;
            return Bytes(extra->value.begin(), extra->value.end());
          });
        }
        if (!got && rex::cvar::GetFlagByName("xnet_stats") == "true") {
          REXLOG_INFO("Presence: {}'s note {} (day {})", state.name,
                      !main ? std::string("not found")
                            : "found (" + std::to_string(main->value.size()) + " bytes, seq " +
                                  std::to_string(main->seq) + ") but not readable",
                      d);
        }
        if (got) break;
      }
      // nothing readable with the key I hold: they may have made a new one (removed a friend): fetch their
      // envelope again, at most once a minute
      if (!got && circles.count(k) && now - envelope_read[k] > std::chrono::seconds(60)) circles.erase(k);
      // a note that is too old is a game that has closed
      const int64_t posted = got ? std::atoll(Field(*got, "t").c_str()) : 0;
      const bool fresh = got && std::llabs(int64_t(std::time(nullptr)) - posted) < kFreshSeconds;
      if (!fresh) got.reset();
      Turn10NoteFriend(PlayerIdFromKey(k));  // a friend, online or not (club invites wait for them)
      // my messages and club notices for them, by doorbell: to their known addresses whether or not their note
      // was read this round (a DHT read often misses), each sent 3 times 3 s apart (no ack; the receiver keeps one)
      {
        struct Outgoing {
          uint64_t to;
          uint32_t type;
          std::string params;
          std::string text;  // made at the first send (its time is checked by the receiver)
          int sent = 0;
          std::chrono::steady_clock::time_point next{};
        };
        static std::vector<Outgoing> pending;
        for (auto& o : Turn10TakeOutbox())
          pending.push_back({std::get<0>(o), std::get<1>(o), std::move(std::get<2>(o))});
        const uint64_t id = PlayerIdFromKey(k);
        std::vector<std::string> to;
        bool may = true;
        {
          std::lock_guard lock(g_mutex);
          to = g_db_addresses[k];
          may = !HideAddress() || g_trusted.count(k);  // hidden: only trusted friends hear my doorbell
        }
        const auto at = std::chrono::steady_clock::now();
        for (auto it = pending.begin(); it != pending.end();) {
          if (it->to != id || to.empty() || !may || at < it->next) {
            ++it;
            continue;
          }
          if (it->text.empty()) it->text = fmt::format("{} {} {}", std::time(nullptr), it->type, Base64(it->params));
          for (const auto& a : to) doorbell.Send(a, RingPacket(*me, k, kRingNotice, it->text));
          if (it->sent++ == 0) REXLOG_INFO("Presence: sent {} a message", state.name);
          it->next = at + std::chrono::seconds(3);
          it = it->sent >= 3 ? pending.erase(it) : it + 1;
        }
      }
      if (got) {  // their best laps (and their name and tag now) into my LEADERBOARDS and RIVALS
        const uint64_t id = PlayerIdFromKey(k);
        Turn10FriendLaps(id, state.name, Field(*got, "tg"), Field(*got, "lp"));  // shown by the name in MY friends list
        // their ghosts I don't have, by doorbell (asked again after 20 s twice, then at most every 5 minutes)
        static std::map<std::string, std::chrono::steady_clock::time_point> asked;
        static std::map<std::string, int> ask_count;  // (with asked: per friend and blob; cleared if they pile up)
        if (asked.size() > 4096) asked.clear(), ask_count.clear();
        std::vector<std::string> to;
        bool may = true;
        {
          std::lock_guard lock(g_mutex);
          to = g_db_addresses[k];
          may = !HideAddress() || g_trusted.count(k);  // hidden: only trusted friends hear my doorbell
        }
        // files of mine they bought: credits for me
        if (!Field(*got, "pb").empty()) Turn10FriendPurchases(id, state.name, Field(*got, "pb"), PlayerIdFromKey(me->public_key));
        // their club (they lead it) changed: its roster, if I'm in it (the stand-in checks)
        Turn10SetMyFriendId(PlayerIdFromKey(me->public_key));
        // (each new version is asked for up to 3 times, 20 s apart, until its answer has come: one UDP packet each
        // way, no ack, so a lost ask or answer is asked again)
        struct Asking {
          std::string version;
          int count = 0;
          std::chrono::steady_clock::time_point at{};
        };
        const auto due = [&](Asking& a, const std::string& version, const std::string& what) {
          const std::string got_key = FriendCode(k) + " " + what;
          std::lock_guard lock(g_mutex);
          if (version != a.version) {
            a = Asking{version};
            g_blobs_received.erase(got_key);
          }
          if (g_blobs_received.count(got_key)) return false;  // answered
          if (a.count >= 3 || (a.count > 0 && now - a.at < std::chrono::seconds(20))) return false;
          ++a.count;
          a.at = now;
          return true;
        };
        static std::map<Key32, Asking> club_asking;
        const std::string cv = Field(*got, "cv");
        if (!to.empty() && may && !cv.empty() && due(club_asking[k], cv, "club")) {
          AskBlobs(doorbell, *me, k, to, {"club"});
          REXLOG_INFO("Presence: asked {} for their club roster ({})", state.name, cv);
        }
        // their club garage changed: their shared cars (kept only for members of my club: the stand-in checks)
        static std::map<Key32, Asking> cars_asking;
        const std::string gc = Field(*got, "gc");
        if (!to.empty() && may && !gc.empty() && due(cars_asking[k], gc, "cars")) {
          AskBlobs(doorbell, *me, k, to, {"cars"});
          REXLOG_INFO("Presence: asked {} for their club garage ({})", state.name, gc);
        }
        // their storefront changed: their list (then each new file) by doorbell
        static std::map<Key32, std::string> files_seen;
        static std::map<Key32, std::chrono::steady_clock::time_point> files_asked;
        const std::string sf = Field(*got, "sf");
        if (!to.empty() && may && !sf.empty() && sf != files_seen[k] &&
            (files_asked[k] == std::chrono::steady_clock::time_point{} || now - files_asked[k] > std::chrono::minutes(1))) {
          files_asked[k] = now;
          AskBlobs(doorbell, *me, k, to, {"files"});
          REXLOG_INFO("Presence: asked {} for their storefront ({})", state.name, sf);
          static std::map<Key32, int> tries;  // a version is fetched at most 3 times (a minute apart)
          if (++tries[k] >= 3) files_seen[k] = sf, tries[k] = 0;
        }
        if (!to.empty() && may)
          for (const auto& [event, ms] : Turn10MissingGhosts(id)) {
            const std::string what = std::to_string(event) + " " + std::to_string(ms);
            auto& last = asked[FriendCode(k) + " " + what];
            // a lost ask (one UDP packet, no ack) is asked again after 20 s twice, then every 5 minutes
            int& count = ask_count[FriendCode(k) + " " + what];
            const auto wait = count < 3 ? std::chrono::seconds(20) : std::chrono::seconds(300);
            if (last != std::chrono::steady_clock::time_point{} && now - last < wait) continue;
            last = now;
            ++count;
            const std::string text = std::to_string(std::time(nullptr)) + " " + what;
            for (const auto& a : to) doorbell.Send(a, RingPacket(*me, k, kRingGhostAsk, text));
            REXLOG_INFO("Presence: asked {} for their ghost (event {})", state.name, event);
          }
      }
      if (got && Field(*got, "mv") == "1") {  // they made a new key (removed a friend): their new envelope, now
        circles.erase(k);
        when = now;
        continue;
      }
      // hiding: their envelope again when its version moved on (once per version; untrusted never get one)
      const bool hidden = got && Field(*got, "hid") == "1";
      if (hidden && Field(*got, "hv") != extras_seen[k] && Field(*got, "hv") != extras_tried[k]) {
        extras_tried[k] = Field(*got, "hv");
        circles.erase(k);
        when = now;
        continue;
      }
      const bool extras_now = hidden && Field(*got, "hv") == extras_seen[k] && !their_extras[k].empty();
      const std::string status = got ? Field(*got, "st") : "";
      std::string code = got ? Field(*got, "jc") : "";
      if (extras_now && status == "hosting" && !Field(their_extras[k], "jc").empty()) code = Field(their_extras[k], "jc");
      if (status != state.status || code != state.join_code) {
        REXLOG_INFO("Presence: {} is {}{}", state.name, status.empty() ? "not seen" : status,
                    code.empty() ? "" : " (join code " + HiddenForLog(code) + ")");
      }
      // an invite for me: a hosting friend's note naming my tag (asked once per join code)
      if (got && status == "hosting" && !code.empty()) {
        const auto mine = FriendTag(me->public_key);
        const std::string tag = HexOf(mine.data(), mine.size());
        const std::string inv = Field(*got, "inv");
        if (inv.find(tag) != std::string::npos && state.invite_seen != code) {
          state.invite_seen = code;
          AskInvite(k, state.name, code, "by note");
        } else if (inv.find(tag) == std::string::npos) {
          state.invite_seen.clear();
        }
      }
      if (got) {
        std::vector<std::string> list;
        for (const char* f : {"dl", "db"}) {  // LAN first (same home), then public
          const std::string a = extras_now ? Field(their_extras[k], f) : Field(*got, f);
          if (!a.empty()) list.push_back(a);
        }
        std::lock_guard lock(g_mutex);
        g_db_addresses[k] = list;
      }
      state.status = status;
      state.join_code = code;
      if (++reads >= kReadsPerPass) break;
    }
    std::lock_guard lock(g_mutex);
    g_friends.clear();
    g_friend_keys.clear();
    for (const auto& [k, name] : friends) {
      states[k].trusted = g_trusted.count(k) > 0;
      g_friends.push_back(states[k]);
      g_friend_keys.push_back(k);
    }
  }
}

}  // namespace

void RequestAddFriend(const std::string& code_or_link, const std::string& name) {
  std::lock_guard lock(g_mutex);
  g_requests.push_back(Request{true, code_or_link, name, {}});
}

void RequestRemoveFriend(const Key32& public_key) {
  std::lock_guard lock(g_mutex);
  g_requests.push_back(Request{false, {}, {}, public_key});
}

ConnectionCheck CurrentConnectionCheck() {
  std::lock_guard lock(g_mutex);
  return g_check;
}

void RequestInvite(const Key32& public_key) {
  std::lock_guard lock(g_mutex);
  g_invites[public_key] = std::chrono::steady_clock::now() + kInviteLife;
  g_db_invites.push_back(public_key);  // rung on the doorbell at once; the note is the fallback
}

void SetTrusted(const Key32& public_key, bool trusted) {
  std::lock_guard lock(g_mutex);
  if (trusted) {
    g_trusted.insert(public_key);
  } else {
    g_trusted.erase(public_key);
  }
  for (auto& f : g_friends)
    if (f.public_key == public_key) f.trusted = trusted;
  if (g_dir.empty()) return;
  std::ofstream out(g_dir / "trusted.txt", std::ios::binary | std::ios::trunc);
  for (const Key32& k : g_trusted) out << HexOf(k.data(), k.size()) << "\n";
  REXLOG_INFO("Presence: {} trusted friend{}", g_trusted.size(), g_trusted.size() == 1 ? "" : "s");
}

void SetCantConnectHandler(std::function<void(const std::string& host, std::function<void(bool keep)> answer)> handler,
                           std::function<bool()> cancel) {
  std::lock_guard lock(g_mutex);
  g_cant_connect_handler = std::move(handler);
  g_cant_connect_cancel = std::move(cancel);
}

void SetInviteHandler(std::function<void(const std::string& from, const std::string& join_code)> handler) {
  std::lock_guard lock(g_mutex);
  g_invite_handler = std::move(handler);
}

void StartPresence(const std::filesystem::path& config_dir) {
  if (g_started.exchange(true)) return;
  // The race tunnel's joins: signed with this player's identity; a host admits by WHO CAN JOIN.
  rex::system::tunnel::SetJoinSigner([](const uint8_t* m, size_t n, uint8_t pub[32], uint8_t sig[64]) {
    std::lock_guard lock(g_mutex);
    if (!g_identity) return false;
    const auto s = Sign(*g_identity, m, n);
    std::copy(g_identity->public_key.begin(), g_identity->public_key.end(), pub);
    std::copy(s.begin(), s.end(), sig);
    return true;
  });
  rex::system::tunnel::SetJoinAdmission([](const uint8_t pub[32], const uint8_t* m, size_t n, const uint8_t sig[64]) {
    if (rex::cvar::GetFlagByName("fm4_online_who") == "anyone") return true;
    Key32 k{};
    std::copy(pub, pub + 32, k.begin());
    std::array<uint8_t, 64> s{};
    std::copy(sig, sig + 64, s.begin());
    if (!Verify(k, s, m, n)) return false;  // unsigned, or not who it says
    // a race this game took over from its host: its players come back, friends of mine or not
    if (rex::system::tunnel::InRoster(pub)) return true;
    std::lock_guard lock(g_mutex);
    return std::find(g_friend_keys.begin(), g_friend_keys.end(), k) != g_friend_keys.end();
  });
  std::thread(Run, config_dir).detach();
}

std::string MyFriendCode() {
  std::lock_guard lock(g_mutex);
  return g_code;
}

std::vector<FriendState> FriendStates() {
  std::lock_guard lock(g_mutex);
  return g_friends;
}

std::vector<std::pair<Key32, std::string>> ReadFriendsFile(const std::filesystem::path& path) {
  std::vector<std::pair<Key32, std::string>> out;
  std::ifstream in(path);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.empty() || line[0] == '#') continue;
    std::istringstream fields(line);
    std::string hex, name;
    fields >> hex;
    std::getline(fields >> std::ws, name);
    Key32 k{};
    if (KeyFromHex(hex, k)) out.emplace_back(k, name.empty() ? FriendCode(k) : name);
  }
  return out;
}

bool WriteFriendsFile(const std::filesystem::path& path, const std::vector<std::pair<Key32, std::string>>& friends) {
  std::ofstream out(path, std::ios::trunc);
  out << "# Friends (FM4 online): <public key> <name>. Added from the game; keep this file private.\n";
  for (const auto& [k, name] : friends) out << HexOf(k.data(), k.size()) << " " << name << "\n";
  return bool(out);
}

}  // namespace fm4_static_recomp::online
