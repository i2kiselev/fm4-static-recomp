// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

#include "ui/controls_page.h"
#include "ui/dev_tools_page.h"
#include "ui/gameplay_page.h"
#include "ui/graphics_page.h"
#include "ui/hostui/native_menu.h"
#include "ui/wheel_page.h"

namespace {
using namespace fm4_static_recomp::hostui;
const std::string tabs[] = {"GRAPHICS", "KEYBOARD", "MOUSE", "GAMEPLAY", "WHEEL", "DEV TOOLS"};
float Width(std::string_view text) { return float(text.size()) * 7.0f; }

TEST_CASE("Native Race Settings shows only save and cancel", "[native_options]") {
  fm4_static_recomp::config::HostConfig config({});
  auto screen = fm4_static_recomp::ui::CreateRaceSettingsPage(config);
  const auto page = LayoutNativeMenu(*screen, {}, true, Width);
  CHECK(page.view.save_on_accept);
  CHECK_FALSE(page.view.can_apply);
  CHECK(page.view.clear.empty());
  CHECK(page.FooterButton(1050) == NavCommand::kAccept);
  CHECK(page.FooterButton(1150) == NavCommand::kBack);
  CHECK_FALSE(page.FooterButton(950));
  CHECK(page.view.rows[0].help.find("incomplete replays") != std::string::npos);
  REQUIRE(screen->rows().size() == NativeSession::kRaceSettingsRows);
  screen->Handle(NavCommand::kDown);
  const auto grid = LayoutNativeMenu(*screen, {}, true, Width);
  CHECK(grid.view.details.focus == 1);
  CHECK(grid.view.rows[1].label == "GRID SIZE");
  CHECK(grid.view.rows[1].help.find("Drag races") != std::string::npos);
  screen->Handle(NavCommand::kDown);
  const auto position = LayoutNativeMenu(*screen, {}, true, Width);
  CHECK(position.view.details.focus == 2);
  CHECK(position.view.rows[2].label == "GRID POSITION");
  CHECK(position.view.rows[2].help.find("restart") != std::string::npos);
}

TEST_CASE("A stalled native shortcut falls back exactly once", "[native_options]") {
  using Result = NativeShortcut::Result;
  NativeShortcut request;
  CHECK_FALSE(request.Request(1.0));
  request.Poll(1.0, 100);
  CHECK(request.Request(1.05));
  SECTION("the scene update runs first") {
    CHECK(request.Poll(1.40, 100) == Result::kFallback);
    CHECK(request.Poll(1.41) == Result::kNone);
  }
  SECTION("the frame update runs first") {
    CHECK(request.Poll(1.40) == Result::kFallback);
    CHECK(request.Poll(1.41, 100) == Result::kNone);
  }
  SECTION("profile leaves before the next update") {
    CHECK(request.Poll(1.10, 0) == Result::kFallback);
    CHECK(request.Poll(1.20, 100) == Result::kNone);
  }
  SECTION("accepted transition can take longer than a frame") {
    CHECK(request.Poll(1.08) == Result::kNone);
    CHECK(request.Poll(1.09, 100) == Result::kDispatch);
    request.SetActive(true);
    CHECK(request.Poll(4.0) == Result::kNone);
    CHECK(request.Request(4.0));
    CHECK(request.Poll(4.01, 100) == Result::kNone);
    request.SetActive(false);
    CHECK_FALSE(request.Request(4.02));
  }
}

TEST_CASE("Pause shortcuts stay with the menu that received them", "[native_options]") {
  using Result = NativeShortcut::Result;
  NativeShortcut request;
  request.Poll(1.0, 100);
  CHECK(request.Request(1.01));
  CHECK(request.Request(1.02));
  SECTION("one dispatch while pause stays active") {
    CHECK(request.Poll(1.03, 100) == Result::kDispatch);
    CHECK(request.Poll(1.04, 100) == Result::kNone);
  }
  SECTION("another menu cannot inherit the request") {
    CHECK(request.Poll(1.03, 200) == Result::kFallback);
    CHECK(request.Poll(1.04, 200) == Result::kNone);
  }
}

TEST_CASE("A pending HUD transition belongs to one menu stack", "[native_options]") {
  const NativeTransition requested{1, 200, 300, 400};
  CHECK(requested.Matches(requested, 0x3A));
  CHECK_FALSE(requested.Matches(requested, 0x7D));
  CHECK_FALSE(requested.Matches({2, 200, 300, 400}, 0x3A));
  CHECK_FALSE(requested.Matches({1, 240, 300, 400}, 0x3A));
  CHECK_FALSE(requested.Matches({1, 200, 320, 400}, 0x3A));
  CHECK_FALSE(requested.Matches({1, 200, 300, 440}, 0x3A));
}

TEST_CASE("Deferred native work cannot escape the owning scene", "[native_options]") {
  auto session = std::make_shared<NativeSession>();
  const auto deferred = session;
  NativeMenu menu;
  menu.category = "OLD";
  NativeMenu shown;
  SECTION("destroyed before deferred open") {
    session->Invalidate();
    CHECK_FALSE(deferred->alive());
    CHECK_FALSE(deferred->Publish(menu));
    CHECK_FALSE(deferred->Take(shown));
  }
  SECTION("the strip and separators follow the rows consumed by the guest") {
    menu.details = {0, 6, false, {5}};
    CHECK_FALSE(session->Publish(menu));
    REQUIRE(session->Take(shown));
    menu.details = {1, 1, true, {}};
    CHECK(session->Publish(menu) == shown.details);
    CHECK(session->Publish(menu) != menu.details);
    REQUIRE(session->Take(shown));
    CHECK(session->Publish(menu) == menu.details);
    CHECK_FALSE(session->Take(shown));
  }
  SECTION("closing keeps the last displayed strip until the scene leaves") {
    menu.details = {3, 0, true, {1, 2}};
    session->Publish(menu);
    REQUIRE(session->Take(shown));
    menu.details = {0, 5, false, {9}};
    session->Publish(menu);
    session->Close();
    CHECK(session->TakeClose());
    CHECK_FALSE(session->TakeClose());
    CHECK_FALSE(session->Take(shown));
    CHECK_FALSE(session->Publish(menu));
    CHECK(session->ClosingDetails() == shown.details);
    session->Invalidate();
    CHECK_FALSE(session->ClosingDetails());
  }
  SECTION("closing before the guest displays the first rows") {
    session->Publish(menu);
    session->Close();
    CHECK_FALSE(session->ClosingDetails());
    CHECK_FALSE(session->Take(shown));
    CHECK(session->TakeClose());
  }
  SECTION("a new scene at the same guest address") {
    CHECK_FALSE(session->Publish(menu));
    REQUIRE(session->Take(shown));
    CHECK(session->Publish(menu));
    CHECK_FALSE(session->Take(shown));
    menu.category = "UNAPPLIED";
    session->Publish(menu);
    session->Invalidate();
    session = std::make_shared<NativeSession>();
    deferred->Close();
    CHECK(deferred->TakeClose());
    CHECK_FALSE(deferred->TakeClose());
    CHECK_FALSE(deferred->Take(shown));
    CHECK_FALSE(session->closing());
    CHECK_FALSE(session->Take(shown));
    menu.category = "NEW";
    session->Publish(menu);
    REQUIRE(session->Take(shown));
    CHECK(shown.category == "NEW");
  }
}

TEST_CASE("Native PC Options keep keyboard columns, clear, save and feedback", "[native_options]") {
  std::vector<MenuRow> rows(48);
  for (auto& row : rows) {
    row.label = "BRAKE";
    row.slots = [] { return std::vector<std::string>{"S", "J"}; };
    row.clear_label = [](size_t) { return std::string("CLEAR KEY"); };
    row.description = "CHANGE picks a key.";
  }
  MenuScreen screen("KEYBOARD", std::move(rows));
  screen.set_apply([] {});
  screen.SetFocus(30);
  screen.SetSlot(1);
  screen.set_status([] { return MenuStatus{.text = "COULD NOT SAVE CONTROLS.TOML", .warning = true}; });
  auto page = LayoutNativeMenu(screen, {}, true, Width);
  CHECK(page.first + page.view.details.focus == 30);
  const auto& row = page.view.rows[page.view.details.focus];
  CHECK(row.value.starts_with("S"));
  CHECK(row.value.ends_with("[ J ]"));
  CHECK(row.help == "SET picks a key.");
  CHECK(page.view.choice == 2);
  CHECK(page.view.category == "31 / 48    CATEGORY");
  const auto pad = LayoutNativeMenu(screen, {}, false, Width);
  CHECK(pad.view.category == page.view.category);
  CHECK(pad.view.rows == page.view.rows);
  CHECK(page.view.status == "COULD NOT SAVE CONTROLS.TOML");
  screen.set_status([] { return MenuStatus{}; });
  page = LayoutNativeMenu(screen, {}, true, Width);
  CHECK(page.FooterButton(800) == NavCommand::kAccept);
  CHECK(page.FooterButton(905) == NavCommand::kClear);
  CHECK(page.FooterButton(1050) == NavCommand::kApply);
  CHECK(page.FooterButton(1160) == NavCommand::kBack);
  page.view.clear = "DEFAULT KEYS";
  CHECK(page.FooterButton(784) == NavCommand::kAccept);
  CHECK(page.FooterButton(858) == NavCommand::kClear);
  screen.set_status([] { return MenuStatus{.text = "UNSAVED CHANGES", .dirty = true}; });
  page = LayoutNativeMenu(screen, 25, true, Width);
  CHECK(page.first == 25);
  CHECK(page.view.status == "UNSAVED CHANGES");
  CHECK(page.FooterButton(1100) == NavCommand::kApply);
  screen.set_status([] { return MenuStatus{.text = "PRESS THE KEY FOR BRAKE (CANCELS IN 5 S)"}; });
  screen.set_capture({.active = [] { return true; }});
  page = LayoutNativeMenu(screen, {}, true, Width);
  CHECK(page.view.capturing);
  CHECK(page.view.status == "PRESS A KEY    CLICK TO CANCEL    (CANCELS IN 5 S)");
  CHECK(page.view.clear.empty());
  CHECK_FALSE(page.FooterButton(1050));
}

TEST_CASE("Scrolling to the same visible index replaces the description and group boundaries",
          "[native_options]") {
  std::vector<MenuRow> rows(20);
  for (size_t i = 0; i < rows.size(); ++i) {
    rows[i].label = std::to_string(i);
    rows[i].description = "Setting " + rows[i].label;
    rows[i].divider_above = i == 1 || i == 6;
  }
  MenuScreen screen("GRAPHICS", std::move(rows));
  screen.SetFocus(6);
  const auto before = LayoutNativeMenu(screen, {}, false, Width);
  REQUIRE(before.view.details.focus == 6);
  CHECK(before.view.rows[6].help == "Setting 6");
  CHECK(before.view.details.dividers == std::vector<size_t>{1, 6});
  screen.Handle(NavCommand::kDown);
  const auto after = LayoutNativeMenu(screen, {}, false, Width);
  CHECK(after.view.details.focus == before.view.details.focus);
  CHECK(after.view.rows[6].help == "Setting 7");
  CHECK(after.view.details.dividers == std::vector<size_t>{5});
  CHECK(after.view.category == "8 / 20    CATEGORY");
}

TEST_CASE("Native range and pointer span agree at both ends", "[native_options]") {
  int fps = 60;
  MenuRow frame;
  frame.label = "FRAME RATE";
  frame.slider = MenuSlider{[] { return std::pair{60, 165}; }, [&] { return fps; },
                            [&](int value) { fps = value; }};
  int applied = fps;
  frame.unapplied = [&] { return fps != applied; };
  MenuRow dependent;
  dependent.label = "SHARPNESS";
  bool enabled = false;
  dependent.enabled = [&] { return enabled; };
  dependent.value = [] { return std::string("30 %"); };
  MenuRow fullscreen;
  fullscreen.label = "FULLSCREEN";
  MenuScreen page("GRAPHICS", {frame, dependent, fullscreen});
  page.set_apply([&] { applied = fps; });
  auto layout = LayoutNativeMenu(page, {}, false, Width);
  CHECK(layout.view.category == "CATEGORY");
  CHECK(layout.FooterButton(1000) == NavCommand::kApply);
  CHECK(layout.view.rows[1].value == "30 %");
  CHECK_FALSE(layout.view.rows[1].enabled);
  enabled = true;
  const auto available = LayoutNativeMenu(page, {}, false, Width);
  CHECK(available.view.rows[1].enabled);
  CHECK(available.view.rows != layout.view.rows);
  enabled = false;
  CHECK(layout.view.choice == 0);
  CHECK(layout.bar_start == 571 + 6 * 7);
  CHECK(layout.view.rows[0].label == "FRAME RATE");
  CHECK(layout.view.rows[0].value.starts_with("60   II—"));
  REQUIRE(layout.bar_end > layout.bar_start);
  page.SlideTo(1);
  layout = LayoutNativeMenu(page, {}, false, Width);
  CHECK(layout.view.choice == 2);
  CHECK(layout.view.rows[0].value.ends_with("165 FPS"));
  CHECK(layout.view.rows[0].value.find("—II   165") != std::string::npos);
  page.Handle(NavCommand::kLeft);
  CHECK(fps == 164);
  page.Handle(NavCommand::kDown);
  REQUIRE(page.focus() == 2);
  layout = LayoutNativeMenu(page, {}, false, Width);
  CHECK(layout.view.rows[0].label == "FRAME RATE  *");
  page.Handle(NavCommand::kApply);
  layout = LayoutNativeMenu(page, {}, false, Width);
  CHECK(layout.view.rows[0].label == "FRAME RATE");
}

TEST_CASE("The native list reaches every page row and both slots of every binding",
          "[native_options]") {
  namespace ui = fm4_static_recomp::ui;
  fm4_static_recomp::config::HostConfig config("unused.toml");
  const auto pages = std::array{
      ui::CreateGraphicsPage(config, {}), ui::CreateControlsPage(config, {}),
      ui::CreateMousePage(config, {}), ui::CreateGameplayPage(config),
      ui::CreateWheelPage(config), ui::CreateDevToolsPage({})};
  for (size_t tab = 0; tab < pages.size(); ++tab) {
    auto& screen = *pages[tab];
    CAPTURE(screen.title());
    CHECK(screen.title() == tabs[tab]);
    const auto& rows = screen.rows();
    std::vector<bool> seen(rows.size());
    const auto first = screen.focus();
    for (size_t index = 0; index < rows.size(); ++index) {
      const auto& row = rows[index];
      if (!row.is_enabled()) continue;
      CAPTURE(index, row.label);
      REQUIRE(screen.focus() == index);
      auto layout = LayoutNativeMenu(screen, {}, false, Width);
      REQUIRE(layout.first + layout.view.details.focus == index);
      CHECK(layout.view.can_apply == (tab != 5));
      const auto& dividers = layout.view.details.dividers;
      if ((tab == 0 || tab == 3) && !index) CHECK_FALSE(dividers.empty());
      CHECK_FALSE(layout.view.rows[layout.view.details.focus].help.empty());
      for (size_t i = 0; i < layout.view.rows.size() && layout.first + i < rows.size(); ++i) {
        const auto& source = rows[layout.first + i];
        const auto& visible = layout.view.rows[i];
        CHECK(visible.label.find(source.label) != std::string::npos);
        if (!source.heading) {
          CHECK_FALSE(visible.value.empty());
          CHECK(visible.enabled == source.is_enabled());
        }
        const bool divided = std::ranges::find(dividers, i) != dividers.end();
        CHECK(divided == (i > 0 && source.divider_above));
        seen[layout.first + i] = true;
      }
      if (row.slots && row.slots().size() == 1) {
        CHECK(layout.view.single);
        CHECK(layout.view.choice == 0);
      }
      if (row.slots && row.slots().size() == 2) {
        CHECK_FALSE(layout.view.single);
        for (size_t slot = 0; slot < 2; ++slot) {
          screen.SetSlot(slot);
          screen.Handle(NavCommand::kAccept);
          const auto entry = LayoutNativeMenu(screen, {}, true, Width);
          REQUIRE(entry.view.capturing);
          CHECK(entry.view.rows[entry.view.details.focus].value.find("[ PRESS A KEY ]") != std::string::npos);
          CHECK(entry.view.choice == slot * 2);
          screen.Handle(NavCommand::kBack);
          CHECK_FALSE(screen.capturing());
        }
      }
      screen.Handle(NavCommand::kDown);
    }
    CHECK(screen.focus() == first);
    CHECK(std::ranges::all_of(seen, [](bool visible) { return visible; }));
  }
}
}  // namespace
