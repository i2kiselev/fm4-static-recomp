// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <rex/platform.h>
#include <rex/kernel/xam/online.h>

#if REX_PLATFORM_WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#endif

#include "online_play.h"
#include "online/backend.h"

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstring>
#include <cstdlib>
#include <cstdint>
#include <array>
#include <mutex>
#include <random>
#include <thread>
#include <utility>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xnet_tunnel.h>

#include <fmt/format.h>

REXCVAR_DEFINE_BOOL(fm4_online_play, false, "Forza Motorsport 4",
                    "Race friends at home or over the internet (experimental)");
REXCVAR_DEFINE_STRING(fm4_online_network, "auto", "Forza Motorsport 4",
                      "The network to play on: auto, or a network's name in Windows");

REXCVAR_DEFINE_STRING(fm4_online_mode, "network", "Forza Motorsport 4",
                      "How to connect: network (home network or VPN), host (friends join with your code) or join");
REXCVAR_DEFINE_STRING(fm4_online_join_code, "", "Forza Motorsport 4", "The code of the game to join");
REXCVAR_DEFINE_BOOL(fm4_online_share_code, false, "Forza Motorsport 4",
                    "Post my friend code's lookup note (so friends can add me by the short code); on once the "
                    "code is copied from the ONLINE tab. Links (fm4friend:) work without it");
REXCVAR_DEFINE_STRING(fm4_online_meeting_points, "", "Forza Motorsport 4",
                      "Meeting points (host:port, comma separated, at most 4): optional helpers anyone can run that list "
                      "public races and introduce players behind strict routers");
REXCVAR_DEFINE_BOOL(fm4_online_public_race, false, "Forza Motorsport 4",
                    "Public race: when hosting with WHO CAN JOIN = ANYONE WITH THE CODE, list the race (and its join "
                    "code) on the meeting points");
REXCVAR_DEFINE_BOOL(fm4_online_hide_address, false, "Forza Motorsport 4",
                    "Hide my address: only friends marked TRUSTED get my internet address; the others join my race "
                    "through a trusted friend in it (the friend relay)");
REXCVAR_DEFINE_BOOL(fm4_online_instant_invites, true, "Forza Motorsport 4",
                    "Instant invites: my game's address goes (encrypted) to my friends while I'm online, so an "
                    "invite arrives at once; off: invites take about 15 s and friends see my address only while I host");
REXCVAR_DEFINE_STRING(fm4_online_stun, "stun.l.google.com:19302", "Forza Motorsport 4",
                      "The STUN server that tells this game its public address for instant invites (host:port); "
                      "empty: none (instant invites then work on the home network only)");
REXCVAR_DEFINE_STRING(fm4_online_who, "friends", "Forza Motorsport 4",
                      "Who can join my race: friends (players in my FRIENDS list, checked by their key) or anyone "
                      "(anyone holding my join code)");
REXCVAR_DEFINE_BOOL(fm4_online_public_board, true, "Forza Motorsport 4",
                    "PUBLIC BOARD: my best laps (name, tag, time, car) on the public DHT board for everyone, and "
                    "everyone's in LEADERBOARDS and RIVALS (no address is shared: the board is DHT items, not a "
                    "connection to anyone)");
REXCVAR_DEFINE_STRING(fm4_online_tag, "", "Forza Motorsport 4",
                      "My tag: up to 4 letters or digits shown beside my name on friends' leaderboards and Rivals "
                      "(names can't be unique without a server; the tag tells players with the same name apart)");
REXCVAR_DEFINE_STRING(fm4_online_public_address, "", "Forza Motorsport 4",
                      "A hosting game's public address, when the router can't say it (IPv4 or IPv6)");
REXCVAR_DEFINE_STRING(fm4_online_friends, "", "Forza Motorsport 4",
                      "Friends that FIND RACE asks directly: Name=address, separated by commas");
REXCVAR_DEFINE_STRING(fm4_online_backend, "dht", "Forza Motorsport 4",
                      "Where friends' notes and the public board live, and how packets reach friends: dht (the "
                      "public BitTorrent DHT and direct UDP, the only one in this build). For a hosted service: see "
                      "src/online/README.md");

