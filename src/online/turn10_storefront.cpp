// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.

// STOREFRONT: my files, friends' and public files, purchases and credits.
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
static void LoadFriendFiles();
static uint32_t PageOf(const StoreFile& f);
static void StorefrontFile(Xtsw& r, const StoreFile& f, const Player& owner, const std::filesystem::path& create_path, const std::filesystem::path& payload_path, const std::string& tag);
static bool FindFile(uint32_t id, AnyFile& out);
static std::string SearchKind(const std::string& method);

std::atomic<int64_t> g_store_interest{0};  // when STOREFRONT was last searched (the board reads public files then)
std::mutex g_files_lock;
std::vector<StoreFile> g_files;
std::vector<FriendFile> g_friend_files;
std::vector<Purchase> g_purchases;
bool g_files_loaded = false;
std::filesystem::path g_files_dir;  // set at the start

static void LoadFriendFiles() {  // under g_files_lock
  std::ifstream in(g_files_dir / "friends" / "files.txt");
  FriendFile f;
  while (in >> f.file.id >> f.their_id >> f.owner.xuid >> f.file.type >> f.file.kind >> f.file.price >> f.file.quantity >>
         f.file.layers >> f.file.payload >> f.file.when) {
    std::string rest;
    std::getline(in >> std::ws, rest);
    const size_t tab = rest.find('\t');  // owner name, tab, title
    f.owner.gamertag = rest.substr(0, tab);
    f.file.title = tab == std::string::npos ? std::string() : rest.substr(tab + 1);
    g_friend_files.push_back(f);
  }
}

void LoadFiles() {  // under g_files_lock
  if (g_files_loaded || g_files_dir.empty()) return;
  g_files_loaded = true;
  LoadFriendFiles();
  {
    std::ifstream bought(g_files_dir / "purchases.txt");
    Purchase p;
    long long when = 0;
    while (bought >> p.seller >> p.their_id >> p.price >> when) p.when = when, g_purchases.push_back(p);
  }
  std::ifstream in(g_files_dir / "files.txt");
  StoreFile f;
  while (in >> f.id >> f.type >> f.kind >> f.price >> f.quantity >> f.layers >> f.payload >> f.when) {
    std::getline(in >> std::ws, f.title);
    g_files.push_back(f);
  }
}

// MY STOREFRONT's tab (GetPageList / GetFileListForPage "page") for a file: 0 tuning setups, 1 designs, 2 vinyl
// groups (photos and replays are listed elsewhere).
static uint32_t PageOf(const StoreFile& f) { return f.kind == "Tuning" ? 0 : f.kind == "Livery" ? 1 : f.kind == "LayerGroup" ? 2 : 3; }

// Past a Create's kind-specific part: vinyl groups layerGroupDesc {NumLayers u16, ForStorefrontUse}; designs
// liveryDesc {MakeId, ModelId u16, TextureId u32, ForStorefrontUse}; tunings tuningDesc {Make, Model, Class,
// Environment, Track u16, ForStorefrontUse}; then payloadSize. False for a kind not known yet.
// model: the car a design or tuning is for (the file's Ordinal: 0 = "unknown content" on a friend's game).
bool SkipKindPart(XtswReader& in, const std::string& kind, uint32_t* model) {
  uint32_t car = 0;
  if (kind == "LayerGroup") in.Read(2), in.Read(1);
  else if (kind == "Livery") in.Read(2), car = uint32_t(in.Read(2)), in.Read(4), in.Read(1);
  else if (kind == "Tuning") in.Read(2), car = uint32_t(in.Read(2)), in.Read(2), in.Read(2), in.Read(2), in.Read(1);
  else return false;
  if (model) *model = car;
  in.Read(4);  // payloadSize
  return in.ok;
}

