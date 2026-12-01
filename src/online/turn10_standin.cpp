// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.

// The Turn 10 stand-in's server: requests in, answers out; logon, profile and who is who.
#include "online/turn10_standin.h"
#include "online/turn10_internal.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using SocketHandle = SOCKET;
#define FM4_CLOSE closesocket
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
using SocketHandle = int;
#define INVALID_SOCKET (-1)
#define FM4_CLOSE close
#endif

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <fmt/format.h>

REXCVAR_DEFINE_BOOL(fm4_turn10_capture, false, "Forza Motorsport 4",
                    "Debug: save every Turn 10 request to config/turn10-requests and dump the game's xtsw types (for "
                    "working out new calls)");

namespace fm4_static_recomp::online::turn10 {

// this file's own helpers
static std::string Printable(const std::vector<char>& data, size_t limit);
static uint32_t GuestWord(const uint8_t* base, uint32_t a);
static std::string GuestText(const uint8_t* base, uint32_t a);
static void DumpTypes(const std::filesystem::path& file);
static void MyUserData(Xtsw& r, uint64_t xuid, const std::string& gamertag);
static void Permissions(Xtsw& r, uint32_t count);

constexpr size_t kMaxRequest = 1 << 20;   // a request bigger than this is dropped (the largest, a ghost, is far less)
constexpr int kMaxConnections = 16;       // the game keeps one or two open
std::atomic<int> g_connections{0};
std::atomic<int> g_port{0};

// The player ids of my friends (the presence service names them): club invites and other things that travel
// only to friends are refused for anyone else (a public player from the board has no way to get them).
std::mutex g_friends_lock;
std::set<uint64_t> g_friend_ids;

bool IsFriendId(uint64_t id) {
  std::lock_guard<std::mutex> lock(g_friends_lock);
  return g_friend_ids.count(id) != 0;
}

std::atomic<bool> g_started{false};
std::atomic<int> g_requests{0};

static std::string Printable(const std::vector<char>& data, size_t limit) {
  std::string out;
  for (size_t i = 0; i < data.size() && i < limit; ++i) {
    const char c = data[i];
    out += c == '\r' ? std::string() : c == '\n' ? std::string(" | ") : (c >= 0x20 && c < 0x7F) ? std::string(1, c)
                                                                                                : std::string(".");
  }
  return out;
}

// tool: the game's xtsw serializer descriptors (9 words: ?, 0, count, kind, name, 0, 7FFFFFFF, 7FFFFFFF, size,
// typeref; typeref is filled at runtime), dumped once the game has built them (at its first request): every
// service type with its fields, so requests and results can be laid out.
static uint32_t GuestWord(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return __builtin_bswap32(v);
}

static std::string GuestText(const uint8_t* base, uint32_t a) {
  if (a < 0x82000000 || a >= 0x83000000) return {};
  std::string s;
  for (int i = 0; i < 80; ++i) {
    const char c = char(base[a + i]);
    if (!c) break;
    if (c < 0x20 || c >= 0x7F) return {};
    s += c;
  }
  return s;
}

static void DumpTypes(const std::filesystem::path& file) {
  const uint8_t* base = rex::system::kernel_state()->memory()->virtual_membase();
  std::ofstream out(file);
  int n = 0;
  for (uint32_t a = 0x82000000; a < 0x82300000; a += 4) {
    if (GuestWord(base, a + 24) != 0x7FFFFFFF || GuestWord(base, a + 28) != 0x7FFFFFFF) continue;
    const std::string name = GuestText(base, GuestWord(base, a + 16));
    if (name.empty()) continue;
    const uint32_t ref = GuestWord(base, a + 36);
    std::string refwords;
    if (ref >= 0x82000000 && ref < 0x9F000000)
      for (int i = 0; i < 6; ++i) refwords += fmt::format(" {:08X}", GuestWord(base, ref + 4 * i));
    out << fmt::format("{:08X} count {} kind {} size {:X} name {} | ref {:08X}:{}\n", a, GuestWord(base, a + 8),
                       GuestWord(base, a + 12), GuestWord(base, a + 32), name, ref, refwords);
    ++n;
  }
  REXLOG_INFO("Turn 10 stand-in: {} serializer descriptors dumped to {}", n, file.string());
}

std::mutex g_player_lock;
Player g_player;

// UserData (Logon's userData, GetUserData): the player's id and name, no club, no career level/badge/title yet.
void UserData(Xtsw& r, uint64_t xuid, const std::string& gamertag, const std::string& tag) {
  r.U64(xuid);                      // qwXuid
  r.Bytes(gamertag);                // wzGamerTag
  r.U8(0);                          // flags
  r.U32(0);                         // clanId
  r.Bytes(tag);                     // clanTag: the player's own tag (fm4_online_tag)
  r.U32(0);                         // roleInClan
  r.U8(0), r.U16(0), r.U16(0);      // currentCareerLevel, currentBadgeId, currentPlayerTitleId
}

// A time (xtsw kind 11, a SYSTEMTIME in the game): on the wire a string "YYYY-MM-DDTHH:MM:SS" (827760C0 reads it
// with swscanf and checks the 'T'; an optional ".fff" follows), UTC.
void Time(Xtsw& r, std::time_t when) {
  std::tm utc{};
#ifdef _WIN32
  gmtime_s(&utc, &when);
#else
  gmtime_r(&when, &utc);
#endif
  char text[32];
  std::strftime(text, sizeof(text), "%Y-%m-%dT%H:%M:%S", &utc);
  r.Bytes(text);
}

void TimeNow(Xtsw& r) { Time(r, std::time(nullptr)); }

std::string ReadAll(const std::filesystem::path& path) {
  std::ifstream f(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

std::atomic<uint64_t> g_my_friend_id{0};  // the id my friends know me by (from my key: presence sets it)

// The player's own record (Logon, GetUserData): with their club (clanId, tag, role), so the game knows it at once.
static void MyUserData(Xtsw& r, uint64_t xuid, const std::string& gamertag) {
  Club c;
  {
    std::lock_guard<std::mutex> lock(g_club_lock);
    c = LoadClub();
  }
  for (const ClubMember& m : c.members)
    if (m.xuid == xuid) {
      r.U64(xuid), r.Bytes(gamertag), r.U8(0), r.U32(c.id), r.Bytes(c.tag), r.U32(m.role);
      r.U8(0), r.U16(0), r.U16(0);
      return;
    }
  UserData(r, xuid, gamertag);
}

std::string Hex(const std::string& b) {
  std::string out;
  for (const unsigned char c : b) out += fmt::format("{:02x}", c);
  return out;
}

std::string Unhex(const std::string& h) {
  std::string out;
  for (size_t i = 0; i + 1 < h.size(); i += 2) out += char(std::strtoul(h.substr(i, 2).c_str(), nullptr, 16));
  return out;
}

// The Turn 10 permissions table (Logon and GetPermissionsTable): every method allowed. The game gates RIVALS,
// LEADERBOARDS, AUCTION HOUSE and STOREFRONT on it (a method missing from the table = FEATURE UNAVAILABLE).
// MethodPermission: MethodId, Tier, IsEnabled, Access (0 = allowed).
static void Permissions(Xtsw& r, uint32_t count) {
  r.U32(count);
  for (uint32_t id = 0; id < count; ++id) r.U32(id), r.U32(0), r.U8(1), r.U32(0);
}

// Forza.WebServices.User Logon: the answer the game needs to count as connected (a valid profile, no bans, the
// player's own id and name, no club, the usual timeouts).
std::string LogonResult(const std::string& params) {
  XtswReader in{params};
  const uint64_t xuid = in.Read(8);
  const std::string gamertag = in.Bytes();
  Xtsw r;
  r.U8(1);                          // isProfileValid
  r.U32(0);                         // lastOnlineProfileUpdateAllTablesTranId
  Permissions(r, 256);              // permissions
  r.U32(0);                         // featureAreasBanMask
  r.U8(0);                          // userFlags
  r.U64(0);                         // upsellOfferId
  r.Bytes("");                      // upsellText
  r.EmptyArray();                   // vipOfferIds
  {
    std::lock_guard<std::mutex> lock(g_player_lock);
    g_player = {xuid, gamertag};
  }
  MyUserData(r, xuid, gamertag);
  r.U16(1);                         // notificationNonce
  r.U32(30);                        // notificationPollIntervalSeconds (MESSAGE CENTER: friends' messages)
  // MESSAGE CENTER folders (type = the notification types' high byte: 1 messages, 5 car club, 128 Forza: gifts,
  // storefront; 131 (0x83xx) the AUCTION HOUSE's: sold, won, outbid, failed); the COMMUNITY menu shows them as its
  // CHOOSE CATEGORY row
  const std::pair<uint32_t, const char*> folders[] = {
      {1, "Messages"}, {5, "Car Club"}, {131, "Auction House"}, {128, "Forza"}};
  r.U32(uint32_t(std::size(folders)));
  for (const auto& [type, name] : folders) r.U32(type), r.Bytes(name), r.Bytes(""), r.U32(0);
  r.U32(0);                         // storefrontCap
  r.U8(0), r.U32(0), r.Bytes("");   // gameplayLogConfig: Enabled, FlushInterval, Throttle
  r.EmptyArray();                   // carsToUnshareFromGame
  r.U32(30000), r.U32(40000);       // defaultTimeoutMs, defaultContentTimeoutMs
  return r.out;
}

std::string Header(const std::string& text, const std::string& name) {
  const size_t at = text.find("\r\n" + name + ": ");
  if (at == std::string::npos) return {};
  const size_t start = at + 4 + name.size(), end = text.find("\r\n", start);
  return text.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

// A name another game sent (a friend's note or blob, the public board): printable ASCII, at most 15 characters,
// without the game's text markup braces or '|' (auctions.txt's name separator). Names are kept in line-based files.
std::string CleanText(const std::string& raw, size_t max) {
  std::string out;
  for (const char c : raw)
    if (c >= 0x20 && c < 0x7F && c != '{' && c != '}' && c != '|' && out.size() < max) out += c;
  while (!out.empty() && out.back() == ' ') out.pop_back();
  while (!out.empty() && out.front() == ' ') out.erase(out.begin());
  return out;
}

std::string CleanName(const std::string& raw) {
  const std::string out = CleanText(raw, 15);
  return out.empty() ? std::string("Player") : out;
}

// One connection: the game's requests, answered where the answer is known. Only the game may talk to it: headers
// are read before the body only, the Host must be this machine and a request with an Origin (a web page in a
// browser) is refused. With fm4_turn10_capture on, every request is also saved (for working out new calls).
void Serve(SocketHandle client, std::filesystem::path dir) {
  struct Gone {  // the connection count back down however this ends
    ~Gone() { g_connections--; }
  } gone;
  std::vector<char> all;
  char buffer[4096];
  size_t searched = 0;                   // the header end is looked for in new bytes only
  size_t end = std::string_view::npos;  // where this request's headers end, once found
  for (bool read = true;;) {
    if (read) {  // more bytes, unless what is already here may hold the next whole request
      const int got = recv(client, buffer, int(sizeof(buffer)), 0);
      if (got <= 0) break;
      all.insert(all.end(), buffer, buffer + got);
      if (all.size() > kMaxRequest) break;
    }
    read = true;
    if (end == std::string_view::npos) {
      end = std::string_view(all.data(), all.size()).find("\r\n\r\n", searched > 3 ? searched - 3 : 0);
      searched = all.size();
      if (end == std::string_view::npos) continue;
    }
    const std::string head(all.data(), end + 2);  // the request line and headers (each ends with \r\n)
    const size_t length = size_t(std::strtoul(Header(head, "Content-Length").c_str(), nullptr, 10));
    if (length > kMaxRequest) break;
    if (all.size() < end + 4 + length) continue;  // the body isn't all here yet
    const std::string host = Header(head, "Host");
    if (!Header(head, "Origin").empty() || (host != "127.0.0.1" && host != "127.0.0.1:" + std::to_string(g_port.load()))) {
      REXLOG_WARN("Turn 10 stand-in: a request from outside the game refused (Host {}, Origin {})", host,
                  Header(head, "Origin"));
      break;
    }
    if (REXCVAR_GET(fm4_turn10_capture)) {
      const int n = g_requests++;
      if (n == 0) DumpTypes(dir / "turn10-types.txt");
      std::error_code ec;
      std::filesystem::create_directories(dir, ec);
      std::ofstream(dir / ("request-" + std::to_string(n) + ".bin"), std::ios::binary)
          .write(all.data(), std::streamsize(end + 4 + length));
      REXLOG_INFO("Turn 10 stand-in: request {} ({} bytes): {}", n, end + 4 + length, Printable(all, 300));
    }
    {
      const std::string method = Header(head, "X-Method");
      const std::string params(all.begin() + std::ptrdiff_t(end + 4), all.begin() + std::ptrdiff_t(end + 4 + length));
      all.erase(all.begin(), all.begin() + std::ptrdiff_t(end + 4 + length));  // a next request may follow
      searched = 0;
      end = std::string_view::npos;
      const std::string service = Header(head, "X-ClassName");
      REXLOG_INFO("Turn 10 stand-in: call {} {} ({} bytes)", service.substr(0, service.find(',')), method, length);
      Answer answer;
      const Call call{method, service, params};
      if (!(HandleCore(call, answer) || HandleScores(call, answer) || HandleStorefront(call, answer) ||
            HandleAuctions(call, answer) || HandleClubs(call, answer) || HandleMessages(call, answer))) {
        static std::mutex warned_lock;
        static std::set<std::string> warned;  // once per method
        std::lock_guard<std::mutex> wlock(warned_lock);
        if (warned.insert(method).second)
          REXLOG_WARN("Turn 10 stand-in: {} {}: no handler, empty success", service.substr(0, service.find(',')), method);
      }
      std::string& body = answer.body;
      const uint32_t fail_code = answer.fail_code;
      const std::string& fail_message = answer.fail_message;
      // every answer starts with Xls' 12-byte status (read by 82788578): u32 status (0 ok; 2 failed, with the
      // u32 code that follows), u32 code, u32 message length (+ the message when failed); then the method's result
      Xtsw status;
      if (fail_code) {
        status.U32(2), status.U32(fail_code), status.Bytes(fail_message);
        body = status.out;
      } else {
        status.U32(0), status.U32(0), status.U32(0);
        body = status.out + body;
      }
      const std::string reply = "HTTP/1.1 200 OK\r\nContent-Type: bin/xtsw\r\nContent-Length: " +
                                std::to_string(body.size()) + "\r\nConnection: Keep-Alive\r\n\r\n" + body;
      send(client, reply.data(), int(reply.size()), 0);
    }
    if (!all.empty()) {  // the next request came in the same read: answer it before waiting for more
      read = false;
      continue;
    }
  }
  FM4_CLOSE(client);
}

bool HandleCore(const Call& call, Answer& answer) {
  const std::string& method = call.method;
  const std::string& service = call.service;
  const std::string& params = call.params;
  std::string& body = answer.body;
  uint32_t& fail_code = answer.fail_code;
  std::string& fail_message = answer.fail_message;
  (void)service, (void)params, (void)body, (void)fail_code, (void)fail_message;
  if (method == "Logon" || method == "Logon2") {
    // (Logon2: the title update's (Rev 1) logon: the same xuid + gamertag first, the same UserLogonResponse back)
    body = LogonResult(params);
  } else if (method == "GetStringTableInfo") {
    // no extra DLC string table: empty path, ids 0, empty digest
    Xtsw r;
    r.Bytes("");
    for (int i = 0; i < 7; ++i) r.U32(0);  // Id, Version, Priority, DirStart, DirSize, DirEntries, Size
    r.Bytes(""), r.U32(0);                 // Digest, DigestId
    body = r.out;
  } else if (method == "GetUserData") {
    Xtsw r;
    Player p;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      p = g_player;
    }
    MyUserData(r, p.xuid, p.gamertag);
    body = r.out;
  } else if (method == "GetPermissionsTable") {
    XtswReader in{params};
    const uint32_t asked = uint32_t(in.Read(4));  // maxPermissions
    Xtsw r;
    Permissions(r, asked && asked < 256 ? asked : 256);
    r.U32(0), r.U8(0);  // featureAreasBanMask, userFlags
    body = r.out;
  } else if (method == "StartNewSession") {
    // MESSAGE CENTER: a session (its nonce comes back with each RetrieveForUser), ask again in 30 s
    Xtsw r;
    r.U16(1), r.U32(30);
    body = r.out;
  } else if (method == "GetPayout") {
    Xtsw r;
    r.U32(0);  // amount: no daily credit bonus
    body = r.out;
  } else if (service.rfind("Forza.WebServices.OnlineProfile", 0) == 0 || method == "Write" || method == "WriteRaceStats" ||
             method == "UpdateProfileCheckpoint" || method == "ValidateProfileCheckpoint") {
    // profile uploads and the gameplay log: nothing to return
  } else {
    return false;
  }
  return true;
}

}  // namespace fm4_static_recomp::online::turn10

namespace fm4_static_recomp::online {
using namespace turn10;

void Turn10NoteFriend(uint64_t id) {
  std::lock_guard<std::mutex> lock(g_friends_lock);
  g_friend_ids.insert(id);
}  // the board reads this event's public laps (defined below)

// A player's name as my leaderboards show it ("[TAG] name"), from the laps I hold; empty if none.
std::string Turn10PlayerName(uint64_t id) {
  std::lock_guard<std::mutex> lock(g_scores_lock);
  LoadScores();
  for (const Score& sc : g_scores)
    if (sc.player.xuid == id && IsFriendLap(sc)) {
      const auto [name, tag] = RowName(sc);
      return tag.empty() ? name : "[" + tag + "] " + name;
    }
  return {};
}

bool Turn10IsFriend(uint64_t id) { return IsFriendId(id); }

// XamShowGamerCardUIForXUID reaches us with only the id's low 32 bits: the full id of the player I hold laps of.
uint64_t Turn10FullPlayerId(uint64_t id) {
  if (id >> 32) return id;
  std::lock_guard<std::mutex> lock(g_scores_lock);
  LoadScores();
  for (const Score& sc : g_scores)
    if (IsFriendLap(sc) && (sc.player.xuid & 0xFFFFFFFFull) == id) return sc.player.xuid;
  return id;
}

// Hidden by the player (VIEW GAMER CARD > HIDE): every lap and ghost of theirs I hold goes.
// HIDE PLAYER: their laps and ghosts, files and open auctions leave my game (an auction I have bid on stays, so
// my bid comes back when it ends). One lock at a time.
void Turn10ForgetPlayer(uint64_t id) {
  std::error_code ec;
  {
    std::lock_guard<std::mutex> lock(g_scores_lock);
    LoadScores();
    for (const Score& sc : g_scores)
      if (sc.player.xuid == id && IsFriendLap(sc)) std::filesystem::remove(GhostFile(sc), ec);
    g_scores.erase(std::remove_if(g_scores.begin(), g_scores.end(),
                                  [id](const Score& sc) { return sc.player.xuid == id && IsFriendLap(sc); }),
                   g_scores.end());
    std::filesystem::remove(g_scores_dir / "friend-laps.txt", ec);
    for (const Score& sc : g_scores)
      if (IsFriendLap(sc)) SaveScore(sc, "friend-laps.txt");
  }
  {
    std::lock_guard<std::mutex> lock(g_files_lock);
    LoadFiles();
    g_friend_lists.erase(id);
    const size_t before = g_friend_files.size();
    for (const FriendFile& f : g_friend_files)
      if (f.owner.xuid == id) {
        std::filesystem::remove(FriendFilePath(f, ".create"), ec);
        std::filesystem::remove(FriendFilePath(f, ".payload"), ec);
      }
    g_friend_files.erase(std::remove_if(g_friend_files.begin(), g_friend_files.end(),
                                        [id](const FriendFile& f) { return f.owner.xuid == id; }),
                         g_friend_files.end());
    if (g_friend_files.size() != before && !g_files_dir.empty()) {
      std::ofstream out(g_files_dir / "friends" / "files.txt", std::ios::trunc);
      for (const FriendFile& f : g_friend_files)
        out << f.file.id << ' ' << f.their_id << ' ' << f.owner.xuid << ' ' << f.file.type << ' ' << f.file.kind << ' '
            << f.file.price << ' ' << f.file.quantity << ' ' << f.file.layers << ' ' << f.file.payload << ' '
            << f.file.when << ' ' << f.owner.gamertag << '\t' << f.file.title << '\n';
    }
  }
  {
    std::lock_guard<std::mutex> lock(g_auctions_lock);
    LoadAuctions();
    const size_t before = g_auctions.size();
    g_auctions.erase(std::remove_if(g_auctions.begin(), g_auctions.end(),
                                    [id](const AuctionRec& a) {
                                      return a.seller == id && a.their_id && a.state == 0 && !MyBidOn(a.id);
                                    }),
                     g_auctions.end());
    if (g_auctions.size() != before) SaveAuctions();
  }
}

void Turn10SetMyFriendId(uint64_t id) { g_my_friend_id = id; }

void StartTurn10StandIn(const std::filesystem::path& dir) {
  if (g_started.exchange(true)) return;
  // the text the game picks its title server by (it matches "Turn10.*")
  rex::cvar::SetFlagByName("xnet_title_server_info", "Turn10.Services");
  {
    std::lock_guard<std::mutex> lock(g_scores_lock);
    g_scores_dir = dir / "turn10-scores";
  }
  {
    std::lock_guard<std::mutex> lock(g_files_lock);
    g_files_dir = dir / "turn10-files";
  }
  {
    std::lock_guard<std::mutex> lock(g_club_lock);
    g_club_dir = dir / "turn10-club";
  }
  {
    std::lock_guard<std::mutex> lock(g_inbox_lock);
    g_inbox_file = dir / "turn10-inbox.txt";
  }
#ifdef _WIN32
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
  const SocketHandle listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (listener == INVALID_SOCKET) return;
  sockaddr_in at{};
  at.sin_family = AF_INET;
  at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  at.sin_port = 0;
  socklen_t size = sizeof(at);
  if (bind(listener, reinterpret_cast<sockaddr*>(&at), sizeof(at)) != 0 || listen(listener, 8) != 0 ||
      getsockname(listener, reinterpret_cast<sockaddr*>(&at), &size) != 0) {
    FM4_CLOSE(listener);
    return;
  }
  const int port = ntohs(at.sin_port);
  g_port = port;
  rex::cvar::SetFlagByName("xnet_title_services_port", std::to_string(port));
  REXLOG_INFO("Turn 10 stand-in: listening on 127.0.0.1:{}", port);
  const std::filesystem::path out = dir / "turn10-requests";
  std::thread([listener, out] {
    for (;;) {
      const SocketHandle client = accept(listener, nullptr, nullptr);
      if (client == INVALID_SOCKET) continue;
      if (g_connections.fetch_add(1) >= kMaxConnections) {
        g_connections--;
        REXLOG_WARN("Turn 10 stand-in: a connection refused ({} open already)", kMaxConnections);
        FM4_CLOSE(client);
        continue;
      }
      std::thread(Serve, client, out).detach();
    }
  }).detach();
}

}  // namespace fm4_static_recomp::online
