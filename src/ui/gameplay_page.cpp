// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ui/gameplay_page.h"

#include <algorithm>
#include <array>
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
#include "quick_restart.h"

REXCVAR_DEFINE_BOOL(fm4_hide_online_items, true, "Forza Motorsport 4",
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

int ParseFastPostRaceMode(std::string_view mode) {
  return mode == "all" ? 2 : mode == "globe" ? 1 : 0;
}

void SetFastPostRaceMode(std::string_view mode) {
  g_fast_post_race_mode.store(ParseFastPostRaceMode(mode), std::memory_order_relaxed);
}

using hostui::MenuRow;
using hostui::MenuScreen;

constexpr const char* kLaps = "fm4_quick_race_laps";
constexpr const char* kGridSize = "fm4_quick_race_grid_size";
constexpr const char* kGridPosition = "fm4_quick_race_grid_position";
constexpr const char* kHideOnlineItems = "fm4_hide_online_items";
constexpr const char* kMuteNarrator = "fm4_mute_narrator";
constexpr const char* kFastPostRace = "fm4_fast_post_race";
constexpr const char* kSkipTitle = "fm4_skip_title_screen";

// FAST POST-RACE's values, in the order the row steps through them, and their labels.
constexpr std::pair<std::string_view, std::string_view> kFastPostRaceValues[] = {
    {"off", "OFF"}, {"globe", "GLOBE"}, {"all", "GLOBE + XP BARS"}};
constexpr const char* kQuickRestart = "fm4_quick_restart";
constexpr const char* kRestartTrigger = "fm4_quick_restart_trigger";
constexpr const char* kAutoRestart = "fm4_auto_restart_dirty_lap";

// The pad buttons QUICK RESTART can use, as fm4_quick_restart names them, and as shown: the
// D-pad's left and right, which every controller layout leaves unused while driving, so the
// button does nothing else.
constexpr std::array<std::pair<std::string_view, std::string_view>, 2> kButtons = {{
    {"dpad_left", "D-PAD LEFT"},
    {"dpad_right", "D-PAD RIGHT"},
}};
constexpr std::string_view kDefaultButton = "dpad_left";

// AUTO RESTART ON DIRTY LAP's settings, as fm4_auto_restart_dirty_lap names them, and as shown.
constexpr std::array<std::pair<std::string_view, std::string_view>, 4> kAutoRestarts = {{
    {"off", "OFF"},
    {"hot_lap", "HOT LAP"},
    {"races", "RACES"},
    {"all", "HOT LAP + RACES"},
}};

int AutoRestartIndex(std::string_view name) {
  for (size_t i = 0; i < kAutoRestarts.size(); ++i) {
    if (kAutoRestarts[i].first == name) return int(i);
  }
  return 0;
}

int ButtonIndex(std::string_view name) {
  for (size_t i = 0; i < kButtons.size(); ++i) {
    if (kButtons[i].first == name) return int(i);
  }
  return -1;
}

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
  // The button QUICK RESTART goes back to when it is switched on again.
  std::string last_button;
  bool applied = false;
  bool save_failed = false;

  std::string SavedValue(const char* name) const {
    if (name == kSkipTitle) {
      if (const auto saved = config.Get(kSkipTitle); saved && (*saved == "true" || *saved == "false")) {
        return *saved;
      }
      return "false";
    }
    return CurrentValue(name);
  }

  std::string Value(const char* name) const {
    const auto found = pending.find(name);
    return found != pending.end() ? found->second : SavedValue(name);
  }

  void Change(const char* name, std::string value) {
    if (value == Value(name)) return;
    if (value == SavedValue(name)) {
      pending.erase(name);
    } else {
      pending[name] = std::move(value);
    }
    applied = false;
    save_failed = false;
  }

  int GridSize() const {
    const int size = std::atoi(Value(kGridSize).c_str());
    return size ? size : kQuickRaceGridDefault;
  }

  int GridPosition() const { return std::min(std::atoi(Value(kGridPosition).c_str()), GridSize()); }

  bool FastPostRaceOn() const { return ParseFastPostRaceMode(Value(kFastPostRace)) != 0; }

  std::string RestartButton() const {
    const std::string value = Value(kQuickRestart);
    if (ButtonIndex(value) >= 0) return value;
    if (ButtonIndex(last_button) >= 0) return last_button;
    return std::string(kDefaultButton);
  }
  bool RestartOn() const { return ButtonIndex(Value(kQuickRestart)) >= 0; }

  void SaveAndApply() {
    if (pending.empty()) {
      return;
    }
    auto updated = config;
    for (const auto& [name, value] : pending) {
      if (name == kLaps || name == kGridSize || name == kGridPosition) {
        if (value == "0") {
          updated.Remove(name);
        } else {
          updated.Set(name, value);
        }
      } else if (name == kSkipTitle) {
        updated.Set(name, value);
      } else if (name == kHideOnlineItems || name == kMuteNarrator) {
        const std::string_view default_value = name == kHideOnlineItems ? "true" : "false";
        if (value == default_value) {
          updated.Remove(name);
        } else {
          updated.Set(name, value);
        }
      } else if (name == kFastPostRace) {
        if (value == "off") {
          updated.Remove(kFastPostRace);
        } else {
          updated.Set(kFastPostRace, value);
        }
      } else if (name == kQuickRestart) {
        updated.Set(kQuickRestart, "\"" + value + "\"");
      } else if (name == kRestartTrigger) {
        updated.Set(kRestartTrigger, "\"" + value + "\"");
      } else if (name == kAutoRestart) {
        updated.Set(kAutoRestart, "\"" + value + "\"");
      }
    }
    if (!updated.Save()) {
      REXLOG_ERROR("Gameplay page: could not write {}", config.path().string());
      save_failed = true;
      return;
    }
    config = std::move(updated);
    save_failed = false;
    for (const auto& [name, value] : pending) {
      if (name != kSkipTitle) rex::cvar::SetFlagByName(name, value);
      REXLOG_INFO("Gameplay page: {} = {}", name, value);
      if (name == kFastPostRace) SetFastPostRaceMode(value);
    }
    pending.clear();
    applied = true;
  }
};

