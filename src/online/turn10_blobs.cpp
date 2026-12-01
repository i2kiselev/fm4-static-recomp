// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.

// What friends' games swap by doorbell: storefront lists and files, club rosters, shared cars.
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
#include <tuple>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>
#include <fmt/format.h>

namespace fm4_static_recomp::online::turn10 {

}  // namespace fm4_static_recomp::online::turn10

namespace fm4_static_recomp::online {
using namespace turn10;

std::string Turn10Blob(const std::string& what) {
  if (what == "cars" || what.rfind("car:", 0) == 0) {  // my shared cars: the list, or one (create + textures)
    std::lock_guard<std::mutex> lock(g_club_lock);
    std::ifstream in(g_club_dir / "cars" / "cars.txt");
    uint32_t id;
    long long when;
    std::string list;
    while (in >> id >> when) {
      if (what == "cars") {
        list += fmt::format("{} {}\n", id, when);
      } else if (what == "car:" + std::to_string(id)) {
        const std::string create = ReadAll(g_club_dir / "cars" / (std::to_string(id) + ".create"));
        SharedCar c;
        ReadSharedCar(create, c);
        const std::string textures = ReadAll(g_club_dir / "cars" / (std::to_string(c.textures) + ".textures"));
        std::string out(4, '\0');
        for (int i = 0; i < 4; ++i) out[size_t(i)] = char(create.size() >> (24 - 8 * i));
        return out + create + textures;
      }
    }
    return list;
  }
  if (what == "club") {  // my club's roster (I lead it): "id\ttag\tname" then "xuid role name" (me as "self")
    uint64_t me;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      me = g_player.xuid;
    }
    std::lock_guard<std::mutex> lock(g_club_lock);
    const Club c = LoadClub();
    std::string out = fmt::format("{}\t{}\t{}\t{}\n", c.id, c.tag, c.name, c.description);
    for (const ClubMember& m : c.members)
      out += (m.xuid == me ? std::string("self") : std::to_string(m.xuid)) + fmt::format(" {} {}\n", m.role, m.name);
    return out;
  }
  std::lock_guard<std::mutex> lock(g_files_lock);
  LoadFiles();
  if (what == "files") {
    std::string out;
    for (const StoreFile& f : g_files)
      out += fmt::format("{} {} {} {} {} {} {} {} {}\n", f.id, f.type, f.kind, f.price, f.quantity, f.layers, f.payload,
                         f.when, f.title);
    return out;
  }
  if (what.rfind("file:", 0) == 0) {
    const uint32_t id = uint32_t(std::strtoul(what.c_str() + 5, nullptr, 10));
    for (const StoreFile& f : g_files)
      if (f.id == id) {
        const std::string create = ReadAll(g_files_dir / (std::to_string(id) + ".create"));
        const std::string payload = ReadAll(g_files_dir / (std::to_string(id) + ".payload"));
        std::string out(4, '\0');
        for (int i = 0; i < 4; ++i) out[size_t(i)] = char(create.size() >> (24 - 8 * i));
        return out + create + payload;
      }
  }
  return {};
}