// A stored file as the game lists it (ForzaStorefrontFile): its header, owner and preview, read back from the
// Create it came with (vinyl groups: fileHeader, layerGroupDesc {NumLayers, ForStorefrontUse}, payloadSize,
// previewData).
static void StorefrontFile(Xtsw& r, const StoreFile& f, const Player& owner, const std::filesystem::path& create_path,
                    const std::filesystem::path& payload_path, const std::string& tag) {
  std::ifstream c(create_path, std::ios::binary);
  const std::string create((std::istreambuf_iterator<char>(c)), std::istreambuf_iterator<char>());
  XtswReader in{create};
  in.Bytes();
  const std::string description = in.Bytes();
  in.Read(4), in.Read(4), in.Read(4);
  const std::string submitted = in.Bytes();
  in.Read(4), in.Read(4), in.Read(4);
  const uint8_t k1 = uint8_t(in.Read(1)), k2 = uint8_t(in.Read(1));
  std::string preview;
  uint32_t model = 0;
  if (SkipKindPart(in, f.kind, &model)) preview = in.Bytes();
  std::error_code ec;
  const uint32_t size = uint32_t(std::filesystem::file_size(payload_path, ec));
  r.U32(f.id), r.U32(f.type);
  r.Bytes(f.title), r.Bytes(description);
  r.U32(f.price), r.U32(f.quantity), r.U32(0);  // Price, Quantity, DownloadCount
  r.U32(0);                                     // Rating
  Time(r, std::time_t(f.when));                 // SubmissionTime
  r.U8(k1), r.U8(k2);
  UserData(r, owner.xuid, owner.gamertag, tag);
  r.U32(ec ? 0 : size);  // PayloadSize
  r.Bytes(preview);      // PreviewPayload
  r.U16(uint16_t(model)), r.U8(0);  // Ordinal (the car), IsUnderReview
}

// A Storefront file from another game (a friend's, or a stranger's from the public board) is checked whole before it
// is kept: its Create (title, description, price, quantity, downloads, submission time, rating, type, payload, 2
// keyword bytes, the kind's part with its payloadSize, the preview) must read exactly to its end, be of the listed
// kind and price, with sane text and preview sizes, and its payloadSize must be the payload's size: what the game is
// later handed (StorefrontFile, DownloadContent) is then what it would have made itself.
bool StoreFileValid(const std::string& kind, uint32_t price, const std::string& create, const std::string& payload) {
  XtswReader in{create};
  const std::string title = in.Bytes(), description = in.Bytes();
  const uint32_t their_price = uint32_t(in.Read(4));
  in.Read(4), in.Read(4);  // Quantity, DownloadCount
  const std::string submitted = in.Bytes();
  in.Read(4), in.Read(4), in.Read(4);  // Rating, Type, Payload
  in.Read(1), in.Read(1);              // keywords
  uint32_t payload_size = 0;
  if (kind == "LayerGroup") in.Read(2), in.Read(1);
  else if (kind == "Livery") in.Read(2), in.Read(2), in.Read(4), in.Read(1);
  else if (kind == "Tuning") in.Read(2), in.Read(2), in.Read(2), in.Read(2), in.Read(2), in.Read(1);
  else return false;
  payload_size = uint32_t(in.Read(4));
  const std::string preview = in.Bytes();
  return in.ok && in.pos == create.size() && their_price == price && title.size() <= 256 &&
         description.size() <= 4096 && submitted.size() <= 64 && preview.size() <= 512 * 1024 &&
         payload_size == payload.size();
}

std::filesystem::path FriendFilePath(const FriendFile& f, const char* ext) {
  return g_files_dir / "friends" / fmt::format("{:016x}-{}{}", f.owner.xuid, f.their_id, ext);
}

// Credits for RECEIVE CREDITS (the STOREFRONT's own way to pay the player): a sale, or a bid given back.
void AddWaitingCredits(uint32_t amount) {
  std::lock_guard<std::mutex> lock(g_files_lock);
  if (g_files_dir.empty() || !amount) return;
  uint32_t credit = 0;
  std::ifstream(g_files_dir / "credit.txt") >> credit;
  std::error_code ec;
  std::filesystem::create_directories(g_files_dir, ec);
  std::ofstream(g_files_dir / "credit.txt") << SaturatedCredits(credit, amount);
}

