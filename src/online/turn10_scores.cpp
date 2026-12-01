// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.

// LEADERBOARDS and RIVALS: my laps and friends' (and the public board's), ghosts, events.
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

// stb_image (built by the SDK with PNG, so its zlib decoder is there): raw deflate into a fixed buffer
extern "C" int stbi_zlib_decode_noheader_buffer(char* obuffer, int olen, const char* ibuffer, int ilen);

namespace fm4_static_recomp::online::turn10 {

// this file's own helpers
static void ScoreboardRow(Xtsw& r, uint32_t position, uint32_t rank, const Player& p, uint32_t score);
static void LoadFile(const std::filesystem::path& file);
static std::vector<const Score*> Board(uint32_t board, uint32_t track);
static std::string RowNameOf(const Score& o);
static int MonthNow();
static RivalsEvent MonthlyEvent(int month, uint32_t k);
static std::string EventOptionsXml(const RivalsEvent& e);
static void NoteInterest(uint32_t event);

// One leaderboard row (ScoreboardRow, 184 bytes in the game): position, rank, the player, the score (kind 7, 4
// bytes), when, the car, assists used, clean lap, ghost file, club, bounty.
static void ScoreboardRow(Xtsw& r, uint32_t position, uint32_t rank, const Player& p, uint32_t score) {
  r.U32(position), r.U32(rank);
  UserData(r, p.xuid, p.gamertag);
  r.U32(score);
  TimeNow(r);                                   // submittedTime
  r.U16(0), r.U8(0), r.U32(0);                  // carId, carClassId, carPerformanceIndex
  for (int i = 0; i < 6; ++i) r.U8(0);          // usedSTM, TCS, ABS, AutoBrake, AutoShifting, Clutch
  r.U8(1);                                      // isClean
  r.U32(0);                                     // ghostFileId
  r.U32(0), r.Bytes(""), r.Bytes("");           // clanData: clanId, clanTag, clanName
  r.U32(0);                                     // bounty
}

std::mutex g_scores_lock;
std::vector<Score> g_scores;
bool g_scores_loaded = false;
std::filesystem::path g_scores_dir;  // <state>/config/turn10-scores (set at the start)

static void LoadFile(const std::filesystem::path& file) {
  std::ifstream in(file);
  Score s;
  while (in >> s.id >> s.board >> s.track >> s.car >> s.car_class >> s.score_bits >> s.clean >> s.when >> s.player.xuid) {
    std::getline(in >> std::ws, s.player.gamertag);
    g_scores.push_back(s);
  }
}

// My laps (scores.txt) and my friends' (friend-laps.txt: what their notes carried).
void LoadScores(const std::filesystem::path&) {  // under g_scores_lock
  if (g_scores_loaded || g_scores_dir.empty()) return;
  g_scores_loaded = true;
  LoadFile(g_scores_dir / "scores.txt");
  LoadFile(g_scores_dir / "friend-laps.txt");
}

void SaveScore(const Score& s, const char* file) {  // under g_scores_lock
  std::error_code ec;
  std::filesystem::create_directories(g_scores_dir, ec);
  std::ofstream(g_scores_dir / file, std::ios::app)
      << s.id << ' ' << s.board << ' ' << s.track << ' ' << s.car << ' ' << s.car_class << ' ' << s.score_bits << ' '
      << s.clean << ' ' << s.when << ' ' << s.player.xuid << ' ' << s.player.gamertag << '\n';
}

// A friend's lap is kept with id "friend:<their tag>" (the tag their note gave, shown beside their name).
bool IsFriendLap(const Score& s) { return s.id.rfind("friend", 0) == 0; }

// A lap's ghost file: mine are <score id>.ghost; a friend's <their id>-<event>-<ms>.ghost (sent by their game).
std::filesystem::path GhostFile(const Score& s) {  // under g_scores_lock
  if (!IsFriendLap(s)) return g_scores_dir / (s.id + ".ghost");
  return g_scores_dir / fmt::format("{:016x}-{}-{}.ghost", s.player.xuid, s.board,
                                    int64_t(s.Seconds() * 1000.0f + 0.5f));
}

// The best lap per player on one board and track (smaller is better: times), fastest first.
static std::vector<const Score*> Board(uint32_t board, uint32_t track) {  // under g_scores_lock
  std::vector<const Score*> best;
  for (const Score& s : g_scores) {
    if (s.board != board || (track && s.track != track) || !s.clean) continue;  // dirty laps aren't ranked
    auto it = std::find_if(best.begin(), best.end(), [&](const Score* b) { return b->player.xuid == s.player.xuid; });
    if (it == best.end()) best.push_back(&s);
    else if (s.Seconds() < (*it)->Seconds()) *it = &s;
  }
  std::sort(best.begin(), best.end(), [](const Score* a, const Score* b) { return a->Seconds() < b->Seconds(); });
  return best;
}

// A row for one stored lap; its ghost's file id is its place in the store + 1 (DownloadFile).
// The player's own tag (ONLINE tab: MY TAG): up to 4 letters or digits, shown beside their name to friends.
std::string MyTag() {
  std::string tag;
  for (const char c : rex::cvar::GetFlagByName("fm4_online_tag"))
    if (std::isalnum(uint8_t(c)) && tag.size() < 4) tag += char(std::toupper(uint8_t(c)));
  return tag;
}

// A row's name and tag. Laps belong to a player's id (from their key), never to a name, so two players called the
// same never mix; no server can keep names unique, so each player picks a tag (shown beside the name), and my own
// row says "(you)" when a friend has my name (user's choice 2026-11-26: tag + you).
std::map<uint64_t, std::pair<std::string, std::string>> g_friend_now;

static std::string RowNameOf(const Score& o) {  // a friend's name now
  auto it = g_friend_now.find(o.player.xuid);
  return it != g_friend_now.end() ? it->second.first : o.player.gamertag;
}  // under g_scores_lock: name, tag (latest note)

std::pair<std::string, std::string> RowName(const Score& s) {  // under g_scores_lock
  if (IsFriendLap(s)) {
    if (auto it = g_friend_now.find(s.player.xuid); it != g_friend_now.end()) return it->second;
    return {s.player.gamertag, s.id.size() > 7 ? s.id.substr(7) : std::string()};
  }
  bool clash = false;
  for (const Score& o : g_scores)
    if (IsFriendLap(o) && RowNameOf(o) == s.player.gamertag) clash = true;
  return {clash ? s.player.gamertag.substr(0, 9) + " (you)" : s.player.gamertag, MyTag()};
}

// ghost: the lap in g_scores whose ghost the row offers (s itself unless s is a changed copy of it)
void ScoreRowFor(Xtsw& r, uint32_t position, const Score& s, const RowClub& club, const Score* ghost) {
  r.U32(position), r.U32(position);
  const auto [name, tag] = RowName(s);
  UserData(r, s.player.xuid, name, tag);
  r.U32(s.score_bits);
  Time(r, std::time_t(s.when));  // submittedTime
  r.U16(uint16_t(s.car)), r.U8(uint8_t(s.car_class)), r.U32(0);
  for (int i = 0; i < 6; ++i) r.U8(0);
  r.U8(s.clean);
  r.U32(uint32_t((ghost ? ghost : &s) - g_scores.data()) + 1);  // ghostFileId: its place in g_scores
  r.U32(club.id), r.Bytes(club.tag), r.Bytes(club.name);  // clanData
  r.U32(0);
}

constexpr RivalsTrack kRivalsTracks[] = {
#include "online/rivals_tracks.inc"
};

static int MonthNow() {
  const std::time_t now = std::time(nullptr);
  std::tm utc{};
#ifdef _WIN32
  gmtime_s(&utc, &now);
#else
  gmtime_r(&now, &utc);
#endif
  return std::max(0, (utc.tm_year + 1900 - 2026) * 12 + utc.tm_mon);
}

static RivalsEvent MonthlyEvent(int month, uint32_t k) {
  // the same pick on every friend's game: a fixed hash of (month, k) over the circuits, and a class D..S
  std::vector<const RivalsTrack*> circuits;
  for (const RivalsTrack& t : kRivalsTracks)
    if (t.kind == 0) circuits.push_back(&t);
  uint32_t h = uint32_t(month) * 2654435761u ^ (k + 1) * 40503u;
  h ^= h >> 15, h *= 2246822519u, h ^= h >> 13;
  RivalsEvent e;
  e.id = uint16_t(kMonthlyBase + month * 8 + k);
  e.category = kCommunityMonthly;
  e.track = circuits[(h + k * 7919u) % circuits.size()];
  e.car_class = 2 + int((h >> 8) % 5);
  e.month = month;
  return e;
}

std::vector<RivalsEvent> RivalsEvents() {
  std::vector<RivalsEvent> events;
  for (const RivalsTrack& t : kRivalsTracks) {
    RivalsEvent e;
    e.id = uint16_t(kHotLapBase + t.id);
    e.category = kOpenTimeAttack;
    e.track = &t;
    events.push_back(e);
  }
  for (uint32_t k = 0; k < kMonthly; ++k) events.push_back(MonthlyEvent(MonthNow(), k));
  return events;
}

bool FindEvent(uint32_t id, RivalsEvent& out) {
  if (id >= kMonthlyBase) {
    const int month = int(id - kMonthlyBase) / 8;
    const uint32_t k = (id - kMonthlyBase) % 8;
    if (k >= kMonthly) return false;
    out = MonthlyEvent(month, k);
    return true;
  }
  for (const RivalsTrack& t : kRivalsTracks)
    if (kHotLapBase + t.id == id) {
      out = RivalsEvent{};
      out.id = uint16_t(id), out.category = kOpenTimeAttack, out.track = &t;
      return true;
    }
  return false;
}

// An event's rules, in the form of the game's own GameOptionPresets.xml <GameOptions> element.
static std::string EventOptionsXml(const RivalsEvent& e) {
  const RivalsTrack& t = *e.track;
  std::string xml;
  if (t.kind == 2)
    xml = fmt::format("<GameOptions GameTypePreset=\"4\" TrackFilterType=\"Drag\" TrackId=\"{}\">", t.id);
  else if (t.kind == 1)
    xml = fmt::format("<GameOptions GameTypePreset=\"3\" TrackFilterType=\"PointToPoint\" TrackId=\"{}\">", t.id);
  else
    xml = fmt::format("<GameOptions GameTypePreset=\"1\" TrackId=\"{}\">", t.id);
  if (e.car_class >= 0)
    xml += fmt::format("<Buckets><Bucket><CarRestrictions CarClassId=\"{}\"/></Bucket></Buckets>", e.car_class);
  xml += fmt::format("<EndConditionOptions Type=\"NumLaps\" NumLaps=\"{}\"/>", t.kind == 0 ? t.laps : 1);
  xml += "<ScoringOptions Type=\"TimeBased\" BiggerIsBetter=\"0\"/></GameOptions>";
  return xml;
}

// the events whose leaderboards / rivals the game asked about (the board reads their public laps)
std::mutex g_interest_lock;
std::map<uint32_t, int64_t> g_interest;  // event -> when asked

static void NoteInterest(uint32_t event) {
  std::lock_guard<std::mutex> lock(g_interest_lock);
  g_interest[event] = int64_t(std::time(nullptr));
}

bool HandleScores(const Call& call, Answer& answer) {
  const std::string& method = call.method;
  const std::string& service = call.service;
  const std::string& params = call.params;
  std::string& body = answer.body;
  uint32_t& fail_code = answer.fail_code;
  std::string& fail_message = answer.fail_message;
  (void)service, (void)params, (void)body, (void)fail_code, (void)fail_message;
  if (method == "GetTimeTrials") {
    // RIVALS: OPEN TIME ATTACK (every layout) + COMMUNITY MONTHLY (this month's set)
    XtswReader in{params};
    in.Read(4);  // maxTimeTrialCategories
    const uint32_t max = uint32_t(in.Read(4));
    std::vector<RivalsEvent> events = RivalsEvents();
    if (max && events.size() > max) events.erase(events.begin(), events.end() - max);  // keep the monthly
    uint32_t open = 0;
    for (const RivalsEvent& e : events) open += e.category == kOpenTimeAttack;
    Xtsw r;
    r.U32(2);
    r.U32(kOpenTimeAttack), r.U32(0);     // category, startIndex
    r.U32(kCommunityMonthly), r.U32(open);
    r.U32(uint32_t(events.size()));
    for (const RivalsEvent& e : events) {
      const bool monthly = e.category == kCommunityMonthly;
      r.U16(e.id), r.U32(0);  // id, scoreType (time)
      r.Bytes(e.track->short_name);  // the sidebar's title
      r.Bytes(monthly ? fmt::format("This month's class {} event: the same for all your friends. Beat their best "
                                    "lap.", kClassNames[e.car_class])
                      : std::string("Bring any car. Your friends' best laps here are your rivals."));
      r.Bytes("");                            // notRegisteredMessage
      r.U16(e.track->id), r.Bytes(e.track->name);
      r.U32(e.id), r.U32(0);                  // hopperId (GetGameOptions asks by it), gameOptionsIndex
      if (monthly) {
        const int y = 2026 + e.month / 12, m = e.month % 12 + 1;
        r.Bytes(fmt::format("{:04}-{:02}-01T00:00:00", y, m));
        r.Bytes(fmt::format("{:04}-{:02}-01T00:00:00", m == 12 ? y + 1 : y, m == 12 ? 1 : m + 1));
      } else {
        r.Bytes("2011-10-11T00:00:00"), r.Bytes("2099-12-31T00:00:00");
      }
      r.U8(1), r.U8(monthly), r.U8(1);  // userRegistered, featured, active
    }
    body = r.out;
  } else if (method == "GetGameOptions") {
    // a RIVALS event's rules, by its hopperId (= the event id)
    XtswReader in{params};
    RivalsEvent e;
    Xtsw r;
    r.Bytes(FindEvent(uint32_t(in.Read(4)), e) ? EventOptionsXml(e) : std::string());
    body = r.out;
  } else if (method == "SubmitScore") {
    // a finished lap: kept; the game then sends its ghost (UploadFile) under the id given here
    XtswReader in{params};
    Score sc;
    in.Read(4);  // type
    sc.board = uint32_t(in.Read(4)), sc.score_bits = uint32_t(in.Read(4));
    sc.track = uint32_t(in.Read(2)), sc.car = uint32_t(in.Read(2));
    in.Read(4), in.Read(1), in.Read(4), in.Read(4), in.Read(4);  // garageId, driveType, power, torque, weight
    sc.car_class = uint32_t(in.Read(1));
    in.Read(4);  // performance index
    sc.clean = in.Read(1) != 0;
    sc.when = int64_t(std::time(nullptr));
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      sc.player = g_player;
    }
    std::string raw(16, '\0');
    static std::random_device device;  // a fresh id per lap (each lap's ghost is kept under it)
    for (char& c : raw) c = char(device() & 0xFF);
    for (unsigned char c : raw) sc.id += fmt::format("{:02x}", c);
    {
      std::lock_guard<std::mutex> lock(g_scores_lock);
      LoadScores();
      g_scores.push_back(sc);
      SaveScore(sc);
    }
    REXLOG_INFO("Turn 10 stand-in: lap kept: board {} track {} car {} {:.3f} s{}", sc.board, sc.track, sc.car,
                sc.Seconds(), sc.clean ? " clean" : "");
    Xtsw r;
    r.out += raw;  // scoreId (16 bytes)
    r.U8(1);       // uploadFiles: yes, send the ghost
    body = r.out;
  } else if (method == "UploadFile") {
    XtswReader in{params};
    std::string id;
    for (int i = 0; i < 16; ++i) id += fmt::format("{:02x}", unsigned(in.Read(1)));
    const std::string data = in.Bytes();
    {
      std::lock_guard<std::mutex> lock(g_scores_lock);
      LoadScores();
      std::error_code ec;
      std::filesystem::create_directories(g_scores_dir, ec);
      std::ofstream(g_scores_dir / (id + ".ghost"), std::ios::binary)
          .write(data.data(), std::streamsize(data.size()));
    }
    REXLOG_INFO("Turn 10 stand-in: ghost kept for {} ({} bytes)", id, data.size());
  } else if (method == "DownloadFile") {
    // a ghost by file id (a stored lap's place + 1); none = empty
    XtswReader in{params};
    const uint32_t id = uint32_t(in.Read(4));
    std::string data;
    {
      std::lock_guard<std::mutex> lock(g_scores_lock);
      LoadScores();
      if (id >= 1 && id <= g_scores.size()) {
        std::ifstream f(GhostFile(g_scores[id - 1]), std::ios::binary);
        data.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
      }
    }
    Xtsw r;
    r.Bytes(data);
    body = r.out;
  } else if (method == "GetBestScores") {
    // the player's best on this board and track (0 = none yet)
    XtswReader in{params};
    const uint32_t board = uint32_t(in.Read(4)), track = uint32_t(in.Read(2));
    uint64_t me;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      me = g_player.xuid;
    }
    uint32_t best = 0;
    bool clean = false;
    {
      std::lock_guard<std::mutex> lock(g_scores_lock);
      LoadScores();
      for (const Score* sc : Board(board, track))
        if (sc->player.xuid == me) best = sc->score_bits, clean = sc->clean;
    }
    Xtsw r;
    r.U32(best), r.U8(clean);  // timeScore
    r.U32(0), r.U8(0);         // driftScore
    body = r.out;
  } else if (method == "GetRival") {
    // RIVALS: the fastest lap on this board that isn't the player's own (else the player's own best)
    XtswReader in{params};
    const uint32_t board = uint32_t(in.Read(4));
    NoteInterest(board);  // its public laps, from the board
    Player p;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      p = g_player;
    }
    Xtsw r;
    {
      std::lock_guard<std::mutex> lock(g_scores_lock);
      LoadScores();
      const Score* rival = nullptr;
      for (const Score* sc : Board(board, 0))
        if (!rival || (rival->player.xuid == p.xuid && sc->player.xuid != p.xuid)) rival = sc;
      if (rival) {
        ScoreRowFor(r, 1, *rival);
      } else {
        ScoreboardRow(r, 0, 0, p, 0);
      }
    }
    r.U32(0);  // bounty
    body = r.out;
  } else if (method == "GetRows") {
    // LEADERBOARDS for one board and track: everyone's best lap, fastest first; the player's own row
    XtswReader in{params};
    in.Read(4);  // type
    const uint32_t view = uint32_t(in.Read(4));  // 4: CLUB RANKINGS (a row per club: its best member's lap)
    const uint32_t board = uint32_t(in.Read(4)), track = uint32_t(in.Read(4));
    NoteInterest(board);  // its public laps, from the board
    in.Read(4);  // pivotId
    const bool rankings = view == 4;
    const bool club_board = in.Read(1) != 0 || rankings;  // MY CLUB > CLUB LEADERBOARD: only my club's members
    const uint32_t start = uint32_t(in.Read(4)), max = uint32_t(in.Read(4));
    Player p;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      p = g_player;
    }
    std::set<uint64_t> members;  // (by the ids their laps carry: mine, and friends' key ids)
    RowClub club;
    if (club_board) {
      std::lock_guard<std::mutex> lock(g_club_lock);
      const Club c = LoadClub();
      for (const ClubMember& m : c.members) members.insert(m.xuid);
      members.insert(p.xuid);
      club = {c.id, c.tag, c.name};
    }
    Xtsw r;
    {
      std::lock_guard<std::mutex> lock(g_scores_lock);
      LoadScores();
      std::vector<const Score*> rows = Board(board, track);
      if (club_board)
        rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const Score* sc) { return !members.count(sc->player.xuid); }),
                   rows.end());
      if (rankings) {  // my club's one row (other clubs' rankings would need them on the public board: not yet)
        if (rows.size() > 1) rows.resize(1);
        if (!club.id) rows.clear();
        r.U32(uint32_t(rows.size()));
        for (const Score* sc : rows) ScoreRowFor(r, 1, *sc, club);
        if (!rows.empty()) ScoreRowFor(r, 1, *rows[0], club);
        else ScoreboardRow(r, 0, 0, p, 0);
        r.U32(uint32_t(rows.size()));
        body = r.out;
        return true;  // answered (failed)
      }
      const uint32_t total = uint32_t(rows.size());
      const uint32_t from = std::min<uint32_t>(start ? start - 1 : 0, total);
      const uint32_t count = std::min<uint32_t>(total - from, max ? max : 100);
      r.U32(count);
      for (uint32_t i = 0; i < count; ++i) ScoreRowFor(r, from + i + 1, *rows[from + i]);
      const Score* mine = nullptr;
      uint32_t place = 0;
      for (uint32_t i = 0; i < total; ++i)
        if (rows[i]->player.xuid == p.xuid) mine = rows[i], place = i + 1;
      if (mine) ScoreRowFor(r, place, *mine);
      else ScoreboardRow(r, 0, 0, p, 0);
      r.U32(total);  // available
    }
    body = r.out;
  } else if (method == "GetRollupRows") {
    // LEADERBOARDS totals (type 0 the overview, type 2 a RIVALS category: pivot = it, or -1 for all): each
    // player's best laps over the events of it, ranked by events driven, then by the total of those best times
    // (the TIME column). Club views as on one board (isClubBoard; view 4: my club's row). Other families (career
    // CIRCUIT, DRAG..., the artists) have no laps here: empty.
    XtswReader in{params};
    const uint32_t type = uint32_t(in.Read(4)), view = uint32_t(in.Read(4)), pivot = uint32_t(in.Read(4));
    in.Read(4);  // environmentId
    const bool rankings = view == 4;
    const bool club_board = in.Read(1) != 0 || rankings;
    const uint32_t start = uint32_t(in.Read(4)), max = uint32_t(in.Read(4));
    Player p;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      p = g_player;
    }
    std::set<uint64_t> members;
    RowClub club;
    if (club_board) {
      std::lock_guard<std::mutex> lock(g_club_lock);
      const Club c = LoadClub();
      for (const ClubMember& m : c.members) members.insert(m.xuid);
      members.insert(p.xuid);
      club = {c.id, c.tag, c.name};
    }
    struct Total {
      const Score* best = nullptr;  // a lap of theirs (their name, tag, car)
      uint32_t events = 0;
      double seconds = 0;
    };
    std::vector<Total> totals;
    Xtsw r;
    {
      std::lock_guard<std::mutex> lock(g_scores_lock);
      LoadScores();
      // 0 with pivot -1: the LEADERBOARDS overview; 2: a RIVALS category (pivot). Type 0 with any other pivot is a
      // career page (CIRCUIT, DRAG..., a class, a track: pivot and environmentId are those, NOT a Rivals category:
      // category 0 = OPEN TIME ATTACK put the hot laps on every career board): no laps kept for those, empty.
      if ((type == 0 && pivot == 0xFFFFFFFF) || type == 2) {
        std::map<std::pair<uint64_t, uint32_t>, const Score*> best;  // (player, board) -> their best lap
        for (const Score& sc : g_scores) {
          RivalsEvent e;
          if (!FindEvent(sc.board, e) || (pivot != 0xFFFFFFFF && uint32_t(e.category) != pivot)) continue;
          if (club_board && !members.count(sc.player.xuid)) continue;
          auto& b = best[{sc.player.xuid, sc.board}];
          if (!b || sc.Seconds() < b->Seconds()) b = &sc;
        }
        std::map<uint64_t, Total> by_player;
        for (const auto& [key, sc] : best) {
          Total& t = by_player[key.first];
          t.best = t.best ? t.best : sc;
          ++t.events, t.seconds += sc->Seconds();
        }
        for (const auto& [xuid, t] : by_player) totals.push_back(t);
        std::sort(totals.begin(), totals.end(), [](const Total& a, const Total& b) {
          return a.events != b.events ? a.events > b.events : a.seconds < b.seconds;
        });
        if (rankings && totals.size() > 1) totals.resize(1);  // my club's row: its best member's totals
      }
      const auto row = [&](uint32_t position, const Total& t) {
        Score shown = *t.best;
        const float total = float(t.seconds);
        std::memcpy(&shown.score_bits, &total, 4);
        ScoreRowFor(r, position, shown, rankings ? club : RowClub{}, t.best);
      };
      const uint32_t total = uint32_t(totals.size());
      const uint32_t from = std::min<uint32_t>(start ? start - 1 : 0, total);
      const uint32_t count = std::min<uint32_t>(total - from, max ? max : 100);
      r.U32(count);
      for (uint32_t k = 0; k < count; ++k) row(from + k + 1, totals[from + k]);
      int mine = -1;
      for (uint32_t k = 0; k < total; ++k)
        if (totals[k].best->player.xuid == p.xuid) mine = int(k);
      if (mine >= 0) row(uint32_t(mine) + 1, totals[size_t(mine)]);
      else ScoreboardRow(r, 0, 0, p, 0);
      r.U32(total);  // available
      REXLOG_INFO("Turn 10 stand-in: totals (type {}, category {}, view {}{}): {} player{}", type, int32_t(pivot), view,
                  club_board ? ", club" : "", total, total == 1 ? "" : "s");
    }
    body = r.out;
  } else if (method == "NotifyRival") {
    // "I beat your time": nothing to send yet (into the friend's note)
  } else {
    return false;
  }
  return true;
}

}  // namespace fm4_static_recomp::online::turn10