MenuRow RaceCountRow(const std::shared_ptr<Draft>& draft, const char* name, int minimum, int maximum) {
  MenuRow row;
  const auto count = [draft, name] { return std::atoi(draft->Value(name).c_str()); };
  row.spinner_position = [count, maximum] {
    const int value = count();
    return value == 0 ? 0 : value == maximum ? 2 : 1;
  };
  row.value = [count] {
    const int value = count();
    return value ? std::to_string(value) : std::string("DEFAULT");
  };
  row.adjust = [draft, name, count, minimum, maximum](int direction) {
    const int value = count();
    const int next = value == 0 && direction > 0 ? minimum : value + std::clamp(direction, -1, 1);
    draft->Change(name, std::to_string(next < minimum ? 0 : std::min(next, maximum)));
    if (name == kGridSize && value != count()) {
      draft->Change(kGridPosition, std::to_string(draft->GridPosition()));
    }
  };
  row.badge = [name] { return LaunchOptionBadge(name); };
  row.unapplied = [draft, name] { return draft->pending.contains(name); };
  return row;
}

MenuRow OnlineItemsRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "ONLINE MENU ITEMS";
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
      "MUTED silences World Tour event and track introductions in every language. "
      "A line already playing finishes. Autovista commentary stays on. "
      "Both GLOBE options in FAST POST-RACE automatically mute the narrator.";
  row.enabled = [draft] { return !draft->FastPostRaceOn(); };
  row.value = [draft] {
    return std::string(draft->FastPostRaceOn() || draft->Value(kMuteNarrator) == "true" ? "MUTED" : "ON");
  };
  row.adjust = [draft](int direction) {
    const int current = draft->Value(kMuteNarrator) == "true" ? 1 : 0;
    draft->Change(kMuteNarrator, hostui::StepIndex(current, 2, direction) ? "true" : "false");
  };
  row.badge = [draft] { return draft->FastPostRaceOn() ? std::string() : LaunchOptionBadge(kMuteNarrator); };
  row.unapplied = [draft] { return draft->pending.contains(kMuteNarrator); };
  return row;
}

MenuRow FastPostRaceRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "FAST POST-RACE";
  row.divider_above = true;
  row.description =
      "GLOBE speeds up the spin and zoom when you open World Tour and after a race. "
      "GLOBE + XP BARS also speeds up the post-race XP bars. Both GLOBE options automatically mute the "
      "World Tour narrator. OFF restores your narrator setting. "
      "Rewards and gift cars stay the same. Select SAVE & APPLY to use the new setting.";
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

MenuRow SkipTitleRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "START ON THE MAIN MENU";
  row.divider_above = true;
  row.description =
      "Passes the title screen automatically. Off waits for you to press A. SAVE & APPLY saves "
      "the choice for the next start, in the launcher too.";
  row.value = [draft] { return std::string(draft->Value(kSkipTitle) == "true" ? "ON" : "OFF"); };
  row.adjust = [draft](int direction) {
    const int current = draft->Value(kSkipTitle) == "true" ? 1 : 0;
    draft->Change(kSkipTitle, hostui::StepIndex(current, 2, direction) ? "true" : "false");
  };
  row.badge = [] {
    return FromCommandLine(kSkipTitle) ? std::string("A launch option sets this session. This row saves the next start.")
                                     : std::string();
  };
  row.unapplied = [draft] { return draft->pending.contains(kSkipTitle); };
  return row;
}