static bool FindFile(uint32_t id, AnyFile& out) {  // under g_files_lock
  for (const StoreFile& f : g_files)
    if (f.id == id) {
      std::lock_guard<std::mutex> lock(g_player_lock);
      out = {&f, g_player, g_files_dir / (std::to_string(id) + ".create"), g_files_dir / (std::to_string(id) + ".payload"),
             MyTag()};
      return true;
    }
  for (const FriendFile& f : g_friend_files)
    if (f.file.id == id) {
      out = {&f.file, f.owner, FriendFilePath(f, ".create"), FriendFilePath(f, ".payload"), {}};
      return true;
    }
  return false;
}

// The Storefront kind a Search*Files method is about.
static std::string SearchKind(const std::string& method) {
  if (method == "SearchLayergroupFiles") return "LayerGroup";
  if (method == "SearchLiveryFiles") return "Livery";
  if (method == "SearchTuningFiles") return "Tuning";
  if (method == "SearchPhotoFiles") return "Photo";
  if (method == "SearchReplayFiles") return "Replay";
  return {};
}

// a friend's list or file arrived. A list keeps each new file's entry until its data comes; returns what to
// ask for next ("file:<id>" each).
std::map<uint64_t, std::vector<FriendFile>> g_friend_lists;  // under g_files_lock: their latest list

