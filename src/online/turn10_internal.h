// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.

// The Turn 10 stand-in's shared parts (src/online/turn10_*.cpp): types, data and helpers. Internal: the
// rest of the game uses online/turn10_standin.h.
#pragma once

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <map>
#include <mutex>
#include <algorithm>
#include <atomic>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace fm4_static_recomp::online::turn10 {

// One request: the method and service the game called, its parameters (xtsw).
struct Call {
  const std::string& method;
  const std::string& service;
  const std::string& params;
};
// The answer being built: its result (xtsw), or a failure code and message (status 2).
struct Answer {
  std::string body;
  uint32_t fail_code = 0;
  std::string fail_message;
};

// --- core --------------------------------------------------------------------------------------------------
// The bin/xtsw wire format (decoded from the game's own Logon: every field in order, big-endian, no tags): u8/u16/
// u32/u64 at their size, strings and blobs a u32 length + the bytes, arrays a u32 count + the items, structs inline.
struct Xtsw {
  std::string out;
  void U8(uint8_t v) { out += char(v); }
  void U16(uint16_t v) { U8(uint8_t(v >> 8)), U8(uint8_t(v)); }
  void U32(uint32_t v) { U16(uint16_t(v >> 16)), U16(uint16_t(v)); }
  void U64(uint64_t v) { U32(uint32_t(v >> 32)), U32(uint32_t(v)); }
  void Bytes(const std::string& v) { U32(uint32_t(v.size())), out += v; }
  void EmptyArray() { U32(0); }
};

struct XtswReader {
  const std::string& in;
  size_t pos = 0;
  bool ok = true;
  uint64_t Read(size_t n) {
    if (pos + n > in.size()) {
      ok = false;
      return 0;
    }
    uint64_t v = 0;
    for (size_t i = 0; i < n; ++i) v = (v << 8) | uint8_t(in[pos + i]);
    pos += n;
    return v;
  }
  std::string Bytes() {
    const size_t n = size_t(Read(4));
    if (!ok || pos + n > in.size()) {
      ok = false;
      return {};
    }
    std::string v = in.substr(pos, n);
    pos += n;
    return v;
  }
};

// The signed-in player (from the Logon), for the calls that ask about them later.
struct Player {
  uint64_t xuid = 0;
  std::string gamertag;
};

// --- scores ------------------------------------------------------------------------------------------------
// The player's own laps: what SubmitScore sends, kept in <state>/config/turn10-scores/scores.txt (one line
// each: id board track car class score-bits clean when xuid gamertag) with each lap's ghost (UploadFile) beside it as
// <id>.ghost. LEADERBOARDS and RIVALS read them back; friends' and public laps are kept beside them (Turn10FriendLaps).
struct Score {
  std::string id;  // 32 hex digits (the scoreId the game was given)
  uint32_t board = 0, track = 0, car = 0, car_class = 0, score_bits = 0;
  bool clean = false;
  int64_t when = 0;  // when the lap was set (Unix time)
  Player player;
  float Seconds() const {
    float f;
    std::memcpy(&f, &score_bits, 4);
    return f;
  }
};

// A club's row (CLUB RANKINGS): its clanData {clanId, clanTag, clanName}; none for a player's row.
struct RowClub {
  uint32_t id = 0;
  std::string tag, name;
};

// RIVALS events (user's choice 2026-11-26: both). OPEN TIME ATTACK (category 0): one fixed event per track layout,
// any car. COMMUNITY MONTHLY (category 5): kMonthly events (a circuit + a car class) picked from the month, so every
// friend's game shows the same set and their laps compare. An event's id is also its leaderboard (the game submits
// laps under gameScoreboardId = the event id) and its hopperId (GetGameOptions asks for its rules by it).
// Categories seen in the game: 0 Open Time Attack, 1 Spec Hot Laps, 2 Track Days, 3 Drift Zone, 4 TopGear Rivals,
// 5 Community Monthly, 6 Autocross.
struct RivalsTrack {
  uint16_t id;
  const char* name;        // English: venue and layout (the event's track)
  const char* short_name;  // the list title: fits the RIVALS / LEADERBOARDS sidebar (longer runs out past it)
  uint8_t laps;
  uint8_t kind;  // 0 circuit, 1 point to point, 2 drag strip
  uint16_t length;  // metres (one lap)
};

