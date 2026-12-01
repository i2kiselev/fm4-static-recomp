// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.

// AUCTION HOUSE: my auctions and bids, public auctions and their results.
#include "online/turn10_standin.h"
#include "online/turn10_internal.h"
#include "online/thumbnail.h"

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
static std::filesystem::path AuctionsDir();
static void AuctionNotice(uint32_t type, const AuctionRec& a, uint32_t price = 0);
static bool NoteRefund(uint32_t id, uint32_t amount);
static void RefundMyBid(const AuctionRec& a);
static void CloseMyExpiredAuctions(uint64_t me);
static uint32_t NextBid(const AuctionRec& a);
static uint32_t AllowedActions(const AuctionRec& a);
static void AuctionBase(Xtsw& r, const AuctionRec& a);
static std::string AuctionThumbnail(uint32_t textures);
static void AuctionExtended(Xtsw& r, const AuctionRec& a);

std::mutex g_auctions_lock;
std::vector<AuctionRec> g_auctions;
bool g_auctions_loaded = false;

static std::filesystem::path AuctionsDir() { return g_files_dir.parent_path() / "turn10-auctions"; }

void LoadAuctions() {  // under g_auctions_lock
  if (g_auctions_loaded || g_files_dir.empty()) return;
  g_auctions_loaded = true;
  std::map<uint32_t, uint32_t> theirs;  // local id -> the seller's id (public auctions)
  {
    std::ifstream remote(AuctionsDir() / "remote.txt");
    uint32_t local, their;
    while (remote >> local >> their) theirs[local] = their;
  }
  std::ifstream in(AuctionsDir() / "auctions.txt");
  AuctionRec a;
  while (in >> a.id >> a.seller >> a.open >> a.buyout >> a.fee >> a.created >> a.closing >> a.textures >> a.model >>
         a.car_class >> a.year >> a.pi_bits >> a.unicorn >> a.top >> a.top_xuid >> a.bids >> a.state) {
    std::string names;
    std::getline(in >> std::ws, names);
    const size_t bar = names.find('|');
    a.seller_name = names.substr(0, bar);
    a.top_name = bar == std::string::npos ? std::string() : names.substr(bar + 1);
    a.their_id = theirs.count(a.id) ? theirs[a.id] : 0;
    g_auctions.push_back(a);
  }
}

void SaveAuctions() {  // under g_auctions_lock: the whole list (bids and states change)
  std::error_code ec;
  std::filesystem::create_directories(AuctionsDir(), ec);
  std::ofstream out(AuctionsDir() / "auctions.txt", std::ios::trunc);
  for (const AuctionRec& a : g_auctions)
    out << a.id << ' ' << a.seller << ' ' << a.open << ' ' << a.buyout << ' ' << a.fee << ' ' << a.created << ' '
        << a.closing << ' ' << a.textures << ' ' << a.model << ' ' << a.car_class << ' ' << a.year << ' ' << a.pi_bits
        << ' ' << a.unicorn << ' ' << a.top << ' ' << a.top_xuid << ' ' << a.bids << ' ' << a.state << ' '
        << a.seller_name << '|' << a.top_name << '\n';
  std::ofstream remote(AuctionsDir() / "remote.txt", std::ios::trunc);
  for (const AuctionRec& a : g_auctions)
    if (a.their_id) remote << a.id << ' ' << a.their_id << '\n';
}

// My highest bid on an auction (0: none), from mybids.txt.
uint32_t MyBidOn(uint32_t id) {
  uint32_t best = 0;
  std::ifstream bids(AuctionsDir() / "mybids.txt");
  uint32_t bid_id, amount;
  long long when;
  while (bids >> bid_id >> amount >> when)
    if (bid_id == id) best = std::max(best, amount);
  return best;
}

static void AuctionNotice(uint32_t type, const AuctionRec& a, uint32_t price) {
  Xtsw p;
  p.U32(a.id), p.U32(a.model);  // AuctionId, CarId
  if (type == kNoticeAuctionSold) p.U32(price);
  Turn10Deliver(0, "Auction House", type, p.out);
}

// A bid of mine given back once (refunds.txt: "auction amount"): true when this one is new.
static bool NoteRefund(uint32_t id, uint32_t amount) {
  std::ifstream in(AuctionsDir() / "refunds.txt");
  uint32_t i, a;
  while (in >> i >> a)
    if (i == id && a == amount) return false;
  std::ofstream(AuctionsDir() / "refunds.txt", std::ios::app) << id << ' ' << amount << '\n';
  return true;
}

// I was outbid (or lost when it closed): my bid back into RECEIVE CREDITS, with the game's "Auction Outbid" message.
static void RefundMyBid(const AuctionRec& a) {
  const uint32_t mine = MyBidOn(a.id);
  if (!mine || !NoteRefund(a.id, mine)) return;
  AddWaitingCredits(mine);
  AuctionNotice(kNoticeAuctionOutbid, a);
  REXLOG_INFO("Turn 10 stand-in: outbid on auction {}: my {} CR back (RECEIVE CREDITS)", a.id, mine);
}

// The seller's game decides its auctions as they end (under g_auctions_lock): sold to the top bid it saw before the
// close, or ended unsold. Its signed index carries the result to everyone (they follow it, not their own view).
static void CloseMyExpiredAuctions(uint64_t me) {
  const int64_t now = int64_t(std::time(nullptr));
  bool changed = false;
  for (AuctionRec& a : g_auctions)
    if (!a.their_id && a.seller == me && a.state == 0 && a.closing <= now) {
      a.state = a.bids > 0 ? 1 : 2;
      changed = true;
      REXLOG_INFO("Turn 10 stand-in: my auction {} ended: {}", a.id,
                  a.state == 1 ? fmt::format("sold to {} for {} CR", a.top_name, a.top) : std::string("no bids"));
      if (a.state == 1) {  // the sale: into RECEIVE CREDITS with "Auction Sold"; the car is the winner's now
        AddWaitingCredits(a.top);
        AuctionNotice(kNoticeAuctionSold, a, a.top);
        a.state = 3;
      } else {  // unsold: "Auction Failed"; RESOLVE AUCTION gives the car back
        AuctionNotice(kNoticeAuctionFailed, a);
      }
    }
  if (changed) SaveAuctions();
}

