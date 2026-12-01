// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.

#include "online/board.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <map>
#include <optional>
#include <sstream>
#include <memory>
#include <mutex>
#include <fstream>
#include <set>
#include <thread>
#include <tuple>

#include <fmt/format.h>
#include <rex/cvar.h>
#include <rex/logging.h>

#include "online/turn10_standin.h"

namespace fm4_static_recomp::online::board {
namespace {

constexpr const char* kSalt = "fm4-board";
constexpr size_t kLimit = 1000;
constexpr size_t kMaxGhost = 512 * 1024;  // a public ghost bigger than this is refused (a 3-minute lap is far less)
constexpr int kReaders = 4;               // DHT clients reading a category's slots at once
constexpr size_t kMaxFile = 1024 * 1024;  // a public Storefront file bigger than this is neither posted nor fetched

std::string SignedBytes(const Key32& author, const std::string& category, int64_t t, const std::string& data) {
  return BEncode(BValue::Dict({{"a", BValue::Str(std::string(author.begin(), author.end()))},
                               {"c", BValue::Str(category)},
                               {"d", BValue::Str(data)},
                               {"t", BValue::Int(t)}}));
}

std::vector<Entry> NewestPerAuthor(std::vector<Entry> entries) {
  std::map<Key32, Entry> best;
  for (auto& e : entries) {
    auto it = best.find(e.author);
    if (it == best.end() || e.time > it->second.time) best[e.author] = std::move(e);
  }
  std::vector<Entry> out;
  for (auto& [k, e] : best) out.push_back(std::move(e));
  std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.time > b.time; });
  return out;
}

BValue EntryValue(const Entry& e, const std::array<uint8_t, 64>& sig) {
  return BValue::Dict({{"a", BValue::Str(std::string(e.author.begin(), e.author.end()))},
                       {"c", BValue::Str(e.category)},
                       {"d", BValue::Str(e.data)},
                       {"s", BValue::Str(std::string(sig.begin(), sig.end()))},
                       {"t", BValue::Int(e.time)}});
}

}  // namespace

int SlotsFor(const std::string& category) {
  if (category == "files" || category == "auctions") return 64;
  if (category.rfind("lap/", 0) == 0) return 16;
  return 8;
}

Identity SlotIdentity(const std::string& category, int n) {
  const std::string seed = "fm4-board-v2|" + category + "|" + std::to_string(n);
  return MakeIdentity(Blake2b256(reinterpret_cast<const uint8_t*>(seed.data()), seed.size()));
}

BValue MakeEntry(const Identity& me, const std::string& category, int64_t time, const std::string& data) {
  const std::string part = SignedBytes(me.public_key, category, time, data);
  const auto sig = Sign(me, reinterpret_cast<const uint8_t*>(part.data()), part.size());
  return EntryValue(Entry{me.public_key, category, time, data}, sig);
}

std::vector<Entry> ValidEntries(const std::string& slot_value, const std::string& category, int64_t now) {
  std::vector<Entry> out;
  const auto list = BDecode(slot_value);
  if (!list || list->type != BValue::Type::kList) return out;
  for (const BValue& v : list->list) {
    if (v.type != BValue::Type::kDict) continue;
    const BValue *a = v.Get("a"), *c = v.Get("c"), *d = v.Get("d"), *s = v.Get("s"), *t = v.Get("t");
    if (!a || !c || !d || !s || !t || a->s.size() != 32 || s->s.size() != 64 || t->type != BValue::Type::kInt) continue;
    if (c->s != category || t->i > now + 300 || now - t->i > kMaxAge) continue;
    Entry e;
    std::copy(a->s.begin(), a->s.end(), e.author.begin());
    e.category = c->s, e.time = t->i, e.data = d->s;
    std::array<uint8_t, 64> sig{};
    std::copy(s->s.begin(), s->s.end(), sig.begin());
    const std::string part = SignedBytes(e.author, e.category, e.time, e.data);
    if (!Verify(e.author, sig, reinterpret_cast<const uint8_t*>(part.data()), part.size())) continue;
    out.push_back(std::move(e));
  }
  return out;
}

