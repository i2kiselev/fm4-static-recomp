// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "config/host_config.h"

namespace fm4_static_recomp::online {

// A network this PC is on: its name in Windows ("Ethernet", "Hamachi") and its IPv4 address.
struct NetworkAdapter {
  std::string name;
  std::string address;
};

// The networks that are up (no loopback).
std::vector<NetworkAdapter> NetworkAdapters();

// The address to play on for a NETWORK setting: empty for "auto", or when that network is not there now.
std::string ResolveNetworkAddress(std::string_view setting, const std::vector<NetworkAdapter>& adapters);

// A friend FIND RACE asks directly.
struct Friend {
  std::string name;
  std::string address;
};

// fm4_online_friends: "Name=25.1.2.3,Name=25.4.5.6"; an entry that is not a good address is dropped.
std::vector<Friend> ParseFriends(std::string_view setting);
std::string FriendsSetting(const std::vector<Friend>& friends);
// Just the addresses, comma separated, as the SDK's xnet_peers takes them.
std::string FriendAddresses(const std::vector<Friend>& friends);

// This PC's public IPv6 address (the longest-lived one), or empty.
std::string GlobalIpv6();
// A public address as typed: IPv4 or IPv6, trimmed; empty when it is neither, or a private one.
std::string ParsePublicAddress(std::string_view text);

// A friend's IPv4 address from pasted text (spaces trimmed), or empty when it is not one.
std::string ParseAddress(std::string_view text);

// The text on the Windows clipboard, or empty.
std::string ClipboardText();

// A join code: the host's address, relay port and the race secret (80 bits: only holders of the code can talk to
// the race at all), in groups of six, with a check that catches a mistyped character. 28 characters with an IPv4
// address; 53 when it also carries an IPv6 one (the joiner tries both).
struct JoinTarget {
  std::vector<std::string> addresses;
  uint16_t port = 0;
  std::string secret;  // the race secret, 20 hex digits (80 bits): seals every packet of the race
};
std::string MakeJoinCode(std::string_view address, uint16_t port, std::string_view secret_hex,
                         std::string_view ipv6 = {});
// A new race secret (20 hex digits, 80 random bits).
std::string NewRaceSecret();
std::optional<JoinTarget> ReadJoinCode(std::string_view text);

// A hosting game's code now, and what its router said ("" code: not hosting).
struct HostInfo {
  std::string code;
  std::string note;
  // For friends (their game reads it from my note, nobody types it): with my IPv6 address whenever I have one, so
  // friends with IPv6 reach me directly even when my IPv4 can't take players (a shared address).
  std::string friends_code;
};
HostInfo CurrentHostInfo();

bool CopyToClipboard(const std::string& text);

// The party lobby's Y prompt, "INVITE Xbox LIVE Party" (string key kPartyPromptKey): with online play Y is FRIENDS
// (the ONLINE tab, Fm4OnlinePartyButton), so the bar says so. nullopt: the game's text stays.
inline constexpr uint16_t kPartyPromptKey = 0xD0DC;
std::optional<std::u16string> PartyPromptText(uint16_t key, std::u16string_view text);

// What INVITE FRIENDS does with online play on: the app opens the ONLINE tab (from a game thread).
void SetOnlinePageOpener(std::function<void()> opener);

// Sets online.toml's values at startup (below a launch option for the same setting) and turns the SDK's network play
// on with them. The game reads them as it signs in, so a change takes effect the next time it starts.
void ApplySavedOnlineSettings(config::HostConfig& config);

// In a race with other players: a title session is open AND this game has joined someone's race or hosts one
// with others in it. With online play on the game opens a session for every race, single-player ones included,
// so the session alone would turn QUICK RESTART off in every race (and block the ONLINE tab mid-race).
bool InOnlineRace();

}  // namespace fm4_static_recomp::online
