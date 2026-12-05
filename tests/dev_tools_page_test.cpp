// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>

#include <string>

#include "ui/dev_tools_page.h"
#include "ui/hostui/menu.h"

namespace ui = fm4_static_recomp::ui;
using fm4_static_recomp::hostui::MenuScreen;
using fm4_static_recomp::hostui::NavCommand;

namespace {

struct Fake {
  bool on = false;
  double speed = 1.0;
  std::string clipboard;
  bool enabled = true;

  ui::DevToolsServices Services() {
    ui::DevToolsServices s;
    s.camera = [this](const std::string& command, std::string* reply) {
      if (!enabled) {
        *reply = "the free camera is not enabled (--fm4_free_camera=true)";
        return false;
      }
      if (command == "on") on = true;
      if (command == "off") on = false;
      *reply = on ? "1.00 2.00 3.00 90.0 -5.0" : "off";
      return true;
    };
    s.camera_speed = [this] { return speed; };
    s.set_camera_speed = [this](double v) { speed = v; };
    s.copy_to_clipboard = [this](const std::string& text) {
      clipboard = text;
      return true;
    };
    s.channel_listening = [] { return true; };
    return s;
  }
};

}  // namespace

TEST_CASE("DEV TOOLS lists the free camera rows and the control channel", "[dev_tools_page]") {
  Fake fake;
  auto page = ui::CreateDevToolsPage(fake.Services());
  CHECK(page->title() == "DEV TOOLS");
  const auto& rows = page->rows();
  REQUIRE(rows.size() == 6);
  CHECK(rows[0].label == "FREE CAMERA");
  CHECK(rows[0].heading);
  CHECK(rows[1].label == "FREE CAMERA");
  CHECK(rows[1].value() == "OFF");
  CHECK(rows[2].value() == "NORMAL");
  CHECK(rows[3].label == "COPY CAMERA POSITION");
  CHECK_FALSE(rows[3].is_enabled());  // nothing to copy while the camera is off
  CHECK(rows[5].label == "CONTROL CHANNEL");
  CHECK(rows[5].value() == "LISTENING");
  CHECK(page->focus() == 1);
}

TEST_CASE("The free camera turns on, its position copies, and the speed stops at its ends", "[dev_tools_page]") {
  Fake fake;
  auto page = ui::CreateDevToolsPage(fake.Services());
  page->Handle(NavCommand::kAccept);  // FREE CAMERA on
  CHECK(fake.on);
  CHECK(page->rows()[1].value() == "ON");
  CHECK(page->rows()[1].note() == "At 1.00 2.00 3.00 90.0 -5.0.");
  REQUIRE(page->SetFocus(3));
  page->Handle(NavCommand::kAccept);
  CHECK(fake.clipboard == "1.00 2.00 3.00 90.0 -5.0");
  REQUIRE(page->SetFocus(2));
  page->Handle(NavCommand::kRight);
  CHECK(fake.speed == 5.0);
  page->Handle(NavCommand::kRight);  // stays FAST
  CHECK(fake.speed == 5.0);
  page->Handle(NavCommand::kLeft);
  page->Handle(NavCommand::kLeft);
  CHECK(fake.speed == 0.2);
  page->Handle(NavCommand::kLeft);  // stays SLOW
  CHECK(page->rows()[2].value() == "SLOW");
}

TEST_CASE("Without the free camera enabled the row says why", "[dev_tools_page]") {
  Fake fake;
  fake.enabled = false;
  auto page = ui::CreateDevToolsPage(fake.Services());
  page->Handle(NavCommand::kAccept);
  CHECK(page->rows()[1].value() == "OFF");
  CHECK(page->rows()[1].note() == "the free camera is not enabled (--fm4_free_camera=true)");
}
