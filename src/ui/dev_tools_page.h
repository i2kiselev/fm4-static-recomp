// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <functional>
#include <memory>
#include <string>

#include "ui/hostui/menu.h"

namespace fm4_static_recomp::ui {

// What the DEV TOOLS page acts on, so the page can be tested without the game.
struct DevToolsServices {
  // The free camera's commands (src/free_camera.h Command): "on", "off", "" (the pose); false when
  // the free camera is not enabled, with the reason in *reply.
  std::function<bool(const std::string& command, std::string* reply)> camera;
  std::function<double()> camera_speed;           // 0.2, 1 or 5 (a multiplier)
  std::function<void(double)> set_camera_speed;
  std::function<bool(const std::string& text)> copy_to_clipboard;
  std::function<bool()> channel_listening;        // the control channel's pipe is up
};

// PC OPTIONS > DEV TOOLS (only with --fm4_dev_tools=true): the free camera on or off and its speed,
// copying the camera's position, and the control channel's state. Rows act at once (tools, not settings).
std::unique_ptr<hostui::MenuScreen> CreateDevToolsPage(DevToolsServices services);

}  // namespace fm4_static_recomp::ui
