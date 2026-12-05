// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ui/gameplay_page.h"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "quick_race_laps.h"

REXCVAR_DEFINE_BOOL(fm4_hide_online_items, false, "Forza Motorsport 4",
                    "Leaves the menu items that need Xbox LIVE or the Forza servers off the "
                    "menus (COMMUNITY unless online play is on, MARKETPLACE, RIVALS, BUY TUNING SETUPS, BUY DESIGNS), from "
                    "the next time each menu is built");
REXCVAR_DEFINE_STRING(fm4_fast_post_race, "off", "Forza Motorsport 4",
                      "FAST POST-RACE: off; globe (the World Tour globe's spin and zoom to the "
                      "next event play fast); all (also the post-race XP bars fill fast)");

namespace fm4_static_recomp::ui {
namespace {

// fm4_fast_post_race as the guest's threads read it: the cvar is a string the UI thread sets.
std::atomic<int> g_fast_post_race_mode{0};  // 0 off, 1 globe, 2 all

void SetFastPostRaceMode(std::string_view mode) {
  g_fast_post_race_mode.store(mode == "all" ? 2 : mode == "globe" ? 1 : 0, std::memory_order_relaxed);
}

using hostui::MenuRow;
using hostui::MenuScreen;

constexpr const char* kLaps = "fm4_quick_race_laps";
constexpr const char* kHideOnlineItems = "fm4_hide_online_items";
constexpr const char* kMuteNarrator = "fm4_mute_narrator";
constexpr const char* kFastPostRace = "fm4_fast_post_race";

// FAST POST-RACE's values, in the order the row steps through them, and their labels.
constexpr std::pair<std::string_view, std::string_view> kFastPostRaceValues[] = {
    {"off", "OFF"}, {"globe", "GLOBE"}, {"all", "GLOBE + XP BARS"}};

// A saved count the game takes, or nullopt.
std::optional<int> ParseLaps(const std::string& value) {
  const int laps = std::atoi(value.c_str());
  if (std::to_string(laps) != value || laps < 0 || laps > kQuickRaceLapsMax) {
    return std::nullopt;
  }
  return laps;
}

bool IsFastPostRaceValue(std::string_view value) {
  return std::any_of(std::begin(kFastPostRaceValues), std::end(kFastPostRaceValues),
                     [value](const auto& entry) { return entry.first == value; });
}

bool FromCommandLine(const char* name) {
  return rex::cvar::GetFlagSource(name) == rex::cvar::Source::kCommandLine;
}

std::string LaunchOptionBadge(const char* name) {
  return FromCommandLine(name) ? std::string("Set by a launch option for this session.") : std::string();
}

std::string CurrentValue(const char* name) {
  return rex::cvar::GetFlagByName(name);
}

// The page's settings: each drafted value (as fm4_* takes it) until SAVE & APPLY.
struct Draft {
  explicit Draft(config::HostConfig& config) : config(config) {}

  config::HostConfig& config;
  std::map<std::string, std::string> pending;  // cvar -> drafted value
  bool leave_warned = false;
  bool applied = false;
  bool save_failed = false;

  std::string Value(const char* name) const {
    const auto found = pending.find(name);
    return found != pending.end() ? found->second : CurrentValue(name);
  }

  void Change(const char* name, std::string value) {
    if (value == Value(name)) return;
    if (value == CurrentValue(name)) {
      pending.erase(name);
    } else {
      pending[name] = std::move(value);
    }
    leave_warned = false;
    applied = false;
    save_failed = false;
  }

  int Laps() const { return std::atoi(Value(kLaps).c_str()); }