// The next bid the game asks for: the opening price, then 5% over the top bid (at least 100 CR).
static uint32_t NextBid(const AuctionRec& a) {
  if (a.bids == 0) return a.open;
  const uint64_t next = uint64_t(a.top) + std::max<uint64_t>(100, a.top / 20);
  return uint32_t(std::min<uint64_t>(next, kMaxBid + 1ull));  // past the cap: no bid can beat it
}

static uint32_t AllowedActions(const AuctionRec& a) {
  uint64_t me;
  {
    std::lock_guard<std::mutex> plock(g_player_lock);
    me = g_player.xuid;
  }
  const bool mine = !a.their_id && a.seller == me;
  const bool open = a.state == 0 && a.closing > int64_t(std::time(nullptr));
  if (open) {
    if (mine) return a.bids == 0 ? kActRemove : 0;
    return kActBid | (a.buyout && a.buyout > a.top ? kActBuyout : 0);
  }
  if (a.state == 3) return 0;  // settled
  // ended: a sale is paid at once (RECEIVE CREDITS) and settled; unsold, the seller takes the car back or restarts
  if (mine) return a.state == 2 ? (kActResolveCar | kActRestart) : 0;
  if (a.state == 1 && a.top_xuid == me) return kActResolveCar;  // the winner takes the car
  return 0;                                                       // others' bids came back when they were outbid
}

// ForzaAuction: id, topBidAmount, topBidder (UserData), nextBidAmount, numBids u16, status, reportingState,
// closingDate, allowedActions.
static void AuctionBase(Xtsw& r, const AuctionRec& a) {
  r.U32(a.id), r.U32(a.top);
  UserData(r, a.top_xuid, a.top_name);
  r.U32(NextBid(a)), r.U16(uint16_t(a.bids));
  r.U32(a.state), r.U32(0);  // status, reportingState
  Time(r, std::time_t(a.closing));
  r.U32(AllowedActions(a));
}

// The livery thumbnail an auction's textures carry (UploadAuctionTextures: liveryTexture, LiveryThumbnail).
static std::string AuctionThumbnail(uint32_t textures) {
  const std::string blob = ReadAll(g_files_dir / "textures" / (std::to_string(textures) + ".bin"));
  XtswReader in{blob};
  in.Bytes();
  const std::string thumb = in.Bytes();
  return in.ok ? thumb : std::string();
}

AuctionCar ReadAuctionCar(const std::string& create) {
  AuctionCar c;
  XtswReader in{create};
  in.Read(4), in.Read(4), in.Read(4), in.Read(8);
  const size_t car_at = in.pos;
  in.Read(2), in.Read(2), in.Read(4), in.Read(2), in.Read(1), in.Read(4), in.Read(4), in.Read(4), in.Read(2), in.Read(1),
      in.Read(2), in.Read(4), in.Read(4), in.Read(4), in.Read(4), in.Read(1), in.Read(1), in.Read(1), in.Read(1),
      in.Read(1), in.Read(1);
  for (int i = 0; i < 5; ++i) in.Read(4);
  if (!in.ok) return c;
  c.car = create.substr(car_at, in.pos - car_at);
  c.textures = uint32_t(in.Read(4)), c.creator = in.Read(8);
  c.guid = in.Bytes(), c.unencrypted = uint32_t(in.Read(4));
  c.livery = in.Bytes(), c.parts = in.Bytes(), c.trunk = in.Bytes(), c.tuning = in.Bytes();
  const size_t history_at = in.pos;
  for (int i = 0; i < 13; ++i) in.Read(4);
  in.Bytes();
  c.history = in.ok ? create.substr(history_at, in.pos - history_at) : std::string();
  c.livery_locked = in.Read(1) != 0;
  c.ok = in.ok && in.pos == create.size();
  return c;
}

// ForzaAuctionExtended: the base, carModelId, buyoutAmount, carClass u8, carYear u16, performanceIndex (f32),
// isUnicorn, LiveryThumbnail, liveryCreator.
static void AuctionExtended(Xtsw& r, const AuctionRec& a) {
  AuctionBase(r, a);
  r.U32(a.model), r.U32(a.buyout), r.U8(uint8_t(a.car_class)), r.U16(uint16_t(a.year)), r.U32(a.pi_bits);
  r.U8(uint8_t(a.unicorn));
  r.Bytes(AuctionThumbnail(a.textures));
  r.U64(a.seller);
}

// The AUCTION HOUSE was used lately: the board reads the public auctions then.
std::atomic<int64_t> g_auction_interest{0};