namespace fm4_static_recomp::online {
using namespace turn10;

// my personal bests, most recently set first: "event:ms:car:class:clean:when;..." (for my presence note).
std::string Turn10MyBestLaps(size_t count) {
  uint64_t me;
  {
    std::lock_guard<std::mutex> lock(g_player_lock);
    me = g_player.xuid;
  }
  std::lock_guard<std::mutex> lock(g_scores_lock);
  LoadScores();
  std::vector<const Score*> best;  // my best per event
  for (const Score& sc : g_scores) {
    if (sc.player.xuid != me || !sc.clean || me == 0) continue;
    auto it = std::find_if(best.begin(), best.end(), [&](const Score* b) { return b->board == sc.board; });
    if (it == best.end()) best.push_back(&sc);
    else if (sc.Seconds() < (*it)->Seconds()) *it = &sc;
  }
  std::sort(best.begin(), best.end(), [](const Score* a, const Score* b) { return a->when > b->when; });
  std::string out;
  for (size_t i = 0; i < best.size() && i < count; ++i) {
    const Score& sc = *best[i];
    if (!out.empty()) out += ';';
    out += fmt::format("{}:{}:{}:{}:{}:{}", sc.board, int64_t(sc.Seconds() * 1000.0f + 0.5f), sc.car, sc.car_class,
                       sc.clean ? 1 : 0, sc.when);
  }
  return out;
}

// a friend's laps from their note: each kept when it beats what I hold for them on that event.
void Turn10FriendLaps(uint64_t friend_id, const std::string& raw_name, const std::string& tag, const std::string& laps) {
  const std::string name = CleanName(raw_name);
  std::lock_guard<std::mutex> lock(g_scores_lock);
  LoadScores();
  if (g_scores_dir.empty()) return;
  std::string clean_tag;
  for (const char c : tag)
    if (std::isalnum(uint8_t(c)) && clean_tag.size() < 4) clean_tag += char(std::toupper(uint8_t(c)));
  g_friend_now[friend_id] = {name, clean_tag};
  size_t start = 0;
  int added = 0;
  while (start < laps.size()) {
    size_t end = laps.find(';', start);
    if (end == std::string::npos) end = laps.size();
    unsigned board = 0, car = 0, car_class = 0, clean = 0;
    long long ms = 0, when = 0;
    if (std::sscanf(laps.substr(start, end - start).c_str(), "%u:%lld:%u:%u:%u:%lld", &board, &ms, &car, &car_class,
                    &clean, &when) == 6 && ms > 0 && ms < 3600000 && board < 65536) {
      Score sc;
      sc.id = "friend:" + clean_tag;  // their ghost comes later
      sc.board = board, sc.car = car, sc.car_class = car_class, sc.clean = clean != 0, sc.when = when;
      const float seconds = float(ms) / 1000.0f;
      std::memcpy(&sc.score_bits, &seconds, 4);
      sc.player = {friend_id, name};
      // a lap a friend's game could not have set is dropped: an unknown event, a class out of range or not
      // the event's, a dirty lap, faster than 120 m/s (432 km/h) over one lap of the layout
      RivalsEvent e;
      const char* refused = nullptr;
      if (!FindEvent(board, e)) refused = "an unknown event";
      else if (car_class > 10 || (e.car_class >= 0 && int(car_class) != e.car_class)) refused = "the wrong car class";
      else if (!clean) refused = "a dirty lap";
      else if (e.track->length / seconds > 120.0f) refused = "too fast for the track";
      static std::set<std::string> warned;  // each refused lap logged once (notes are read every few seconds)
      if (warned.size() > 1000) warned.clear();  // (public laps can be anything: never a growing list)
      if (refused && warned.insert(fmt::format("{} {}", friend_id, laps.substr(start, end - start))).second) {
        REXLOG_WARN("Turn 10 stand-in: a lap from {} refused ({}): event {} {:.3f} s", name, refused, board, seconds);
      }
      if (refused) {
        start = end + 1;
        continue;
      }
      sc.track = e.track->id;
      bool better = true;
      for (const Score& old : g_scores)
        if (old.player.xuid == friend_id && old.board == board && old.Seconds() <= seconds) better = false;
      if (better) {
        // one lap per player and event: their slower one goes, with its ghost
        std::error_code ec;
        bool removed = false;
        const auto drop = [&](const auto& match) {
          for (const Score& old : g_scores)
            if (match(old)) std::filesystem::remove(GhostFile(old), ec), removed = true;
          g_scores.erase(std::remove_if(g_scores.begin(), g_scores.end(), match), g_scores.end());
        };
        drop([&](const Score& old) { return old.player.xuid == friend_id && old.board == board && IsFriendLap(old); });
        g_scores.push_back(sc);
        ++added;
        if (!IsFriendId(friend_id)) {  // public players: the fastest kMaxPublicLapsPerEvent on the event
          for (;;) {
            const Score* slowest = nullptr;
            size_t count = 0;
            for (const Score& old : g_scores)
              if (old.board == board && IsFriendLap(old) && !IsFriendId(old.player.xuid)) {
                ++count;
                if (!slowest || old.Seconds() > slowest->Seconds()) slowest = &old;
              }
            if (count <= kMaxPublicLapsPerEvent || !slowest) break;
            const uint64_t who = slowest->player.xuid;
            drop([&](const Score& old) { return old.player.xuid == who && old.board == board && IsFriendLap(old); });
          }
        }
        if (removed || g_scores.back().player.xuid != friend_id) {  // something went: the file written again
          std::filesystem::remove(g_scores_dir / "friend-laps.txt", ec);
          for (const Score& kept : g_scores)
            if (IsFriendLap(kept)) SaveScore(kept, "friend-laps.txt");
        } else {
          SaveScore(sc, "friend-laps.txt");
        }
      }
    }
    start = end + 1;
  }
  if (added) REXLOG_INFO("Turn 10 stand-in: {} new lap{} from {}", added, added == 1 ? "" : "s", name);
}

// the ghost of my lap on an event with this time (ms, as my note gave it), or empty.
std::string Turn10MyGhost(uint32_t event, int64_t ms) {
  uint64_t me;
  {
    std::lock_guard<std::mutex> lock(g_player_lock);
    me = g_player.xuid;
  }
  std::lock_guard<std::mutex> lock(g_scores_lock);
  LoadScores();
  for (const Score& sc : g_scores) {
    if (sc.player.xuid != me || sc.board != event || IsFriendLap(sc)) continue;
    if (std::llabs(int64_t(sc.Seconds() * 1000.0f + 0.5f) - ms) > 1) continue;
    std::ifstream f(GhostFile(sc), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
  }
  return {};
}

// a friend's laps whose ghost I don't have yet: (event, ms).
std::vector<std::pair<uint32_t, int64_t>> Turn10MissingGhosts(uint64_t friend_id) {
  std::lock_guard<std::mutex> lock(g_scores_lock);
  LoadScores();
  std::vector<std::pair<uint32_t, int64_t>> out;
  for (const Score& sc : g_scores) {
    if (sc.player.xuid != friend_id || !IsFriendLap(sc)) continue;
    std::error_code ec;
    if (!std::filesystem::exists(GhostFile(sc), ec)) out.emplace_back(sc.board, int64_t(sc.Seconds() * 1000.0f + 0.5f));
  }
  return out;
}

bool Turn10GhostLooksValid(const std::string& data) {
  constexpr size_t kMaxInflated = 4u << 20;
  if (data.size() < 16 || data.size() > 512 * 1024) return false;
  const auto be = [&](size_t at) {
    return uint32_t(uint8_t(data[at])) << 24 | uint32_t(uint8_t(data[at + 1])) << 16 |
           uint32_t(uint8_t(data[at + 2])) << 8 | uint32_t(uint8_t(data[at + 3]));
  };
  const uint32_t frames = be(0), section2 = be(4), deflated = be(8), inflated = be(12);
  if (frames == 0 || frames > 1000000 || inflated == 0 || inflated > kMaxInflated) return false;
  if (uint64_t(16) + section2 + deflated != data.size()) return false;
  const auto inflate = [&](size_t at, uint32_t in, uint32_t out) {
    if (in == 0 || out == 0 || out > kMaxInflated || at + in > data.size()) return false;
    std::vector<char> buffer(out);
    return stbi_zlib_decode_noheader_buffer(buffer.data(), int(out), data.data() + at, int(in)) == int(out);
  };
  if (!inflate(16, deflated, inflated)) return false;
  size_t at = 16 + size_t(deflated);
  uint64_t total = 0;
  while (at < data.size()) {
    if (data.size() - at < 8) return false;
    const uint32_t in = be(at), out = be(at + 4);
    at += 8;
    total += out;
    if (total > kMaxInflated || in > data.size() - at || !inflate(at, in, out)) return false;
    at += in;
  }
  return at == data.size();
}

// a friend's ghost arrived (for a lap of theirs I hold).
void Turn10FriendGhost(uint64_t friend_id, uint32_t event, int64_t ms, const std::string& data) {
  if (!Turn10GhostLooksValid(data)) {
    REXLOG_WARN("Turn 10 stand-in: a ghost for event {} refused: not a well-formed ghost ({} bytes)", event, data.size());
    return;
  }
  std::lock_guard<std::mutex> lock(g_scores_lock);
  LoadScores();
  for (const Score& sc : g_scores) {
    if (sc.player.xuid != friend_id || !IsFriendLap(sc) || sc.board != event) continue;
    if (std::llabs(int64_t(sc.Seconds() * 1000.0f + 0.5f) - ms) > 1) continue;
    std::error_code ec;
    std::filesystem::create_directories(g_scores_dir, ec);
    std::ofstream(GhostFile(sc), std::ios::binary).write(data.data(), std::streamsize(data.size()));
    REXLOG_INFO("Turn 10 stand-in: {}'s ghost for event {} kept ({} bytes)", sc.player.gamertag, event, data.size());
    return;
  }
}

// those asked about in the last hour, and those I have laps on.
std::vector<uint32_t> Turn10BoardInterest() {
  std::set<uint32_t> out;
  {
    std::lock_guard<std::mutex> lock(g_interest_lock);
    const int64_t now = int64_t(std::time(nullptr));
    for (const auto& [event, when] : g_interest)
      if (now - when < 3600) out.insert(event);
  }
  {
    uint64_t me;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      me = g_player.xuid;
    }
    std::lock_guard<std::mutex> lock(g_scores_lock);
    LoadScores();
    for (const Score& s : g_scores)
      if (s.player.xuid == me) out.insert(s.board);
  }
  return std::vector<uint32_t>(out.begin(), out.end());
}

}  // namespace fm4_static_recomp::online