  void SaveAndApply() {
    if (pending.empty()) {
      return;
    }
    for (const auto& [name, value] : pending) {
      if (name == kLaps) {
        if (value == "0") {
          config.Remove(kLaps);
        } else {
          config.Set(kLaps, value);
        }
      } else if (name == kHideOnlineItems || name == kMuteNarrator) {
        if (value == "false") {
          config.Remove(name);
        } else {
          config.Set(name, value);
        }
      } else if (name == kFastPostRace) {
        if (value == "off") {
          config.Remove(kFastPostRace);
        } else {
          config.Set(kFastPostRace, value);
        }
      }
    }
    if (!config.Save()) {
      REXLOG_ERROR("Gameplay page: could not write {}", config.path().string());
      save_failed = true;
      return;
    }
    for (const auto& [name, value] : pending) {
      rex::cvar::SetFlagByName(name, value);
      REXLOG_INFO("Gameplay page: {} = {}", name, value);
      if (name == kFastPostRace) SetFastPostRaceMode(value);
    }
    pending.clear();
    leave_warned = false;
    applied = true;
  }
};

std::string LapsLabel(int laps) { return laps ? std::to_string(laps) : std::string("DEFAULT"); }

MenuRow LapsRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "QUICK RACE LAPS";
  row.description =
      "Experimental: the number of laps of every Quick Race, on every track, up to 99. "
      "Default keeps each track's own count. Track select shows the number from the next "
      "time it opens. Long races are not tested yet: tyre wear, the AI and the results "
      "screen may not hold up.";
  row.value = [draft] { return LapsLabel(draft->Laps()); };
  row.adjust = [draft](int direction) {
    draft->Change(kLaps, std::to_string(std::clamp(draft->Laps() + std::clamp(direction, -1, 1), 0, kQuickRaceLapsMax)));
  };
  row.badge = [] { return LaunchOptionBadge(kLaps); };
  row.unapplied = [draft] { return draft->pending.contains(kLaps); };
  return row;
}

MenuRow OnlineItemsRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "ONLINE MENU ITEMS";
  row.divider_above = true;
  row.description =
      "COMMUNITY and MARKETPLACE on the main menu, RIVALS, BUY TUNING SETUPS and BUY DESIGNS "
      "need Xbox LIVE or the Forza servers, so here they only say the service is unavailable. "
      "HIDDEN leaves them off the menus. With ONLINE PLAY on, COMMUNITY stays, with only RACE "
      "ONLINE and MY PROFILE. Menus update the next time they open, or at the next start.";
  row.value = [draft] {
    return std::string(draft->Value(kHideOnlineItems) == "true" ? "HIDDEN" : "SHOWN");
  };
  row.adjust = [draft](int direction) {
    const int current = draft->Value(kHideOnlineItems) == "true" ? 1 : 0;
    draft->Change(kHideOnlineItems, hostui::StepIndex(current, 2, direction) ? "true" : "false");
  };
  row.badge = [] { return LaunchOptionBadge(kHideOnlineItems); };
  row.unapplied = [draft] { return draft->pending.contains(kHideOnlineItems); };
  return row;
}

MenuRow NarratorRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "WORLD TOUR NARRATOR";
  row.divider_above = true;
  row.description =
      "The voice that introduces World Tour events and tracks in the menus. MUTED skips "
      "the next line in every language; a line already playing finishes. "
      "Jeremy Clarkson's Autovista commentary stays.";
  row.value = [draft] { return std::string(draft->Value(kMuteNarrator) == "true" ? "MUTED" : "ON"); };
  row.adjust = [draft](int direction) {
    const int current = draft->Value(kMuteNarrator) == "true" ? 1 : 0;
    draft->Change(kMuteNarrator, hostui::StepIndex(current, 2, direction) ? "true" : "false");
  };
  row.badge = [] { return LaunchOptionBadge(kMuteNarrator); };
  row.unapplied = [draft] { return draft->pending.contains(kMuteNarrator); };
  return row;
}

MenuRow FastPostRaceRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "FAST POST-RACE";
  row.divider_above = true;
  row.description =
      "Plays the waits after a race fast. GLOBE: the World Tour globe's spin and zoom to the "
      "next event, after a race and on opening World Tour, take a second or two. GLOBE + XP "
      "BARS: the post-race XP bars fill fast too. Level-up rewards, gift cars and every "
      "other screen stay as they are. After SAVE & APPLY it works from the next race, with no restart.";
  row.value = [draft] {
    const std::string value = draft->Value(kFastPostRace);
    for (const auto& [name, label] : kFastPostRaceValues) {
      if (name == value) return std::string(label);
    }
    return std::string("OFF");
  };
  row.adjust = [draft](int direction) {
    constexpr int count = int(std::size(kFastPostRaceValues));
    const std::string value = draft->Value(kFastPostRace);
    int index = 0;
    for (int i = 0; i < count; ++i) {
      if (kFastPostRaceValues[i].first == value) index = i;
    }
    index = hostui::StepIndex(index, count, direction);
    draft->Change(kFastPostRace, std::string(kFastPostRaceValues[index].first));
  };
  row.badge = [] { return LaunchOptionBadge(kFastPostRace); };
  row.unapplied = [draft] { return draft->pending.contains(kFastPostRace); };
  return row;
}

}  // namespace

