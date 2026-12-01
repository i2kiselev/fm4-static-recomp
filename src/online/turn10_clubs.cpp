// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.

// CAR CLUB: the club, its members and invites, the club garage (shared cars).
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
static void ClubDetails(Xtsw& r, const Club& c);
static void ClubUser(Xtsw& r, const Club& c, const ClubMember& m);
static const CarRow* FindCar(uint32_t id);
static void SharedCarRow(Xtsw& r, const SharedCar& c, const Player& owner);

std::mutex g_club_lock;
std::filesystem::path g_club_dir;  // set at the start

Club LoadClub() {  // under g_club_lock
  Club c;
  std::ifstream in(g_club_dir / "club.txt");
  long long created = 0;
  if (!(in >> c.id >> created)) return Club{};
  c.created = created;
  std::string rest;
  std::getline(in >> std::ws, rest);
  const size_t a = rest.find('\t'), b = a == std::string::npos ? a : rest.find('\t', a + 1);
  c.tag = rest.substr(0, a);
  if (a != std::string::npos) c.name = rest.substr(a + 1, b == std::string::npos ? b : b - a - 1);
  if (b != std::string::npos) c.description = rest.substr(b + 1);
  std::ifstream m(g_club_dir / "members.txt");
  ClubMember cm;
  while (m >> cm.xuid >> cm.role) {
    std::getline(m >> std::ws, cm.name);
    c.members.push_back(cm);
  }
  return c;
}

void SaveClub(const Club& c) {  // under g_club_lock
  std::error_code ec;
  std::filesystem::create_directories(g_club_dir, ec);
  std::ofstream(g_club_dir / "club.txt") << c.id << ' ' << c.created << ' ' << c.tag << '\t' << c.name << '\t'
                                         << c.description << '\n';
  std::ofstream m(g_club_dir / "members.txt");
  for (const ClubMember& cm : c.members) m << cm.xuid << ' ' << cm.role << ' ' << cm.name << '\n';
}

static void ClubDetails(Xtsw& r, const Club& c) {
  r.U32(c.id), r.Bytes(c.tag), r.Bytes(c.name), r.Bytes(c.description);
  r.U8(0);                          // isOpenForMembership (friends join by invite)
  Time(r, std::time_t(c.created));  // creationDate
  r.U16(0), r.U16(uint16_t(c.members.size()));  // carCount, memberCount
}

static void ClubUser(Xtsw& r, const Club& c, const ClubMember& m) {
  r.U64(m.xuid), r.Bytes(m.name), r.U8(0), r.U32(c.id), r.Bytes(c.tag), r.U32(m.role);
  r.U8(0), r.U16(0), r.U16(0);
}

constexpr CarRow kCars[] = {
#include "online/cars.inc"
};

static const CarRow* FindCar(uint32_t id) {
  for (const CarRow& c : kCars)
    if (c.id == id) return &c;
  return nullptr;
}

bool ReadSharedCar(const std::string& create, SharedCar& c) {
  XtswReader in{create};
  for (int i = 0; i < 16; ++i) in.Read(1);  // gameCarId
  in.Bytes();                               // ProfileId
  c.model = uint32_t(in.Read(2)), c.colour_index = uint16_t(in.Read(2)), c.rgb = uint32_t(in.Read(4));
  c.metallic = uint8_t(in.Read(1)), c.special = uint16_t(in.Read(2));
  c.pi = uint32_t(in.Read(4)), c.power = uint32_t(in.Read(4)), c.weight = uint32_t(in.Read(4));
  c.cls = uint8_t(in.Read(1)), c.drive = uint8_t(in.Read(1)), c.engine = uint8_t(in.Read(1));
  c.cylinders = uint8_t(in.Read(1)), c.aspiration = uint8_t(in.Read(1)), c.displacement = uint32_t(in.Read(4));
  c.stock = uint8_t(in.Read(1));
  c.speed = uint32_t(in.Read(4)), c.accel = uint32_t(in.Read(4)), c.launch = uint32_t(in.Read(4));
  c.braking = uint32_t(in.Read(4)), c.handling = uint32_t(in.Read(4)), c.torque = uint32_t(in.Read(4));
  c.distribution = uint32_t(in.Read(4));
  c.textures = uint32_t(in.Read(4));
  c.livery = in.Bytes(), c.tuning = in.Bytes();
  return in.ok;
}