bool HandleStorefront(const Call& call, Answer& answer) {
  const std::string& method = call.method;
  const std::string& service = call.service;
  const std::string& params = call.params;
  std::string& body = answer.body;
  uint32_t& fail_code = answer.fail_code;
  std::string& fail_message = answer.fail_message;
  (void)service, (void)params, (void)body, (void)fail_code, (void)fail_message;
  if (method == "DownloadContent") {
    // a Storefront file's data by its id (mine, or a friend's: a design's preview is drawn from it), in parts of
    // the size asked; anything else (no DLC string table) is one empty, last buffer
    XtswReader in{params};
    const uint32_t id = uint32_t(in.Read(4)), offset = uint32_t(in.Read(4)), want = uint32_t(in.Read(4));
    std::string data;
    {
      std::lock_guard<std::mutex> lock(g_files_lock);
      LoadFiles();
      AnyFile a;
      if (FindFile(id, a)) data = ReadAll(a.payload);
    }
    const size_t from = std::min<size_t>(offset, data.size());
    const size_t count = std::min<size_t>(data.size() - from, want ? want : data.size());
    Xtsw r;
    r.U8(from + count >= data.size());                // isLastBuffer
    r.Bytes(data.substr(from, count));                // downloadData
    r.U32(uint32_t(data.size()));                     // totalSize
    body = r.out;
  } else if (method == "GetFeaturedFiles" || method == "GetMostDownloadedFiles" || method == "GetTopRatedFiles") {
    // STOREFRONT lists: none yet (shares friends' files)
    Xtsw r;
    r.EmptyArray();
    body = r.out;
  } else if (service.rfind("Forza.WebServices.Storefront", 0) == 0 && method == "Create") {
    // a file put in MY STOREFRONT: its header kept (the game sends the file's data next)
    XtswReader in{params};
    StoreFile f;
    const std::string svc = service.substr(0, service.find(','));
    f.kind = svc.substr(std::string("Forza.WebServices.Storefront").size());
    f.title = in.Bytes();
    in.Bytes();  // Description (kept in the .create file)
    f.price = uint32_t(in.Read(4)), f.quantity = uint32_t(in.Read(4));
    in.Read(4);  // DownloadCount
    in.Bytes();  // SubmissionTime
    in.Read(4);  // Rating
    f.type = uint32_t(in.Read(4)), f.payload = uint32_t(in.Read(4));
    in.Read(1), in.Read(1);  // keywords
    if (f.kind == "LayerGroup") f.layers = uint32_t(in.Read(2));
    f.when = int64_t(std::time(nullptr));
    for (char& c : f.title)
      if (c == '\n' || c == '\r') c = ' ';
    {
      std::lock_guard<std::mutex> lock(g_files_lock);
      LoadFiles();
      f.id = 1;
      for (const StoreFile& o : g_files) f.id = std::max(f.id, o.id + 1);
      g_files.push_back(f);
      std::error_code ec;
      std::filesystem::create_directories(g_files_dir, ec);
      std::ofstream(g_files_dir / "files.txt", std::ios::app)
          << f.id << ' ' << f.type << ' ' << f.kind << ' ' << f.price << ' ' << f.quantity << ' ' << f.layers << ' '
          << f.payload << ' ' << f.when << ' ' << f.title << '\n';
      std::ofstream(g_files_dir / (std::to_string(f.id) + ".create"), std::ios::binary)
          .write(params.data(), std::streamsize(params.size()));
    }
    REXLOG_INFO("Turn 10 stand-in: my {} \"{}\" kept as file {} ({} bytes of data to come)", f.kind, f.title, f.id,
                f.payload);
    Xtsw r;
    r.U32(f.id);  // contentFileId
    body = r.out;
  } else if (method == "UploadContent") {
    // a stored file's data, in parts: contentId, payloadOffset, totalSize, data
    XtswReader in{params};
    const uint32_t id = uint32_t(in.Read(4)), offset = uint32_t(in.Read(4)), total = uint32_t(in.Read(4));
    const std::string data = in.Bytes();
    bool known = false;
    {
      std::lock_guard<std::mutex> lock(g_files_lock);
      LoadFiles();
      for (StoreFile& f : g_files) known = known || f.id == id;
      if (known && in.ok && offset <= total && data.size() <= total - offset && total <= 8u << 20) {
        const std::filesystem::path path = g_files_dir / (std::to_string(id) + ".payload");
        std::fstream out(path, std::ios::binary | std::ios::in | std::ios::out);
        if (!out) out.open(path, std::ios::binary | std::ios::out);
        out.seekp(offset);
        out.write(data.data(), std::streamsize(data.size()));
      }
    }
    if (offset + data.size() >= total)
      REXLOG_INFO("Turn 10 stand-in: file {} data kept ({} bytes)", id, total);
    Xtsw r;
    r.U32(offset + uint32_t(data.size()));  // payloadUploadedSize
    body = r.out;
  } else if (method == "GetPageList") {
    // MY STOREFRONT: its pages (= its tabs), 12 slots each, used by my files
    XtswReader in{params};
    const uint64_t owner = in.Read(8);
    uint64_t me;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      me = g_player.xuid;
    }
    std::map<uint32_t, uint32_t> used;
    {
      std::lock_guard<std::mutex> lock(g_files_lock);
      LoadFiles();
      if (owner == me || owner == 0)
        for (const StoreFile& f : g_files) ++used[PageOf(f)];
      for (const FriendFile& f : g_friend_files)
        if (f.owner.xuid == owner) ++used[PageOf(f.file)];
    }
    Xtsw r;
    r.U32(3);
    for (uint32_t page = 0; page < 3; ++page) r.U32(page), r.U32(12), r.U32(used[page]);  // Page, Total, Used
    body = r.out;
  } else if (method == "GetFileListForPage") {
    // MY STOREFRONT page (= tab): my files on it
    XtswReader in{params};
    const uint64_t owner = in.Read(8);
    const uint32_t start = uint32_t(in.Read(4)), max = uint32_t(in.Read(4)), page = uint32_t(in.Read(4));
    Player me;
    {
      std::lock_guard<std::mutex> lock(g_player_lock);
      me = g_player;
    }
    Xtsw r;
    {
      std::lock_guard<std::mutex> lock(g_files_lock);
      LoadFiles();
      std::vector<AnyFile> mine;  // the owner's files on this tab (mine or a friend's)
      for (const StoreFile& f : g_files) {
        AnyFile a;
        if (PageOf(f) == page && (owner == me.xuid || owner == 0) && FindFile(f.id, a)) mine.push_back(a);
      }
      for (const FriendFile& f : g_friend_files) {
        AnyFile a;
        if (PageOf(f.file) == page && f.owner.xuid == owner && FindFile(f.file.id, a)) mine.push_back(a);
      }
      const size_t from = std::min<size_t>(start, mine.size());
      const size_t count = std::min<size_t>(mine.size() - from, max ? max : 12);
      r.U32(uint32_t(count));
      for (size_t i = 0; i < count; ++i) {
        const AnyFile& a = mine[from + i];
        StorefrontFile(r, *a.file, a.owner, a.create, a.payload, a.tag);
      }
      r.U32(uint32_t(mine.size()));  // totalFiles
    }
    body = r.out;
  } else if (method == "GetStorefrontFavorites") {
    // my favourite players (ADD AS FAVORITE): favorites.txt "id name" each
    XtswReader in{params};
    in.Read(8);  // storefrontXuid (mine: favourites are kept here only)
    const uint32_t max = uint32_t(in.Read(4));
    std::vector<std::pair<uint64_t, std::string>> favorites;
    {
      std::lock_guard<std::mutex> lock(g_files_lock);  // favorites.txt with the files
      std::ifstream f(g_files_dir.parent_path() / "favorites.txt");
      uint64_t id;
      std::string name;
      while (f >> std::hex >> id >> std::dec && std::getline(f >> std::ws, name)) favorites.emplace_back(id, name);
    }
    if (max && favorites.size() > max) favorites.resize(max);
    Xtsw r;
    r.U32(uint32_t(favorites.size()));
    for (const auto& [id, name] : favorites) UserData(r, id, name);
    body = r.out;
  } else if (method == "AddFavoriteUser" || method == "RemoveFavoriteUser") {
    // a player's player menu: ADD AS FAVORITE (and its undo)
    XtswReader in{params};
    const uint64_t who = in.Read(8);
    std::string name = Turn10PlayerName(who);
    if (name.empty()) name = "Player";
    std::vector<std::pair<uint64_t, std::string>> favorites;
    {
      std::lock_guard<std::mutex> lock(g_files_lock);  // read, change and write favorites.txt as one step
      {
        std::ifstream f(g_files_dir.parent_path() / "favorites.txt");
        uint64_t id;
        std::string n;
        while (f >> std::hex >> id >> std::dec && std::getline(f >> std::ws, n))
          if (id != who) favorites.emplace_back(id, n);
      }
      if (method == "AddFavoriteUser" && who && favorites.size() < 100) favorites.emplace_back(who, name);
      std::ofstream f(g_files_dir.parent_path() / "favorites.txt", std::ios::trunc);
      for (const auto& [id, n] : favorites) f << std::hex << id << std::dec << ' ' << n << '\n';
    }
    REXLOG_INFO("Turn 10 stand-in: {} {} my favourites ({})", name, method == "AddFavoriteUser" ? "added to" : "removed from",
                favorites.size());
  } else if (method == "GetStats") {
    Xtsw r;
    for (int i = 0; i < 14; ++i) r.U32(0);  // uploads, downloads and ranks per kind: none
    body = r.out;
  } else if (method == "GetTotalSales") {
    // my sales to friends so far (sales.txt: buyer time price)
    uint32_t count = 0, earnings = 0;
    {
      std::lock_guard<std::mutex> lock(g_files_lock);
      std::ifstream in(g_files_dir / "sales.txt");
      uint64_t buyer;
      long long when;
      uint32_t price;
      while (in >> buyer >> when >> price) ++count, earnings += price;
    }
    Xtsw r;
    r.U32(count), r.U32(earnings);
    body = r.out;
  } else if (method == "QueryOnlineCredit") {
    // RECEIVE CREDITS asks first how much is waiting (then RetrieveOnlineCredit takes it)
    uint32_t credit = 0;
    {
      std::lock_guard<std::mutex> lock(g_files_lock);
      std::ifstream(g_files_dir / "credit.txt") >> credit;
    }
    Xtsw r;
    r.U32(credit);
    body = r.out;
  } else if (method == "RetrieveOnlineCredit") {
    // RECEIVE CREDITS: what friends paid for my files since last time (credit.txt), then none
    uint32_t credit = 0;
    {
      std::lock_guard<std::mutex> lock(g_files_lock);
      std::ifstream(g_files_dir / "credit.txt") >> credit;
      std::ofstream(g_files_dir / "credit.txt") << 0;
    }
    if (credit) REXLOG_INFO("Turn 10 stand-in: {} CR from sales to friends received", credit);
    Xtsw r;
    r.U32(credit);
    body = r.out;
  } else if (method == "SetDefaultPage" || method == "IncrementViews") {
    // nothing to return
  } else if (service.rfind("Forza.WebServices.Storefront", 0) == 0 && method.rfind("Search", 0) == 0) {
    // STOREFRONT searches: my files and my friends' of that kind (by gamertag, under the price limit)
    XtswReader in{params};
    const uint32_t price_max = uint32_t(in.Read(4));
    for (int i = 0; i < 5; ++i) in.Read(4);  // make, model, class, keywords
    in.Bytes();                               // ManualSearchKeywords
    in.Read(4), in.Read(4), in.Read(4);       // environment, track, layers
    const std::string gamertag = in.Bytes();
    const uint32_t max = uint32_t(in.Read(4));
    const std::string kind = SearchKind(method);
    g_store_interest = int64_t(std::time(nullptr));  // the public files, from the board
    std::vector<StoreFile> found;  // copies: the lists can grow (and move) once the lock is let go
    {
      std::lock_guard<std::mutex> lock(g_files_lock);
      LoadFiles();
      std::string me;
      {
        std::lock_guard<std::mutex> plock(g_player_lock);
        me = g_player.gamertag;
      }
      auto fits = [&](const StoreFile& f, const std::string& owner) {
        return f.kind == kind && (!price_max || price_max == 0xFFFFFFFF || f.price <= price_max) &&
               (gamertag.empty() || gamertag == owner);
      };
      for (const FriendFile& f : g_friend_files)
        if (fits(f.file, f.owner.gamertag)) found.push_back(f.file);
      for (const StoreFile& f : g_files)
        if (fits(f, me)) found.push_back(f);
    }
    if (max && found.size() > max) found.resize(max);
    Xtsw r;
    r.U32(uint32_t(found.size()));
    for (const StoreFile& f : found) {
      uint32_t model = 0;
      {
        std::lock_guard<std::mutex> lock(g_files_lock);
        AnyFile a;
        if (FindFile(f.id, a)) {
          const std::string create = ReadAll(a.create);
          XtswReader c{create};
          c.Bytes(), c.Bytes(), c.Read(4), c.Read(4), c.Read(4), c.Bytes(), c.Read(4), c.Read(4), c.Read(4);
          c.Read(1), c.Read(1);
          SkipKindPart(c, f.kind, &model);
        }
      }
      r.U32(f.id), r.U32(0), r.U32(f.price), r.U32(0), r.U16(uint16_t(model));  // Ordinal: the car
    }
    body = r.out;
  } else if (method == "GetFileHeavyWeightData") {
    // the full entries for a search's files
    XtswReader in{params};
    in.Read(4);  // fileCount
    const uint32_t n = std::min<uint32_t>(uint32_t(in.Read(4)), 100);
    std::vector<uint32_t> ids;
    for (uint32_t i = 0; i < n && in.ok; ++i) ids.push_back(uint32_t(in.Read(4)));
    Xtsw r;
    std::lock_guard<std::mutex> lock(g_files_lock);
    LoadFiles();
    std::vector<AnyFile> files;
    for (const uint32_t id : ids) {
      AnyFile a;
      if (FindFile(id, a)) files.push_back(a);
    }
    r.U32(uint32_t(files.size()));
    for (const AnyFile& a : files) StorefrontFile(r, *a.file, a.owner, a.create, a.payload, a.tag);
    body = r.out;
  } else if (method == "Purchase") {
    // a friend's file (or mine) bought: its data and preview
    XtswReader in{params};
    const uint32_t id = uint32_t(in.Read(4));
    Xtsw r;
    std::lock_guard<std::mutex> lock(g_files_lock);
    LoadFiles();
    AnyFile a;
    if (FindFile(id, a)) {
      const std::string create = ReadAll(a.create);
      XtswReader c{create};  // the preview: as StorefrontFile reads it (vinyl groups)
      c.Bytes(), c.Bytes();
      c.Read(4), c.Read(4), c.Read(4);
      c.Bytes();
      c.Read(4), c.Read(4), c.Read(4), c.Read(1), c.Read(1);
      std::string preview;
      uint32_t model = 0;
      if (SkipKindPart(c, a.file->kind, &model)) preview = c.Bytes();
      r.U32(0);  // returnCredits
      r.Bytes(ReadAll(a.payload)), r.Bytes(preview);
      r.Bytes(a.file->title), r.U16(uint16_t(model)), r.U32(a.file->type);
      UserData(r, a.owner.xuid, a.owner.gamertag, a.tag);
      REXLOG_INFO("Turn 10 stand-in: file {} (\"{}\" by {}) bought", id, a.file->title, a.owner.gamertag);
      for (const FriendFile& f : g_friend_files)
        if (f.file.id == id) {  // a friend's: my note tells them (they get the credits)
          const Purchase bought{f.owner.xuid, f.their_id, f.file.price, int64_t(std::time(nullptr))};
          g_purchases.push_back(bought);
          std::ofstream(g_files_dir / "purchases.txt", std::ios::app)
              << bought.seller << ' ' << bought.their_id << ' ' << bought.price << ' ' << bought.when << '\n';
        }
    } else {
      r.U32(0), r.Bytes(""), r.Bytes(""), r.Bytes(""), r.U16(0), r.U32(0);
      UserData(r, 0, "");
    }
    body = r.out;
  } else if (method == "GetFriendsPopulatedStorefrontXUIDs") {
    // friends with files in their storefront
    Xtsw r;
    std::lock_guard<std::mutex> lock(g_files_lock);
    LoadFiles();
    std::vector<Player> owners;
    for (const FriendFile& f : g_friend_files)
      if (std::none_of(owners.begin(), owners.end(), [&](const Player& o) { return o.xuid == f.owner.xuid; }))
        owners.push_back(f.owner);
    r.U32(uint32_t(owners.size()));
    for (const Player& o : owners) UserData(r, o.xuid, o.gamertag);
    body = r.out;
  } else {
    return false;
  }
  return true;
}

}  // namespace fm4_static_recomp::online::turn10

