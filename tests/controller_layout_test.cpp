// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>

#include "code_image_check.h"
#include "config/host_config.h"
#include "input/controller_layout.h"

using namespace fm4_static_recomp::input;

TEST_CASE("Layout 0 is the layout the default keys were laid out for", "[controller_layout]") {
  CHECK(DrivingAction({0}, PadControl::kRightTrigger) == "Throttle");
  CHECK(DrivingAction({0}, PadControl::kLeftTrigger) == "Brake");
  CHECK(DrivingAction({0}, PadControl::kA) == "Handbrake");
  CHECK(DrivingAction({0}, PadControl::kB) == "Gear up");
  CHECK(DrivingAction({0}, PadControl::kX) == "Gear down");
  CHECK(DrivingAction({0}, PadControl::kY) == "Rewind");
  CHECK(DrivingAction({0}, PadControl::kLeftShoulder) == "Clutch");
  CHECK(DrivingAction({0}, PadControl::kRightShoulder) == "Look straight back");
  CHECK(DrivingAction({0}, PadControl::kRStickPress) == "Heat and damage");
  CHECK(DrivingAction({0}, PadControl::kDpadUp) == "Telemetry up");
  CHECK(DrivingAction({0}, PadControl::kDpadDown) == "Telemetry down");
  CHECK(DrivingAction({0}, PadControl::kDpadLeft) == "Prev. page");
  CHECK(DrivingAction({0}, PadControl::kDpadRight) == "Next page");
  CHECK(DrivingAction({0}, PadControl::kLStickUp).empty());
}

TEST_CASE("Other layouts move the actions between the buttons", "[controller_layout]") {
  CHECK(DrivingAction({7}, PadControl::kA) == "Throttle");
  CHECK(DrivingAction({7}, PadControl::kRightTrigger) == "Gear up");
  CHECK(DrivingAction({11}, PadControl::kRStickUp) == "Throttle");
  CHECK(DrivingAction({11}, PadControl::kRStickLeft).empty());
  CHECK(DrivingAction({12}, PadControl::kLeftTrigger) == "Throttle");
}

TEST_CASE("Steering, the camera and pause are the same in every layout", "[controller_layout]") {
  for (uint32_t layout = 0; layout < kControllerLayoutCount; ++layout) {
    CHECK(DrivingAction({layout}, PadControl::kLStickLeft) == "Steer left");
    CHECK(DrivingAction({layout}, PadControl::kLStickRight) == "Steer right");
    CHECK(DrivingAction({layout}, PadControl::kBack) == "Camera");
    CHECK(DrivingAction({layout}, PadControl::kStart) == "Pause");
  }
}

TEST_CASE("An unknown layout reads as the default one", "[controller_layout]") {
  CHECK(DrivingAction({kControllerLayoutCount}, PadControl::kB) == "Gear up");
}

TEST_CASE("The layout the game applied is kept for the tabs", "[controller_layout]") {
  SetControllerLayout({5, true, true});
  CHECK(ControllerLayout().id == 5);
  CHECK(ControllerLayout().dpad_steering);
  CHECK(ControllerLayout().swap_gears);
  SetControllerLayout({});
  CHECK(ControllerLayout().id == 0);
}

TEST_CASE("Layout hints require a loaded first-player save and a confirmed change", "[controller_layout]") {
  namespace fs = std::filesystem;
  using namespace fm4_static_recomp;
  const auto root = fs::temp_directory_path() /
      ("fm4-wheel-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
  REQUIRE(fs::create_directory(root));
  struct Cleanup {
    fs::path root;
    ~Cleanup() { fs::remove_all(root); }
  } cleanup{root};
  constexpr uint64_t xuid = 0xE030000047B76145;
  constexpr auto file = "E030000047B76145:\\ForzaProfile";
  const auto save = root / "E030000047B76145/4D530910/00000001/ForzaProfile/ForzaProfile";
  const auto hint = root / "wheel-layout/E030000047B76145.txt";
  fs::create_directories(save.parent_path());
  LayoutRecord record(1);
  record.Open(file);
  record.Apply(root, xuid, 0, 1, {0});
  std::ofstream(save) << "original";
  record.Apply(root, xuid, 0, 1, {0});
  record.Open("B13EBABEBABEBABE:\\ForzaProfile");
  record.Apply(root, xuid, 0, 1, {0});
  record.Open(file);
  record.Apply(root, xuid, 1, 1, {3});
  record.Apply(root, xuid, 0, 0, {3});
  record.Apply(root, xuid, 0, 2, {3});
  record.Apply(root, xuid, 0, 1, {5});
  record.Finish();
  CHECK_FALSE(fs::exists(hint));

  record.Open(file);
  record.Apply(root, xuid, 0, 1, {2, false, false, true, true, false});
  CHECK(config::ReadFile(hint) == "2 0 1 1 0 " + FileSha256(save) + "\n");
  record.Open(file);
  record.Apply(root, xuid, 0, 1, {0});
  record.Finish();
  CHECK(config::ReadFile(hint) == "2 0 1 1 0 " + FileSha256(save) + "\n");

  std::ofstream(save) << "changed";
  record.Open(file);
  record.Apply(root, xuid, 0, 1, {4, false, true, false, false, true});
  record.Apply(root, xuid, 0, 0, {0});
  record.Finish();
  CHECK(config::ReadFile(hint) == "4 1 0 0 1 " + FileSha256(save) + "\n");
  record.Open(file);
  std::ofstream(save) << "autosave";
  record.Finish();
  CHECK(config::ReadFile(hint) == "4 1 0 0 1 " + FileSha256(save) + "\n");
  const auto last = config::ReadFile(hint);
  std::ofstream(save) << "restored";
  record.Finish();
  CHECK(config::ReadFile(hint) == last);

  const auto pad = root / "controller-layout/E030000047B76145.txt";
  LayoutRecord controller(0);
  controller.Apply(root, xuid, 0, 0, {7});
  controller.Open(file);
  controller.Apply(root, xuid, 1, 0, {7});
  controller.Apply(root, xuid, 0, 1, {1});
  controller.Apply(root, xuid, 0, 0, {13});
  CHECK_FALSE(fs::exists(pad));
  controller.Apply(root, xuid, 0, 0, {12, true, false, true, false, true});
  CHECK(config::ReadFile(pad) == "12 1 0 1 0 1 " + FileSha256(save) + "\n");
  controller.Open(file);
  controller.Apply(root, xuid, 0, 0, {4});
  CHECK(config::ReadFile(pad) == "12 1 0 1 0 1 " + FileSha256(save) + "\n");
  controller.Open(file);
  std::ofstream(save) << "pad only";
  controller.Finish();
  CHECK(config::ReadFile(pad) == "12 1 0 1 0 1 " + FileSha256(save) + "\n");
  CHECK(config::ReadFile(hint) == last);
}