constexpr uint32_t kOpenTimeAttack = 0, kCommunityMonthly = 5, kMonthly = 5;

constexpr uint16_t kHotLapBase = 1000, kMonthlyBase = 10000;

const char* const kClassNames[] = {"F", "E", "D", "C", "B", "A", "S", "R3", "R2", "R1"};

struct RivalsEvent {
  uint16_t id = 0;
  uint32_t category = 0;
  const RivalsTrack* track = nullptr;
  int car_class = -1;  // -1 = any car
  int month = 0;       // monthly: months since January 2026
};

// --- storefront --------------------------------------------------------------------------------------------
// my Storefront files (vinyl groups, designs, tuning setups...): each Create kept in
// <state>/config/turn10-files: files.txt (one line each: id type kind price quantity numLayers payload-size when
// title) and <id>.create (the Create's parameters as sent: header, description, preview). Friends' and public files are kept as FriendFile.
struct StoreFile {
  uint32_t id = 0, type = 0, price = 0, quantity = 0, layers = 0, payload = 0;
  std::string kind;  // LayerGroup, Livery, Tuning, Photo, Replay (the Create's service)
  int64_t when = 0;
  std::string title;
};

// friends' files (by doorbell): local id (100000 + n), their id, owner; data under turn10-files/friends
struct FriendFile {
  StoreFile file;  // file.id = the local id the game sees
  uint32_t their_id = 0;
  Player owner;
};

// sales between friends: what I bought from friends (my note tells the seller) and what friends bought from me
// (credits waiting for RECEIVE CREDITS), in turn10-files/purchases.txt, sales.txt, credit.txt
struct Purchase {
  uint64_t seller = 0;
  uint32_t their_id = 0, price = 0;
  int64_t when = 0;
};

// The file the game knows by this id (mine, or a friend's local id): its entry, owner, create and payload paths.
struct AnyFile {
  const StoreFile* file = nullptr;
  Player owner;
  std::filesystem::path create, payload;
  std::string tag;
};

// --- auctions ----------------------------------------------------------------------------------------------
// auctions (AUCTION HOUSE). An auction is its Create (the car record, parts, tuning, history: kept whole as
// <id>.create) and a line in auctions.txt: id seller_xuid open buyout fee created closing textures model class year
// pi_bits unicorn top top_xuid bids state seller_name|top_name. state: 0 open, 1 sold, 2 ended unsold, 3 car taken back.
// What other players can fill my disk with, at most (the public board is open to anyone; friends are few).
constexpr size_t kMaxPublicLapsPerEvent = 100;  // the fastest public players on an event (one lap each)
constexpr size_t kMaxPublicFiles = 300;          // Storefront files from public players
constexpr size_t kMaxPublicAuctions = 300;       // open auctions from public players
constexpr uint32_t kMaxBid = 999999999;  // the most a bid (or price) can be: no total can wrap
// credits waiting in RECEIVE CREDITS, added up to the same cap (never wrapping)
inline uint32_t SaturatedCredits(uint32_t have, uint32_t add) { return uint32_t(std::min<uint64_t>(uint64_t(have) + add, kMaxBid)); }

struct AuctionRec {
  uint32_t id = 0;
  uint64_t seller = 0;
  uint32_t open = 0, buyout = 0, fee = 0;
  int64_t created = 0, closing = 0;
  uint32_t textures = 0, model = 0, car_class = 0, year = 0, pi_bits = 0, unicorn = 0;
  uint32_t top = 0;
  uint64_t top_xuid = 0;
  uint32_t bids = 0, state = 0;
  std::string seller_name, top_name;
  uint32_t their_id = 0;  // a public auction (from the board): the seller's own id for it; 0 for mine
};