namespace fm4_static_recomp::online {

std::function<void()> g_online_page_opener;

namespace {

constexpr const char* kPlay = "fm4_online_play";
constexpr const char* kNetwork = "fm4_online_network";
constexpr const char* kFriends = "fm4_online_friends";
constexpr const char* kMode = "fm4_online_mode";
constexpr const char* kJoinCode = "fm4_online_join_code";
constexpr const char* kHostKey = "fm4_online_host_key";
constexpr std::string_view kCodeLetters = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr size_t kSecretBytes = 10;  // 80 bits
constexpr size_t kCodeBytes = 17, kCodeChars = 28;
constexpr size_t kLongCodeBytes = 33, kLongCodeChars = 53;

// A check over the other bytes (CRC-8): any one wrong character changes it.
uint8_t CodeCheck(const std::vector<uint8_t>& bytes) {
  uint8_t crc = 0x5A;
  for (size_t i = 0; i + 1 < bytes.size(); ++i) {
    crc ^= bytes[i];
    for (int bit = 0; bit < 8; ++bit) crc = uint8_t((crc & 0x80) ? (crc << 1) ^ 0x07 : crc << 1);
  }
  return crc;
}

bool FromCommandLine(const char* name) {
  return rex::cvar::GetFlagSource(name) == rex::cvar::Source::kCommandLine;
}

// A setting as saved, or its default once it has been removed. A launch option wins.
void LoadSetting(config::HostConfig& config, const char* name, const char* fallback) {
  if (!FromCommandLine(name)) rex::cvar::SetFlagByName(name, config.Get(name).value_or(fallback));
}

void SetUnlessLaunchOption(const char* name, const std::string& value) {
  if (!FromCommandLine(name)) rex::cvar::SetFlagByName(name, value);
}

}  // namespace

std::vector<NetworkAdapter> NetworkAdapters() {
  std::vector<NetworkAdapter> found;
#if REX_PLATFORM_WIN32
  ULONG size = 16 * 1024;
  std::vector<uint8_t> buffer(size);
  const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
  auto* first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
  ULONG result = GetAdaptersAddresses(AF_INET, flags, nullptr, first, &size);
  if (result == ERROR_BUFFER_OVERFLOW) {
    buffer.resize(size);
    first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
    result = GetAdaptersAddresses(AF_INET, flags, nullptr, first, &size);
  }
  if (result != NO_ERROR) return found;
  for (const IP_ADAPTER_ADDRESSES* a = first; a; a = a->Next) {
    if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || !a->FirstUnicastAddress) continue;
    const auto* ipv4 = reinterpret_cast<const sockaddr_in*>(a->FirstUnicastAddress->Address.lpSockaddr);
    char text[INET_ADDRSTRLEN] = {};
    if (!inet_ntop(AF_INET, &ipv4->sin_addr, text, sizeof(text))) continue;
    char name[256] = {};
    WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, name, sizeof(name) - 1, nullptr, nullptr);
    found.push_back({name, text});
  }
#endif
  return found;
}

std::string ResolveNetworkAddress(std::string_view setting, const std::vector<NetworkAdapter>& adapters) {
  if (setting.empty() || setting == "auto") return {};
  const auto adapter = std::find_if(adapters.begin(), adapters.end(),
                                    [&](const NetworkAdapter& a) { return a.name == setting; });
  return adapter != adapters.end() ? adapter->address : std::string();
}

std::string ParseAddress(std::string_view text) {
  const size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string_view::npos) return {};
  const size_t last = text.find_last_not_of(" \t\r\n");
  const std::string_view trimmed = text.substr(first, last - first + 1);
  int parts = 0, value = -1;
  for (const char c : trimmed) {
    if (c == '.') {
      if (value < 0 || ++parts > 3) return {};
      value = -1;
    } else if (c >= '0' && c <= '9') {
      value = (value < 0 ? 0 : value * 10) + (c - '0');
      if (value > 255) return {};
    } else {
      return {};
    }
  }
  return parts == 3 && value >= 0 ? std::string(trimmed) : std::string();
}