MenuRow QuickRestartRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "QUICK RESTART";
  row.divider_above = true;
  row.description =
      "Press the QUICK RESTART BUTTON while racing (held for a moment, or one tap: see QUICK "
      "RESTART TRIGGER) to restart the race at once: the screen fades to black and comes back on "
      "the countdown, with no menus and a short start. Only while racing, never in menus or during "
      "a countdown.";
  row.value = [draft] { return std::string(draft->RestartOn() ? "ON" : "OFF"); };
  row.adjust = [draft](int direction) {
    if (!hostui::StepIndex(draft->RestartOn() ? 1 : 0, 2, direction)) {
      draft->last_button = draft->RestartButton();
      draft->Change(kQuickRestart, "off");
    } else {
      draft->Change(kQuickRestart, draft->RestartButton());
    }
  };
  row.badge = [] { return LaunchOptionBadge(kQuickRestart); };
  row.unapplied = [draft] { return draft->pending.contains(kQuickRestart); };
  return row;
}

MenuRow QuickRestartButtonRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "QUICK RESTART BUTTON";
  row.description =
      "The pad button for QUICK RESTART: the D-pad's left or right, which no controller layout "
      "uses while driving, so it does nothing else. An extra button on your pad mapped to one "
      "of them makes a dedicated restart button.";
  row.value = [draft] {
    return std::string(kButtons[size_t(std::max(ButtonIndex(draft->RestartButton()), 0))].second);
  };
  row.adjust = [draft](int direction) {
    const int count = int(kButtons.size());
    const int index = hostui::StepIndex(ButtonIndex(draft->RestartButton()), count, direction);
    draft->last_button = std::string(kButtons[size_t(index)].first);
    if (draft->RestartOn()) draft->Change(kQuickRestart, draft->last_button);
  };
  row.enabled = [draft] { return draft->RestartOn(); };
  row.badge = [] { return LaunchOptionBadge(kQuickRestart); };
  row.unapplied = [draft] { return draft->pending.contains(kQuickRestart); };
  return row;
}

MenuRow RestartTriggerRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "QUICK RESTART TRIGGER";
  row.description =
      "HOLD: hold the button while the screen fades to black; let go during the fade to cancel. "
      "TAP: one press restarts, after a short fade, with no cancel.";
  row.value = [draft] { return std::string(draft->Value(kRestartTrigger) == "tap" ? "TAP" : "HOLD"); };
  row.adjust = [draft](int direction) {
    const int current = draft->Value(kRestartTrigger) == "tap" ? 1 : 0;
    draft->Change(kRestartTrigger, hostui::StepIndex(current, 2, direction) ? "tap" : "hold");
  };
  row.enabled = [draft] { return draft->RestartOn(); };
  row.badge = [] { return LaunchOptionBadge(kRestartTrigger); };
  row.unapplied = [draft] { return draft->pending.contains(kRestartTrigger); };
  return row;
}

MenuRow AutoRestartRow(const std::shared_ptr<Draft>& draft) {
  MenuRow row;
  row.label = "AUTO RESTART ON DIRTY LAP";
  row.description =
      "A lap the game marks dirty (off the track, into a wall or contact: the warning by the lap "
      "time) restarts at once, as QUICK RESTART does. HOT LAP: alone on track. RACES: in races "
      "against AI cars, in Free Play and the career; the whole race restarts. Needs QUICK RESTART on.";
  row.value = [draft] {
    return std::string(kAutoRestarts[size_t(AutoRestartIndex(draft->Value(kAutoRestart)))].second);
  };
  row.adjust = [draft](int direction) {
    const int count = int(kAutoRestarts.size());
    const int index = hostui::StepIndex(AutoRestartIndex(draft->Value(kAutoRestart)), count, direction);
    draft->Change(kAutoRestart, std::string(kAutoRestarts[size_t(index)].first));
  };
  row.enabled = [draft] { return draft->RestartOn(); };
  row.badge = [] { return LaunchOptionBadge(kAutoRestart); };
  row.unapplied = [draft] { return draft->pending.contains(kAutoRestart); };
  return row;
}

}  // namespace

