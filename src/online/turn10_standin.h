// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

// The Turn 10 stand-in (D: leaderboards, Rivals, Storefront...): FM4's online services spoke HTTP ("POST
// /Services.F4Release/o.xtsw", bin/xtsw bodies) to Turn 10's servers, which are gone. The SDK gives the game one
// title server (10.77.254.1) and sends its connections there to the port this listens on, on this PC only.
// For now it records what the game asks (to decode the protocol); answers come next.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <tuple>
#include <vector>

namespace fm4_static_recomp::online {

// Starts once: listens on a free port of 127.0.0.1 and sets xnet_title_services_port to it. Requests are written
// to <dir>/turn10-requests (and their start logged).
void StartTurn10StandIn(const std::filesystem::path& dir);

// (leaderboards between friends): my personal bests for my presence note, most recent first, at most count
// ("event:ms:car:class:clean:when;..."), and a friend's (from their note) into LEADERBOARDS and RIVALS.
std::string Turn10MyBestLaps(size_t count);
// (shown by the name in my friends list, with the tag they chose)
void Turn10FriendLaps(uint64_t friend_id, const std::string& name, const std::string& tag, const std::string& laps);

// (ghosts between friends, by doorbell): my ghost for one of my noted laps; a friend's laps still without a
// ghost; a friend's ghost arrived.
std::string Turn10MyGhost(uint32_t event, int64_t ms);
std::vector<std::pair<uint32_t, int64_t>> Turn10MissingGhosts(uint64_t friend_id);
// A ghost from another game is well formed (header sizes add up, every deflate stream inflates exactly).
bool Turn10GhostLooksValid(const std::string& data);
// A Storefront file from another game is well formed (its Create reads exactly, matches the listing and the payload).
bool Turn10StoreFileLooksValid(const std::string& kind, uint32_t price, const std::string& create,
                               const std::string& payload);
void Turn10FriendGhost(uint64_t friend_id, uint32_t event, int64_t ms, const std::string& data);

// (Storefront between friends, by doorbell): my storefront's version for my note; a blob a friend asks for
// ("files" = my list, "file:<id>" = one file); a friend's blob arrived (returns what to ask for next).
std::string Turn10FilesVersion();
std::string Turn10Blob(const std::string& what);
// my club's version for my note (I lead it: "<id>-<members>"); the id friends know me by (presence).
std::string Turn10ClubVersion();
std::string Turn10GarageVersion();
// the events whose public laps the board should read (asked about in the last hour, or mine).
std::vector<uint32_t> Turn10BoardInterest();
// STOREFRONT searched in the last hour (the board reads the public files then).
bool Turn10StoreInterest();
// the public Auction House: my open auctions' index, an auction's create and textures; a seller's index from the
// board (returns their ids to fetch), one of their auctions (checked, kept), and whether the AUCTION HOUSE was used.
std::string Turn10MyAuctionIndex();
std::string Turn10AuctionCreate(uint32_t id);
std::string Turn10AuctionTextures(uint32_t textures);
std::vector<uint32_t> Turn10PublicAuctions(uint64_t seller, const std::string& index);
bool Turn10PublicAuction(uint64_t seller, const std::string& name, const std::string& line, const std::string& create,
                         const std::string& textures);
bool Turn10AuctionInterest();
// A public auction's thumbnail textures, fetched after the auction (kept without them first: no thumbnail until then).
bool Turn10PublicAuctionTextures(uint64_t seller, uint32_t their_id, const std::string& textures);
std::vector<std::pair<uint64_t, uint32_t>> Turn10AuctionsWithoutTextures();
// bids: mine on public auctions ("seller_hex their_id amount when" lines), the auctions whose bids to read
// ((seller id, their id), seller 0 = my own auction by its id), and the bids found for one (bidder, name, amount, when).
std::string Turn10MyPublicBids();
std::vector<std::pair<uint64_t, uint32_t>> Turn10AuctionsToWatch();
void Turn10AuctionBids(uint64_t seller, uint32_t id,
                       const std::vector<std::tuple<uint64_t, std::string, uint32_t, int64_t>>& bids);
// A friend's player id (the presence service, for each friend): what travels only to friends checks it.
void Turn10NoteFriend(uint64_t id);
bool Turn10IsFriend(uint64_t id);
// The full player id for a gamer card call (it carries only the low 32 bits).
uint64_t Turn10FullPlayerId(uint64_t id);
// A player's name as the leaderboards show it ("[TAG] name"), or empty; and forgetting all their laps and ghosts.
std::string Turn10PlayerName(uint64_t id);
void Turn10ForgetPlayer(uint64_t id);
void Turn10SetMyFriendId(uint64_t id);
// sales: my purchases from friends for my note; a friend's purchases (those of my files add to my credits).
std::string Turn10MyPurchases();
void Turn10FriendPurchases(uint64_t buyer, const std::string& name, const std::string& text, uint64_t my_id);
// MESSAGE CENTER between friends: what I send (friend id, notification type, parameters), and a friend's.
std::vector<std::tuple<uint64_t, uint32_t, std::string>> Turn10TakeOutbox();
void Turn10Deliver(uint64_t from, const std::string& name, uint32_t type, const std::string& params);
std::vector<std::string> Turn10FriendBlob(uint64_t friend_id, const std::string& name, const std::string& what,
                                          const std::string& data);

}  // namespace fm4_static_recomp::online