std::unique_ptr<MenuScreen> CreateGameplayPage(config::HostConfig& config) {
  auto draft = std::make_shared<Draft>(config);
  std::vector<MenuRow> rows;
  rows.push_back(LapsRow(draft));
  rows.push_back(OnlineItemsRow(draft));
  rows.push_back(NarratorRow(draft));
  rows.push_back(FastPostRaceRow(draft));
  auto screen = std::make_unique<MenuScreen>("GAMEPLAY", std::move(rows));
  screen->set_apply([draft] { draft->SaveAndApply(); });
  screen->set_leave([draft] {
    if (draft->pending.empty() || draft->leave_warned) {
      return true;
    }
    draft->leave_warned = true;
    return false;
  });
  screen->set_status([draft] {
    if (draft->save_failed) {
      return hostui::MenuStatus{.text = "COULD NOT SAVE GAMEPLAY.TOML", .warning = true};
    }
    if (!draft->pending.empty()) {
      return hostui::MenuStatus{.text = "UNSAVED CHANGES", .warning = draft->leave_warned};
    }
    if (draft->applied) {
      return hostui::MenuStatus{.text = "SETTINGS SAVED AND APPLIED."};
    }
    return hostui::MenuStatus{};
  });
  screen->set_update([draft](bool closing) {
    if (closing && !draft->pending.empty()) {
      REXLOG_INFO("Gameplay page: discarded an unapplied change");
    }
  });
  return screen;
}

int FastPostRaceMode() { return g_fast_post_race_mode.load(std::memory_order_relaxed); }

void ApplySavedGameplaySettings(const config::HostConfig& config) {
  if (const auto value = config.Get(kLaps)) {
    if (FromCommandLine(kLaps)) {
      REXLOG_INFO("Gameplay settings: {} comes from the command line, not {}", kLaps,
                  config.path().string());
    } else if (const auto laps = ParseLaps(*value);
               !laps || !rex::cvar::SetFlagByName(kLaps, std::to_string(*laps))) {
      REXLOG_WARN("Gameplay settings: ignored {} = {} in {}", kLaps, *value, config.path().string());
    } else {
      REXLOG_INFO("Gameplay settings: {} = {}", kLaps, *laps);
    }
  }
  for (const char* name : {kHideOnlineItems, kMuteNarrator}) {
    if (const auto value = config.Get(name)) {
      if (FromCommandLine(name)) {
        REXLOG_INFO("Gameplay settings: {} comes from the command line, not {}", name,
                    config.path().string());
      } else if ((*value != "true" && *value != "false") || !rex::cvar::SetFlagByName(name, *value)) {
        REXLOG_WARN("Gameplay settings: ignored {} = {} in {}", name, *value, config.path().string());
      } else {
        REXLOG_INFO("Gameplay settings: {} = {}", name, *value);
      }
    }
  }
  if (const auto value = config.Get(kFastPostRace); value && !FromCommandLine(kFastPostRace)) {
    if (IsFastPostRaceValue(*value) && rex::cvar::SetFlagByName(kFastPostRace, *value)) {
      REXLOG_INFO("Gameplay settings: {} = {}", kFastPostRace, *value);
    } else {
      REXLOG_WARN("Gameplay settings: ignored {} = {}", kFastPostRace, *value);
    }
  }
  const std::string fast_post_race = REXCVAR_GET(fm4_fast_post_race);
  if (!IsFastPostRaceValue(fast_post_race)) {
    REXLOG_WARN("Gameplay settings: {} = {} is not one of off, globe, all: it stays off", kFastPostRace,
                fast_post_race);
  }
  SetFastPostRaceMode(fast_post_race);
}

}  // namespace fm4_static_recomp::ui
