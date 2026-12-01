// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.

#include "online/meeting_points.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#endif

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/xnet_tunnel.h>

#include "online/doorbell.h"
#include "online_play.h"

namespace fm4_static_recomp::online {

namespace {

constexpr const char* kGame = "fm4";
constexpr size_t kMaxPoints = 4, kMaxRaces = 10;
constexpr auto kAnnounceEvery = std::chrono::seconds(20), kListEvery = std::chrono::seconds(10),
               kIntroEvery = std::chrono::seconds(2);

std::mutex g_mutex;
std::vector<PublicRace> g_races;           // under g_mutex
std::vector<std::string> g_point_numbers;  // under g_mutex: the points resolved ("ip:port"), for checking senders
std::atomic<bool> g_started{false};

// "host:port" (a name or an address; "[v6]:port") to numeric "ip:port" / "[v6]:port", or "".
std::string Resolve(const std::string& point) {
  const size_t colon = point.rfind(':');
  if (colon == std::string::npos) return {};
  std::string host = point.substr(0, colon);
  if (host.size() > 2 && host.front() == '[') host = host.substr(1, host.size() - 2);
  const std::string port = point.substr(colon + 1);
  addrinfo hints{}, *res = nullptr;
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_DGRAM;
  if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res) != 0 || !res) return {};
  char text[INET6_ADDRSTRLEN] = {};
  std::string out;
  if (res->ai_family == AF_INET) {
    inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(res->ai_addr)->sin_addr, text, sizeof(text));
    out = std::string(text) + ":" + port;
  } else if (res->ai_family == AF_INET6) {
    inet_ntop(AF_INET6, &reinterpret_cast<sockaddr_in6*>(res->ai_addr)->sin6_addr, text, sizeof(text));
    out = "[" + std::string(text) + "]:" + port;
  }
  freeaddrinfo(res);
  return out;
}

// The address part of "ip:port" / "[v6]:port" / "v6:port" (the tunnel writes IPv6 without brackets).
std::string HostPart(std::string a) {
  const size_t colon = a.rfind(':');
  if (colon != std::string::npos) a = a.substr(0, colon);
  if (a.size() > 2 && a.front() == '[') a = a.substr(1, a.size() - 2);
  if (a.rfind("::ffff:", 0) == 0) a = a.substr(7);
  return a;
}

// "[v6]:port" -> "v6:port" (tunnel::Punch splits at the last ':')
std::string ForPunch(const std::string& a) {
  if (a.size() > 2 && a.front() == '[') {
    const size_t end = a.find("]:");
    if (end != std::string::npos) return a.substr(1, end - 1) + a.substr(end + 1);
  }
  return a;
}

bool FromAPoint(const std::string& from) {
  const std::string host = HostPart(from);
  std::lock_guard lock(g_mutex);
  return std::any_of(g_point_numbers.begin(), g_point_numbers.end(),
                     [&](const std::string& p) { return HostPart(p) == host; });
}

