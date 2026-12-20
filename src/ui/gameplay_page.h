// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <memory>

#include "config/host_config.h"
#include "ui/hostui/menu.h"

namespace fm4_static_recomp::ui {

// The GAMEPLAY tab after MOUSE, kept in gameplay.toml: the experimental Quick Race lap count
// (fm4_quick_race_laps; DEFAULT removes the line, the next track select and race take it) and
// the menu items that need Xbox LIVE (fm4_hide_online_items).
// QUICK RESTART, its button and its trigger (fm4_quick_restart, fm4_quick_restart_trigger),
// and AUTO RESTART ON DIRTY LAP (fm4_auto_restart_dirty_lap: off, hot_lap, races or all).
// SAVE & APPLY (Y) writes them and sets them at once; START ON THE MAIN MENU takes effect next start.
std::unique_ptr<hostui::MenuScreen> CreateGameplayPage(config::HostConfig& config);

// Sets the saved values at startup, below a launch option for the same setting.
void ApplySavedGameplaySettings(const config::HostConfig& config);

// FAST POST-RACE as set now, safe from any thread: 0 off, 1 globe, 2 all.
int FastPostRaceMode();

}  // namespace fm4_static_recomp::ui
