// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.

// MESSAGE CENTER: my inbox, messages and notices to and from friends.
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

// this file's own helpers
static void SaveInbox();

std::mutex g_inbox_lock;
std::vector<InboxItem> g_inbox;
bool g_inbox_loaded = false;
std::filesystem::path g_inbox_file;
std::vector<Outgoing> g_outbox;  // under g_inbox_lock

void LoadInbox() {  // under g_inbox_lock
  if (g_inbox_loaded || g_inbox_file.empty()) return;
  g_inbox_loaded = true;
  std::ifstream in(g_inbox_file);
  InboxItem n;
  long long when = 0;
  std::string hex;
  while (in >> n.id >> n.type >> n.read >> when >> n.from >> hex) n.when = when, n.params = Unhex(hex), g_inbox.push_back(n);
}

static void SaveInbox() {  // under g_inbox_lock
  std::ofstream out(g_inbox_file);
  for (const InboxItem& n : g_inbox)
    out << n.id << ' ' << n.type << ' ' << n.read << ' ' << n.when << ' ' << n.from << ' ' << (n.params.empty() ? "-" : Hex(n.params)) << '\n';
}

bool HandleMessages(const Call& call, Answer& answer) {
  const std::string& method = call.method;
  const std::string& service = call.service;
  const std::string& params = call.params;
  std::string& body = answer.body;
  uint32_t& fail_code = answer.fail_code;
  std::string& fail_message = answer.fail_message;
  (void)service, (void)params, (void)body, (void)fail_code, (void)fail_message;
  if (method == "RetrieveForUser") {
    // MESSAGE CENTER: my inbox, newest first
    XtswReader in{params};
    in.Read(2);  // nonce
    const uint32_t max = uint32_t(in.Read(4)), room = uint32_t(in.Read(4));
    uint64_t me;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      me = g_player.xuid;
    }
    Xtsw r;
    std::string block;
    {
      std::lock_guard<std::mutex> lock(g_inbox_lock);
      LoadInbox();
      std::vector<const InboxItem*> items;
      for (auto it = g_inbox.rbegin(); it != g_inbox.rend(); ++it) {
        if (max && items.size() >= max) break;
        if (room && block.size() + it->params.size() > room) break;
        items.push_back(&*it);
        block += it->params;
      }
      r.U32(uint32_t(items.size()));
      for (const InboxItem* n : items) {
        const uint64_t expires = uint64_t(n->when + 30 * 86400 + 11644473600LL) * 10000000ull;  // FILETIME
        r.U64(n->id), r.U64(me), r.U16(uint16_t(n->type)), r.U8(0), r.U8(n->read), r.U32(0), r.U64(expires);
        r.U16(uint16_t(n->params.size()));
      }
    }
    r.Bytes(block);  // parameterBlock
    r.U32(30);       // nextRetrieveSeconds
    body = r.out;
  } else if (method == "MarkRead" || method == "Clear") {
    XtswReader in{params};
    const uint64_t id = in.Read(8);
    std::lock_guard<std::mutex> lock(g_inbox_lock);
    LoadInbox();
    if (method == "MarkRead") {
      for (InboxItem& n : g_inbox)
        if (n.id == id) n.read = true;
    } else {
      g_inbox.erase(std::remove_if(g_inbox.begin(), g_inbox.end(), [&](const InboxItem& n) { return n.id == id; }),
                    g_inbox.end());
    }
    SaveInbox();
  } else if (method == "GetCategories") {
    Xtsw r;
    r.EmptyArray();
    body = r.out;
  } else if (method == "SendTextNotification") {
    // a message to a friend: "<my name>: <text>", out by doorbell (presence)
    XtswReader in{params};
    const uint64_t to = in.Read(8);
    const std::string text = in.Bytes();
    std::string name;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      name = g_player.gamertag;
    }
    Xtsw m;
    m.Bytes((name + ": " + text).substr(0, 300));  // MessageNotificationParameters {Message}
    {
      std::lock_guard<std::mutex> lock(g_inbox_lock);
      g_outbox.push_back({to, 256, m.out});
    }
    REXLOG_INFO("Turn 10 stand-in: a message to {:016X} queued", to);
    Xtsw r;
    r.U64(uint64_t(std::time(nullptr)));  // notificationId
    body = r.out;
  } else {
    return false;
  }
  return true;
}

}  // namespace fm4_static_recomp::online::turn10