void SetOnlinePageOpener(std::function<void()> opener) { g_online_page_opener = std::move(opener); }

BackendKind ChosenBackend() {
  const std::string name = REXCVAR_GET(fm4_online_backend);
  if (const auto kind = ParseBackend(name)) return *kind;
  static std::once_flag warned;
  std::call_once(warned, [&] { REXLOG_WARN("Online: no backend named '{}' in this build: using the DHT", name); });
  return BackendKind::kDht;
}

std::optional<std::u16string> PartyPromptText(uint16_t key, std::u16string_view text) {
  // the key can name another table's string: only the party prompt, in any language (they all say Xbox LIVE)
  if (key != kPartyPromptKey || !REXCVAR_GET(fm4_online_play) || text.find(u"LIVE") == std::u16string_view::npos) {
    return std::nullopt;
  }
  return u"FRIENDS";
}

std::vector<Friend> ParseFriends(std::string_view setting) {
  std::vector<Friend> friends;
  for (size_t at = 0; at < setting.size();) {
    const size_t end = std::min(setting.find(',', at), setting.size());
    const std::string_view entry = setting.substr(at, end - at);
    const size_t equals = entry.find('=');
    const std::string address =
        ParseAddress(equals == std::string_view::npos ? entry : entry.substr(equals + 1));
    if (!address.empty()) {
      std::string name(equals == std::string_view::npos ? std::string_view(address) : entry.substr(0, equals));
      if (const size_t first = name.find_first_not_of(' '); first != std::string::npos) name.erase(0, first);
      friends.push_back({name.empty() ? address : std::move(name), address});
    }
    at = end + 1;
  }
  return friends;
}

std::string FriendsSetting(const std::vector<Friend>& friends) {
  std::string text;
  for (const Friend& one : friends) {
    if (!text.empty()) text += ",";
    text += one.name + "=" + one.address;
  }
  return text;
}

std::string FriendAddresses(const std::vector<Friend>& friends) {
  std::string text;
  for (const Friend& one : friends) {
    if (!text.empty()) text += ",";
    text += one.address;
  }
  return text;
}

std::string ClipboardText() {
  std::string text;
#if REX_PLATFORM_WIN32
  if (!OpenClipboard(nullptr)) return text;
  if (HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
    if (const auto* wide = static_cast<const wchar_t*>(GlobalLock(data))) {
      char utf8[128] = {};
      if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, sizeof(utf8) - 1, nullptr, nullptr) > 0) text = utf8;
      GlobalUnlock(data);
    }
  }
  CloseClipboard();
#endif
  return text;
}

std::string NewRaceSecret() {
  std::random_device random;
  std::string s;
  for (size_t i = 0; i < kSecretBytes / 2; ++i) s += fmt::format("{:04X}", uint16_t(random()));
  return s;
}

std::string MakeJoinCode(std::string_view address, uint16_t port, std::string_view secret_hex, std::string_view ipv6) {
  if (secret_hex.size() != 2 * kSecretBytes) return {};
  in_addr ip{};
  if (inet_pton(AF_INET, std::string(address).c_str(), &ip) != 1) return {};
  in6_addr ip6{};
  const bool has_v6 = !ipv6.empty() && inet_pton(AF_INET6, std::string(ipv6).c_str(), &ip6) == 1;
  std::vector<uint8_t> bytes(has_v6 ? kLongCodeBytes : kCodeBytes);
  std::memcpy(bytes.data(), &ip, 4);
  bytes[4] = uint8_t(port >> 8), bytes[5] = uint8_t(port);
  for (size_t i = 0; i < kSecretBytes; ++i) {
    const unsigned long v = std::strtoul(std::string(secret_hex.substr(2 * i, 2)).c_str(), nullptr, 16);
    bytes[6 + i] = uint8_t(v);
  }
  if (has_v6) std::memcpy(bytes.data() + 6 + kSecretBytes, &ip6, 16);
  bytes.back() = CodeCheck(bytes);
  std::string letters;
  uint32_t buffer = 0;
  int bits = 0;
  for (const uint8_t byte : bytes) {
    buffer = (buffer << 8) | byte;
    bits += 8;
    while (bits >= 5) {
      bits -= 5;
      letters += kCodeLetters[(buffer >> bits) & 31];
    }
  }
  if (bits) letters += kCodeLetters[(buffer << (5 - bits)) & 31];
  std::string code;
  for (size_t i = 0; i < letters.size(); i += 6) {
    if (i) code += '-';
    code += letters.substr(i, 6);
  }
  return code;
}

