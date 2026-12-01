// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "config/host_config.h"
#include "online_play.h"
#include "ui/hostui/menu.h"

namespace fm4_static_recomp::ui {

// The ONLINE tab: ONLINE PLAY (off by default) and the NETWORK to play on, kept in online.toml. SAVE & APPLY (Y) writes
// them; the game takes them the next time it starts. `adapters` lists the networks and `clipboard` reads a pasted friend address (tests give their own).
std::unique_ptr<hostui::MenuScreen> CreateOnlinePage(
    config::HostConfig& config,
    std::function<std::vector<online::NetworkAdapter>()> adapters = online::NetworkAdapters,
    std::function<std::string()> clipboard = online::ClipboardText);

}  // namespace fm4_static_recomp::ui