bool HandleAuctions(const Call& call, Answer& answer) {
  const std::string& method = call.method;
  const std::string& service = call.service;
  const std::string& params = call.params;
  std::string& body = answer.body;
  uint32_t& fail_code = answer.fail_code;
  std::string& fail_message = answer.fail_message;
  (void)service, (void)params, (void)body, (void)fail_code, (void)fail_message;
  if (method == "UploadAuctionTextures") {
    // a design's livery texture and thumbnail (sent before its Create, which names the id given here)
    uint32_t id = 1;
    {
      std::lock_guard<std::mutex> lock(g_files_lock);
      std::error_code ec;
      std::filesystem::create_directories(g_files_dir / "textures", ec);
      while (std::filesystem::exists(g_files_dir / "textures" / (std::to_string(id) + ".bin"), ec)) ++id;
      // the thumbnail at half size (a quarter of the bytes on the public board); the livery texture as it came
      std::string kept = params;
      {
        XtswReader in{params};
        const std::string texture = in.Bytes(), thumbnail = in.Bytes();
        if (in.ok && in.pos == params.size() && !thumbnail.empty()) {
          Xtsw t;
          t.Bytes(texture), t.Bytes(ShrinkThumbnail(thumbnail));
          kept = t.out;
        }
      }
      std::ofstream(g_files_dir / "textures" / (std::to_string(id) + ".bin"), std::ios::binary)
          .write(kept.data(), std::streamsize(kept.size()));
      REXLOG_INFO("Turn 10 stand-in: textures {} bytes, kept {}", params.size(), kept.size());
    }
    REXLOG_INFO("Turn 10 stand-in: design textures kept as {} ({} bytes)", id, params.size());
    Xtsw r;
    r.U32(id);  // texturesId
    body = r.out;
  } else if (method == "SearchForAuction") {
    // AUCTION HOUSE > SEARCH: the open auctions (price range kept; newest first)
    XtswReader in{params};
    in.Read(8);  // xuidOwner
    const uint32_t price_min = uint32_t(in.Read(4)), price_max = uint32_t(in.Read(4));
    for (int i = 0; i < 8; ++i) in.Read(2);  // make, car, livery, country, class, years, drive
    in.Read(4), in.Read(4), in.Read(4), in.Read(2), in.Read(1);  // engine, power, review, unicorn
    in.Read(8), in.Read(8);                                      // contentFlag
    const uint32_t max_ids = uint32_t(in.Read(4)), max_results = uint32_t(in.Read(4));
    std::vector<AuctionRec> open;
    {
      std::lock_guard<std::mutex> lock(g_auctions_lock);
      LoadAuctions();
      const int64_t now = int64_t(std::time(nullptr));
      for (auto it = g_auctions.rbegin(); it != g_auctions.rend(); ++it) {
        const uint32_t price = std::max(it->top, it->open);
        // 0xFFFFFFFF: ANY (the game sends it for every filter left on ANY)
        const bool above = price_min == 0xFFFFFFFF || price >= price_min;
        const bool below = price_max == 0xFFFFFFFF || price_max == 0 || price <= price_max;
        if (it->state == 0 && it->closing > now && above && below)
          open.push_back(*it);
      }
    }
    Xtsw r;
    const size_t ids = std::min<size_t>(open.size(), max_ids ? max_ids : open.size());
    r.U32(uint32_t(ids));
    for (size_t i = 0; i < ids; ++i) r.U32(open[i].id);
    r.U32(uint32_t(open.size()));
    const size_t full = std::min<size_t>(open.size(), max_results ? max_results : open.size());
    r.U32(uint32_t(full));
    for (size_t i = 0; i < full; ++i) AuctionExtended(r, open[i]);
    body = r.out;
  } else if (method == "GetAuctions") {
    // auctions by id: their state (ForzaAuction) and, for the second list, their full entries
    XtswReader in{params};
    auto read_ids = [&in] {
      std::vector<uint32_t> ids;
      const uint32_t n = std::min<uint32_t>(uint32_t(in.Read(4)), 200);
      for (uint32_t i = 0; i < n && in.ok; ++i) ids.push_back(uint32_t(in.Read(4)));
      return ids;
    };
    const std::vector<uint32_t> ids = read_ids();
    in.Read(4);  // maxAuctionResults
    const std::vector<uint32_t> extended = read_ids();
    std::vector<AuctionRec> a, e;
    {
      std::lock_guard<std::mutex> lock(g_auctions_lock);
      LoadAuctions();
      for (const AuctionRec& x : g_auctions) {
        if (std::find(ids.begin(), ids.end(), x.id) != ids.end()) a.push_back(x);
        if (std::find(extended.begin(), extended.end(), x.id) != extended.end()) e.push_back(x);
      }
    }
    Xtsw r;
    r.U32(uint32_t(a.size()));
    for (const AuctionRec& x : a) AuctionBase(r, x);
    r.U32(uint32_t(e.size()));
    for (const AuctionRec& x : e) AuctionExtended(r, x);
    body = r.out;
  } else if (method == "GetDetails" && service.rfind("Forza.WebServices.Auction", 0) == 0) {
    // an auction's page: its seller, livery, car record, parts, trunk and tuning (from its Create)
    XtswReader in{params};
    const uint32_t id = uint32_t(in.Read(4));
    AuctionRec a;
    bool found = false;
    {
      std::lock_guard<std::mutex> lock(g_auctions_lock);
      LoadAuctions();
      for (const AuctionRec& x : g_auctions)
        if (x.id == id) a = x, found = true;
    }
    const AuctionCar c = found ? ReadAuctionCar(ReadAll(AuctionsDir() / (std::to_string(id) + ".create")))
                               : AuctionCar{};
    if (!c.ok) {
      fail_code = 0x80154003;
      fail_message = "That auction isn't here any more.";
      return true;  // answered (failed)
    }
    Xtsw r;
    UserData(r, a.seller, a.seller_name);
    r.Bytes(c.livery);
    r.out += c.car;
    r.Bytes(c.parts), r.Bytes(c.trunk), r.Bytes(c.tuning);
    body = r.out;
  } else if (service.rfind("Forza.WebServices.Auction", 0) == 0 && method == "Create") {
    // a car put up for auction: kept whole (the game takes it out of the garage); its id answered
    XtswReader in{params};
    AuctionRec a;
    a.open = uint32_t(in.Read(4)), a.buyout = uint32_t(in.Read(4)), a.fee = uint32_t(in.Read(4));
    const uint64_t duration_ms = in.Read(8);
    in.Read(2);                              // make
    a.model = uint32_t(in.Read(2));          // carId
    in.Read(4), in.Read(2), in.Read(1), in.Read(4), in.Read(4), in.Read(4);  // garageId .. perfIndex
    in.Read(2);                              // perfIndexFriendly
    a.car_class = uint32_t(in.Read(1)), a.year = uint32_t(in.Read(2));
    in.Read(4), in.Read(4), in.Read(4), in.Read(4), in.Read(1), in.Read(1);  // power .. isLiveryLocked
    a.unicorn = uint32_t(in.Read(1));
    in.Read(1), in.Read(1), in.Read(1);      // isReward, wasOriginallyFromAuctionHouse, wasOriginallyGifted
    for (int i = 0; i < 5; ++i) in.Read(4);  // ratings
    a.textures = uint32_t(in.Read(4));
    {  // the perfIndex as the car record has it (its 5th field), for the listing
      XtswReader pi{params};
      pi.Read(4), pi.Read(4), pi.Read(4), pi.Read(8), pi.Read(2), pi.Read(2), pi.Read(4), pi.Read(2), pi.Read(1),
          pi.Read(4), pi.Read(4);
      a.pi_bits = uint32_t(pi.Read(4));
    }
    {
      std::lock_guard<std::mutex> plock(g_player_lock);
      a.seller = g_player.xuid, a.seller_name = g_player.gamertag;
    }
    a.created = int64_t(std::time(nullptr));
    a.closing = a.created + int64_t(std::min<uint64_t>(duration_ms, 7ull * 86400000) / 1000);
    if (!in.ok || duration_ms == 0) {
      fail_code = 0x80154002;
      fail_message = "The auction could not be read.";
      return true;  // answered (failed)
    }
    {
      std::lock_guard<std::mutex> lock(g_auctions_lock);
      LoadAuctions();
      a.id = 1;
      for (const AuctionRec& o : g_auctions) a.id = std::max(a.id, o.id + 1);
      std::error_code ec;
      std::filesystem::create_directories(AuctionsDir(), ec);
      std::ofstream(AuctionsDir() / (std::to_string(a.id) + ".create"), std::ios::binary)
          .write(params.data(), std::streamsize(params.size()));
      g_auctions.push_back(a);
      SaveAuctions();
    }
    REXLOG_INFO("Turn 10 stand-in: auction {} created (car {}, opening {} CR, buyout {}, closes in {} h)", a.id,
                a.model, a.open, a.buyout, (a.closing - a.created) / 3600);
    Xtsw r;
    r.U32(a.id);  // auctionId
    body = r.out;
  } else if (method == "GetMyAuctions") {
    // AUCTION HOUSE > MY AUCTIONS: mine not yet taken back
    XtswReader in{params};
    in.Read(8), in.Read(8);  // contentFlag
    const uint32_t max_ids = uint32_t(in.Read(4)), max_results = uint32_t(in.Read(4));
    const uint32_t max_updates = uint32_t(in.Read(4));  // more than this and the game drops the whole answer
    REXLOG_INFO("Turn 10 stand-in: GetMyAuctions asks for {} ids, {} results, {} updates", max_ids, max_results,
                max_updates);
    std::vector<AuctionRec> mine;
    {
      uint64_t me;
      {
        std::lock_guard<std::mutex> plock(g_player_lock);
        me = g_player.xuid;
      }
      std::lock_guard<std::mutex> lock(g_auctions_lock);
      LoadAuctions();
      CloseMyExpiredAuctions(me);
      for (const AuctionRec& a : g_auctions)
        if (a.seller == me && !a.their_id && a.state != 3) mine.push_back(a);
    }
    Xtsw r;
    const size_t ids = std::min<size_t>(mine.size(), max_ids ? max_ids : mine.size());
    r.U32(uint32_t(ids));
    for (size_t i = 0; i < ids; ++i) r.U32(mine[i].id);
    r.U32(uint32_t(mine.size()));  // totalAvailable
    const size_t full = std::min<size_t>(mine.size(), max_results ? max_results : mine.size());
    r.U32(uint32_t(full));
    for (size_t i = 0; i < full; ++i) AuctionExtended(r, mine[i]);
    // auctionUpdateResults: my auctions that have ended and are not settled (the game resolves them from here)
    std::vector<const AuctionRec*> ended;
    for (const AuctionRec& a : mine)
      if ((a.state == 1 || a.state == 2) && ended.size() < max_updates) ended.push_back(&a);
    r.U32(uint32_t(ended.size()));
    for (const AuctionRec* a : ended) AuctionBase(r, *a);
    body = r.out;
  } else if (method == "PlaceBid") {
    // a bid (or, at the buyout price, a buyout): at least the next bid, at most the buyout; mine is the top
    // bid now (the board carries it to the seller and the other bidders). amountRefunded: my own earlier top bid.
    XtswReader in{params};
    const uint32_t id = uint32_t(in.Read(4)), amount = uint32_t(in.Read(4));
    Player me;
    {
      std::lock_guard<std::mutex> plock(g_player_lock);
      me = g_player;
    }
    uint32_t refunded = 0;
    bool placed = false, bought = false;
    {
      std::lock_guard<std::mutex> lock(g_auctions_lock);
      LoadAuctions();
      const int64_t now = int64_t(std::time(nullptr));
      for (AuctionRec& a : g_auctions) {
        if (a.id != id || a.state != 0 || a.closing <= now || a.seller == me.xuid) continue;
        if (amount < NextBid(a) || (a.buyout && amount > a.buyout)) break;
        if (a.top_xuid == me.xuid) refunded = a.top;
        a.top = amount, a.top_xuid = me.xuid, a.top_name = me.gamertag, ++a.bids;
        if (a.buyout && amount == a.buyout) a.closing = now, bought = true;  // the buyout ends it at once
        std::ofstream(AuctionsDir() / "mybids.txt", std::ios::app) << a.id << ' ' << amount << ' ' << now << '\n';
        SaveAuctions();
        placed = true;
        break;
      }
    }
    if (!placed) {
      fail_code = 0x80154004;
      fail_message = "That bid can't be placed: the auction has ended or the price has changed.";
      return true;  // answered (failed)
    }
    REXLOG_INFO("Turn 10 stand-in: {} of {} CR on auction {}", bought ? "buyout" : "bid", amount, id);
    Xtsw r;
    r.U32(refunded);  // amountRefunded
    body = r.out;
  } else if (method == "RetrieveCarForAuction") {
    // RESOLVE AUCTION, the car: to the winner, or back to the seller of an unsold or removed one (settled once)
    XtswReader in{params};
    const uint32_t id = uint32_t(in.Read(4));
    uint64_t me;
    {
      std::lock_guard<std::mutex> plock(g_player_lock);
      me = g_player.xuid;
    }
    AuctionRec a;
    bool ok = false;
    {
      std::lock_guard<std::mutex> lock(g_auctions_lock);
      LoadAuctions();
      CloseMyExpiredAuctions(me);
      for (AuctionRec& x : g_auctions) {
        if (x.id != id) continue;
        const bool mine = !x.their_id && x.seller == me;
        ok = (mine && x.state == 2) || (!mine && x.state == 1 && x.top_xuid == me) || (mine && x.state == 1);
        // the seller of a sold car asks too (the game resolves with this call first): answered with the car and
        // isOwner 0, not settled (its payment call settles it)
        if (ok) a = x;
        if (ok && !(mine && x.state == 1)) x.state = 3, SaveAuctions();
      }
    }
    const AuctionCar c = ok ? ReadAuctionCar(ReadAll(AuctionsDir() / (std::to_string(id) + ".create"))) : AuctionCar{};
    if (!c.ok) {
      fail_code = 0x80154005;
      fail_message = "That car isn't yours to collect.";
      return true;  // answered (failed)
    }
    Xtsw r;
    r.out += c.car, r.out += c.history;
    r.U8(a.state == 1 && !a.their_id ? 0 : 1);  // isOwner: the car becomes theirs (not for a sold car's seller)
    r.Bytes(c.parts), r.Bytes(c.trunk), r.Bytes(c.tuning), r.Bytes(c.livery);
    r.out += std::string(16, '\0');  // liveryGuid
    r.U32(c.unencrypted);
    body = r.out;
    REXLOG_INFO("Turn 10 stand-in: auction {}'s car collected ({})", id, a.their_id ? "won" : "back to me");
  } else if (method == "RetrievePaymentForAuctionSold" || method == "RetrievePaymentsForAuctionLost") {
    // RESOLVE AUCTION, the credits: the seller's sale, or an outbid bidder's bid back (settled once)
    XtswReader in{params};
    const uint32_t id = uint32_t(in.Read(4));
    uint64_t me;
    {
      std::lock_guard<std::mutex> plock(g_player_lock);
      me = g_player.xuid;
    }
    uint32_t amount = 0;
    bool settled = false;  // lost, and my bid already came back through RECEIVE CREDITS when I was outbid
    {
      std::lock_guard<std::mutex> lock(g_auctions_lock);
      LoadAuctions();
      CloseMyExpiredAuctions(me);
      for (AuctionRec& x : g_auctions) {
        if (x.id != id || x.state == 0 || x.state == 3) continue;
        const bool mine = !x.their_id && x.seller == me;
        if (mine && x.state == 1) {
          amount = x.top;
        } else if (!mine && x.top_xuid != me) {
          const uint32_t bid = MyBidOn(x.id);
          if (bid && NoteRefund(x.id, bid)) amount = bid;  // paid here, once (never again as a refund)
          else settled = bid != 0;
        }
        if (amount || settled) x.state = 3, SaveAuctions();
        break;
      }
    }
    if (settled) {  // nothing more to pay: the game's RESOLVE just clears it
      REXLOG_INFO("Turn 10 stand-in: auction {}: my bid was already given back", id);
      Xtsw r;
      r.U32(0);
      body = r.out;
      return true;
    }
    if (!amount) {
      fail_code = 0x80154006;
      fail_message = "There are no credits to collect for that auction.";
      return true;  // answered (failed)
    }
    REXLOG_INFO("Turn 10 stand-in: auction {}: {} CR collected", id, amount);
    Xtsw r;
    r.U32(amount);  // bidAmount
    body = r.out;
  } else if (method == "Cancel" && service.rfind("Forza.WebServices.Auction", 0) == 0) {
    // REMOVE AUCTION: mine, with no bids: it ends unsold (RESOLVE then gives the car back)
    XtswReader in{params};
    const uint32_t id = uint32_t(in.Read(4));
    uint64_t me;
    {
      std::lock_guard<std::mutex> plock(g_player_lock);
      me = g_player.xuid;
    }
    bool ok = false;
    {
      std::lock_guard<std::mutex> lock(g_auctions_lock);
      LoadAuctions();
      for (AuctionRec& x : g_auctions)
        if (x.id == id && !x.their_id && x.seller == me && x.state == 0 && x.bids == 0)
          x.state = 2, x.closing = int64_t(std::time(nullptr)), ok = true, SaveAuctions();
    }
    if (!ok) {
      fail_code = 0x80154007;
      fail_message = "That auction can't be removed: it has bids or has ended.";
      return true;  // answered (failed)
    }
    REXLOG_INFO("Turn 10 stand-in: my auction {} removed", id);
  } else if (method == "Restart" && service.rfind("Forza.WebServices.Auction", 0) == 0) {
    // RESTART AUCTION: mine, ended unsold: the same car again with new prices and length
    XtswReader in{params};
    const uint32_t id = uint32_t(in.Read(4));
    const uint32_t open = uint32_t(in.Read(4)), buyout = uint32_t(in.Read(4)), fee = uint32_t(in.Read(4));
    const uint64_t duration_ms = in.Read(8);
    uint64_t me;
    {
      std::lock_guard<std::mutex> plock(g_player_lock);
      me = g_player.xuid;
    }
    uint32_t fresh = 0;
    if (in.ok && duration_ms) {
      std::lock_guard<std::mutex> lock(g_auctions_lock);
      LoadAuctions();
      CloseMyExpiredAuctions(me);
      AuctionRec* old_one = nullptr;
      for (AuctionRec& x : g_auctions)
        if (x.id == id && !x.their_id && x.seller == me && x.state == 2) old_one = &x;
      if (old_one) {
        AuctionRec a = *old_one;
        old_one->state = 3;
        a.id = 1;
        for (const AuctionRec& o : g_auctions) a.id = std::max(a.id, o.id + 1);
        a.open = open, a.buyout = buyout, a.fee = fee, a.top = 0, a.top_xuid = 0, a.top_name.clear(), a.bids = 0;
        a.state = 0, a.created = int64_t(std::time(nullptr));
        a.closing = a.created + int64_t(std::min<uint64_t>(duration_ms, 7ull * 86400000) / 1000);
        std::error_code ec;
        std::filesystem::copy_file(AuctionsDir() / (std::to_string(id) + ".create"),
                                   AuctionsDir() / (std::to_string(a.id) + ".create"),
                                   std::filesystem::copy_options::overwrite_existing, ec);
        if (!ec) {
          g_auctions.push_back(a);
          fresh = a.id;
        } else {
          old_one->state = 2;
        }
        SaveAuctions();
      }
    }
    if (!fresh) {
      fail_code = 0x80154008;
      fail_message = "That auction can't be restarted.";
      return true;  // answered (failed)
    }
    REXLOG_INFO("Turn 10 stand-in: my auction {} restarted as {} ({} CR)", id, fresh, open);
    Xtsw r;
    r.U32(fresh);  // auctionIdNew
    body = r.out;
  } else if (method == "GetMyBids") {
    // AUCTION HOUSE > MY BIDS: the auctions I have bid on (newest first)
    XtswReader in{params};
    in.Read(8), in.Read(8);  // contentFlag
    in.Read(1);              // unicornsOnly
    const uint32_t max_ids = uint32_t(in.Read(4)), max_results = uint32_t(in.Read(4));
    std::vector<AuctionRec> mine;
    {
      std::lock_guard<std::mutex> lock(g_auctions_lock);  // mybids.txt is written under it
      std::set<uint32_t> bid_on;
      std::ifstream bids(AuctionsDir() / "mybids.txt");
      uint32_t bid_id, amount;
      long long when;
      while (bids >> bid_id >> amount >> when) bid_on.insert(bid_id);
      LoadAuctions();
      for (auto it = g_auctions.rbegin(); it != g_auctions.rend(); ++it)
        if (bid_on.count(it->id) && it->state != 3) mine.push_back(*it);
    }
    Xtsw r;
    const size_t ids = std::min<size_t>(mine.size(), max_ids ? max_ids : mine.size());
    r.U32(uint32_t(ids));
    for (size_t i = 0; i < ids; ++i) r.U32(mine[i].id);
    r.U32(uint32_t(mine.size()));
    const size_t full = std::min<size_t>(mine.size(), max_results ? max_results : mine.size());
    r.U32(uint32_t(full));
    for (size_t i = 0; i < full; ++i) AuctionExtended(r, mine[i]);
    body = r.out;
  } else if (method == "GetGlobalConfig") {
    g_auction_interest = int64_t(std::time(nullptr));  // the public auctions, from the board
    // AUCTION HOUSE settings: listing fees per duration, the search filters' steps, refresh rate, now
    Xtsw r;
    r.U32(3);
    for (const uint32_t hours : {24u, 48u, 72u}) r.U32(hours), r.U32(hours * 50);  // feeData: hours, credits
    r.U32(5);
    for (const uint32_t price : {10000u, 50000u, 100000u, 500000u, 1000000u}) r.U32(price);
    r.U32(5);
    for (const uint16_t year : {1960, 1970, 1980, 1990, 2000}) r.U16(year);
    r.U32(5);
    for (const uint16_t power : {200, 300, 400, 500, 600}) r.U16(power);
    r.U16(60);   // refreshParams.auctionsRefreshSeconds
    r.U32(24);   // defaultTime (hours)
    TimeNow(r);  // serverCurrentTime
    body = r.out;
  } else {
    return false;
  }
  return true;
}

}  // namespace fm4_static_recomp::online::turn10