std::optional<JoinTarget> ReadJoinCode(std::string_view text) {
  std::string letters;
  for (const char raw : text) {
    if (raw == '-' || std::isspace(static_cast<unsigned char>(raw))) continue;
    char c = char(std::toupper(static_cast<unsigned char>(raw)));
    if (c == 'O') c = '0';
    if (c == 'I' || c == 'L') c = '1';
    if (kCodeLetters.find(c) == std::string_view::npos) return std::nullopt;
    letters += c;
  }
  if (letters.size() != kCodeChars && letters.size() != kLongCodeChars) return std::nullopt;
  const bool has_v6 = letters.size() == kLongCodeChars;
  std::vector<uint8_t> bytes(has_v6 ? kLongCodeBytes : kCodeBytes);
  uint32_t buffer = 0;
  int bits = 0;
  size_t at = 0;
  for (const char c : letters) {
    buffer = (buffer << 5) | uint32_t(kCodeLetters.find(c));
    bits += 5;
    if (bits >= 8) {
      bits -= 8;
      if (at < bytes.size()) bytes[at++] = uint8_t(buffer >> bits);
    }
  }
  if (at != bytes.size() || (buffer & ((1u << bits) - 1)) != 0 || CodeCheck(bytes) != bytes.back()) return std::nullopt;
  JoinTarget target;
  target.port = uint16_t(bytes[4] << 8 | bytes[5]);
  if (!target.port) return std::nullopt;
  for (size_t i = 0; i < kSecretBytes; ++i) target.secret += fmt::format("{:02X}", bytes[6 + i]);
  char shown[INET6_ADDRSTRLEN] = {};
  if (has_v6) {
    in6_addr ip6{};
    std::memcpy(&ip6, bytes.data() + 6 + kSecretBytes, 16);
    if (!inet_ntop(AF_INET6, &ip6, shown, sizeof(shown))) return std::nullopt;
    target.addresses.push_back(shown);
  }
  in_addr ip{};
  std::memcpy(&ip, bytes.data(), 4);
  if (!inet_ntop(AF_INET, &ip, shown, sizeof(shown))) return std::nullopt;
  if (ip.s_addr != 0) target.addresses.push_back(shown);  // 0.0.0.0: an IPv6-only code (a helper reached over IPv6)
  if (target.addresses.empty()) return std::nullopt;
  return target;
}

std::string GlobalIpv6() {
  std::string best;
#if REX_PLATFORM_WIN32
  ULONG size = 32 * 1024;
  std::vector<uint8_t> buffer(size);
  const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
  auto* first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
  ULONG result = GetAdaptersAddresses(AF_INET6, flags, nullptr, first, &size);
  if (result == ERROR_BUFFER_OVERFLOW) {
    buffer.resize(size);
    first = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
    result = GetAdaptersAddresses(AF_INET6, flags, nullptr, first, &size);
  }
  if (result != NO_ERROR) return best;
  ULONG longest = 0;
  for (const IP_ADAPTER_ADDRESSES* a = first; a; a = a->Next) {
    if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->IfType == IF_TYPE_TUNNEL) continue;
    for (const IP_ADAPTER_UNICAST_ADDRESS* u = a->FirstUnicastAddress; u; u = u->Next) {
      if (u->DadState != IpDadStatePreferred) continue;
      const auto* ip = reinterpret_cast<const sockaddr_in6*>(u->Address.lpSockaddr);
      if ((ip->sin6_addr.s6_addr[0] & 0xE0) != 0x20) continue;  // 2000::/3, global
      if (best.empty() || u->PreferredLifetime > longest) {
        char text[INET6_ADDRSTRLEN] = {};
        if (inet_ntop(AF_INET6, &ip->sin6_addr, text, sizeof(text))) {
          best = text;
          longest = u->PreferredLifetime;
        }
      }
    }
  }