int Post(RecordStore& store, const Identity& me, const std::string& category, const std::string& data) {
  // my entries are signed with my friend key, and the nodes that store them see my address: with HIDE MY ADDRESS
  // on, nothing of mine goes on the board (reading it shows nobody who I am)
  if (rex::cvar::GetFlagByName("fm4_online_hide_address") == "true") {
    static std::atomic<bool> told{false};
    if (!told.exchange(true)) REXLOG_INFO("Board: HIDE MY ADDRESS is on: nothing of mine is posted (reading only)");
    return -1;
  }
  const int64_t now = int64_t(std::time(nullptr));
  const BValue mine = MakeEntry(me, category, now, data);
  const int slots = SlotsFor(category);
  const int start = me.public_key[0] % slots;
  int failed = 0;
  for (int i = 0; i < slots; ++i) {
    const int n = (start + i) % slots;
    const Identity slot = SlotIdentity(category, n);
    std::vector<Entry> others;
    if (const auto got = store.Get(slot.public_key, kSalt))
      for (auto& e : ValidEntries(got->value, category, now))
        if (e.author != me.public_key) others.push_back(std::move(e));
    others = NewestPerAuthor(std::move(others));
    // others' signed entries kept as they were (their signatures still hold): re-read them from the slot
    BValue list;
    list.type = BValue::Type::kList;
    list.list.push_back(mine);
    size_t kept = 0;
    if (const auto got = store.Get(slot.public_key, kSalt))
      if (const auto old = BDecode(got->value); old && old->type == BValue::Type::kList)
        for (const BValue& v : old->list) {
          const BValue* a = v.Get("a");
          if (!a || a->s == std::string(me.public_key.begin(), me.public_key.end())) continue;
          BValue one;
          one.type = BValue::Type::kList;
          one.list.push_back(v);
          if (ValidEntries(BEncode(one), category, now).empty()) continue;
          list.list.push_back(v);
          if (BEncode(list).size() > kLimit) {
            list.list.pop_back();
            break;
          }
          ++kept;
        }
    if (kept < others.size() && i < slots - 1) continue;  // full of others: the next slot before pushing anyone out
    if (BEncode(list).size() > kLimit) return -1;
    if (store.Put(slot, kSalt, BEncode(list)) > 0) return n;
    // not stored (no node took it, or the slot is pinned): two more slots at most
    if (++failed == 3) return -1;
  }
  return -1;
}

std::vector<Entry> Read(RecordStore& store, const std::string& category) {
  std::vector<RecordStore*> one{&store};
  return Read(one, category);
}

std::vector<Entry> Read(const std::vector<RecordStore*>& clients, const std::string& category) {
  // the slots split between the clients (each its own socket and node table), read at the same time
  const int64_t now = int64_t(std::time(nullptr));
  std::vector<std::vector<Entry>> found(clients.size());
  std::vector<std::thread> threads;
  for (size_t c = 0; c < clients.size(); ++c)
    threads.emplace_back([&, c] {
      for (int n = int(c); n < SlotsFor(category); n += int(clients.size()))
        if (const auto got = clients[c]->Get(SlotIdentity(category, n).public_key, kSalt, true))
          for (auto& e : ValidEntries(got->value, category, now)) found[c].push_back(std::move(e));
    });
  for (auto& t : threads) t.join();
  std::vector<Entry> all;
  for (auto& f : found)
    for (auto& e : f) all.push_back(std::move(e));
  return NewestPerAuthor(std::move(all));
}

namespace {
std::mutex g_hidden_lock;
std::filesystem::path g_hidden_file;
std::map<uint64_t, std::string> g_hidden;  // player id -> the name when hidden
std::atomic<bool> g_read_again{false};  // shown again: read every category at once (not in 5 minutes)

void SaveHidden() {  // under g_hidden_lock
  if (g_hidden_file.empty()) return;
  std::ofstream out(g_hidden_file, std::ios::trunc);
  for (const auto& [id, name] : g_hidden) out << std::hex << id << std::dec << ' ' << name << '\n';
}

}  // namespace

void Hide(uint64_t player_id, const std::string& name) {
  {
    std::lock_guard lock(g_hidden_lock);
    g_hidden[player_id] = name;
    SaveHidden();
  }
  Turn10ForgetPlayer(player_id);
  REXLOG_INFO("Board: {} hidden ({:016X})", name, player_id);
}

size_t HiddenCount() {
  std::lock_guard lock(g_hidden_lock);
  return g_hidden.size();
}

void ShowAllHidden() {
  std::lock_guard lock(g_hidden_lock);
  g_hidden.clear();
  SaveHidden();
  g_read_again = true;
  REXLOG_INFO("Board: hidden players shown again");
}

bool IsHidden(uint64_t player_id) {
  std::lock_guard lock(g_hidden_lock);
  return g_hidden.count(player_id) != 0;
}

std::string PutContent(RecordStore& store, const std::string& bytes) {
  std::vector<RecordStore*> one{&store};
  return PutContent(one, bytes);
}