// AUCTION HOUSE messages (MESSAGE CENTER's AUCTION HOUSE folder, category 131; the game's own titles and texts):
// 0x8300 Auction Failed, 0x8301 Auction Won, 0x8302 Auction Sold (with the price), 0x8303 Auction Outbid.
constexpr uint32_t kNoticeAuctionFailed = 0x8300, kNoticeAuctionWon = 0x8301, kNoticeAuctionSold = 0x8302,
                   kNoticeAuctionOutbid = 0x8303;

// What the auction's page offers (allowedActions, found by trying each bit on the AUCTION DETAILS menu): 0x01 BID,
// 0x02 BUYOUT, 0x04 / 0x08 RESOLVE AUCTION (the car / the payment), 0x10 RESTART AUCTION, 0x20 REMOVE AUCTION; a
// higher bit says "You have been banned": never set.
constexpr uint32_t kActBid = 0x01, kActBuyout = 0x02, kActResolveCar = 0x04, kActRestart = 0x10, kActRemove = 0x20;

// A kept Create, in its parts (ForzaAuctionCreate_Params after the prices and duration).
struct AuctionCar {
  std::string car;  // the 76-byte car record, as sent
  uint32_t textures = 0;
  uint64_t creator = 0;
  std::string guid;
  uint32_t unencrypted = 0;
  std::string livery, parts, trunk, tuning;
  std::string history;  // the 13 u32 + originalOwner string, as sent
  bool livery_locked = false;
  bool ok = false;
};

// --- clubs -------------------------------------------------------------------------------------------------
// car club: mine (or the one I joined), kept in <state>/config/turn10-club: club.txt "id created tag\tname\t
// description" and members.txt "xuid role name" (role 1 = leader, 3 = member: as the game shows them). Friends see it
// through notes (next).
struct ClubMember {
  uint64_t xuid = 0;
  uint32_t role = 0;
  std::string name;
};

struct Club {
  uint32_t id = 0;
  int64_t created = 0;
  std::string tag, name, description;
  std::vector<ClubMember> members;
};

// club garage: the car table (cars.inc) and my shared cars, <state>/config/turn10-club/cars/<id>.create (the
// SharedCar.Create as sent), <id>.textures (UploadCarTextures: livery texture, thumbnail), cars.txt "id when".
struct CarRow {
  uint16_t id, year, make, family, body;
  uint8_t type, region, country, special, engine;
  uint32_t content;
  const char* make_name;
  const char* model_name;
};

// A shared car's Create, read: completeCarData's fields (raw where the list copies them), texturesId, livery, tuning.
struct SharedCar {
  uint32_t id = 0, model = 0, textures = 0;
  int64_t when = 0;
  std::string data;  // completeCarData from modelId on (the list copies most of it)
  uint16_t colour_index = 0, special = 0;
  uint32_t rgb = 0;
  uint8_t metallic = 0, cls = 0, drive = 0, engine = 0, cylinders = 0, aspiration = 0, stock = 0;
  uint32_t pi = 0, power = 0, weight = 0, displacement = 0, speed = 0, accel = 0, launch = 0, braking = 0,
           handling = 0, torque = 0, distribution = 0;
  std::string livery, tuning;
};

// --- messages ----------------------------------------------------------------------------------------------
// MESSAGE CENTER: my inbox (friends' messages, club invitations...), <state>/config/turn10-inbox.txt: one line
// each "id type read when from params-hex"; and what I send to friends, waiting for the presence service (outbox).
struct InboxItem {
  uint64_t id = 0, from = 0;
  uint32_t type = 0;
  bool read = false;
  int64_t when = 0;
  std::string params;  // the type's parameters, xtsw
};

struct Outgoing {
  uint64_t to = 0;
  uint32_t type = 0;
  std::string params;
};