#endif
  return best;
}

std::string ParsePublicAddress(std::string_view text) {
  const size_t first = text.find_first_not_of(" \t\r\n");
  if (first == std::string_view::npos) return {};
  const size_t last = text.find_last_not_of(" \t\r\n");
  const std::string trimmed(text.substr(first, last - first + 1));
  in6_addr ip6{};
  if (inet_pton(AF_INET6, trimmed.c_str(), &ip6) == 1) {
    return (ip6.s6_addr[0] & 0xE0) == 0x20 ? trimmed : std::string();
  }
  if (ParseAddress(trimmed).empty()) return {};
  in_addr ip{};
  if (inet_pton(AF_INET, trimmed.c_str(), &ip) != 1) return {};
  const uint32_t v = ntohl(ip.s_addr);
  const bool hidden = (v >> 24) == 10 || (v >> 24) == 127 || (v >> 24) == 0 || (v >> 20) == 0xAC1 || (v >> 16) == 0xC0A8 ||
                      (v >> 16) == 0xA9FE || (v >> 22) == (0x64400000u >> 22) || (v >> 28) >= 0xE;
  return hidden ? std::string() : trimmed;
}

namespace {
HostInfo ComputeHostInfo() {
  namespace tunnel = rex::system::tunnel;
  const std::string key = tunnel::Active() ? tunnel::HostKey() : std::string();
  if (key.empty()) return {};
  const auto port = uint16_t(std::atoi(rex::cvar::GetFlagByName("xnet_relay_port").c_str()));
  const tunnel::RouterPort status = tunnel::RouterStatus();
  const std::string external = tunnel::PublicAddress();
  // What the host typed comes first; then what the router said; then this PC's own addresses.
  const std::string typed = ParsePublicAddress(std::string(REXCVAR_GET(fm4_online_public_address)));
  const bool typed_v6 = typed.find(':') != std::string::npos;
  std::string address = !typed.empty() && !typed_v6 ? typed : status == tunnel::RouterPort::kOpen ? external : std::string();
  const bool reachable_v4 = !address.empty();
  if (address.empty()) {
    const std::vector<NetworkAdapter> adapters = NetworkAdapters();
    address = ResolveNetworkAddress(std::string(REXCVAR_GET(fm4_online_network)), adapters);
    if (address.empty() && !adapters.empty()) address = adapters.front().address;
  }
  // A short code when the IPv4 address reaches the internet; otherwise it carries IPv6 as well.
  const std::string ipv6 = typed_v6 ? typed : reachable_v4 ? std::string() : GlobalIpv6();
  HostInfo info;
  info.code = MakeJoinCode(address, port, key, ipv6);
  const std::string any_v6 = typed_v6 ? typed : GlobalIpv6();
  // C3: with no port open on the router, friends get the race socket's address as the internet sees it (a STUN
  // answer), and ask me to punch toward them; only when the router kept the port (the code has one port)
  std::string friends_v4 = address;
  if (typed.empty() && status != tunnel::RouterPort::kOpen) {
    const std::string mapped = tunnel::MappedAddress();
    const size_t colon = mapped.rfind(':');
    if (colon != std::string::npos && std::atoi(mapped.c_str() + colon + 1) == port) friends_v4 = mapped.substr(0, colon);
  }
  info.friends_code = MakeJoinCode(friends_v4, port, key, any_v6);
  if (!typed.empty()) {
    info.note = fmt::format("Using your PUBLIC ADDRESS. Forward UDP {} to this PC on your router.", port);
  } else if (status == tunnel::RouterPort::kOpen) {
    info.note = "Ready: friends can join over the internet. Press A to copy the code.";
  } else if (status == tunnel::RouterPort::kOpening) {
    info.note = "Asking your router to open the port...";
  } else if (!ipv6.empty()) {
    info.note = "Works at home. Over the internet, only friends with IPv6, if your router lets them in.";
  } else if (status == tunnel::RouterPort::kSharedAddress) {
    info.note = "Your provider shares your address, so this code only works at home. Let a friend host, or use a VPN (see the online guide).";
  } else {
    info.note = fmt::format("This code only works at home. Turn on UPnP, or forward UDP {} and fill in PUBLIC ADDRESS.", port);
  }
  return info;
}
}  // namespace