void Run() {
  namespace tunnel = rex::system::tunnel;
  // a meeting point's "MP1 PUNCH <address>" (an introduction): send toward that player so my router lets them in
  tunnel::SetSideHandler([](const std::string& from, const std::string& message) {
    if (!FromAPoint(from)) return;  // only the meeting points I added
    if (message.rfind("MP1 PUNCH ", 0) == 0) {
      const std::string at = ForPunch(message.substr(10));
      for (int i = 0; i < 3; ++i) tunnel::Punch(at);
      static std::atomic<int> logged{0};
      if (logged++ < 5) REXLOG_INFO("Meeting point: introduced to a player, punched toward them");
    } else if (message.rfind("MP1 OK ", 0) == 0) {
      static std::atomic<bool> logged{false};
      if (!logged.exchange(true)) REXLOG_INFO("Meeting point: my race is listed");
    }
  });
  Doorbell lister;  // its own socket for the lists (the race socket may not be up)
  auto next_announce = std::chrono::steady_clock::now(), next_list = next_announce, next_intro = next_announce;
  std::string last_points;
  size_t last_count = size_t(-1);
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const std::string setting = rex::cvar::GetFlagByName("fm4_online_meeting_points");
    if (rex::cvar::GetFlagByName("fm4_online_play") != "true" || setting.empty()) {
      std::lock_guard lock(g_mutex);
      g_races.clear();
      last_count = size_t(-1);
      continue;
    }
    const auto now = std::chrono::steady_clock::now();
    if (setting != last_points) {  // (re)resolve the points when the setting changes
      last_points = setting;
      std::vector<std::string> numbers;
      for (const std::string& p : ReadMeetingPoints(setting))
        if (const std::string n = Resolve(p); !n.empty()) numbers.push_back(n);
      std::lock_guard lock(g_mutex);
      g_point_numbers = numbers;
      REXLOG_INFO("Meeting point: {} set", numbers.size());
    }
    std::vector<std::string> points;
    {
      std::lock_guard lock(g_mutex);
      points = g_point_numbers;
    }
    // a host with PUBLIC RACE on (and WHO CAN JOIN = ANYONE): announced from the race socket
    const HostInfo host = CurrentHostInfo();
    const bool listed = !host.code.empty() && rex::cvar::GetFlagByName("fm4_online_public_race") == "true" &&
                        rex::cvar::GetFlagByName("fm4_online_who") == "anyone" &&
                        rex::cvar::GetFlagByName("fm4_online_hide_address") != "true";
    // why a race isn't listed, once per change (for bug reports)
    static std::string last_why = "-";
    const std::string why =
        host.code.empty() ? "" :
        rex::cvar::GetFlagByName("fm4_online_public_race") != "true" ? "" :
        rex::cvar::GetFlagByName("fm4_online_who") != "anyone" ? "not listed: WHO CAN JOIN is " + rex::cvar::GetFlagByName("fm4_online_who") :
        rex::cvar::GetFlagByName("fm4_online_hide_address") == "true" ? "not listed: HIDE MY ADDRESS is on" :
        points.empty() ? "not listed: no meeting point could be found" : "listing my race";
    if (why != last_why) {
      last_why = why;
      if (!why.empty()) REXLOG_INFO("Meeting point: {}", why);
    }
    if (listed && now >= next_announce) {
      next_announce = now + kAnnounceEvery;
      const std::string listing = MakeListing(rex::cvar::GetFlagByName("user_name"), tunnel::PlayerCount(), 16,
                                              host.code);
      for (const auto& p : points) tunnel::SendSide(ForPunch(p), std::string("MP1 ANNOUNCE ") + kGame + " " + listing);
    }
    // the lists
    if (now >= next_list) {
      next_list = now + kListEvery;
      for (const auto& p : points) lister.Send(p, Bytes{'M', 'P', '1', ' ', 'L', 'I', 'S', 'T', ' ', 'f', 'm', '4'});
      std::vector<PublicRace> races;
      const auto until = now + std::chrono::milliseconds(800);
      while (std::chrono::steady_clock::now() < until) {
        const auto got = lister.Receive(200);
        if (!got || !FromAPoint(got->first)) continue;
        const std::string text(got->second.begin(), got->second.end());
        for (PublicRace& r : ParseRaces(text))
          if (std::none_of(races.begin(), races.end(), [&](const PublicRace& o) { return o.code == r.code; }) &&
              r.code != host.code)
            races.push_back(std::move(r));
      }
      if (races.size() > kMaxRaces) races.resize(kMaxRaces);
      if (races.size() != last_count) {
        last_count = races.size();
        REXLOG_INFO("Meeting point: {} public race{}", races.size(), races.size() == 1 ? "" : "s");
      }
      std::lock_guard lock(g_mutex);
      g_races = std::move(races);
    }
    // joining a listed race: ask the meeting points to introduce me (from the race socket, every 2 s)
    const bool joining = host.code.empty() && tunnel::Status() == tunnel::Link::kConnecting &&
                         rex::cvar::GetFlagByName("fm4_online_mode") == "join";
    if (joining && now >= next_intro) {
      next_intro = now + kIntroEvery;
      const std::string target = rex::cvar::GetFlagByName("fm4_online_join_code");
      std::vector<PublicRace> races;
      {
        std::lock_guard lock(g_mutex);
        races = g_races;
      }
      for (const PublicRace& r : races) {
        if (r.code != target) continue;
        for (const auto& p : points) tunnel::SendSide(ForPunch(p), std::string("MP1 INTRO ") + kGame + " " + r.host);
        static std::atomic<int> logged{0};
        if (logged++ < 3) REXLOG_INFO("Meeting point: asked to be introduced to {}'s race", r.name);
      }
    }
  }
}

}  // namespace