// core
extern std::mutex g_friends_lock;
extern std::set<uint64_t> g_friend_ids;
bool IsFriendId(uint64_t id);
extern std::atomic<bool> g_started;
extern std::atomic<int> g_requests;
extern std::mutex g_player_lock;
extern Player g_player;
void UserData(Xtsw& r, uint64_t xuid, const std::string& gamertag, const std::string& tag = "");
void Time(Xtsw& r, std::time_t when);
void TimeNow(Xtsw& r);
std::string ReadAll(const std::filesystem::path& path);
extern std::atomic<uint64_t> g_my_friend_id;
std::string Hex(const std::string& b);
std::string Unhex(const std::string& h);
std::string LogonResult(const std::string& params);
std::string Header(const std::string& text, const std::string& name);
std::string CleanName(const std::string& raw);
// Text from another game, as the game may show it: printable ASCII without the game's markup ({}) or our field
// separator (|), at most max characters, trimmed (may be empty).
std::string CleanText(const std::string& raw, size_t max);
bool HandleCore(const Call& call, Answer& answer);  // false: not one of its requests

// scores
extern std::mutex g_scores_lock;
extern std::vector<Score> g_scores;
extern bool g_scores_loaded;
extern std::filesystem::path g_scores_dir;
void LoadScores(const std::filesystem::path& = {});
void SaveScore(const Score& s, const char* file = "");
bool IsFriendLap(const Score& s);
std::filesystem::path GhostFile(const Score& s);
std::string MyTag();
extern std::map<uint64_t, std::pair<std::string, std::string>> g_friend_now;
std::pair<std::string, std::string> RowName(const Score& s);
void ScoreRowFor(Xtsw& r, uint32_t position, const Score& s, const RowClub& club = {}, const Score* ghost = nullptr);
std::vector<RivalsEvent> RivalsEvents();
bool FindEvent(uint32_t id, RivalsEvent& out);
extern std::mutex g_interest_lock;
extern std::map<uint32_t, int64_t> g_interest;
bool HandleScores(const Call& call, Answer& answer);  // false: not one of its requests

// storefront
extern std::atomic<int64_t> g_store_interest;
extern std::mutex g_files_lock;
extern std::vector<StoreFile> g_files;
extern std::vector<FriendFile> g_friend_files;
extern std::vector<Purchase> g_purchases;
extern bool g_files_loaded;
extern std::filesystem::path g_files_dir;
void LoadFiles();
bool SkipKindPart(XtswReader& in, const std::string& kind, uint32_t* model = nullptr);
bool StoreFileValid(const std::string& kind, uint32_t price, const std::string& create, const std::string& payload);
std::filesystem::path FriendFilePath(const FriendFile& f, const char* ext);
void AddWaitingCredits(uint32_t amount);
extern std::map<uint64_t, std::vector<FriendFile>> g_friend_lists;
bool HandleStorefront(const Call& call, Answer& answer);  // false: not one of its requests

// auctions
extern std::mutex g_auctions_lock;
extern std::vector<AuctionRec> g_auctions;
extern bool g_auctions_loaded;
void LoadAuctions();
void SaveAuctions();
uint32_t MyBidOn(uint32_t id);
AuctionCar ReadAuctionCar(const std::string& create);
extern std::atomic<int64_t> g_auction_interest;
bool HandleAuctions(const Call& call, Answer& answer);  // false: not one of its requests

// clubs
extern std::mutex g_club_lock;
extern std::filesystem::path g_club_dir;
Club LoadClub();
void SaveClub(const Club& c);
bool ReadSharedCar(const std::string& create, SharedCar& c);
bool HandleClubs(const Call& call, Answer& answer);  // false: not one of its requests

// messages
extern std::mutex g_inbox_lock;
extern std::vector<InboxItem> g_inbox;
extern bool g_inbox_loaded;
extern std::filesystem::path g_inbox_file;
extern std::vector<Outgoing> g_outbox;
void LoadInbox();
bool HandleMessages(const Call& call, Answer& answer);  // false: not one of its requests

}  // namespace fm4_static_recomp::online::turn10