std::string PutContent(const std::vector<RecordStore*>& clients, const std::string& bytes) {
  std::vector<std::string> level;  // this level's chunks
  for (size_t at = 0; at < bytes.size() || level.empty(); at += kChunk) level.push_back("D" + bytes.substr(at, kChunk));
  for (;;) {
    std::vector<std::array<uint8_t, 20>> targets(level.size());
    std::vector<int> stored(level.size(), 0);
    std::vector<std::thread> threads;
    for (size_t c = 0; c < clients.size(); ++c)
      threads.emplace_back([&, c] {
        for (size_t i = c; i < level.size(); i += clients.size()) targets[i] = clients[c]->PutChunk(level[i], &stored[i]);
      });
    for (auto& t : threads) t.join();
    // a chunk no node took: tried again on other clients (a cold client's first lookups often miss)
    for (int attempt = 1; attempt <= 3; ++attempt)
      for (size_t i = 0; i < level.size(); ++i)
        if (stored[i] == 0) targets[i] = clients[(i + size_t(attempt)) % clients.size()]->PutChunk(level[i], &stored[i]);
    std::string hashes;
    for (size_t i = 0; i < level.size(); ++i) {
      if (stored[i] == 0) return {};
      hashes.append(reinterpret_cast<const char*>(targets[i].data()), targets[i].size());
    }
    if (level.size() == 1) {
      static const char* kHex = "0123456789abcdef";
      std::string ref;
      for (unsigned char c : hashes) ref += kHex[c >> 4], ref += kHex[c & 15];
      return ref + ":" + std::to_string(bytes.size());
    }
    std::vector<std::string> up;
    const size_t per = (kChunk / 20) * 20;
    for (size_t at = 0; at < hashes.size(); at += per) up.push_back("I" + hashes.substr(at, per));
    level = std::move(up);
  }
}

std::optional<std::string> GetContent(RecordStore& store, const std::string& reference, size_t max_size) {
  std::vector<RecordStore*> one{&store};
  return GetContent(one, reference, max_size);
}

std::optional<std::string> GetContent(const std::vector<RecordStore*>& clients, const std::string& reference,
                                      size_t max_size) {
  if (reference.size() < 42 || reference[40] != ':') return std::nullopt;
  size_t size = 0;
  for (size_t i = 41; i < reference.size(); ++i) {
    if (reference[i] < '0' || reference[i] > '9' || size > max_size) return std::nullopt;
    size = size * 10 + size_t(reference[i] - '0');
  }
  if (size > max_size) return std::nullopt;
  std::array<uint8_t, 20> root{};
  const auto nib = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
  };
  for (size_t i = 0; i < 20; ++i) {
    const int hi = nib(reference[2 * i]), lo = nib(reference[2 * i + 1]);
    if (hi < 0 || lo < 0) return std::nullopt;
    root[i] = uint8_t(hi << 4 | lo);
  }
  // level by level: every chunk of a level fetched at once by all the clients; index chunks name the next level in order
  size_t budget = size / kChunk + size / (kChunk * 49) + 4;  // chunks there can be: a hostile index can't loop us
  std::vector<std::array<uint8_t, 20>> level{root};
  for (int depth = 0; depth < 6 && !level.empty(); ++depth) {
    if (level.size() > budget) return std::nullopt;
    budget -= level.size();
    std::vector<std::optional<std::string>> got(level.size());
    std::vector<std::thread> threads;
    for (size_t c = 0; c < clients.size(); ++c)
      threads.emplace_back([&, c] {
        for (size_t i = c; i < level.size(); i += clients.size()) got[i] = clients[c]->GetChunk(level[i]);
      });
    for (auto& t : threads) t.join();
    // a chunk not found: asked again through other clients (another node table, other nodes)
    for (int attempt = 1; attempt <= 3; ++attempt)
      for (size_t i = 0; i < level.size(); ++i)
        if (!got[i]) got[i] = clients[(i + size_t(attempt)) % clients.size()]->GetChunk(level[i]);
    std::string out;
    std::vector<std::array<uint8_t, 20>> below;
    bool data = false, index = false;
    for (const auto& chunk : got) {
      if (!chunk || chunk->empty()) return std::nullopt;
      if ((*chunk)[0] == 'D') {
        data = true;
        out += chunk->substr(1);
        if (out.size() > size) return std::nullopt;
      } else if ((*chunk)[0] == 'I' && (chunk->size() - 1) % 20 == 0) {
        index = true;
        for (size_t at = 1; at < chunk->size(); at += 20) {
          std::array<uint8_t, 20> h{};
          std::copy(chunk->begin() + long(at), chunk->begin() + long(at + 20), h.begin());
          below.push_back(h);
        }
      } else {
        return std::nullopt;
      }
    }
    if (data && index) return std::nullopt;  // a level is all data or all index (as PutContent makes it)
    if (data) return out.size() == size ? std::optional<std::string>(out) : std::nullopt;
    level = std::move(below);
  }
  return std::nullopt;
}

