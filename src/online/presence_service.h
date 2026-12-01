// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

// Friends' presence with no server: while ONLINE PLAY is on, a background thread posts this player's
// encrypted note on the BitTorrent DHT (friend_notes, dht_client) whenever it changes and every 10
// minutes (with the time: a note over 20 minutes old reads as OFFLINE), keeps the friend-code pointer up,
// and reads each friend's note every 4 seconds (an invite shows within a few seconds).
// Files in the config folder: identity.key (this player's 32-byte seed: never share it), friends.txt
// (one friend per line: "<public key hex> <name>", re-read when it changes) and dhtnodes.txt (the warm
// node table). Logs "Presence: ..." for each change, which tests and the UI follow.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "online/friend_notes.h"

namespace fm4_static_recomp::online {

// For logs: a join code, link or address cut to its first 6 characters (a log shared in a bug report must not
// give away an internet address or a race secret).
inline std::string HiddenForLog(const std::string& s) { return s.size() <= 6 ? std::string("...") : s.substr(0, 6) + "..."; }

struct FriendState {
  Key32 public_key{};
  std::string name;       // from friends.txt (what the player called them)
  std::string status;     // "", "online", "hosting" (empty: no fresh note)
  std::string join_code;  // when hosting
  std::string invite_seen;  // the join code of their invite already asked about
  bool trusted = false;     // gets my address while HIDE MY ADDRESS is on (trusted.txt)
};

// Starts the thread once (does nothing while online play is off).
void StartPresence(const std::filesystem::path& config_dir);
std::string MyFriendCode();                // empty until the identity is ready

// The connection check (two STUN answers for the doorbell's socket, and IPv6), for the ONLINE tab and the log.
struct ConnectionCheck {
  bool done = false;       // checked (or skipped: no STUN server set)
  bool reached = false;    // a STUN server answered: the internet is there, the public address known
  bool stable = false;     // both servers saw the same address and port: friends can reach this game
  bool compared = false;   // two servers answered, so stable means something
  bool ipv6 = false;
};
ConnectionCheck CurrentConnectionCheck();
std::vector<FriendState> FriendStates();   // a copy, for the UI

// Add a friend by friend code (XXXX-XXXX-XXXX: looked up over the DHT and checked against the code) or
// by link (fm4friend:...), under a name; remove one. Done on the presence thread: the result is logged
// ("Presence: added ..." / "Presence: no player found for ..."). Tests can also drop lines
// "<code or link> <name>" into config\add-friend.txt (read and deleted).
void RequestAddFriend(const std::string& code_or_link, const std::string& name);
void RequestRemoveFriend(const Key32& public_key);

// Invite a friend to my race (I must be hosting): their tag goes in my note for 5 minutes, posted at once.
void RequestInvite(const Key32& public_key);
// Called (presence thread) once per invite a hosting friend sends me: their name and join code.
// a friend who gets my address while HIDE MY ADDRESS is on (trusted.txt in the config folder).
void SetTrusted(const Key32& public_key, bool trusted);
void SetInviteHandler(std::function<void(const std::string& from, const std::string& join_code)> handler);
// Called (join thread) when a join is still not through 30 s in, after the punch and friend relay asks: the host's
// name ("" when not a friend). keep(false) stops joining; keep(true) asks again 60 s later. cancel() (join thread)
// when the join got through before the player answered: true when the question was taken back unseen.
void SetCantConnectHandler(std::function<void(const std::string& host, std::function<void(bool keep)> answer)> handler,
                           std::function<bool()> cancel);

// friends.txt helpers (also for tests): add by friend code (resolved over the DHT) or by link.
std::vector<std::pair<Key32, std::string>> ReadFriendsFile(const std::filesystem::path& path);
bool WriteFriendsFile(const std::filesystem::path& path, const std::vector<std::pair<Key32, std::string>>& friends);

}  // namespace fm4_static_recomp::online