static void SharedCarRow(Xtsw& r, const SharedCar& c, const Player& owner) {
  const CarRow* row = FindCar(c.model);
  UserData(r, owner.xuid, owner.gamertag);
  Time(r, std::time_t(c.when)), Time(r, std::time_t(c.when));  // sharedDate, lastUsedDate
  r.U32(c.id), r.U16(uint16_t(c.model)), r.U32(0), r.U32(c.pi);  // id, modelId, raceCount, perfIndex
  r.U16(row ? row->year : 0), r.U16(row ? row->make : 0), r.U16(row ? row->family : 0), r.U16(row ? row->body : 0);
  r.U8(row ? row->type : 0), r.U8(row ? row->region : 0), r.U8(row ? row->country : 0), r.U8(row ? row->special : 0);
  r.U8(row ? row->engine : 0);
  r.U32(c.power), r.U32(c.weight);
  r.U8(c.cls), r.U8(c.drive), r.U8(c.engine), r.U8(c.cylinders), r.U8(c.aspiration);
  r.U32(c.displacement), r.U8(c.stock);
  r.U32(c.speed), r.U32(c.accel), r.U32(c.launch), r.U32(c.braking), r.U32(c.handling), r.U32(c.torque);
  r.U32(c.distribution);
  r.Bytes(row ? row->make_name : ""), r.Bytes(row ? row->model_name : "");
  r.U32(row ? row->content : 0), r.U32(1);  // contentId, version
}