namespace fm4_static_recomp::online {
using namespace turn10;

bool Turn10StoreFileLooksValid(const std::string& kind, uint32_t price, const std::string& create,
                               const std::string& payload) {
  return StoreFileValid(kind, price, create, payload);
}

// what my note says about my storefront (changes when a file is added): "<count>-<last id>", or empty.
std::string Turn10FilesVersion() {
  std::lock_guard<std::mutex> lock(g_files_lock);
  LoadFiles();
  if (g_files.empty()) return {};
  return fmt::format("{}-{}", g_files.size(), g_files.back().id);
}

// STOREFRONT searched lately: the board reads the public files then.
bool Turn10StoreInterest() { return int64_t(std::time(nullptr)) - g_store_interest.load() < 3600; }

// my latest purchases from friends, for my note ("<seller id hex>:<their file id>:<price>:<time>;...", 8 at most).
std::string Turn10MyPurchases() {
  std::lock_guard<std::mutex> lock(g_files_lock);
  LoadFiles();
  std::string out;
  const size_t from = g_purchases.size() > 8 ? g_purchases.size() - 8 : 0;
  for (size_t i = from; i < g_purchases.size(); ++i) {
    const Purchase& b = g_purchases[i];
    if (!out.empty()) out += ';';
    out += fmt::format("{:x}:{}:{}:{}", b.seller, b.their_id, b.price, b.when);
  }
  return out;
}

// a friend's note says they bought files: the ones that are mine (my_id: the id friends know me by) and new
// add their price to my credits waiting (each purchase counted once: sales.txt).
void Turn10FriendPurchases(uint64_t buyer, const std::string& raw_name, const std::string& text, uint64_t my_id) {
  const std::string name = CleanName(raw_name);
  std::vector<std::string> pending_notices;  // delivered after the files lock (the inbox has its own)
  {
  std::lock_guard<std::mutex> lock(g_files_lock);
  LoadFiles();
  if (g_files_dir.empty()) return;
  // sales.txt: "buyer when price file" (older lines have no file). One sale per buyer and file is credited: a
  // friend's game could otherwise make up purchases to hand me credits.
  std::set<std::pair<uint64_t, uint32_t>> sold;  // (buyer, my file id)
  std::set<std::pair<uint64_t, long long>> old_sales;  // (buyer, when) of lines without a file id
  {
    std::ifstream in(g_files_dir / "sales.txt");
    for (std::string line; std::getline(in, line);) {
      std::istringstream cols(line);
      uint64_t b = 0;
      long long when = 0;
      uint32_t price = 0, file = 0;
      if (!(cols >> b >> when >> price)) continue;
      if (cols >> file) sold.insert({b, file});
      else old_sales.insert({b, when});
    }
  }
  const long long now = (long long)std::time(nullptr);
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find(';', start);
    if (end == std::string::npos) end = text.size();
    unsigned long long seller = 0;
    unsigned their_id = 0, price = 0;
    long long when = 0;
    if (std::sscanf(text.substr(start, end - start).c_str(), "%llx:%u:%u:%lld", &seller, &their_id, &price, &when) == 4 &&
        seller == my_id && !sold.count({buyer, their_id}) && !old_sales.count({buyer, when}) && when <= now + 300 &&
        when > now - 30ll * 86400) {
      const StoreFile* mine = nullptr;
      for (const StoreFile& f : g_files)
        if (f.id == their_id) mine = &f;
      if (mine && price == mine->price) {  // only my files, at my price
        sold.insert({buyer, their_id});
        std::error_code ec;
        std::filesystem::create_directories(g_files_dir, ec);
        std::ofstream(g_files_dir / "sales.txt", std::ios::app) << buyer << ' ' << when << ' ' << price << ' ' << their_id
                                                                 << '\n';
        uint32_t credit = 0;
        std::ifstream(g_files_dir / "credit.txt") >> credit;
        std::ofstream(g_files_dir / "credit.txt") << SaturatedCredits(credit, price);
        REXLOG_INFO("Turn 10 stand-in: {} bought my \"{}\" ({} CR waiting in RECEIVE CREDITS)", name, mine->title,
                    SaturatedCredits(credit, price));
        // the game's own STOREFRONT MESSAGE ("MONEY RECEIVED: You have N CR available"): type 0x8308, the amount first
        Xtsw notice;
        notice.U32(SaturatedCredits(credit, price)), notice.U32(0), notice.U32(0), notice.U64(buyer), notice.Bytes(name.substr(0, 15)),
            notice.U32(0);
        pending_notices.push_back(notice.out);
      }
    }
    start = end + 1;
  }
  }
  for (const std::string& notice : pending_notices) Turn10Deliver(buyer, name, 0x8308, notice);
}

}  // namespace fm4_static_recomp::online