std::vector<std::string> Turn10FriendBlob(uint64_t friend_id, const std::string& raw_name, const std::string& what,
                                          const std::string& data) {
  const std::string name = CleanName(raw_name);
  if (what == "cars" || what.rfind("car:", 0) == 0) {  // a club member's shared cars
    std::lock_guard<std::mutex> lock(g_club_lock);
    const std::filesystem::path dir = g_club_dir / "cars" / "friends";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (what == "cars") {
      std::vector<std::string> next;
      std::istringstream in(data);
      uint32_t id;
      long long when;
      while (in >> id >> when)
        if (!std::filesystem::exists(dir / fmt::format("{:016x}-{}.create", friend_id, id), ec) && next.size() < 12)
          next.push_back("car:" + std::to_string(id));
      return next;
    }
    if (data.size() < 4) return {};
    const uint32_t size = uint32_t(uint8_t(data[0])) << 24 | uint32_t(uint8_t(data[1])) << 16 |
                          uint32_t(uint8_t(data[2])) << 8 | uint8_t(data[3]);
    if (size > data.size() - 4) return {};
    const uint32_t theirs = uint32_t(std::strtoul(what.c_str() + 4, nullptr, 10));
    const std::string stem = fmt::format("{:016x}-{}", friend_id, theirs);
    std::ofstream(dir / (stem + ".create"), std::ios::binary).write(data.data() + 4, std::streamsize(size));
    std::ofstream(dir / (stem + ".textures"), std::ios::binary)
        .write(data.data() + 4 + size, std::streamsize(data.size() - 4 - size));
    uint32_t local = 100000;
    {
      std::ifstream in(dir / "cars.txt");
      uint32_t l, t;
      uint64_t o;
      long long w;
      std::string n;
      while (in >> l >> t >> o >> w >> n) local = std::max(local, l + 1);
    }
    std::string safe = name;
    for (char& ch : safe)
      if (ch == ' ') ch = '_';
    std::ofstream(dir / "cars.txt", std::ios::app) << local << ' ' << theirs << ' ' << friend_id << ' ' << std::time(nullptr)
                                                   << ' ' << safe << '\n';
    REXLOG_INFO("Turn 10 stand-in: {}'s shared car kept for the club garage (car {})", name, local);
    return {};
  }
  if (what == "club") {  // my club's leader sent its roster: mine follows it (me by my real id)
    std::lock_guard<std::mutex> lock(g_club_lock);
    Club c = LoadClub();
    std::istringstream in(data);
    std::string head;
    std::getline(in, head);
    if (!c.id || std::to_string(c.id) != head.substr(0, head.find('\t'))) return {};
    // only my club's leader (as my roster has it) speaks for the club; a MAKE LEADER handover reaches me through
    // the old leader's roster first, so the new leader is followed after that
    if (!std::any_of(c.members.begin(), c.members.end(),
                     [&](const ClubMember& x) { return x.xuid == friend_id && x.role == 1; })) {
      REXLOG_WARN("Turn 10 stand-in: a club roster from {} refused (not the club's leader)", name);
      return {};
    }
    uint64_t me;
    std::string my_name;
    {
      std::lock_guard<std::mutex> plock(g_player_lock);
      me = g_player.xuid, my_name = g_player.gamertag;
    }
    std::vector<ClubMember> members;
    std::string who;
    ClubMember m;
    while (in >> who >> m.role) {
      std::getline(in >> std::ws, m.name);
      m.name = CleanName(m.name);
      m.xuid = who == "self" ? friend_id : std::strtoull(who.c_str(), nullptr, 10);
      if (m.xuid == g_my_friend_id.load()) m.xuid = me, m.name = my_name;
      members.push_back(m);
    }
    if (std::any_of(members.begin(), members.end(), [&](const ClubMember& x) { return x.xuid == me; })) {
      c.members = members;
      {  // "id\ttag\tname\tdescription": the leader's settings
        std::vector<std::string> head_fields;
        size_t at = 0;
        while (true) {
          const size_t tab = head.find('\t', at);
          head_fields.push_back(head.substr(at, tab == std::string::npos ? std::string::npos : tab - at));
          if (tab == std::string::npos) break;
          at = tab + 1;
        }
        if (head_fields.size() >= 3 && !head_fields[2].empty()) c.name = CleanText(head_fields[2], 64);
        if (head_fields.size() >= 4) c.description = CleanText(head_fields[3], 512);
      }
      SaveClub(c);
      // the new leader's own roster: my handover (MAKE LEADER) has reached them
      if (std::any_of(members.begin(), members.end(), [&](const ClubMember& x) { return x.xuid == friend_id && x.role == 1; })) {
        std::error_code ec;
        std::filesystem::remove(g_club_dir / "handover", ec);
      }
      REXLOG_INFO("Turn 10 stand-in: club roster from {} ({} members)", name, members.size());
    }
    return {};
  }
  std::lock_guard<std::mutex> lock(g_files_lock);
  LoadFiles();
  std::vector<std::string> next;
  if (what == "files") {
    std::vector<FriendFile>& list = g_friend_lists[friend_id];
    list.clear();
    std::istringstream in(data);
    FriendFile f;
    while (in >> f.their_id >> f.file.type >> f.file.kind >> f.file.price >> f.file.quantity >> f.file.layers >>
           f.file.payload >> f.file.when) {
      std::getline(in >> std::ws, f.file.title);
      f.file.title = CleanText(f.file.title, 256);
      f.owner = {friend_id, name};
      list.push_back(f);
      const bool have = std::any_of(g_friend_files.begin(), g_friend_files.end(), [&](const FriendFile& o) {
        return o.owner.xuid == friend_id && o.their_id == f.their_id;
      });
      if (!have && next.size() < 36) next.push_back("file:" + std::to_string(f.their_id));
    }
    return next;
  }
  if (what.rfind("file:", 0) != 0 || data.size() < 4) return next;
  const uint32_t their_id = uint32_t(std::strtoul(what.c_str() + 5, nullptr, 10));
  const uint32_t create_size = uint32_t(uint8_t(data[0])) << 24 | uint32_t(uint8_t(data[1])) << 16 |
                               uint32_t(uint8_t(data[2])) << 8 | uint8_t(data[3]);
  if (create_size > data.size() - 4) return next;
  // held already (two answers to one ask can cross): one copy per friend and file
  if (std::any_of(g_friend_files.begin(), g_friend_files.end(),
                  [&](const FriendFile& o) { return o.owner.xuid == friend_id && o.their_id == their_id; }))
    return next;
  if (!IsFriendId(friend_id) &&
      size_t(std::count_if(g_friend_files.begin(), g_friend_files.end(),
                           [](const FriendFile& o) { return !IsFriendId(o.owner.xuid); })) >= kMaxPublicFiles) {
    static std::atomic<bool> told{false};
    if (!told.exchange(true)) REXLOG_WARN("Turn 10 stand-in: {} public files held already: no more kept", kMaxPublicFiles);
    return next;
  }
  for (const FriendFile& listed : g_friend_lists[friend_id]) {
    if (listed.their_id != their_id) continue;
    if (!StoreFileValid(listed.file.kind, listed.file.price, data.substr(4, create_size),
                                   data.substr(4 + create_size))) {
      REXLOG_WARN("Turn 10 stand-in: {}'s {} \"{}\" refused: not a well-formed file", name, listed.file.kind,
                  listed.file.title);
      break;
    }
    FriendFile f = listed;
    f.file.id = 100000;
    for (const FriendFile& o : g_friend_files) f.file.id = std::max(f.file.id, o.file.id + 1);
    std::error_code ec;
    std::filesystem::create_directories(g_files_dir / "friends", ec);
    std::ofstream(FriendFilePath(f, ".create"), std::ios::binary).write(data.data() + 4, std::streamsize(create_size));
    std::ofstream(FriendFilePath(f, ".payload"), std::ios::binary)
        .write(data.data() + 4 + create_size, std::streamsize(data.size() - 4 - create_size));
    std::ofstream(g_files_dir / "friends" / "files.txt", std::ios::app)
        << f.file.id << ' ' << f.their_id << ' ' << f.owner.xuid << ' ' << f.file.type << ' ' << f.file.kind << ' '
        << f.file.price << ' ' << f.file.quantity << ' ' << f.file.layers << ' ' << f.file.payload << ' ' << f.file.when
        << ' ' << f.owner.gamertag << '\t' << f.file.title << '\n';
    g_friend_files.push_back(f);
    REXLOG_INFO("Turn 10 stand-in: {}'s {} \"{}\" kept (file {})", name, f.file.kind, f.file.title, f.file.id);
    break;
  }
  return next;
}

}  // namespace fm4_static_recomp::online