bool HandleClubs(const Call& call, Answer& answer) {
  const std::string& method = call.method;
  const std::string& service = call.service;
  const std::string& params = call.params;
  std::string& body = answer.body;
  uint32_t& fail_code = answer.fail_code;
  std::string& fail_message = answer.fail_message;
  (void)service, (void)params, (void)body, (void)fail_code, (void)fail_message;
  if (method == "CreateClan") {
    // my club: tag, name; I lead it
    XtswReader in{params};
    Club c;
    c.tag = in.Bytes(), c.name = in.Bytes();
    Player me;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      me = g_player;
    }
    c.id = 1000 + uint32_t(me.xuid % 900000u);
    c.created = int64_t(std::time(nullptr));
    for (char& ch : c.name)
      if (ch == '\t' || ch == '\n') ch = ' ';
    for (char& ch : c.tag)
      if (ch == '\t' || ch == '\n' || ch == ' ') ch = '_';
    c.members.push_back({me.xuid, 1, me.gamertag});  // the leader
    {
      std::lock_guard<std::mutex> lock(g_club_lock);
      if (LoadClub().id) {  // one club at a time: never write over the one I am in
        fail_code = 0x80154001;
        fail_message = "You are already in a car club. Quit it first.";
        return true;  // answered (failed)
      }
      SaveClub(c);
    }
    REXLOG_INFO("Turn 10 stand-in: club [{}] {} created ({})", c.tag, c.name, c.id);
    Xtsw r;
    r.U32(c.id);
    body = r.out;
  } else if (method == "GetClanStatus") {
    XtswReader in{params};
    const uint64_t xuid = in.Read(8);
    Club c;
    {
      std::lock_guard<std::mutex> lock(g_club_lock);
      c = LoadClub();
    }
    const bool member = std::any_of(c.members.begin(), c.members.end(), [&](const ClubMember& m) { return m.xuid == xuid; });
    Xtsw r;
    r.U8(1), r.U32(member ? c.id : 0);  // acceptsClanInvites, clanId
    body = r.out;
  } else if (method == "GetClanMembers") {
    Club c;
    {
      std::lock_guard<std::mutex> lock(g_club_lock);
      c = LoadClub();
    }
    Xtsw r;
    r.U32(uint32_t(c.members.size()));
    for (const ClubMember& m : c.members) ClubUser(r, c, m), r.U8(0);  // + recentClanStatusChange
    r.U32(uint32_t(c.members.size()));  // totalMembers
    body = r.out;
  } else if (method == "GetClanDetails" || method == "GetClanFullInfo") {
    Club c;
    {
      std::lock_guard<std::mutex> lock(g_club_lock);
      c = LoadClub();
    }
    Xtsw r;
    ClubDetails(r, c);
    if (method == "GetClanFullInfo") {
      std::vector<const ClubMember*> leaders;
      for (const ClubMember& m : c.members)
        if (m.role == 1) leaders.push_back(&m);
      r.U32(uint32_t(leaders.size()));
      for (const ClubMember* m : leaders) ClubUser(r, c, *m);
    }
    body = r.out;
  } else if (method == "UploadCarTextures") {
    // a car shared to the club: its livery texture and thumbnail first (its Create names this id)
    uint32_t id = 1;
    {
      std::lock_guard<std::mutex> lock(g_club_lock);
      std::error_code ec;
      std::filesystem::create_directories(g_club_dir / "cars", ec);
      while (std::filesystem::exists(g_club_dir / "cars" / (std::to_string(id) + ".textures"), ec)) ++id;
      std::ofstream(g_club_dir / "cars" / (std::to_string(id) + ".textures"), std::ios::binary)
          .write(params.data(), std::streamsize(params.size()));
    }
    Xtsw r;
    r.U32(id);
    body = r.out;
  } else if (service.rfind("Forza.WebServices.SharedCar", 0) == 0 && method == "Create") {
    // my car in the club garage
    SharedCar c;
    uint32_t id = 1;
    if (ReadSharedCar(params, c)) {
      std::lock_guard<std::mutex> lock(g_club_lock);
      std::error_code ec;
      std::filesystem::create_directories(g_club_dir / "cars", ec);
      while (std::filesystem::exists(g_club_dir / "cars" / (std::to_string(id) + ".create"), ec)) ++id;
      std::ofstream(g_club_dir / "cars" / (std::to_string(id) + ".create"), std::ios::binary)
          .write(params.data(), std::streamsize(params.size()));
      std::ofstream(g_club_dir / "cars" / "cars.txt", std::ios::app) << id << ' ' << std::time(nullptr) << '\n';
      const CarRow* row = FindCar(c.model);
      REXLOG_INFO("Turn 10 stand-in: shared car {} ({} {}) to the club garage", id, row ? row->make_name : "?",
                  row ? row->model_name : "?");
    }
    Xtsw r;
    r.U32(id);  // carId
    body = r.out;
  } else if (method == "GetClubCars" || method == "GetCarDetails" || method == "DownloadSharedCar") {
    // the club garage (my shared cars; members' come next), a car's details (thumbnail, colours), its
    // livery and tuning
    Player me;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      me = g_player;
    }
    std::vector<SharedCar> cars;
    std::vector<std::string> thumbs;
    std::vector<Player> owners;
    {
      std::lock_guard<std::mutex> lock(g_club_lock);
      const Club club = LoadClub();
      auto add = [&](const std::filesystem::path& create, const std::filesystem::path& textures, uint32_t id,
                     int64_t when, const Player& owner) {
        SharedCar c;
        if (!ReadSharedCar(ReadAll(create), c)) return;
        c.id = id, c.when = when;
        cars.push_back(c);
        const std::string tex = ReadAll(textures);
        XtswReader t{tex};
        t.Bytes();  // liveryTexture
        thumbs.push_back(t.Bytes());
        owners.push_back(owner);
      };
      std::ifstream in(g_club_dir / "cars" / "cars.txt");
      uint32_t id;
      long long when;
      while (in >> id >> when) {
        SharedCar probe;
        ReadSharedCar(ReadAll(g_club_dir / "cars" / (std::to_string(id) + ".create")), probe);
        add(g_club_dir / "cars" / (std::to_string(id) + ".create"),
            g_club_dir / "cars" / (std::to_string(probe.textures) + ".textures"), id, when, me);
      }
      // members' cars (by doorbell): only while they're in my club
      std::ifstream fin(g_club_dir / "cars" / "friends" / "cars.txt");
      uint32_t local, theirs;
      uint64_t owner;
      std::string name;
      while (fin >> local >> theirs >> owner >> when >> name) {
        if (std::none_of(club.members.begin(), club.members.end(), [&](const ClubMember& m) { return m.xuid == owner; }))
          continue;
        const std::string stem = fmt::format("{:016x}-{}", owner, theirs);
        add(g_club_dir / "cars" / "friends" / (stem + ".create"), g_club_dir / "cars" / "friends" / (stem + ".textures"),
            local, when, Player{owner, name});
      }
    }
    XtswReader in{params};
    Xtsw r;
    if (method == "GetClubCars") {
      r.U32(uint32_t(cars.size()));
      for (size_t k = 0; k < cars.size(); ++k) SharedCarRow(r, cars[k], owners[k]);
    } else if (method == "GetCarDetails") {
      in.Read(4);
      const uint32_t n = std::min<uint32_t>(uint32_t(in.Read(4)), 100);
      std::vector<size_t> found;
      for (uint32_t i = 0; i < n && in.ok; ++i) {
        const uint32_t id = uint32_t(in.Read(4));
        for (size_t k = 0; k < cars.size(); ++k)
          if (cars[k].id == id) found.push_back(k);
      }
      r.U32(uint32_t(found.size()));
      for (const size_t k : found) {
        const SharedCar& c = cars[k];
        r.U32(c.id), r.Bytes(thumbs[k]), r.U16(c.colour_index), r.U32(c.rgb), r.U8(c.metallic), r.U16(c.special);
      }
    } else {
      const uint32_t id = uint32_t(in.Read(4));
      std::string livery, tuning;
      for (const SharedCar& c : cars)
        if (c.id == id) livery = c.livery, tuning = c.tuning;
      r.Bytes(livery), r.Bytes(tuning);
    }
    body = r.out;
  } else if (method == "GetClanHistory") {
    Xtsw r;
    r.EmptyArray();
    body = r.out;
  } else if (method == "GetUsersToInvite") {
    // INVITE MEMBER: my friends (those whose notes I've read), not in my club yet
    Club c;
    {
      std::lock_guard<std::mutex> lock(g_club_lock);
      c = LoadClub();
    }
    std::vector<std::pair<uint64_t, std::string>> friends;
    {
      std::lock_guard<std::mutex> lock(g_scores_lock);
      for (const auto& [id, nt] : g_friend_now)
        if (std::none_of(c.members.begin(), c.members.end(), [&](const ClubMember& m) { return m.xuid == id; }))
          friends.emplace_back(id, nt.first);
    }
    Xtsw r;
    r.U32(uint32_t(friends.size()));
    for (const auto& [id, name] : friends) {
      UserData(r, id, name);
      r.U8(1), r.U8(1), r.Bytes("");  // acceptsClanInvites, hasEverLoggedIn, clanName
    }
    body = r.out;
  } else if (method == "InviteToClan") {
    // a club invitation to a friend's MESSAGE CENTER (type 1281: ClanInvitationParameters)
    XtswReader in{params};
    const uint64_t to = in.Read(8);
    if (!IsFriendId(to)) {
      // only friends' games can get it (by doorbell): never say "sent" for a player it can't reach
      fail_code = 0x80154001;
      fail_message = "Club invites go to players on your FRIENDS list. Add them with their friend code first.";
      REXLOG_INFO("Turn 10 stand-in: club invitation to {:016X} refused: not a friend", to);
      return true;  // answered (failed)
    }
    Club c;
    {
      std::lock_guard<std::mutex> lock(g_club_lock);
      c = LoadClub();
    }
    Player me;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      me = g_player;
    }
    Xtsw p;
    p.U64(me.xuid), p.U32(c.id), p.Bytes(c.name), p.Bytes(c.tag), p.Bytes(me.gamertag);
    {
      std::lock_guard<std::mutex> lock(g_club_lock);
      std::ofstream(g_club_dir / "invited.txt", std::ios::app) << to << '\n';  // their "joined" is believed only then
    }
    {
      std::lock_guard<std::mutex> lock(g_inbox_lock);
      g_outbox.push_back({to, 1281, p.out});
    }
    REXLOG_INFO("Turn 10 stand-in: club invitation to {:016X} queued", to);
  } else if (method == "AcceptClanInvite") {
    // I join the club the invitation (in my inbox) is for; its leader is told (type 1287: ClanNewMember)
    XtswReader in{params};
    const uint32_t clan = uint32_t(in.Read(4));
    const uint64_t invitation = in.Read(8);
    InboxItem inv;
    {
      std::lock_guard<std::mutex> lock(g_inbox_lock);
      LoadInbox();
      for (const InboxItem& n : g_inbox)
        if (n.type == 1281 && n.id == invitation) inv = n;  // that club invitation, nothing else
    }
    XtswReader ip{inv.params};
    ip.Read(8);
    Club c;
    c.id = uint32_t(ip.Read(4));
    c.name = ip.Bytes(), c.tag = ip.Bytes();
    const std::string sponsor = ip.Bytes();
    c.created = int64_t(std::time(nullptr));
    Player me;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      me = g_player;
    }
    if (ip.ok && c.id == clan) {
      c.members.push_back({inv.from, 1, CleanName(sponsor)});  // the leader who invited me
      c.members.push_back({me.xuid, 3, me.gamertag});         // a member
      c.name = CleanText(c.name, 64), c.tag = CleanText(c.tag, 15);
      {
        std::lock_guard<std::mutex> lock(g_club_lock);
        if (LoadClub().id) {  // one club at a time
          fail_code = 0x80154001;
          fail_message = "You are already in a car club. Quit it before joining another.";
          return true;  // answered (failed)
        }
        SaveClub(c);
      }
      Xtsw p;
      p.U64(me.xuid), p.Bytes(me.gamertag), p.Bytes(c.name), p.Bytes(c.tag);
      {
        std::lock_guard<std::mutex> lock(g_inbox_lock);
        g_outbox.push_back({inv.from, 1287, p.out});
      }
      REXLOG_INFO("Turn 10 stand-in: joined club [{}] {} ({}'s)", c.tag, c.name, sponsor);
    }
  } else if (method == "ChangeClanDetails") {
    // MY CLUB > SETTINGS > SAVE (the leader or a co-leader): the club's name and description; the roster
    // carries them to the members (its version changes). isOpenForMembership is kept for the club's page.
    XtswReader in{params};
    std::string name = in.Bytes(), description = in.Bytes();
    in.Read(1);  // isOpenForMembership (clubs are joined by invitation here)
    for (std::string* t : {&name, &description})
      for (char& ch : *t)
        if (ch == '\t' || ch == '\n' || ch == '\r') ch = ' ';
    uint64_t me;
    {
      std::lock_guard<std::mutex> plock(g_player_lock);
      me = g_player.xuid;
    }
    bool ok = false;
    {
      std::lock_guard<std::mutex> lock(g_club_lock);
      Club c = LoadClub();
      const bool may_edit = std::any_of(c.members.begin(), c.members.end(),
                                        [&](const ClubMember& m) { return m.xuid == me && m.role <= 2; });
      if (in.ok && c.id && may_edit && !name.empty() && name.size() <= 64 && description.size() <= 512) {
        c.name = name, c.description = description;
        SaveClub(c);
        ok = true;
      }
    }
    if (!ok) {
      fail_code = 0x8015400A;
      fail_message = "Only the club's leader or a co-leader can change its settings.";
      return true;  // answered (failed)
    }
    REXLOG_INFO("Turn 10 stand-in: club settings saved: \"{}\" ({} characters of description)", name,
                description.size());
  } else if (method == "ChangeMemberRole") {
    // the leader's PROMOTE (a member's role up) or MAKE LEADER (role 1: the lead passes, I become a member);
    // the club's roster carries it to the members (its version changes)
    XtswReader in{params};
    const uint64_t who = in.Read(8);
    const uint32_t role = uint32_t(in.Read(4));
    uint64_t me;
    {
      std::lock_guard<std::mutex> plock(g_player_lock);
      me = g_player.xuid;
    }
    bool ok = false;
    {
      std::lock_guard<std::mutex> lock(g_club_lock);
      Club c = LoadClub();
      const bool i_lead = std::any_of(c.members.begin(), c.members.end(),
                                      [&](const ClubMember& m) { return m.xuid == me && m.role == 1; });
      if (in.ok && i_lead && who != me && role >= 1 && role <= 3) {
        for (ClubMember& m : c.members) {
          if (m.xuid == who) m.role = role, ok = true;
          else if (role == 1 && m.xuid == me) m.role = 3;  // one leader: me a member now
        }
        if (ok) SaveClub(c);
        if (ok && role == 1) std::ofstream(g_club_dir / "handover") << who;  // keep sending the roster till they lead
      }
    }
    if (!ok) {
      fail_code = 0x80154009;
      fail_message = "Only the club's leader can change a member's role.";
      return true;  // answered (failed)
    }
    REXLOG_INFO("Turn 10 stand-in: club member {:016X} is now {}", who,
                role == 1 ? "the leader" : role == 2 ? "an officer" : "a member");
  } else if (method == "RemoveFromClan" || method == "LeaveClan") {
    // I quit (LeaveClan, QUIT CLUB), or the leader removes a member: the leader / the removed one is told
    XtswReader in{params};
    uint64_t me;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      me = g_player.xuid;
    }
    const uint64_t who = method == "LeaveClan" ? me : in.Read(8);
    std::lock_guard<std::mutex> lock(g_club_lock);
    Club c = LoadClub();
    uint64_t leader = 0;
    for (const ClubMember& m : c.members)
      if (m.role == 1) leader = m.xuid;
    Xtsw p;
    p.Bytes(c.name), p.Bytes(c.tag);
    if (who == me) {  // I quit: gone here, the leader drops me
      std::error_code ec;
      std::filesystem::remove(g_club_dir / "club.txt", ec);
      std::filesystem::remove(g_club_dir / "members.txt", ec);
      std::lock_guard<std::mutex> ilock(g_inbox_lock);
      if (leader && leader != me) {
        g_outbox.push_back({leader, 1286, p.out});
      } else {  // the leader quits: the club ends, every member's game drops it
        for (const ClubMember& m : c.members)
          if (m.xuid != me) g_outbox.push_back({m.xuid, 1283, p.out});
      }
      REXLOG_INFO("Turn 10 stand-in: I left club [{}] {}", c.tag, c.name);
    } else {  // the leader removes them: they are told (their game drops the club)
      c.members.erase(std::remove_if(c.members.begin(), c.members.end(), [&](const ClubMember& m) { return m.xuid == who; }),
                      c.members.end());
      SaveClub(c);
      std::lock_guard<std::mutex> ilock(g_inbox_lock);
      g_outbox.push_back({who, 1283, p.out});
    }
  } else {
    return false;
  }
  return true;
}

}  // namespace fm4_static_recomp::online::turn10