namespace fm4_static_recomp::online {
using namespace turn10;

// what I send to friends (taken by the presence service: friend id, notification type, parameters).
std::vector<std::tuple<uint64_t, uint32_t, std::string>> Turn10TakeOutbox() {
  std::lock_guard<std::mutex> lock(g_inbox_lock);
  std::vector<std::tuple<uint64_t, uint32_t, std::string>> out;
  for (const Outgoing& o : g_outbox) out.emplace_back(o.to, o.type, o.params);
  g_outbox.clear();
  return out;
}

// a friend's notification for my MESSAGE CENTER (a message, a club invitation...).
void Turn10Deliver(uint64_t from, const std::string& raw_name, uint32_t type, const std::string& params) {
  const std::string name = CleanName(raw_name);
  {
    // the inbox lock only for the inbox: the club part below takes the club lock, and RemoveFromClan takes them the
    // other way round (club, then the outbox)
    std::lock_guard<std::mutex> lock(g_inbox_lock);
    LoadInbox();
    if (g_inbox_file.empty()) return;
    InboxItem n;
    n.from = from, n.type = type, n.params = params, n.when = int64_t(std::time(nullptr));
    n.id = uint64_t(n.when) * 1000;
    for (const InboxItem& o : g_inbox) n.id = std::max(n.id, o.id + 1);
    g_inbox.push_back(n);
    SaveInbox();
  }
  REXLOG_INFO("Turn 10 stand-in: {} sent a {} to my MESSAGE CENTER", name, type == 256 ? "message" : "notification");
  if (type == 1286 || type == 1283) {  // a member quit my club / the leader removed me
    std::lock_guard<std::mutex> club_lock(g_club_lock);
    Club c = LoadClub();
    if (type == 1286) {
      c.members.erase(std::remove_if(c.members.begin(), c.members.end(), [&](const ClubMember& m) { return m.xuid == from; }),
                      c.members.end());
      SaveClub(c);
      REXLOG_INFO("Turn 10 stand-in: {} left my club", name);
    } else if (std::any_of(c.members.begin(), c.members.end(), [&](const ClubMember& m) { return m.xuid == from && m.role == 1; })) {
      std::error_code ec;
      std::filesystem::remove(g_club_dir / "club.txt", ec);
      std::filesystem::remove(g_club_dir / "members.txt", ec);
      REXLOG_INFO("Turn 10 stand-in: {} removed me from the club", name);
    }
  }
  if (type == 1287) {  // a friend joined my club (they accepted my invitation)
    std::lock_guard<std::mutex> club_lock(g_club_lock);
    Club c = LoadClub();
    const bool in = std::any_of(c.members.begin(), c.members.end(), [&](const ClubMember& m) { return m.xuid == from; });
    // only a friend I invited (and only once per invitation)
    std::vector<uint64_t> invited;
    {
      std::ifstream list(g_club_dir / "invited.txt");
      for (uint64_t id; list >> id;) invited.push_back(id);
    }
    const auto asked = std::find(invited.begin(), invited.end(), from);
    if (asked == invited.end()) {
      REXLOG_WARN("Turn 10 stand-in: {} says they joined my club, but I never invited them", name);
    } else if (c.id && !in) {
      invited.erase(asked);
      std::ofstream list(g_club_dir / "invited.txt");
      for (const uint64_t id : invited) list << id << '\n';
      c.members.push_back({from, 3, name});  // a member
      SaveClub(c);
      REXLOG_INFO("Turn 10 stand-in: {} joined my club [{}] {}", name, c.tag, c.name);
    }
  }
}

}  // namespace fm4_static_recomp::online