void Run(const std::filesystem::path& dir, const Identity& me) {
  const std::unique_ptr<RecordStore> owned = MakeRecordStore(dir / "dhtnodes-board.txt");
  RecordStore& store = *owned;
  // Slow network work runs on its own threads, each with its own DHT clients, so the board's loop (laps, bids, files)
  // never waits on it: the thumbnails of public auctions (~90 KB each), and posting my auctions (their content).
  struct Shared {
    std::mutex mutex;
    std::map<std::pair<uint64_t, uint32_t>, std::string> texture_refs;  // a public auction's thumbnail, by seller + id
  };
  static Shared shared;
  const auto make_clients = [&dir](const std::string& name, std::vector<std::unique_ptr<RecordStore>>& owned) {
    std::vector<RecordStore*> clients;
    for (int i = 0; i < kReaders; ++i) {
      owned.push_back(MakeRecordStore(dir / (name + "-" + std::to_string(i) + ".txt")));
      if (owned.back()->ok()) clients.push_back(owned.back().get());
    }
    return clients;
  };
  std::thread([make_clients] {
    std::vector<std::unique_ptr<RecordStore>> owned;
    const std::vector<RecordStore*> readers = make_clients("dhtnodes-thumbs", owned);
    // a thumbnail that doesn't come: tried again after 3 s, then twice as long each time (to 10 min), 8 times at most
    struct Tries {
      int count = 0;
      std::chrono::steady_clock::time_point next{};
    };
    std::map<std::pair<uint64_t, uint32_t>, Tries> tries;
    for (;;) {
      std::this_thread::sleep_for(std::chrono::seconds(3));
      if (readers.empty() || rex::cvar::GetFlagByName("fm4_online_public_board") == "false" ||
          rex::cvar::GetFlagByName("fm4_online_play") != "true")
        continue;
      const auto now = std::chrono::steady_clock::now();
      for (const auto& [seller_id, their] : Turn10AuctionsWithoutTextures()) {
        Tries& t = tries[{seller_id, their}];
        if (t.count >= 8 || now < t.next) continue;
        std::string ref;
        {
          std::lock_guard lock(shared.mutex);
          const auto it = shared.texture_refs.find({seller_id, their});
          if (it == shared.texture_refs.end()) continue;
          ref = it->second;
        }
        const auto start = std::chrono::steady_clock::now();
        const auto tex = GetContent(readers, ref, kMaxFile);
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        if (tex && Turn10PublicAuctionTextures(seller_id, their, *tex)) {
          REXLOG_INFO("Board: an auction thumbnail in ({:.1f} s, {} bytes)", took, tex->size());
          tries.erase({seller_id, their});
        } else {
          ++t.count;
          t.next = now + std::min<std::chrono::seconds>(std::chrono::seconds(3LL << t.count), std::chrono::minutes(10));
          REXLOG_INFO("Board: an auction thumbnail not fetched yet ({:.1f} s, try {} of 8)", took, t.count);
        }
      }
    }
  }).detach();
  std::thread([make_clients, me] {
    std::vector<std::unique_ptr<RecordStore>> owned;
    const std::vector<RecordStore*> readers = make_clients("dhtnodes-uploads", owned);
    if (readers.empty()) return;
    RecordStore& store = *readers[0];
    std::string last_auctions;
    std::map<uint32_t, std::string> auction_refs;  // each open auction's last stored content refs (create, textures)
    std::chrono::steady_clock::time_point auctions_posted{};
    for (;;) {
      std::this_thread::sleep_for(std::chrono::seconds(5));
      if (rex::cvar::GetFlagByName("fm4_online_public_board") == "false" ||
          rex::cvar::GetFlagByName("fm4_online_play") != "true" ||
          rex::cvar::GetFlagByName("fm4_online_hide_address") == "true")  // reading only (see Post)
        continue;
      const auto now = std::chrono::steady_clock::now();
      const std::string name = rex::cvar::GetFlagByName("user_name"), tag = rex::cvar::GetFlagByName("fm4_online_tag");
    // my open auctions (AUCTION HOUSE): each one's create and textures as content, my index as content, one signed
    // entry in "auctions" ("index\ttag\tname"); when they change, and every 30 min
    if (const std::string auctions = Turn10MyAuctionIndex();
        // a change posts at once; a failed post (content not stored) is tried again a minute later, not every loop
        (auctions != last_auctions && now - auctions_posted > std::chrono::minutes(1)) ||
        (!auctions.empty() && now - auctions_posted > std::chrono::minutes(30))) {
      auctions_posted = now;
      std::string index;
      bool all = true;
      std::istringstream lines(auctions);
      for (std::string line; std::getline(lines, line);) {
        // "id open buyout closing model class year pi unicorn textures [state top winner]": textures is the 10th
        std::istringstream cols(line);
        std::vector<std::string> col;
        for (std::string c; cols >> c;) col.push_back(c);
        if (col.size() < 10) continue;
        const uint32_t id = uint32_t(std::strtoul(col[0].c_str(), nullptr, 10));
        const uint32_t textures = uint32_t(std::strtoul(col[9].c_str(), nullptr, 10));
        if (col.size() >= 13 && col[10] != "0") {  // ended: only its result is read (nobody fetches its car)
          index += line + "\t-\t-\n";
          continue;
        }
        const std::string create = Turn10AuctionCreate(id), tex = Turn10AuctionTextures(textures);
        const std::string create_ref = create.empty() ? std::string() : PutContent(readers, create);
        const std::string tex_ref = tex.empty() || tex.size() > kMaxFile ? std::string() : PutContent(readers, tex);
        if (create_ref.empty() || tex_ref.empty()) {
          all = false;
          // the last refs that were stored keep it listed (dropped from the index, readers would think it ended)
          if (const auto old = auction_refs.find(id); old != auction_refs.end())
            index += line + "\t" + old->second + "\n";
          continue;
        }
        auction_refs[id] = create_ref + "\t" + tex_ref;
        index += line + "\t" + create_ref + "\t" + tex_ref + "\n";
      }
      // an empty index is posted too: it closes my auctions on everyone's game
      const std::string index_ref = PutContent(readers, index.empty() ? std::string("\n") : index);
      if (!index_ref.empty()) {
        const int slot = Post(store, me, "auctions", index_ref + "\t" + tag + "\t" + name);
        REXLOG_INFO("Board: my auctions posted ({} listed{}, slot {})", std::count(index.begin(), index.end(), '\n'),
                    all ? "" : ", some content not stored yet", slot);
        if (all) last_auctions = auctions;
      }
    }
    }
  }).detach();
  // readers: this one and three more (each its own socket and warm node table), so a category's 8 slots are looked
  // up four at a time
  std::vector<std::unique_ptr<RecordStore>> extra;
  std::vector<RecordStore*> readers{&store};
  for (int i = 1; i < kReaders; ++i) {
    extra.push_back(MakeRecordStore(dir / ("dhtnodes-board-" + std::to_string(i) + ".txt")));
    if (extra.back()->ok()) readers.push_back(extra.back().get());
  }
  {
    std::lock_guard lock(g_hidden_lock);
    g_hidden_file = dir / "hidden-players.txt";
    std::ifstream in(g_hidden_file);
    uint64_t id;
    while (in >> std::hex >> id >> std::dec) {
      std::string name;
      std::getline(in >> std::ws, name);
      g_hidden[id] = name;
    }
  }
  std::map<std::string, std::chrono::steady_clock::time_point> posted, read;
  std::map<std::string, std::string> posted_lap;  // what each event's entry last said
  // files and purchases (public Storefront): what was posted last, and each seller's index version read
  std::string last_files, last_buys;
  std::chrono::steady_clock::time_point auctions_read{};

  std::string last_bids;
  std::chrono::steady_clock::time_point bids_posted{}, bids_read{};
  std::chrono::steady_clock::time_point files_posted{}, buys_posted{}, files_read{}, buys_read{};
  std::map<uint64_t, std::string> seller_versions;
  const uint64_t my_id = PlayerIdFromKey(me.public_key);
  for (;;) {
    std::this_thread::sleep_for(std::chrono::seconds(5));
    if (rex::cvar::GetFlagByName("fm4_online_public_board") == "false" ||
        rex::cvar::GetFlagByName("fm4_online_play") != "true")
      continue;
    const auto now = std::chrono::steady_clock::now();
    if (g_read_again.exchange(false)) read.clear();
    const bool post = rex::cvar::GetFlagByName("fm4_online_hide_address") != "true";  // false: reading only (see Post)
    // my best laps: each to its event's category ("ms:car:class:clean:when:tag:name"), when new or every 30 min
    const std::string laps = post ? Turn10MyBestLaps(8) : std::string();
    const std::string name = rex::cvar::GetFlagByName("user_name"), tag = rex::cvar::GetFlagByName("fm4_online_tag");
    size_t start = 0;
    while (start < laps.size()) {
      size_t end = laps.find(';', start);
      if (end == std::string::npos) end = laps.size();
      const std::string lap = laps.substr(start, end - start);
      start = end + 1;
      const std::string event = lap.substr(0, lap.find(':'));
      const std::string category = "lap/" + event;
      auto& last = posted[category];
      // each event's lap on its own: a new best posts that one; an unchanged one is put again every 100 min (DHT
      // items last about two hours), not with every other event's change
      auto& last_text = posted_lap[category];
      if (lap == last_text && last != std::chrono::steady_clock::time_point{} && now - last < std::chrono::minutes(100))
        continue;
      last = now;
      last_text = lap;
      // my ghost for it as content (re-put with the lap, so it outlives the DHT's expiry)
      std::string ghost_ref;
      {
        const std::string rest = lap.substr(lap.find(':') + 1);
        const int64_t ms = std::atoll(rest.substr(0, rest.find(':')).c_str());
        const std::string ghost = Turn10MyGhost(uint32_t(std::atoll(event.c_str())), ms);
        if (!ghost.empty() && ghost.size() <= kMaxGhost) ghost_ref = PutContent(store, ghost);
      }
      const int slot = Post(store, me, category, lap.substr(lap.find(':') + 1) + ":" + ghost_ref + ":" + tag + ":" + name);
      REXLOG_INFO("Board: my lap posted to {} (slot {}, ghost {})", category, slot, ghost_ref.empty() ? "none" : ghost_ref);
    }
    // the events the game asked about (and mine): their public laps into the stand-in, each every 5 min at most
    for (const uint32_t event : Turn10BoardInterest()) {
      const std::string category = "lap/" + std::to_string(event);
      auto& last = read[category];
      if (last != std::chrono::steady_clock::time_point{} && now - last < std::chrono::minutes(5)) continue;
      last = now;
      int got = 0;
      const auto read_start = std::chrono::steady_clock::now();
      const std::vector<Entry> entries = Read(readers, category);
      const double read_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - read_start).count();
      struct GhostToFetch {
        uint64_t id;
        int64_t ms;
        std::string ref;
      };
      std::vector<GhostToFetch> ghosts;
      for (const Entry& e : entries) {
        if (e.author == me.public_key) continue;
        // "ms:car:class:clean:when:ghost:tag:name" (ghost "<root>:<size>" or empty) -> the stand-in's lap form
        std::string fields = e.data;
        std::vector<std::string> parts;
        for (int k = 0; k < 6; ++k) {
          const size_t c = fields.find(':');
          if (c == std::string::npos) break;
          parts.push_back(fields.substr(0, c));
          fields = fields.substr(c + 1);
        }
        if (parts.size() != 6) continue;
        std::string ghost_ref;
        if (!parts[5].empty()) {  // the reference holds a ':' itself: its size comes next
          const size_t c = fields.find(':');
          if (c == std::string::npos) continue;
          ghost_ref = parts[5] + ":" + fields.substr(0, c);
          fields = fields.substr(c + 1);
        }
        const size_t c = fields.find(':');
        if (c == std::string::npos) continue;
        const std::string tag = fields.substr(0, c), name = fields.substr(c + 1, 15);
        const uint64_t id = PlayerIdFromKey(e.author);
        if (IsHidden(id)) continue;  // hidden by me: never back in my leaderboards
        Turn10FriendLaps(id, name, tag,
                         std::to_string(event) + ":" + parts[0] + ":" + parts[1] + ":" + parts[2] + ":" + parts[3] + ":" + parts[4]);
        if (!ghost_ref.empty()) ghosts.push_back({id, std::atoll(parts[0].c_str()), ghost_ref});
        ++got;
      }
      REXLOG_INFO("Board: {} public lap{} on {} (read in {:.1f} s)", got, got == 1 ? "" : "s", category, read_seconds);
      // the fastest few public laps' ghosts (RIVALS races them), when the stand-in kept the lap and lacks its ghost
      std::sort(ghosts.begin(), ghosts.end(), [](const GhostToFetch& a, const GhostToFetch& b) { return a.ms < b.ms; });
      if (ghosts.size() > 3) ghosts.resize(3);
      for (const GhostToFetch& g : ghosts) {
        bool missing = false;
        for (const auto& [ev, ms] : Turn10MissingGhosts(g.id))
          if (ev == event && std::llabs(ms - g.ms) <= 1) missing = true;
        if (!missing) continue;
        if (const auto ghost = GetContent(readers, g.ref, kMaxGhost)) {
          Turn10FriendGhost(g.id, event, g.ms, *ghost);
        } else {
          REXLOG_INFO("Board: a public ghost on {} could not be fetched ({})", category, g.ref);
        }
      }
    }
    // my files (STOREFRONT uploads): each file's data and my index as content, one signed entry in "files"
    // ("version\tindex\ttag\tname"); when the list changes, and every 30 min (content outlives the DHT's expiry)
    if (const std::string files = post ? Turn10Blob("files") : std::string();
        !files.empty() && ((files != last_files && now - files_posted > std::chrono::minutes(1)) ||
                           now - files_posted > std::chrono::minutes(30))) {
      files_posted = now;
      std::string index;
      bool all = true;
      std::istringstream lines(files);
      for (std::string line; std::getline(lines, line);) {
        const std::string id = line.substr(0, line.find(' '));
        const std::string blob = Turn10Blob("file:" + id);
        const std::string ref = blob.empty() || blob.size() > kMaxFile ? std::string() : PutContent(readers, blob);
        if (ref.empty()) {
          all = false;
          continue;
        }
        index += line + "\t" + ref + "\n";
      }
      const std::string index_ref = index.empty() ? std::string() : PutContent(readers, index);
      if (!index_ref.empty()) {
        const int slot = Post(store, me, "files", Turn10FilesVersion() + "\t" + index_ref + "\t" + tag + "\t" + name);
        REXLOG_INFO("Board: my files posted (slot {}, index {}{})", slot, index_ref, all ? "" : ", some not stored yet");
        if (all) last_files = files;
      }
    }
    // my purchases: to each seller's "buys/<their id>" (their game adds the credits): "name\tseller:id:price:when;..."
    if (const std::string buys = post ? Turn10MyPurchases() : std::string();
        !buys.empty() && (buys != last_buys || now - buys_posted > std::chrono::minutes(30))) {
      buys_posted = now;
      std::map<std::string, std::string> by_seller;
      size_t at = 0;
      while (at < buys.size()) {
        size_t end = buys.find(';', at);
        if (end == std::string::npos) end = buys.size();
        const std::string one = buys.substr(at, end - at);
        std::string& list = by_seller[one.substr(0, one.find(':'))];
        list += (list.empty() ? "" : ";") + one;
        at = end + 1;
      }
      for (const auto& [seller, list] : by_seller) Post(store, me, "buys/" + seller, name + "\t" + list);
      last_buys = buys;
      REXLOG_INFO("Board: my purchases posted to {} seller{}", by_seller.size(), by_seller.size() == 1 ? "" : "s");
    }
    // the public files, while STOREFRONT is browsed (every 5 min at most): each seller's index when its version is new,
    // then the files the stand-in asks for
    // (and every 15 min in the background: STOREFRONT shows them at once when searched)
    if (files_read == std::chrono::steady_clock::time_point{} ||
        now - files_read > (Turn10StoreInterest() ? std::chrono::minutes(5) : std::chrono::minutes(15))) {
      files_read = now;
      int sellers = 0, kept = 0;
      for (const Entry& e : Read(readers, "files")) {
        const uint64_t id = PlayerIdFromKey(e.author);
        if (e.author == me.public_key || IsHidden(id) || Turn10IsFriend(id)) continue;  // friends' come by doorbell
        std::vector<std::string> f;
        std::istringstream fields(e.data);
        for (std::string part; std::getline(fields, part, '\t');) f.push_back(part);
        if (f.size() < 4 || seller_versions[id] == f[0]) continue;
        ++sellers;
        const auto index = GetContent(readers, f[1], 256 * 1024);
        if (!index) continue;
        std::string list;
        std::map<std::string, std::string> refs;  // their file id -> its content
        std::istringstream lines(*index);
        for (std::string line; std::getline(lines, line);) {
          const size_t tab = line.rfind('\t');
          if (tab == std::string::npos) continue;
          list += line.substr(0, tab) + "\n";
          refs[line.substr(0, line.find(' '))] = line.substr(tab + 1);
        }
        const std::string seller = f[3].substr(0, 15);
        bool all = true;
        int asked = 0;
        for (const std::string& want : Turn10FriendBlob(id, seller, "files", list)) {
          if (++asked > 12) {  // the rest next time
            all = false;
            break;
          }
          const auto it = refs.find(want.substr(5));
          const auto blob = it == refs.end() ? std::nullopt : GetContent(readers, it->second, kMaxFile);
          if (!blob) {
            all = false;
            continue;
          }
          Turn10FriendBlob(id, seller, want, *blob);
          ++kept;
        }
        if (all) seller_versions[id] = f[0];
      }
      REXLOG_INFO("Board: public files: {} seller{} new, {} file{} fetched (each checked as it is kept)", sellers,
                  sellers == 1 ? "" : "s", kept,
                  kept == 1 ? "" : "s");
    }
    // the public auctions, while the AUCTION HOUSE is used (every 2 min at most)
    // (and every 10 min in the background: the AUCTION HOUSE lists them at once when opened)
    if (auctions_read == std::chrono::steady_clock::time_point{} ||
        now - auctions_read > (Turn10AuctionInterest() ? std::chrono::minutes(2) : std::chrono::minutes(10))) {
      auctions_read = now;
      int sellers = 0, kept = 0;
      for (const Entry& e : Read(readers, "auctions")) {
        const uint64_t id = PlayerIdFromKey(e.author);
        if (e.author == me.public_key || IsHidden(id)) continue;
        std::vector<std::string> f;
        std::istringstream fields(e.data);
        for (std::string part; std::getline(fields, part, '\t');) f.push_back(part);
        if (f.size() < 3) continue;
        const auto index = GetContent(readers, f[0], 64 * 1024);
        if (!index) continue;
        ++sellers;
        std::string list;
        std::map<uint32_t, std::array<std::string, 3>> by_id;  // their id -> line, create ref, textures ref
        std::istringstream lines(*index);
        for (std::string line; std::getline(lines, line);) {
          std::vector<std::string> c;
          std::istringstream cols(line);
          for (std::string part; std::getline(cols, part, '\t');) c.push_back(part);
          if (c.size() != 3) continue;
          list += c[0] + "\n";
          by_id[uint32_t(std::strtoul(c[0].c_str(), nullptr, 10))] = {c[0], c[1], c[2]};
        }
        const std::string seller = f[2].substr(0, 15);
        int asked = 0;
        // the auctions first (a car record is ~1 KB: they list at once, with no thumbnail yet)
        for (const uint32_t want : Turn10PublicAuctions(id, list)) {
          if (++asked > 24) break;  // the rest next time
          const auto it = by_id.find(want);
          if (it == by_id.end()) continue;
          const auto create = GetContent(readers, it->second[1], 512 * 1024);
          if (create && Turn10PublicAuction(id, seller, it->second[0], *create, std::string())) ++kept;
        }
        {
          std::lock_guard lock(shared.mutex);
          for (const auto& [their, cols] : by_id) shared.texture_refs[{id, their}] = cols[2];
        }
      }
      // their thumbnails (~90 KB each) come on the thumbnail thread: the listing shows one from the next refresh
      REXLOG_INFO("Board: public auctions: {} seller{}, {} new auction{} kept", sellers, sellers == 1 ? "" : "s", kept,
                  kept == 1 ? "" : "s");
    }
    // my bids on public auctions: each to its auction's "bids/<seller>-<id>" ("amount\tname"; the entry's signed time is
    // the bid's time); when they change, and every 30 min
    if (const std::string bids = post ? Turn10MyPublicBids() : std::string();
        !bids.empty() && (bids != last_bids || now - bids_posted > std::chrono::minutes(30))) {
      bids_posted = now;
      std::istringstream lines(bids);
      int posted = 0;
      for (std::string line; std::getline(lines, line);) {
        char seller[32] = {};
        unsigned their = 0, amount = 0;
        long long when = 0;
        if (std::sscanf(line.c_str(), "%31s %u %u %lld", seller, &their, &amount, &when) != 4) continue;
        Post(store, me, fmt::format("bids/{}-{}", seller, their), std::to_string(amount) + "\t" + name);
        ++posted;
      }
      last_bids = bids;
      REXLOG_INFO("Board: my bids posted ({})", posted);
    }
    // the bids on my open auctions and on the public ones I can see (every minute while the AUCTION HOUSE is used,
    // every 5 min otherwise, for mine)
    if (const auto watch = Turn10AuctionsToWatch();
        !watch.empty() && (bids_read == std::chrono::steady_clock::time_point{} ||
                           now - bids_read > (Turn10AuctionInterest() ? std::chrono::minutes(1) : std::chrono::minutes(5)))) {
      bids_read = now;
      for (const auto& [seller, id] : watch) {
        const std::string category = fmt::format("bids/{:x}-{}", seller ? seller : my_id, id);
        std::vector<std::tuple<uint64_t, std::string, uint32_t, int64_t>> found;
        for (const Entry& e : Read(readers, category)) {
          const uint64_t bidder = e.author == me.public_key ? 0 : PlayerIdFromKey(e.author);
          if (bidder && IsHidden(bidder)) continue;
          const size_t tab = e.data.find('\t');
          const uint32_t amount = uint32_t(std::strtoul(e.data.c_str(), nullptr, 10));
          if (!amount) continue;
          found.emplace_back(bidder, tab == std::string::npos ? std::string() : e.data.substr(tab + 1, 15), amount, e.time);
        }
        if (!found.empty()) Turn10AuctionBids(seller, id, found);
      }
    }
    // who bought my files (every 5 min): their purchases of mine add my credits (each counted once)
    if (!last_files.empty() && (buys_read == std::chrono::steady_clock::time_point{} ||
                                now - buys_read > std::chrono::minutes(5))) {
      buys_read = now;
      for (const Entry& e : Read(readers, fmt::format("buys/{:x}", my_id))) {
        const uint64_t buyer = PlayerIdFromKey(e.author);
        const size_t tab = e.data.find('\t');
        if (e.author == me.public_key || IsHidden(buyer) || tab == std::string::npos) continue;
        Turn10FriendPurchases(buyer, e.data.substr(0, std::min<size_t>(tab, 15)), e.data.substr(tab + 1), my_id);
      }
    }
  }
}

}  // namespace fm4_static_recomp::online::board