namespace fm4_static_recomp::online {
using namespace turn10;

// A ghost from another game (a friend's, or a stranger's from the public board) is checked whole before the
// game's own reader sees it: the 16-byte header (w0 frames, w1 section 2 bytes, w2/w3 section 1 deflated/inflated
// sizes) must add up to the file, section 1 must inflate (raw deflate) to exactly w3, and section 2 must be blocks
// of {deflated size, inflated size, raw deflate} that each inflate exactly and end with the file. Decoding happens
// here in host code into buffers of the stated sizes (stb's decoder stops at the buffer), so a malformed ghost is
// refused instead of reaching the title's decompressor.
// my open auctions for the public board: one line each ("id open buyout closing model class year pi_bits
// unicorn textures"), and an auction's create / textures by id.
std::string Turn10MyAuctionIndex() {
  uint64_t me;
  {
    std::lock_guard<std::mutex> plock(g_player_lock);
    me = g_player.xuid;
  }
  std::lock_guard<std::mutex> lock(g_auctions_lock);
  LoadAuctions();
  CloseMyExpiredAuctions(me);
  std::string out;
  const int64_t now = int64_t(std::time(nullptr));
  // open ones, and those ended in the last 7 days with their result (state top winner: winner as the board knows them)
  for (const AuctionRec& a : g_auctions)
    if (a.seller == me && !a.their_id && (a.state == 0 || now - a.closing < 7 * 86400))
      out += fmt::format("{} {} {} {} {} {} {} {} {} {} {} {} {:x}\n", a.id, a.open, a.buyout, a.closing, a.model,
                         a.car_class, a.year, a.pi_bits, a.unicorn, a.textures, a.state == 3 ? (a.bids ? 1 : 2) : a.state,
                         a.top, a.top_xuid);
  return out;
}

std::string Turn10AuctionCreate(uint32_t id) {
  std::lock_guard<std::mutex> lock(g_auctions_lock);
  return ReadAll(AuctionsDir() / (std::to_string(id) + ".create"));
}

std::string Turn10AuctionTextures(uint32_t textures) {
  std::lock_guard<std::mutex> lock(g_files_lock);
  return ReadAll(g_files_dir / "textures" / (std::to_string(textures) + ".bin"));
}

// A seller's public auctions arrived (their index): the ones not held yet are asked for (their ids); the ones held
// that are no longer listed (sold, ended, cancelled) close here.
std::vector<uint32_t> Turn10PublicAuctions(uint64_t seller, const std::string& index) {
  struct Listed {
    uint32_t state = 0, top = 0;
    uint64_t winner = 0;
  };
  std::map<uint32_t, Listed> listed;
  std::istringstream in(index);
  for (std::string line; std::getline(in, line);) {
    unsigned id = 0, open = 0, buyout = 0, model = 0, cls = 0, year = 0, pi = 0, unicorn = 0, tex = 0, state = 0, top = 0;
    long long closing = 0;
    unsigned long long winner = 0;
    const int n = std::sscanf(line.c_str(), "%u %u %u %lld %u %u %u %u %u %u %u %u %llx", &id, &open, &buyout, &closing,
                              &model, &cls, &year, &pi, &unicorn, &tex, &state, &top, &winner);
    if (n >= 10 && id) listed[id] = {n == 13 ? state : 0, n == 13 ? top : 0, n == 13 ? winner : 0};
  }
  uint64_t me, my_board_id = g_my_friend_id.load();
  std::string my_name;
  {
    std::lock_guard<std::mutex> plock(g_player_lock);
    me = g_player.xuid, my_name = g_player.gamertag;
  }
  std::vector<uint32_t> want;
  std::lock_guard<std::mutex> lock(g_auctions_lock);
  LoadAuctions();
  bool changed = false;
  for (AuctionRec& a : g_auctions) {
    if (a.seller != seller || !a.their_id || a.state == 3) continue;
    const auto it = listed.find(a.their_id);
    if (it == listed.end()) {  // gone from the index: ended (removed) once its time is up, nothing to settle but a lost
      // bid. Before then it may only be missing from one read (a chunk that didn't come back): wait.
      if (a.state == 0 && a.closing < int64_t(std::time(nullptr))) a.state = 2, changed = true;
      continue;
    }
    if (it->second.state == 0 || it->second.state == a.state) continue;
    // the seller's result: everyone follows it
    a.state = it->second.state, a.top = it->second.top;
    if (a.state == 1) {
      a.top_xuid = it->second.winner == my_board_id ? me : it->second.winner;
      if (a.top_xuid == me) a.top_name = my_name;
      a.bids = std::max<uint32_t>(a.bids, 1);
    }
    changed = true;
    if (a.state == 1 && a.top_xuid == me) {
      AuctionNotice(kNoticeAuctionWon, a);  // "Auction Won": RESOLVE AUCTION takes the car
    } else if (MyBidOn(a.id)) {
      RefundMyBid(a);  // lost: my bid back (once)
      a.state = 3;
    }
    REXLOG_INFO("Turn 10 stand-in: {}'s auction {} ended: {}", a.seller_name, a.id,
                a.state == 1 ? (a.top_xuid == me ? std::string("I won it") : fmt::format("sold for {} CR", a.top))
                             : std::string("no sale"));
  }
  for (const auto& [id, l] : listed)
    if (l.state == 0 && std::none_of(g_auctions.begin(), g_auctions.end(),
                                     [&](const AuctionRec& a) { return a.seller == seller && a.their_id == id; }))
      want.push_back(id);
  if (changed) SaveAuctions();
  return want;
}

// One of them: its index line, create and textures; checked whole (the create reads exactly, the thumbnail is a
// pair of byte fields within size) before it is kept under a local id.
bool Turn10PublicAuction(uint64_t seller, const std::string& raw_name, const std::string& line, const std::string& create,
                         const std::string& textures) {
  const std::string name = CleanName(raw_name);
  AuctionRec a;
  long long closing = 0;
  unsigned their = 0, open = 0, buyout = 0, model = 0, cls = 0, year = 0, pi = 0, unicorn = 0, tex = 0;
  if (std::sscanf(line.c_str(), "%u %u %u %lld %u %u %u %u %u %u", &their, &open, &buyout, &closing, &model, &cls,
                  &year, &pi, &unicorn, &tex) != 10)
    return false;
  const AuctionCar car = ReadAuctionCar(create);
  XtswReader t{textures};
  t.Bytes(), t.Bytes();
  const bool textures_ok = textures.empty() || (t.ok && t.pos == textures.size() && textures.size() <= 1024 * 1024);
  const int64_t now = int64_t(std::time(nullptr));
  if (!car.ok || !textures_ok || closing <= now || closing > now + 8 * 86400 || (buyout && buyout < open)) {
    REXLOG_WARN("Turn 10 stand-in: {}'s auction {} refused: not a well-formed auction", name, their);
    return false;
  }
  if (!IsFriendId(seller)) {  // public sellers: at most kMaxPublicAuctions open ones held (ended ones pruned first)
    std::lock_guard<std::mutex> lock(g_auctions_lock);
    LoadAuctions();
    const size_t before = g_auctions.size();
    std::error_code ec;
    g_auctions.erase(std::remove_if(g_auctions.begin(), g_auctions.end(),
                                    [&](const AuctionRec& x) {
                                      const bool old = x.their_id && x.state != 0 && x.closing < now - 7 * 86400 &&
                                                       !MyBidOn(x.id);
                                      if (old) std::filesystem::remove(AuctionsDir() / (std::to_string(x.id) + ".create"), ec);
                                      return old;
                                    }),
                     g_auctions.end());
    if (g_auctions.size() != before) SaveAuctions();
    const size_t open_public = size_t(std::count_if(g_auctions.begin(), g_auctions.end(), [](const AuctionRec& x) {
      return x.their_id && x.state == 0 && !IsFriendId(x.seller);
    }));
    if (open_public >= kMaxPublicAuctions) return false;
  }
  a.seller = seller, a.seller_name = name, a.their_id = their;
  a.open = open, a.buyout = buyout, a.closing = closing, a.created = now;
  a.model = model, a.car_class = cls, a.year = year, a.pi_bits = pi, a.unicorn = unicorn ? 1 : 0;
  if (!textures.empty()) {  // the textures under a local id (none yet: the listing shows no thumbnail until they come)
    std::lock_guard<std::mutex> lock(g_files_lock);
    std::error_code ec;
    std::filesystem::create_directories(g_files_dir / "textures", ec);
    a.textures = 100000;
    while (std::filesystem::exists(g_files_dir / "textures" / (std::to_string(a.textures) + ".bin"), ec)) ++a.textures;
    std::ofstream(g_files_dir / "textures" / (std::to_string(a.textures) + ".bin"), std::ios::binary)
        .write(textures.data(), std::streamsize(textures.size()));
  }
  std::lock_guard<std::mutex> lock(g_auctions_lock);
  LoadAuctions();
  a.id = 100000;
  for (const AuctionRec& o : g_auctions) a.id = std::max(a.id, o.id + 1);
  std::error_code ec;
  std::filesystem::create_directories(AuctionsDir(), ec);
  std::ofstream(AuctionsDir() / (std::to_string(a.id) + ".create"), std::ios::binary)
      .write(create.data(), std::streamsize(create.size()));
  g_auctions.push_back(a);
  SaveAuctions();
  REXLOG_INFO("Turn 10 stand-in: {}'s auction kept (car {}, {} CR, local {})", name, model, open, a.id);
  return true;
}

// A public auction's textures, fetched after it was kept (its thumbnail shows from the next refresh); false when it
// is gone or they are not well formed.
bool Turn10PublicAuctionTextures(uint64_t seller, uint32_t their_id, const std::string& textures) {
  XtswReader t{textures};
  t.Bytes(), t.Bytes();
  if (!t.ok || t.pos != textures.size() || textures.size() > 1024 * 1024) return false;
  uint32_t tex = 100000;
  {
    std::lock_guard<std::mutex> lock(g_files_lock);
    std::error_code ec;
    std::filesystem::create_directories(g_files_dir / "textures", ec);
    while (std::filesystem::exists(g_files_dir / "textures" / (std::to_string(tex) + ".bin"), ec)) ++tex;
    std::ofstream(g_files_dir / "textures" / (std::to_string(tex) + ".bin"), std::ios::binary)
        .write(textures.data(), std::streamsize(textures.size()));
  }
  std::lock_guard<std::mutex> lock(g_auctions_lock);
  LoadAuctions();
  for (AuctionRec& a : g_auctions)
    if (a.seller == seller && a.their_id == their_id && a.textures == 0) {
      a.textures = tex;
      SaveAuctions();
      return true;
    }
  return false;
}

// Public auctions kept without their thumbnail yet: (seller, their id) each.
std::vector<std::pair<uint64_t, uint32_t>> Turn10AuctionsWithoutTextures() {
  std::vector<std::pair<uint64_t, uint32_t>> out;
  std::lock_guard<std::mutex> lock(g_auctions_lock);
  LoadAuctions();
  for (const AuctionRec& a : g_auctions)
    if (a.their_id && a.textures == 0 && a.state == 0) out.emplace_back(a.seller, a.their_id);
  return out;
}

// my bids on public auctions, for the board: "seller_id their_id amount when" each (my latest per auction).
std::string Turn10MyPublicBids() {
  std::map<uint32_t, std::pair<uint32_t, long long>> latest;  // local id -> amount, when
  {
    std::lock_guard<std::mutex> lock(g_auctions_lock);  // mybids.txt is written under it
    std::ifstream bids(AuctionsDir() / "mybids.txt");
    uint32_t id, amount;
    long long when;
    while (bids >> id >> amount >> when) latest[id] = {amount, when};
  }
  std::lock_guard<std::mutex> lock(g_auctions_lock);
  LoadAuctions();
  std::string out;
  for (const AuctionRec& a : g_auctions)
    if (a.their_id && latest.count(a.id))
      out += fmt::format("{:x} {} {} {}\n", a.seller, a.their_id, latest[a.id].first, latest[a.id].second);
  return out;
}

// The auctions whose bids the board should read: my open auctions (seller id 0 = mine, by my own id) and the public
// ones I can see that are open or just closed. (seller id, their id or my id for mine).
std::vector<std::pair<uint64_t, uint32_t>> Turn10AuctionsToWatch() {
  uint64_t me;
  {
    std::lock_guard<std::mutex> plock(g_player_lock);
    me = g_player.xuid;
  }
  std::vector<std::pair<uint64_t, uint32_t>> out;
  std::lock_guard<std::mutex> lock(g_auctions_lock);
  LoadAuctions();
  const int64_t now = int64_t(std::time(nullptr));
  for (const AuctionRec& a : g_auctions)
    if (a.state == 0 && a.closing > now - 3600) out.emplace_back(a.their_id ? a.seller : 0, a.their_id ? a.their_id : a.id);
  (void)me;
  return out;
}

// The bids the board found for one auction (bidder id, name, amount, when). The top bid is the highest that is at
// least the opening price, at most the buyout and placed before the close (a buyout closes it at its time); every
// game works the same answer out of the same signed bids.
void Turn10AuctionBids(uint64_t seller, uint32_t id, const std::vector<std::tuple<uint64_t, std::string, uint32_t, int64_t>>& bids) {
  Player me;
  {
    std::lock_guard<std::mutex> plock(g_player_lock);
    me = g_player;
  }
  std::lock_guard<std::mutex> lock(g_auctions_lock);
  LoadAuctions();
  for (AuctionRec& a : g_auctions) {
    const bool match = seller == 0 ? (!a.their_id && a.id == id) : (a.seller == seller && a.their_id == id);
    if (!match) continue;
    if (a.state != 0) return;  // closed: its result is settled (a late or partial read must not change it)
    // in time order: each bid must beat the top so far by the step (as the game asked), a buyout ends it
    std::vector<std::tuple<uint64_t, std::string, uint32_t, int64_t>> sorted = bids;
    std::sort(sorted.begin(), sorted.end(), [](const auto& x, const auto& y) { return std::get<3>(x) < std::get<3>(y); });
    AuctionRec t = a;
    t.top = 0, t.top_xuid = 0, t.top_name.clear(), t.bids = 0;
    for (const auto& [bidder, name, amount, when] : sorted) {
      if (amount > kMaxBid || when > t.closing || amount < NextBid(t) || (t.buyout && amount > t.buyout)) continue;
      // bidder 0: me (the board knows me by my key, the game by my player id)
      t.top = amount, t.top_xuid = bidder ? bidder : me.xuid, t.top_name = bidder ? CleanName(name) : me.gamertag;
      ++t.bids;
      if (t.buyout && amount == t.buyout) {
        t.closing = when;
        break;
      }
    }
    // only ever upward: a read that misses an entry (the DHT can) must not lower the top bid or drop bids
    if (t.top > a.top || (t.top == a.top && t.bids > a.bids)) {
      const bool was_mine = a.top_xuid == me.xuid;
      a.top = t.top, a.top_xuid = t.top_xuid, a.top_name = t.top_name, a.bids = t.bids, a.closing = t.closing;
      SaveAuctions();
      if (was_mine && a.top_xuid != me.xuid) RefundMyBid(a);  // outbid: my bid back at once
      REXLOG_INFO("Turn 10 stand-in: auction {} top bid {} CR by {} ({} bid{})", a.id, a.top, a.top_name, a.bids,
                  a.bids == 1 ? "" : "s");
    }
    return;
  }
}

bool Turn10AuctionInterest() { return int64_t(std::time(nullptr)) - g_auction_interest.load() < 3600; }

}  // namespace fm4_static_recomp::online