// The ONLINE page asks every frame and presence every few seconds; the adapters and IPv6 lookups behind it are
// slow, so one answer serves for a second.
HostInfo CurrentHostInfo() {
  static std::mutex mutex;
  static std::chrono::steady_clock::time_point at{};
  static HostInfo cached;
  std::lock_guard lock(mutex);
  const auto now = std::chrono::steady_clock::now();
  if (at == std::chrono::steady_clock::time_point{} || now - at >= std::chrono::seconds(1)) {
    cached = ComputeHostInfo();
    at = now;
  }
  return cached;
}

bool CopyToClipboard(const std::string& text) {
#if REX_PLATFORM_WIN32
  if (!OpenClipboard(nullptr)) return false;
  EmptyClipboard();
  bool done = false;
  if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1)) {
    if (void* to = GlobalLock(memory)) {
      std::memcpy(to, text.c_str(), text.size() + 1);
      GlobalUnlock(memory);
      done = SetClipboardData(CF_TEXT, memory) != nullptr;
    }
    if (!done) GlobalFree(memory);
  }
  CloseClipboard();
  return done;
#else
  (void)text;
  return false;
#endif
}

void ApplySavedOnlineSettings(config::HostConfig& config) {
  LoadSetting(config, kPlay, "false");
  LoadSetting(config, kNetwork, "auto");
  LoadSetting(config, kFriends, "");
  LoadSetting(config, kMode, "network");
  LoadSetting(config, kJoinCode, "");
  LoadSetting(config, "fm4_online_public_address", "");
  LoadSetting(config, "fm4_online_who", "friends");
  LoadSetting(config, "fm4_online_tag", "");
  LoadSetting(config, "fm4_online_public_board", "true");
  LoadSetting(config, "fm4_online_instant_invites", "true");
  LoadSetting(config, "xnet_help_relay", "true");
  LoadSetting(config, "fm4_online_hide_address", "false");
  LoadSetting(config, "fm4_online_meeting_points", "");
  LoadSetting(config, "fm4_online_public_race", "false");
  LoadSetting(config, "fm4_online_stun", "stun.l.google.com:19302");
  LoadSetting(config, "fm4_online_backend", "dht");

  const bool play = REXCVAR_GET(fm4_online_play);
  const bool was_on = rex::cvar::GetFlagByName("xnet_online") == "true";
  if (!FromCommandLine("xnet_online") && !rex::cvar::SetFlagByName("xnet_online", play ? "true" : "false")) {
    REXLOG_ERROR("Online play: this build's SDK has no network play");
    return;
  }
  if (was_on && !play) rex::kernel::xam::ResetOnlineIdentity();
  if (was_on != play) rex::kernel::xam::NotifyOnlineChanged(play);

  std::string relay_host = "false", relay_join;
  const std::string mode = REXCVAR_GET(fm4_online_mode);
  if (play) {
    if (!FromCommandLine("xnet_address")) {
      const std::string network = REXCVAR_GET(fm4_online_network);
      const std::string address = ResolveNetworkAddress(network, NetworkAdapters());
      if (network != "auto" && address.empty()) {
        REXLOG_WARN("Online play: the network {} is not up: using this PC's main one", network);
      }
      rex::cvar::SetFlagByName("xnet_address", address);
    }
    SetUnlessLaunchOption("xnet_peers", FriendAddresses(ParseFriends(REXCVAR_GET(fm4_online_friends))));
    if (mode == "host") {
      // One key for good, so a code handed out stays right from one session to the next.
      std::string key = config.Get(kHostKey).value_or("");
      if (key.size() != 2 * kSecretBytes) {  // (an old 8-digit key is replaced: codes now carry 80 bits)
        key = NewRaceSecret();
        config.Set(kHostKey, config::Quote(key));
        if (!config.Save()) REXLOG_WARN("Online play: could not keep the host key");
      }
      SetUnlessLaunchOption("xnet_relay_key", key);
      // A fresh random port each time hosting starts (the join code carries it), so a port someone learned
      // can't be hammered for good; kept at 47624 when the player forwarded it by hand (PUBLIC ADDRESS set).
      if (REXCVAR_GET(fm4_online_public_address)[0] == '\0') {
        std::random_device random;
        SetUnlessLaunchOption("xnet_relay_port", std::to_string(49152 + random() % 16000));
      } else {
        SetUnlessLaunchOption("xnet_relay_port", "47624");
      }
      relay_host = "true";
    } else if (mode == "join") {
      if (const auto target = ReadJoinCode(std::string(REXCVAR_GET(fm4_online_join_code)))) {
        std::string addresses;
        for (const std::string& one : target->addresses) addresses += (addresses.empty() ? "" : ",") + one;
        relay_join = fmt::format("{}:{}:{}", target->port, target->secret, addresses);
      } else {
        REXLOG_WARN("Online play: no valid join code saved");
      }
    }
  }
  SetUnlessLaunchOption("xnet_relay_host", relay_host);
  SetUnlessLaunchOption("xnet_relay_join", relay_join);

#if REX_PLATFORM_WIN32
  static const bool winsock_ready = [] {
    WSADATA data;
    return WSAStartup(MAKEWORD(2, 2), &data) == 0;
  }();
  (void)winsock_ready;
#endif
  // Stopping the old connection can take a moment, and a join goes on waiting for its host: not on this thread.
  std::thread([] { rex::system::tunnel::Apply(); }).detach();
  REXLOG_INFO("Online play: {}, connection {}, network {}, backend {}", play ? "on" : "off", mode,
              std::string(REXCVAR_GET(fm4_online_network)), BackendDescription(ChosenBackend()));
}

}  // namespace fm4_static_recomp::online