std::unique_ptr<MenuScreen> CreateRaceSettingsPage(config::HostConfig& config) {
  auto draft = std::make_shared<Draft>(config);
  auto laps = RaceCountRow(draft, kLaps, 1, kQuickRaceLapsMax);
  laps.label = "QUICK RACE LAPS";
  laps.description =
      "Set the number of laps for every Quick Race on every track, up to 99. "
      "DEFAULT keeps each track's own count.\n\n"
      "WARNING: Races above 10 laps may result in incomplete replays.";
  auto grid = RaceCountRow(draft, kGridSize, 2, kQuickRaceGridMax);
  grid.label = "GRID SIZE";
  grid.description =
      "Choose 2 to 16 cars, including yours. DEFAULT keeps the original grid. "
      "Drag races keep their own grid size.";
  MenuRow position;
  position.label = "GRID POSITION";
  position.description =
      "REVERSE puts the lowest PI cars first. RANDOM draws your place on each start and restart. "
      "DEFAULT keeps the original order. Drag races keep their own rules.";
  position.spinner_position = [draft] {
    const int place = draft->GridPosition();
    return place == 0 ? 0 : place == draft->GridSize() ? 2 : 1;
  };
  position.value = [draft] {
    const int place = draft->GridPosition();
    if (place == kQuickRaceGridReverse) return std::string("REVERSE");
    if (place == kQuickRaceGridRandom) return std::string("RANDOM");
    return place ? std::to_string(place) : std::string("DEFAULT");
  };
  position.adjust = [draft](int direction) {
    const int place = draft->GridPosition();
    // Keep saved values independent of the spinner order.
    constexpr int choices[] = {0, kQuickRaceGridReverse, kQuickRaceGridRandom};
    const int index = place > 0 ? place + 2 : int(std::find(choices, choices + 3, place) - choices);
    const int next = std::clamp(index + std::clamp(direction, -1, 1), 0, draft->GridSize() + 2);
    if (next != index) draft->Change(kGridPosition, std::to_string(next < 3 ? choices[next] : next - 2));
  };
  position.badge = [] { return LaunchOptionBadge(kGridPosition); };
  position.unapplied = [draft] { return draft->pending.contains(kGridPosition); };
  auto screen = std::make_unique<MenuScreen>("RACE SETTINGS", std::vector<MenuRow>{laps, grid, position});
  screen->set_save_on_accept([draft] { draft->SaveAndApply(); });
  screen->set_status([draft] {
    if (draft->save_failed) {
      return hostui::MenuStatus{.text = "COULD NOT SAVE GAMEPLAY.TOML", .warning = true, .dirty = true};
    }
    return hostui::MenuStatus{.dirty = !draft->pending.empty()};
  });
  return screen;
}

std::unique_ptr<MenuScreen> CreateGameplayPage(config::HostConfig& config) {
  auto draft = std::make_shared<Draft>(config);
  std::vector<MenuRow> rows;
  rows.push_back(OnlineItemsRow(draft));
  rows.push_back(NarratorRow(draft));
  rows.push_back(FastPostRaceRow(draft));
  rows.push_back(QuickRestartRow(draft));
  rows.push_back(QuickRestartButtonRow(draft));
  rows.push_back(RestartTriggerRow(draft));
  rows.push_back(AutoRestartRow(draft));
  rows.push_back(SkipTitleRow(draft));
  auto screen = std::make_unique<MenuScreen>("GAMEPLAY", std::move(rows));
  screen->set_apply([draft] { draft->SaveAndApply(); });
  screen->set_status([draft] {
    if (draft->save_failed) {
      return hostui::MenuStatus{.text = "COULD NOT SAVE GAMEPLAY.TOML", .warning = true, .dirty = true};
    }
    if (!draft->pending.empty()) {
      return hostui::MenuStatus{.text = "UNSAVED CHANGES", .dirty = true};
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
  for (const char* name : {kGridSize, kGridPosition}) {
    if (const auto value = config.Get(name); value && !FromCommandLine(name) &&
        !rex::cvar::SetFlagByName(name, *value)) {
      REXLOG_WARN("Gameplay settings: ignored {} = {} in {}", name, *value, config.path().string());
    }
  }
  for (const char* name : {kHideOnlineItems, kMuteNarrator, kSkipTitle}) {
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
  if (const auto value = config.Get(kQuickRestart); value && !FromCommandLine(kQuickRestart)) {
    if (*value == "off" || ButtonIndex(*value) >= 0) {
      rex::cvar::SetFlagByName(kQuickRestart, *value);
      REXLOG_INFO("Gameplay settings: {} = {}", kQuickRestart, *value);
    } else {
      REXLOG_WARN("Gameplay settings: ignored {} = {}", kQuickRestart, *value);
    }
  }
  if (const auto value = config.Get(kRestartTrigger); value && !FromCommandLine(kRestartTrigger)) {
    rex::cvar::SetFlagByName(kRestartTrigger, *value == "tap" ? "tap" : "hold");
  }
  if (const auto value = config.Get(kAutoRestart); value && !FromCommandLine(kAutoRestart)) {
    if (ParseAutoRestart(*value)) {
      rex::cvar::SetFlagByName(kAutoRestart, *value);
      REXLOG_INFO("Gameplay settings: {} = {}", kAutoRestart, *value);
    } else {
      REXLOG_WARN("Gameplay settings: ignored {} = {}", kAutoRestart, *value);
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
