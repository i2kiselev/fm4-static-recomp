// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

// Meeting points: optional helpers anyone can run (the separate open-source "meetpoint"), added by the
// player in fm4_online_meeting_points. They list public races (a host with PUBLIC RACE on and WHO CAN JOIN =
// ANYONE WITH THE CODE announces its race from the race socket) and introduce a player behind a strict router to
// a listed host, so both routers open (hole punching). They never carry race traffic; the friends' DHT stays the
// default and works without any.

#include <string>
#include <vector>

namespace fm4_static_recomp::online {

struct PublicRace {
  std::string host;  // where the meeting point sees the race ("ip:port")
  std::string name;  // the host's player name
  int players = 0;
  int max_players = 16;
  std::string code;  // its join code
};

// Starts the thread once (it idles while online play is off or no meeting point is set).
void StartMeetingPoints();
// The public races the meeting points list now (refreshed every 10 s), newest first, at most 10.
std::vector<PublicRace> PublicRaces();

// For tests: "MP1 RACES" answer text to races (bad lines skipped).
std::vector<PublicRace> ParseRaces(const std::string& answer);
// For tests: a listing for the announce ("name|players|max|code"; the name made safe: no spaces, '|' or controls).
std::string MakeListing(const std::string& name, int players, int max_players, const std::string& code);
// For tests: the meeting points setting ("host:port, host:port"), cleaned, at most 4; bad entries dropped.
std::vector<std::string> ReadMeetingPoints(const std::string& setting);

}  // namespace fm4_static_recomp::online