// The lobby's connect listener (sub_82693F68), its state just read (r10): a joiner who was not invited is refused
// unless the state is 6. Invites went through Xbox LIVE, so with online play a private lobby takes whoever finds it.
void Fm4OnlineLobbyOpen(PPCRegister& r10) {
  if (REXCVAR_GET(fm4_online_play)) r10.u64 = 6;
}

// INVITE FRIENDS' action (sub_8253D558), before it asks for the Xbox friends list, which isn't there: friends are
// on the ONLINE tab. True skips the call.
bool Fm4OnlineInviteFriends() {
  if (!REXCVAR_GET(fm4_online_play) || !fm4_static_recomp::online::g_online_page_opener) return false;
  fm4_static_recomp::online::g_online_page_opener();
  return true;
}

// Y in the party lobby (sub_82540AC8), before it asks for the Xbox LIVE party (XamShowPartyUI): with online play,
// FRIENDS, the ONLINE tab (the bar says so: online::PartyPromptText). True skips the party.
bool Fm4OnlinePartyButton() { return Fm4OnlineInviteFriends(); }

// XStringVerify could not reach Xbox LIVE (2): the text is fine (0); see main-xex.toml.
void Fm4OfflineStringVerify(PPCRegister& r3) {
  static bool logged = false;
  if (!logged) {
    logged = true;
    REXLOG_INFO("Online: text check has no Xbox LIVE to ask: accepted");
  }
  r3.u64 = 0;
}
void Fm4OfflineStringResult(PPCRegister& r11) { r11.u64 = 0; }
// XStringVerify failed (no LIVE filter offline): the text is fine (main-xex.toml).
bool Fm4OfflineStringNoResponse(PPCRegister& r3) { return r3.u32 != 0; }