std::string MakeListing(const std::string& name, int players, int max_players, const std::string& code) {
  std::string safe;
  for (const char c : name)
    if (c > 0x20 && c < 0x7F && c != '|') safe += c;
  if (safe.size() > 24) safe.resize(24);
  if (safe.empty()) safe = "PLAYER";
  return safe + "|" + std::to_string(std::clamp(players, 0, 99)) + "|" + std::to_string(std::clamp(max_players, 1, 99)) +
         "|" + code;
}

std::vector<PublicRace> ParseRaces(const std::string& answer) {
  std::vector<PublicRace> out;
  std::istringstream in(answer);
  std::string line;
  if (!std::getline(in, line) || line.rfind("MP1 RACES", 0) != 0) return out;
  while (std::getline(in, line) && out.size() < kMaxRaces) {
    const size_t space = line.find(' ');
    if (space == std::string::npos) continue;
    PublicRace r;
    r.host = line.substr(0, space);
    std::vector<std::string> f;
    std::istringstream fields(line.substr(space + 1));
    for (std::string part; std::getline(fields, part, '|');) f.push_back(part);
    if (f.size() != 4 || f[0].empty() || !ReadJoinCode(f[3])) continue;
    for (const char c : f[0])  // the host's name, as the race list shows it: printable, one word, short
      if (c > 0x20 && c < 0x7F && c != '{' && c != '}' && r.name.size() < 24) r.name += c;
    const size_t colon = r.host.rfind(':');  // the host as the meeting point saw it: IPv4:port (sent back in INTRO)
    const int port = colon == std::string::npos ? 0 : std::atoi(r.host.c_str() + colon + 1);
    if (r.name.empty() || port <= 0 || port > 65535 || ParseAddress(r.host.substr(0, colon)).empty()) continue;
    r.players = std::atoi(f[1].c_str());
    r.max_players = std::max(1, std::atoi(f[2].c_str()));
    r.code = f[3];
    out.push_back(std::move(r));
  }
  return out;
}

std::vector<std::string> ReadMeetingPoints(const std::string& setting) {
  std::vector<std::string> out;
  std::string part;
  std::istringstream in(setting);
  while (std::getline(in, part, ',') && out.size() < kMaxPoints) {
    part.erase(std::remove_if(part.begin(), part.end(), [](char c) { return c == ' ' || c == '\t'; }), part.end());
    const size_t colon = part.rfind(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= part.size()) continue;
    const int port = std::atoi(part.c_str() + colon + 1);
    if (port <= 0 || port > 65535 || part.find_first_not_of("0123456789", colon + 1) != std::string::npos) continue;
    if (part.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-:[]") != std::string::npos)
      continue;
    if (std::find(out.begin(), out.end(), part) == out.end()) out.push_back(part);
  }
  return out;
}

void StartMeetingPoints() {
  if (g_started.exchange(true)) return;
  std::thread(Run).detach();
}

std::vector<PublicRace> PublicRaces() {
  std::lock_guard lock(g_mutex);
  return g_races;
}

}  // namespace fm4_static_recomp::online
