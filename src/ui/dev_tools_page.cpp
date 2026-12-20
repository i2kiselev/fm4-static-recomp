// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ui/dev_tools_page.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace fm4_static_recomp::ui {
namespace {

using hostui::MenuRow;
using hostui::MenuScreen;

struct State {
  DevToolsServices services;
  std::string last;  // the last action's result, for the status line
};

bool CameraOn(State& state) {
  std::string reply;
  return state.services.camera && state.services.camera("", &reply) && reply != "off";
}

MenuRow Heading(const char* label, bool divider) {
  MenuRow row;
  row.label = label;
  row.heading = true;
  row.divider_above = divider;
  return row;
}

}  // namespace

std::unique_ptr<MenuScreen> CreateDevToolsPage(DevToolsServices services) {
  auto state = std::make_shared<State>();
  state->services = std::move(services);
  std::vector<MenuRow> rows;
  rows.push_back(Heading("FREE CAMERA", false));
  {
    MenuRow row;
    row.label = "FREE CAMERA";
    row.description =
        "Flies the game's view anywhere in photo mode: pause a race, open PHOTO MODE and fly around the still "
        "track. It starts where the game's camera is. In the game window: W A S D move, R and F go up "
        "and down, the arrow keys look around, Shift is faster, Ctrl slower; F8 turns it on and off too.";
    row.value = [state] { return std::string(CameraOn(*state) ? "ON" : "OFF"); };
    row.adjust = [state](int) {
      std::string reply;
      if (state->services.camera && state->services.camera(CameraOn(*state) ? "off" : "on", &reply)) {
        state->last.clear();
      } else {
        state->last = reply;
      }
    };
    row.note = [state] {
      if (!state->last.empty()) return state->last;
      std::string reply;
      if (state->services.camera && state->services.camera("", &reply) && reply != "off") return "At " + reply + ".";
      return std::string();
    };
    rows.push_back(row);
  }
  {
    MenuRow row;
    row.label = "CAMERA SPEED";
    row.description = "How fast the free camera flies and turns with the keys: SLOW for close work, FAST to cross the track.";
    row.value = [state] {
      const double speed = state->services.camera_speed ? state->services.camera_speed() : 1.0;
      return std::string(speed < 0.5 ? "SLOW" : speed > 2.0 ? "FAST" : "NORMAL");
    };
    row.adjust = [state](int direction) {
      if (!state->services.camera_speed || !state->services.set_camera_speed) return;
      static const double kSpeeds[] = {0.2, 1.0, 5.0};
      const double speed = state->services.camera_speed();
      int index = speed < 0.5 ? 0 : speed > 2.0 ? 2 : 1;
      index += direction < 0 ? -1 : 1;
      if (index < 0 || index > 2) return;  // values stop at their ends
      state->services.set_camera_speed(kSpeeds[index]);
    };
    rows.push_back(row);
  }
  {
    MenuRow row;
    row.label = "COPY CAMERA POSITION";
    row.description =
        "Copies the free camera's position and direction (x y z yaw pitch) to the clipboard, for a test script "
        "or fm4cam.ps1 (\"on x y z yaw pitch\" puts the camera back there).";
    row.value = [] { return std::string("COPY"); };
    row.adjust = [state](int) {
      std::string reply;
      if (!state->services.camera || !state->services.camera("", &reply) || reply == "off") {
        state->last = "Turn the free camera on first.";
        return;
      }
      state->last = state->services.copy_to_clipboard && state->services.copy_to_clipboard(reply)
                        ? "Copied: " + reply
                        : std::string("Could not copy to the clipboard.");
    };
    row.enabled = [state] { return CameraOn(*state); };
    row.note = [state] { return state->last; };
    rows.push_back(row);
  }
  rows.push_back(Heading("TEST SCRIPTS", true));
  {
    MenuRow row;
    row.label = "CONTROL CHANNEL";
    row.description =
        "Test scripts drive the game through a local pipe, \\\\.\\pipe\\fm4dev: presses, frame captures, the "
        "free camera, options and memory, each answered when done (tools/devctl.py; commands in src/dev_channel.h).";
    row.value = [state] {
      return std::string(state->services.channel_listening && state->services.channel_listening() ? "LISTENING" : "OFF");
    };
    row.adjust = [](int) {};  // information only (selectable, so its description shows)
    rows.push_back(row);
  }
  return std::make_unique<MenuScreen>("DEV TOOLS", std::move(rows));
}

}  // namespace fm4_static_recomp::ui