namespace fm4_static_recomp::online {
using namespace turn10;

// a blob a friend asks for by doorbell: "files" (my list) or "file:<id>" (u32 create size, create, payload).
// my club's version for my note when I lead it ("<id>-<members>"), else empty.
std::string Turn10ClubVersion() {
  uint64_t me;
  {
    std::lock_guard<std::mutex> lock(g_player_lock);
    me = g_player.xuid;
  }
  std::lock_guard<std::mutex> lock(g_club_lock);
  const Club c = LoadClub();
  bool lead = false;
  uint64_t h = 1469598103934665603ull;  // FNV-1a over every member and role: a promotion changes it too
  for (const ClubMember& m : c.members) {
    lead = lead || (m.xuid == me && m.role == 1);
    for (const uint64_t v : {m.xuid, uint64_t(m.role)}) h = (h ^ v) * 1099511628211ull;
  }
  for (const std::string* t : {&c.name, &c.description})  // SETTINGS change it too
    for (const char ch : *t) h = (h ^ uint8_t(ch)) * 1099511628211ull;
  // the old leader too, after MAKE LEADER, until the new leader's own roster comes back (the handover reaches them)
  std::error_code ec;
  const bool handing_over = std::filesystem::exists(g_club_dir / "handover", ec);
  return lead || handing_over ? fmt::format("{}-{}-{:x}", c.id, c.members.size(), h & 0xFFFFFFFF) : std::string();
}

// my club garage's version for my note ("<count>-<last id>"), empty without cars or a club.
std::string Turn10GarageVersion() {
  std::lock_guard<std::mutex> lock(g_club_lock);
  if (!LoadClub().id) return {};
  std::ifstream in(g_club_dir / "cars" / "cars.txt");
  uint32_t id, count = 0, last = 0;
  long long when;
  while (in >> id >> when) ++count, last = id;
  return count ? fmt::format("{}-{}", count, last) : std::string();
}

}  // namespace fm4_static_recomp::online
