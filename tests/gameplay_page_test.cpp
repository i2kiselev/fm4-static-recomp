// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <bit>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>

#include <rex/cvar.h>

#include "config/host_config.h"
#include "narrator_mute.h"
#include "quick_race_laps.h"
#include "quick_restart.h"
#include "ui/gameplay_page.h"
#include "ui/manufacturer_query.h"
#include "ui/hostui/menu.h"

REXCVAR_DEFINE_BOOL(fm4_skip_title_screen, false, "Forza Motorsport 4", "Test stand-in");

namespace {

namespace config = fm4_static_recomp::config;
namespace ui = fm4_static_recomp::ui;
using fm4_static_recomp::QuickRaceLaps;
using fm4_static_recomp::AutoRestart;
using fm4_static_recomp::ConfiguredAutoRestart;
using fm4_static_recomp::ConfiguredQuickRestartButton;
using fm4_static_recomp::QuickRaceLapsSetting;
using fm4_static_recomp::QuickRestartTap;
using fm4_static_recomp::hostui::MenuScreen;
using fm4_static_recomp::hostui::NavCommand;

struct Page {
  explicit Page(std::string_view text)
      : path(std::filesystem::temp_directory_path() / "fm4_gameplay_page_test.toml"),
        config(path) {
    ResetFlags();
    std::ofstream(path, std::ios::binary | std::ios::trunc) << text;
    REQUIRE(config.Load());
    screen = ui::CreateGameplayPage(config);
    REQUIRE(screen->SetFocus(0));
  }
  ~Page() {
    std::filesystem::remove(path);
    ResetFlags();
  }

  static void ResetFlags() {
    rex::cvar::ResetToDefault("fm4_quick_race_laps");
    rex::cvar::ResetToDefault("fm4_quick_race_grid_size");
    rex::cvar::ResetToDefault("fm4_quick_race_grid_position");
    rex::cvar::ResetToDefault("fm4_hide_online_items");
    rex::cvar::ResetToDefault("fm4_skip_title_screen");
    rex::cvar::SetFlagByName("fm4_mute_narrator", "false");
    rex::cvar::ResetToDefault("fm4_fast_post_race");
    ui::ApplySavedGameplaySettings(config::HostConfig({}));
    rex::cvar::SetFlagByName("fm4_quick_restart", "off");
    rex::cvar::SetFlagByName("fm4_quick_restart_trigger", "hold");
    rex::cvar::SetFlagByName("fm4_auto_restart_dirty_lap", "off");
  }

  std::string Value(size_t row = 0) const { return screen->rows()[row].value(); }
  // Moves the focus to `row` and steps its value.
  void Step(size_t row, NavCommand command) {
    REQUIRE(screen->SetFocus(row));
    screen->Handle(command);
  }
  std::string File() const {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
  }

  std::filesystem::path path;
  config::HostConfig config;
  std::unique_ptr<MenuScreen> screen;
};

}  // namespace

TEST_CASE("Narrator changes are drafted until apply and ON removes the saved mute", "[gameplay_page][narrator]") {
  Page page("");
  REQUIRE(page.screen->rows().size() == 8);
  CHECK(page.screen->rows()[1].label == "WORLD TOUR NARRATOR");
  CHECK(page.Value(1) == "ON");
  page.Step(1, NavCommand::kRight);
  CHECK(page.Value(1) == "MUTED");
  CHECK(rex::cvar::GetFlagByName("fm4_mute_narrator") == "false");
  CHECK(page.File().empty());
  page.screen->Handle(NavCommand::kApply);
  CHECK(rex::cvar::GetFlagByName("fm4_mute_narrator") == "true");
  CHECK(page.File() == "fm4_mute_narrator = true\n");
  page.Step(1, NavCommand::kAccept);
  CHECK(page.Value(1) == "ON");
  page.screen->Handle(NavCommand::kApply);
  CHECK(rex::cvar::GetFlagByName("fm4_mute_narrator") == "false");
  CHECK(page.File().find("fm4_mute_narrator") == std::string::npos);
}

TEST_CASE("Saved narrator mute reaches playback at startup and rejects invalid values", "[gameplay_page][narrator]") {
  {
    Page page("fm4_mute_narrator = true\n");
    ui::ApplySavedGameplaySettings(page.config);
    CHECK(page.Value(1) == "MUTED");
    CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  }
  Page page("fm4_mute_narrator = maybe\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(page.Value(1) == "ON");
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("A narrator launch option wins over the saved value", "[gameplay_page][narrator]") {
  Page page("fm4_mute_narrator = true\n");
  rex::cvar::ResetToDefault("fm4_mute_narrator");
  REQUIRE(rex::cvar::SetFlagFromCommandLine("fm4_mute_narrator", "false"));
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(page.Value(1) == "ON");
  CHECK_FALSE(page.screen->rows()[1].badge().empty());
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("Narrator drafts discard and arrows stop without clearing applied confirmation", "[gameplay_page][narrator]") {
  Page page("");
  page.Step(1, NavCommand::kLeft);
  CHECK(page.Value(1) == "ON");
  CHECK_FALSE(page.screen->rows()[1].unapplied());
  page.Step(1, NavCommand::kRight);
  CHECK(page.Value(1) == "MUTED");
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  auto reopened = ui::CreateGameplayPage(page.config);
  CHECK(reopened->rows()[1].value() == "ON");
  page.screen->Handle(NavCommand::kApply);
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  page.Step(1, NavCommand::kRight);
  CHECK(page.Value(1) == "MUTED");
  CHECK_FALSE(page.screen->rows()[1].unapplied());
  CHECK(page.screen->status().text == "SETTINGS SAVED AND APPLIED.");
  page.Step(1, NavCommand::kAccept);
  CHECK(page.Value(1) == "ON");
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("A failed gameplay save cannot change narrator playback", "[gameplay_page][narrator]") {
  Page page("");
  page.Step(1, NavCommand::kRight);
  REQUIRE(std::filesystem::remove(page.path));
  REQUIRE(std::filesystem::create_directory(page.path));
  page.screen->Handle(NavCommand::kApply);
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  CHECK(page.screen->rows()[1].unapplied());
  CHECK(page.screen->status().warning);
}

TEST_CASE("Narrator and online changes preserve saved laps", "[gameplay_page][narrator]") {
  Page page("fm4_quick_race_laps = 1\n");
  ui::ApplySavedGameplaySettings(page.config);
  page.Step(0, NavCommand::kLeft);
  page.Step(1, NavCommand::kRight);
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.config.Get("fm4_quick_race_laps") == "1");
  CHECK(page.config.Get("fm4_hide_online_items") == "false");
  CHECK(page.config.Get("fm4_mute_narrator") == "true");
  CHECK(QuickRaceLapsSetting() == 1);
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "false");
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("Race setup takes the setting on tracks with a Quick Race count", "[quick_race_laps]") {
  CHECK(QuickRaceLaps(3, 2, 0) == 3);
  CHECK(QuickRaceLaps(3, 2, 12) == 12);
  CHECK(QuickRaceLaps(5, 5, 1) == 1);
  CHECK(QuickRaceLaps(0, 2, 12) == 0);
  CHECK(QuickRaceLaps(4, 1, 12) == 4);
  CHECK(QuickRaceLaps(4, 0x22, 12) == 4);
}

TEST_CASE("Manufacturer NEW checks the current profile by car key", "[manufacturer_query]") {
  char sql[256] =
      "SELECT COUNT() FROM Data_Car WHERE MakeID=54 AND IsCarOnDisc(Id)=0 AND IsCarVisible(Id) "
      "AND IsDrivableCar(Id)=1 AND Id NOT IN  (SELECT rowid & 4294967295 FROM Profile2_ContentSeen "
      "WHERE (rowid >> 32)=1) ";
  const std::string original(sql);
  fm4_static_recomp::UseSeenCarKey({sql, original.size() + 1});
  CHECK(sql == original);
  fm4_static_recomp::UseSeenCarKey(sql);
  CHECK(std::string_view(sql) ==
        "SELECT COUNT() FROM Data_Car WHERE MakeID=54 AND IsCarOnDisc(Id)=0 AND IsCarVisible(Id) "
        "AND IsDrivableCar(Id)=1 AND NOT EXISTS (SELECT 1 FROM Profile2_ContentSeen "
        "WHERE rowid=4294967296+Data_Car.Id AND (rowid>>32)=1)");
}

TEST_CASE("Other content types retain their original lookup", "[manufacturer_query]") {
  char sql[256] = "Id NOT IN  (SELECT rowid & 4294967295 FROM Profile0_ContentSeen "
                  "WHERE (rowid >> 32)=2) ";
  const std::string original(sql);
  fm4_static_recomp::UseSeenCarKey(sql);
  CHECK(sql == original);
}

TEST_CASE("Only Race Settings offers the Quick Race lap spinner", "[gameplay_page]") {
  Page page("");
  CHECK(page.screen->title() == "GAMEPLAY");
  for (const auto& row : page.screen->rows()) CHECK(row.label != "QUICK RACE LAPS");
  page.screen = ui::CreateRaceSettingsPage(page.config);
  CHECK(page.screen->title() == "RACE SETTINGS");
  REQUIRE(page.screen->rows().size() == 3);
  CHECK(page.screen->rows()[0].label == "QUICK RACE LAPS");
  CHECK(page.screen->rows()[0].description.find("10 laps") != std::string::npos);
  CHECK(page.Value() == "DEFAULT");
  page.screen->Handle(NavCommand::kLeft);
  CHECK(page.Value() == "DEFAULT");
  for (int i = 1; i <= 99; ++i) {
    page.screen->Handle(NavCommand::kRight);
    CHECK(page.Value() == std::to_string(i));
  }
  page.screen->Handle(NavCommand::kRight);
  CHECK(page.Value() == "99");
  CHECK(QuickRaceLapsSetting() == 0);
  CHECK(page.screen->Handle(NavCommand::kAccept) == MenuScreen::Result::kBack);
  CHECK(page.File() == "fm4_quick_race_laps = 99\n");
  CHECK(QuickRaceLapsSetting() == 99);
}

TEST_CASE("Quick Race grid counts include the player and preserve restricted fields", "[grid_size]") {
  using fm4_static_recomp::QuickRaceOpponents;
  CHECK(QuickRaceOpponents(11, 5, false, 0) == 11);
  CHECK(QuickRaceOpponents(11, 5, false, 1) == 11);
  CHECK(QuickRaceOpponents(11, 5, false, 17) == 11);
  CHECK(QuickRaceOpponents(11, 5, true, 16) == 11);
  CHECK(QuickRaceOpponents(11, 5, true, 2) == 11);
  CHECK(QuickRaceOpponents(7, 5, false, 16) == 7);
  CHECK(QuickRaceOpponents(0, 5, false, 16) == 0);
  for (int cars = 2; cars <= 16; ++cars) {
    CHECK(QuickRaceOpponents(11, 5, false, cars) == cars - 1);
  }
  for (unsigned mode = 0; mode <= 0x23; ++mode) {
    if (mode != 5) CHECK(QuickRaceOpponents(11, mode, false, 16) == 11);
  }
}

TEST_CASE("Race Settings saves grid and laps together and restores the original grid", "[gameplay_page][grid_size]") {
  Page page("");
  for (const auto& row : page.screen->rows()) CHECK(row.label != "GRID SIZE");
  page.screen = ui::CreateRaceSettingsPage(page.config);
  REQUIRE(page.screen->rows().size() == 3);
  CHECK(page.screen->rows()[1].label == "GRID SIZE");
  page.Step(0, NavCommand::kRight);
  page.Step(1, NavCommand::kLeft);
  CHECK(page.Value(1) == "DEFAULT");
  for (int cars = 2; cars <= 16; ++cars) {
    page.screen->Handle(NavCommand::kRight);
    CHECK(page.Value(1) == std::to_string(cars));
  }
  page.screen->Handle(NavCommand::kRight);
  CHECK(page.Value(1) == "16");
  CHECK(fm4_static_recomp::QuickRaceGridSizeSetting() == 0);
  CHECK(page.screen->Handle(NavCommand::kAccept) == MenuScreen::Result::kBack);
  CHECK(page.config.Get("fm4_quick_race_grid_size") == "16");
  CHECK(fm4_static_recomp::QuickRaceGridSizeSetting() == 16);
  page.screen = ui::CreateRaceSettingsPage(page.config);
  CHECK(page.Value(1) == "16");
  REQUIRE(page.screen->SetFocus(1));
  for (int i = 0; i < 15; ++i) page.screen->Handle(NavCommand::kLeft);
  CHECK(page.Value(1) == "DEFAULT");
  CHECK(page.screen->Handle(NavCommand::kAccept) == MenuScreen::Result::kBack);
  CHECK(page.File() == "fm4_quick_race_laps = 1\n");
  CHECK(fm4_static_recomp::QuickRaceGridSizeSetting() == 0);
}

TEST_CASE("Grid size loads the saved count", "[gameplay_page][grid_size]") {
  Page page("fm4_quick_race_grid_size = 8\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(fm4_static_recomp::QuickRaceGridSizeSetting() == 8);
}

TEST_CASE("Grid size respects the launch option and cancel", "[gameplay_page][grid_size]") {
  Page page("fm4_quick_race_grid_size = 8\n");
  REQUIRE(rex::cvar::SetFlagFromCommandLine("fm4_quick_race_grid_size", "14"));
  ui::ApplySavedGameplaySettings(page.config);
  page.screen = ui::CreateRaceSettingsPage(page.config);
  CHECK(page.Value(1) == "14");
  CHECK_FALSE(page.screen->rows()[1].badge().empty());
  page.Step(1, NavCommand::kLeft);
  CHECK(page.screen->Handle(NavCommand::kBack) == MenuScreen::Result::kBack);
  CHECK(page.File() == "fm4_quick_race_grid_size = 8\n");
  CHECK(fm4_static_recomp::QuickRaceGridSizeSetting() == 14);
}

TEST_CASE("Invalid grid sizes leave Race Settings at DEFAULT", "[gameplay_page][grid_size]") {
  for (const std::string value : {"-1", "1", "17", "5x"}) {
    Page page("fm4_quick_race_grid_size = " + value + "\n");
    ui::ApplySavedGameplaySettings(page.config);
    page.screen = ui::CreateRaceSettingsPage(page.config);
    CHECK(page.Value(1) == "DEFAULT");
    CHECK(fm4_static_recomp::QuickRaceGridSizeSetting() == 0);
  }
}

TEST_CASE("Quick Race starting places use the final field", "[grid_position]") {
  using fm4_static_recomp::QuickRaceGridPosition;
  for (int cars = 2; cars <= 16; ++cars) {
    CHECK(QuickRaceGridPosition(0, cars, 5, 1) == 0);
    CHECK(QuickRaceGridPosition(-2, cars, 5, 1) == -2);
    for (int position = 1; position <= 16; ++position) {
      CHECK(QuickRaceGridPosition(position, cars, 5, 1) == (position > cars ? cars : position));
    }
    for (int i = 0; i < 32; ++i) {
      const int random = QuickRaceGridPosition(-1, cars, 5, 1);
      CHECK(random >= 1);
      CHECK(random <= cars);
    }
  }
  CHECK(QuickRaceGridPosition(1, 12, 5, 5) == 0);
  CHECK(QuickRaceGridPosition(-2, 12, 5, 5) == 0);
  for (unsigned mode = 0; mode <= 0x23; ++mode) {
    if (mode != 5) {
      CHECK(QuickRaceGridPosition(-1, 12, mode, 1) == 0);
      CHECK(QuickRaceGridPosition(-2, 12, mode, 1) == 0);
    }
  }
  for (int cars : {0, 1, 17}) {
    CHECK(QuickRaceGridPosition(-2, cars, 5, 1) == 0);
    CHECK(QuickRaceGridPosition(-1, cars, 5, 1) == 0);
    CHECK(QuickRaceGridPosition(1, cars, 5, 1) == 0);
  }
}

TEST_CASE("REVERSE keeps the whole grid in ascending PI order across restarts", "[grid_position]") {
  using Entry = std::array<uint32_t, 3>;
  auto pi = [](float value) { return std::byteswap(std::bit_cast<uint32_t>(value)); };
  const Entry fast{1, pi(355), 11};
  const Entry tied{2, pi(355), 12};
  const Entry middle{3, pi(320.5f), 13};
  const Entry slow{4, pi(320), 14};
  std::array grid{fast, tied, middle, slow};
  const std::array expected{slow, middle, fast, tied};
  for (int start = 0; start < 2; ++start) {
    fm4_static_recomp::SortQuickRaceGridByPi(reinterpret_cast<uint8_t*>(grid.data()), grid.size());
    CHECK(grid == expected);
  }
}

TEST_CASE("REVERSE respects command line and cancellation",
          "[gameplay_page][grid_position]") {
  Page page("fm4_quick_race_grid_position = 3\n");
  REQUIRE(rex::cvar::SetFlagFromCommandLine("fm4_quick_race_grid_position", "-2"));
  ui::ApplySavedGameplaySettings(page.config);
  page.screen = ui::CreateRaceSettingsPage(page.config);
  CHECK(page.Value(2) == "REVERSE");
  CHECK_FALSE(page.screen->rows()[2].badge().empty());
  page.Step(2, NavCommand::kLeft);
  CHECK(page.Value(2) == "DEFAULT");
  CHECK(page.screen->Handle(NavCommand::kBack) == MenuScreen::Result::kBack);
  CHECK(page.File() == "fm4_quick_race_grid_position = 3\n");
  CHECK(fm4_static_recomp::QuickRaceGridPositionSetting() == -2);
}

TEST_CASE("REVERSE saves and follows grid changes", "[gameplay_page][grid_position]") {
  Page page("");
  page.screen = ui::CreateRaceSettingsPage(page.config);
  page.Step(2, NavCommand::kRight);
  page.Step(1, NavCommand::kRight);
  CHECK(page.Value(2) == "REVERSE");
  CHECK(page.screen->Handle(NavCommand::kAccept) == MenuScreen::Result::kBack);
  CHECK(page.config.Get("fm4_quick_race_grid_position") == "-2");
  CHECK(fm4_static_recomp::QuickRaceGridPositionSetting() == -2);
}

TEST_CASE("Grid position follows the drafted size and saves the last available place",
          "[gameplay_page][grid_position]") {
  Page page("");
  for (const auto& row : page.screen->rows()) CHECK(row.label != "GRID POSITION");
  page.screen = ui::CreateRaceSettingsPage(page.config);
  REQUIRE(page.screen->rows().size() == 3);
  CHECK(page.screen->rows()[2].label == "GRID POSITION");
  page.Step(2, NavCommand::kLeft);
  CHECK(page.Value(2) == "DEFAULT");
  page.Step(2, NavCommand::kRight);
  CHECK(page.Value(2) == "REVERSE");
  page.Step(2, NavCommand::kRight);
  CHECK(page.Value(2) == "RANDOM");
  for (int position = 1; position <= 12; ++position) {
    page.Step(2, NavCommand::kRight);
    CHECK(page.Value(2) == std::to_string(position));
  }
  page.Step(2, NavCommand::kRight);
  CHECK(page.Value(2) == "12");
  CHECK(page.screen->rows()[2].spinner_position() == 2);
  page.Step(1, NavCommand::kRight);
  CHECK(page.Value(2) == "2");
  page.Step(1, NavCommand::kRight);
  CHECK(page.Value(2) == "2");
  for (int i = 3; i < 16; ++i) page.Step(1, NavCommand::kRight);
  for (int i = 2; i < 16; ++i) page.Step(2, NavCommand::kRight);
  CHECK(page.Value(2) == "16");
  page.Step(1, NavCommand::kLeft);
  CHECK(page.Value(2) == "15");
  CHECK(fm4_static_recomp::QuickRaceGridPositionSetting() == 0);
  CHECK(page.screen->Handle(NavCommand::kAccept) == MenuScreen::Result::kBack);
  CHECK(page.config.Get("fm4_quick_race_grid_position") == "15");
  CHECK(page.config.Get("fm4_quick_race_grid_size") == "15");
  CHECK(fm4_static_recomp::QuickRaceGridPositionSetting() == 15);
}

TEST_CASE("Random starts survive size changes and DEFAULT removes only grid position",
          "[gameplay_page][grid_position]") {
  Page page("fm4_quick_race_grid_position = -1\nfm4_quick_race_laps = 5\n");
  ui::ApplySavedGameplaySettings(page.config);
  page.screen = ui::CreateRaceSettingsPage(page.config);
  CHECK(page.Value(2) == "RANDOM");
  page.Step(1, NavCommand::kRight);
  CHECK(page.Value(2) == "RANDOM");
  page.Step(2, NavCommand::kRight);
  CHECK(page.Value(2) == "1");
  page.Step(2, NavCommand::kLeft);
  CHECK(page.Value(2) == "RANDOM");
  page.Step(2, NavCommand::kLeft);
  CHECK(page.Value(2) == "REVERSE");
  page.Step(2, NavCommand::kLeft);
  CHECK(page.Value(2) == "DEFAULT");
  CHECK(page.screen->Handle(NavCommand::kAccept) == MenuScreen::Result::kBack);
  CHECK_FALSE(page.config.Get("fm4_quick_race_grid_position"));
  CHECK(page.config.Get("fm4_quick_race_grid_size") == "2");
  CHECK(page.config.Get("fm4_quick_race_laps") == "5");
  CHECK(fm4_static_recomp::QuickRaceGridPositionSetting() == 0);
}

TEST_CASE("Grid position honours launch overrides and cancels without changing the saved grid",
          "[gameplay_page][grid_position]") {
  Page page("fm4_quick_race_grid_position = 3\n");
  REQUIRE(rex::cvar::SetFlagFromCommandLine("fm4_quick_race_grid_position", "16"));
  ui::ApplySavedGameplaySettings(page.config);
  page.screen = ui::CreateRaceSettingsPage(page.config);
  CHECK(page.Value(2) == "12");
  CHECK_FALSE(page.screen->rows()[2].badge().empty());
  page.Step(1, NavCommand::kLeft);
  page.Step(2, NavCommand::kRight);
  CHECK_FALSE(page.screen->rows()[2].unapplied());
  page.Step(1, NavCommand::kRight);
  CHECK(page.Value(2) == "2");
  CHECK(page.screen->Handle(NavCommand::kBack) == MenuScreen::Result::kBack);
  CHECK(page.File() == "fm4_quick_race_grid_position = 3\n");
  CHECK(fm4_static_recomp::QuickRaceGridPositionSetting() == 16);
}

TEST_CASE("Invalid grid positions leave Race Settings at DEFAULT", "[gameplay_page][grid_position]") {
  for (const std::string value : {"-3", "17", "5x"}) {
    Page page("fm4_quick_race_grid_position = " + value + "\n");
    ui::ApplySavedGameplaySettings(page.config);
    page.screen = ui::CreateRaceSettingsPage(page.config);
    CHECK(page.Value(2) == "DEFAULT");
    CHECK(fm4_static_recomp::QuickRaceGridPositionSetting() == 0);
  }
}

TEST_CASE("Cancel keeps saved laps and DEFAULT restores the track count immediately", "[gameplay_page]") {
  Page page("fm4_mute_narrator = true\nfm4_quick_race_laps = 1\n");
  ui::ApplySavedGameplaySettings(page.config);
  page.screen = ui::CreateRaceSettingsPage(page.config);
  CHECK(page.Value() == "1");
  page.screen->Handle(NavCommand::kLeft);
  CHECK(page.Value() == "DEFAULT");
  CHECK(page.screen->Handle(NavCommand::kBack) == MenuScreen::Result::kBack);
  CHECK(page.screen->prompt() == MenuScreen::Prompt::kNone);
  CHECK(page.File() == "fm4_mute_narrator = true\nfm4_quick_race_laps = 1\n");
  CHECK(QuickRaceLapsSetting() == 1);
  page.screen = ui::CreateRaceSettingsPage(page.config);
  CHECK(page.Value() == "1");
  page.screen->Handle(NavCommand::kLeft);
  CHECK(page.screen->Handle(NavCommand::kAccept) == MenuScreen::Result::kBack);
  CHECK(page.File() == "fm4_mute_narrator = true\n");
  CHECK(QuickRaceLapsSetting() == 0);
}

TEST_CASE("Race Settings opens on the launch value and cancellation preserves the file", "[gameplay_page]") {
  Page page("fm4_quick_race_laps = 8\n");
  REQUIRE(rex::cvar::SetFlagFromCommandLine("fm4_quick_race_laps", "20"));
  ui::ApplySavedGameplaySettings(page.config);
  page.screen = ui::CreateRaceSettingsPage(page.config);
  CHECK(page.Value() == "20");
  CHECK_FALSE(page.screen->rows()[0].badge().empty());
  page.screen->Handle(NavCommand::kRight);
  CHECK(page.screen->Handle(NavCommand::kBack) == MenuScreen::Result::kBack);
  CHECK(page.File() == "fm4_quick_race_laps = 8\n");
  CHECK(QuickRaceLapsSetting() == 20);
}

TEST_CASE("Failed Race Settings saves stay open with the draft intact", "[gameplay_page]") {
  Page page("");
  page.screen = ui::CreateRaceSettingsPage(page.config);
  page.screen->Handle(NavCommand::kRight);
  REQUIRE(std::filesystem::remove(page.path));
  REQUIRE(std::filesystem::create_directory(page.path));
  CHECK(page.screen->Handle(NavCommand::kAccept) == MenuScreen::Result::kChanged);
  CHECK(page.Value() == "1");
  CHECK(page.screen->status().warning);
  CHECK(QuickRaceLapsSetting() == 0);
  CHECK_FALSE(page.config.Get("fm4_quick_race_laps"));
  REQUIRE(std::filesystem::remove(page.path));
  CHECK(page.screen->Handle(NavCommand::kAccept) == MenuScreen::Result::kBack);
  CHECK(page.File() == "fm4_quick_race_laps = 1\n");
}

TEST_CASE("A saved count out of range is ignored", "[gameplay_page]") {
  Page page("fm4_quick_race_laps = 150\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(QuickRaceLapsSetting() == 0);
}

TEST_CASE("ONLINE MENU ITEMS defaults to HIDDEN and saves SHOWN",
          "[gameplay_page]") {
  Page page("");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(page.screen->rows()[0].label == "ONLINE MENU ITEMS");
  REQUIRE(page.Value(0) == "HIDDEN");
  page.Step(0, NavCommand::kLeft);
  CHECK(page.Value(0) == "SHOWN");
  CHECK(page.screen->rows()[0].unapplied());
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "true");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_hide_online_items = false\n");
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "false");
  page.Step(0, NavCommand::kAccept);
  CHECK(page.Value(0) == "HIDDEN");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File().find("fm4_hide_online_items") == std::string::npos);
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "true");
}

TEST_CASE("A saved online items setting is applied at startup, a bad one ignored",
          "[gameplay_page]") {
  {
    Page page("fm4_hide_online_items = false\n");
    ui::ApplySavedGameplaySettings(page.config);
    CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "false");
    CHECK(page.Value(0) == "SHOWN");
  }
  Page page("fm4_hide_online_items = sometimes\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "true");
}

TEST_CASE("Leaving online menu changes unapplied keeps saved and active settings", "[gameplay_page]") {
  Page page("fm4_hide_online_items = false\n");
  ui::ApplySavedGameplaySettings(page.config);
  REQUIRE_FALSE(page.screen->rows().empty());
  REQUIRE(page.screen->rows()[0].label == "ONLINE MENU ITEMS");
  REQUIRE(page.screen->SetFocus(0));
  page.screen->Handle(NavCommand::kRight);
  CHECK(page.screen->rows()[0].value() == "HIDDEN");
  CHECK(page.screen->rows()[0].unapplied());
  CHECK(page.File() == "fm4_hide_online_items = false\n");
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "false");
  auto reopened = ui::CreateGameplayPage(page.config);
  CHECK(reopened->rows()[0].value() == "SHOWN");
}

TEST_CASE("Online menu arrows stop at endpoints and accept cycles", "[gameplay_page]") {
  Page page("");
  page.Step(0, NavCommand::kRight);
  CHECK(page.Value(0) == "HIDDEN");
  page.Step(0, NavCommand::kLeft);
  CHECK(page.Value(0) == "SHOWN");
  page.Step(0, NavCommand::kLeft);
  CHECK(page.Value(0) == "SHOWN");
  page.Step(0, NavCommand::kAccept);
  CHECK(page.Value(0) == "HIDDEN");
}

TEST_CASE("FAST POST-RACE steps OFF, GLOBE, GLOBE + XP BARS and saves on apply", "[gameplay_page]") {
  Page page("");
  CHECK(page.screen->rows()[2].label == "FAST POST-RACE");
  CHECK(page.Value(2) == "OFF");
  page.Step(2, NavCommand::kLeft);
  CHECK(page.Value(2) == "OFF");
  CHECK_FALSE(page.screen->rows()[2].unapplied());
  page.Step(2, NavCommand::kRight);
  CHECK(page.Value(2) == "GLOBE");
  CHECK(page.screen->rows()[2].unapplied());
  CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "off");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_fast_post_race = globe\n");
  CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "globe");
  page.Step(2, NavCommand::kRight);
  page.Step(2, NavCommand::kRight);
  CHECK(page.Value(2) == "GLOBE + XP BARS");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_fast_post_race = all\n");
  CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "all");
}

TEST_CASE("Both fast modes lock the narrator to MUTED without overwriting the preference",
          "[gameplay_page][narrator]") {
  Page page("");
  const auto& narrator = page.screen->rows()[1];
  page.Step(2, NavCommand::kRight);
  CHECK(page.Value(1) == "MUTED");
  CHECK_FALSE(narrator.is_enabled());
  CHECK_FALSE(page.screen->SetFocus(1));
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  auto reopened = ui::CreateGameplayPage(page.config);
  CHECK(reopened->rows()[1].value() == "ON");
  CHECK(reopened->rows()[1].is_enabled());
  page.screen->Handle(NavCommand::kApply);
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0));
  page.Step(2, NavCommand::kRight);
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.Value(1) == "MUTED");
  CHECK_FALSE(narrator.is_enabled());
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  CHECK_FALSE(page.config.Get("fm4_mute_narrator"));
  page.Step(2, NavCommand::kAccept);
  CHECK(page.Value(1) == "ON");
  CHECK(narrator.is_enabled());
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  page.screen->Handle(NavCommand::kApply);
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("Disabling fast playback keeps a saved narrator mute", "[gameplay_page][narrator]") {
  Page page("fm4_fast_post_race = globe\nfm4_mute_narrator = true\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK_FALSE(page.screen->rows()[1].is_enabled());
  page.Step(2, NavCommand::kLeft);
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.screen->rows()[1].is_enabled());
  CHECK(page.Value(1) == "MUTED");
  CHECK(page.config.Get("fm4_mute_narrator") == "true");
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("FAST POST-RACE OFF removes the saved value", "[gameplay_page]") {
  Page page("fm4_fast_post_race = globe\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "globe");
  CHECK(page.Value(2) == "GLOBE");
  page.Step(2, NavCommand::kLeft);
  CHECK(page.Value(2) == "OFF");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File().find("fm4_fast_post_race") == std::string::npos);
  CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "off");
}

TEST_CASE("A saved FAST POST-RACE is applied at startup, a bad one ignored", "[gameplay_page]") {
  {
    Page page("fm4_fast_post_race = all\n");
    ui::ApplySavedGameplaySettings(page.config);
    CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "all");
    CHECK(page.Value(2) == "GLOBE + XP BARS");
  }
  Page page("fm4_fast_post_race = fastest\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "off");
}

TEST_CASE("FAST POST-RACE arrows stop at the ends, accept cycles, and the guest's threads get the applied value",
          "[gameplay_page]") {
  Page page("");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(ui::FastPostRaceMode() == 0);
  page.Step(2, NavCommand::kLeft);
  CHECK(page.Value(2) == "OFF");
  CHECK_FALSE(page.screen->rows()[2].unapplied());
  page.Step(2, NavCommand::kAccept);
  CHECK(page.Value(2) == "GLOBE");
  page.Step(2, NavCommand::kAccept);
  CHECK(page.Value(2) == "GLOBE + XP BARS");
  page.Step(2, NavCommand::kRight);
  CHECK(page.Value(2) == "GLOBE + XP BARS");
  page.Step(2, NavCommand::kAccept);
  CHECK(page.Value(2) == "OFF");
  page.Step(2, NavCommand::kAccept);
  page.Step(2, NavCommand::kAccept);
  page.screen->Handle(NavCommand::kApply);
  CHECK(ui::FastPostRaceMode() == 2);
  page.Step(2, NavCommand::kLeft);
  page.screen->Handle(NavCommand::kApply);
  CHECK(ui::FastPostRaceMode() == 1);
  page.Step(2, NavCommand::kLeft);
  page.screen->Handle(NavCommand::kApply);
  CHECK(ui::FastPostRaceMode() == 0);
}

TEST_CASE("A saved FAST POST-RACE sets what the guest's threads get, a bad one leaves it off",
          "[gameplay_page]") {
  {
    Page page("fm4_fast_post_race = globe\n");
    ui::ApplySavedGameplaySettings(page.config);
    CHECK(ui::FastPostRaceMode() == 1);
    CHECK(page.Value(1) == "MUTED");
    CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  }
  Page page("fm4_fast_post_race = fastest\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(ui::FastPostRaceMode() == 0);
}

TEST_CASE("A FAST POST-RACE launch option wins over the saved value", "[gameplay_page]") {
  Page page("fm4_fast_post_race = globe\n");
  rex::cvar::ResetToDefault("fm4_fast_post_race");
  REQUIRE(rex::cvar::SetFlagFromCommandLine("fm4_fast_post_race", "all"));
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "all");
  CHECK(ui::FastPostRaceMode() == 2);
  CHECK(page.Value(2) == "GLOBE + XP BARS");
  CHECK_FALSE(page.screen->rows()[2].badge().empty());
  CHECK(page.Value(1) == "MUTED");
  CHECK_FALSE(page.screen->rows()[1].is_enabled());
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("QUICK RESTART is off by default, its button and trigger greyed out", "[gameplay_page]") {
  Page page("");
  const auto& rows = page.screen->rows();
  CHECK(rows[3].label == "QUICK RESTART");
  CHECK(rows[4].label == "QUICK RESTART BUTTON");
  CHECK(rows[5].label == "QUICK RESTART TRIGGER");
  CHECK(page.Value(3) == "OFF");
  CHECK(page.Value(4) == "D-PAD LEFT");
  CHECK(page.Value(5) == "HOLD");
  CHECK_FALSE(rows[4].is_enabled());
  CHECK_FALSE(rows[5].is_enabled());
  CHECK(ConfiguredQuickRestartButton() == 0);
}

TEST_CASE("QUICK RESTART switched on saves its button and applies at once", "[gameplay_page]") {
  Page page("");
  page.Step(3, NavCommand::kRight);
  CHECK(page.Value(3) == "ON");
  CHECK(page.screen->rows()[3].unapplied());
  CHECK(ConfiguredQuickRestartButton() == 0);
  page.Step(4, NavCommand::kRight);
  CHECK(page.Value(4) == "D-PAD RIGHT");
  page.Step(4, NavCommand::kAccept);
  CHECK(page.Value(4) == "D-PAD LEFT");
  page.Step(5, NavCommand::kRight);
  CHECK(page.Value(5) == "TAP");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_quick_restart = \"dpad_left\"\nfm4_quick_restart_trigger = \"tap\"\n");
  CHECK(ConfiguredQuickRestartButton() == 0x0004);
  CHECK(QuickRestartTap());
}

TEST_CASE("QUICK RESTART switched off keeps the button for next time", "[gameplay_page]") {
  Page page("fm4_quick_restart = \"dpad_right\"\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(ConfiguredQuickRestartButton() == 0x0008);
  CHECK(page.Value(3) == "ON");
  page.Step(3, NavCommand::kLeft);
  CHECK(page.Value(3) == "OFF");
  CHECK(page.Value(4) == "D-PAD RIGHT");
  page.screen->Handle(NavCommand::kApply);
  CHECK(ConfiguredQuickRestartButton() == 0);
  page.Step(3, NavCommand::kRight);
  CHECK(page.Value(4) == "D-PAD RIGHT");
}

TEST_CASE("A saved QUICK RESTART button other than the D-pad sides is ignored", "[gameplay_page]") {
  Page page("fm4_quick_restart = \"x\"\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(ConfiguredQuickRestartButton() == 0);
  CHECK(page.Value(3) == "OFF");
}

TEST_CASE("AUTO RESTART ON DIRTY LAP is off by default and greyed out until QUICK RESTART is on",
          "[gameplay_page]") {
  Page page("");
  const auto& rows = page.screen->rows();
  CHECK(rows[6].label == "AUTO RESTART ON DIRTY LAP");
  CHECK(page.Value(6) == "OFF");
  CHECK_FALSE(rows[6].is_enabled());
  CHECK_FALSE(page.screen->SetFocus(6));  // greyed out: it can't be selected
  page.Step(3, NavCommand::kRight);  // QUICK RESTART on
  CHECK(rows[6].is_enabled());
  page.Step(6, NavCommand::kRight);
  CHECK(page.Value(6) == "HOT LAP");
  CHECK(rows[6].unapplied());
  CHECK(ConfiguredAutoRestart() == AutoRestart::kOff);
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() ==
        "fm4_auto_restart_dirty_lap = \"hot_lap\"\nfm4_quick_restart = \"dpad_left\"\n");
  CHECK(ConfiguredAutoRestart() == AutoRestart::kHotLap);
  page.Step(3, NavCommand::kLeft);  // QUICK RESTART off again: greyed out, its value kept
  CHECK_FALSE(rows[6].is_enabled());
  CHECK(page.Value(6) == "HOT LAP");
}

TEST_CASE("AUTO RESTART ON DIRTY LAP goes through HOT LAP, RACES and both", "[gameplay_page]") {
  Page page("fm4_quick_restart = \"dpad_left\"\n");
  ui::ApplySavedGameplaySettings(page.config);
  page.Step(6, NavCommand::kRight);
  CHECK(page.Value(6) == "HOT LAP");
  page.Step(6, NavCommand::kRight);
  CHECK(page.Value(6) == "RACES");
  page.Step(6, NavCommand::kRight);
  CHECK(page.Value(6) == "HOT LAP + RACES");
  page.screen->Handle(NavCommand::kApply);
  CHECK(ConfiguredAutoRestart() == AutoRestart::kAll);
  page.Step(6, NavCommand::kLeft);
  CHECK(page.Value(6) == "RACES");
}

TEST_CASE("A saved AUTO RESTART is applied at startup, a bad one ignored", "[gameplay_page]") {
  {
    Page page("fm4_auto_restart_dirty_lap = \"races\"\n");
    ui::ApplySavedGameplaySettings(page.config);
    CHECK(ConfiguredAutoRestart() == AutoRestart::kRaces);
    CHECK(page.Value(6) == "RACES");
  }
  Page page("fm4_auto_restart_dirty_lap = \"often\"\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(ConfiguredAutoRestart() == AutoRestart::kOff);
  CHECK(page.Value(6) == "OFF");
}

TEST_CASE("QUICK RESTART rows: the arrows stop at the ends and accept cycles", "[gameplay_page]") {
  Page page("");
  REQUIRE(page.screen->rows()[3].label == "QUICK RESTART");
  REQUIRE(page.screen->rows()[4].label == "QUICK RESTART BUTTON");
  REQUIRE(page.screen->rows()[5].label == "QUICK RESTART TRIGGER");
  REQUIRE(page.screen->rows()[6].label == "AUTO RESTART ON DIRTY LAP");
  page.Step(3, NavCommand::kLeft);
  CHECK(page.Value(3) == "OFF");
  CHECK_FALSE(page.screen->rows()[3].unapplied());
  page.Step(3, NavCommand::kAccept);
  CHECK(page.Value(3) == "ON");
  page.Step(3, NavCommand::kRight);
  CHECK(page.Value(3) == "ON");
  page.Step(3, NavCommand::kAccept);
  CHECK(page.Value(3) == "OFF");
  page.Step(3, NavCommand::kRight);
  CHECK(page.Value(3) == "ON");

  CHECK(page.Value(4) == "D-PAD LEFT");
  page.Step(4, NavCommand::kLeft);
  CHECK(page.Value(4) == "D-PAD LEFT");
  page.Step(4, NavCommand::kAccept);
  CHECK(page.Value(4) == "D-PAD RIGHT");
  page.Step(4, NavCommand::kRight);
  CHECK(page.Value(4) == "D-PAD RIGHT");
  page.Step(4, NavCommand::kAccept);
  CHECK(page.Value(4) == "D-PAD LEFT");
  page.Step(4, NavCommand::kRight);
  CHECK(page.Value(4) == "D-PAD RIGHT");

  page.Step(5, NavCommand::kLeft);
  CHECK(page.Value(5) == "HOLD");
  page.Step(5, NavCommand::kAccept);
  CHECK(page.Value(5) == "TAP");
  page.Step(5, NavCommand::kRight);
  CHECK(page.Value(5) == "TAP");
  page.Step(5, NavCommand::kAccept);
  CHECK(page.Value(5) == "HOLD");

  page.Step(6, NavCommand::kLeft);
  CHECK(page.Value(6) == "OFF");
  page.Step(6, NavCommand::kAccept);
  CHECK(page.Value(6) == "HOT LAP");
  page.Step(6, NavCommand::kAccept);
  CHECK(page.Value(6) == "RACES");
  page.Step(6, NavCommand::kRight);
  CHECK(page.Value(6) == "HOT LAP + RACES");
  page.Step(6, NavCommand::kRight);
  CHECK(page.Value(6) == "HOT LAP + RACES");
  page.Step(6, NavCommand::kAccept);
  CHECK(page.Value(6) == "OFF");

  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_quick_restart = \"dpad_right\"\n");
  CHECK(ConfiguredQuickRestartButton() == 0x0008);
  CHECK_FALSE(QuickRestartTap());
  CHECK(ConfiguredAutoRestart() == AutoRestart::kOff);
}

TEST_CASE("START ON THE MAIN MENU drafts and saves for the next start", "[gameplay_page][skip_title]") {
  Page page("");
  REQUIRE(page.screen->rows()[7].label == "START ON THE MAIN MENU");
  CHECK(page.Value(7) == "OFF");
  page.Step(7, NavCommand::kLeft);
  CHECK_FALSE(page.screen->rows()[7].unapplied());
  page.Step(7, NavCommand::kAccept);
  CHECK(page.Value(7) == "ON");
  CHECK(page.File().empty());
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "false");
  page.Step(7, NavCommand::kRight);
  CHECK(page.Value(7) == "ON");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_skip_title_screen = true\n");
  CHECK_FALSE(page.screen->rows()[7].unapplied());
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "false");
  auto reopened = ui::CreateGameplayPage(page.config);
  CHECK(reopened->rows()[7].value() == "ON");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "true");
  page.Step(7, NavCommand::kAccept);
  CHECK(page.Value(7) == "OFF");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_skip_title_screen = false\n");
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "true");
  rex::cvar::ResetToDefault("fm4_skip_title_screen");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "false");
}

TEST_CASE("The title launch override never replaces the saved preference", "[gameplay_page][skip_title]") {
  Page page("fm4_skip_title_screen = true\n");
  REQUIRE(rex::cvar::SetFlagFromCommandLine("fm4_skip_title_screen", "false"));
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "false");
  CHECK(page.Value(7) == "ON");
  CHECK_FALSE(page.screen->rows()[7].badge().empty());
  page.Step(7, NavCommand::kLeft);
  page.Step(7, NavCommand::kRight);
  CHECK_FALSE(page.screen->rows()[7].unapplied());
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_skip_title_screen = true\n");
  rex::cvar::ResetToDefault("fm4_skip_title_screen");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "true");
}

TEST_CASE("An unsaved title launch override can be saved for future starts", "[gameplay_page][skip_title]") {
  Page page("");
  REQUIRE(rex::cvar::SetFlagFromCommandLine("fm4_skip_title_screen", "true"));
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(page.Value(7) == "OFF");
  page.Step(7, NavCommand::kAccept);
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_skip_title_screen = true\n");
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "true");
}

TEST_CASE("Title preference discards and ignores malformed saved values", "[gameplay_page][skip_title]") {
  Page page("fm4_skip_title_screen = maybe\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(page.Value(7) == "OFF");
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "false");
  page.Step(7, NavCommand::kLeft);
  CHECK_FALSE(page.screen->rows()[7].unapplied());
  page.Step(7, NavCommand::kRight);
  CHECK(page.Value(7) == "ON");
  auto reopened = ui::CreateGameplayPage(page.config);
  CHECK(reopened->rows()[7].value() == "OFF");
  CHECK(page.File() == "fm4_skip_title_screen = maybe\n");
}

TEST_CASE("Yes saves the narrator choice and leaves, while Cancel keeps editing", "[gameplay_page][confirm]") {
  Page page("");
  page.Step(1, NavCommand::kRight);
  page.screen->Handle(NavCommand::kBack);
  CHECK(page.screen->Handle(NavCommand::kRight) == MenuScreen::Result::kNone);
  CHECK(page.screen->Handle(NavCommand::kApply) == MenuScreen::Result::kNone);
  CHECK(page.screen->Handle(NavCommand::kBack) == MenuScreen::Result::kChanged);
  CHECK(page.File().empty());
  CHECK(page.Value(1) == "MUTED");
  page.screen->Handle(NavCommand::kClose);
  CHECK(page.screen->Handle(NavCommand::kAccept) == MenuScreen::Result::kBack);
  CHECK(page.File() == "fm4_mute_narrator = true\n");
}

TEST_CASE("A failed title preference save preserves the saved config and a retryable draft", "[gameplay_page][skip_title]") {
  const std::string original = "fm4_skip_title_screen = false\nfm4_quick_race_laps = 12\n";
  Page page(original);
  ui::ApplySavedGameplaySettings(page.config);
  page.Step(7, NavCommand::kRight);
  page.Step(1, NavCommand::kRight);
  auto temporary = page.path;
  temporary += ".tmp";
  REQUIRE(std::filesystem::create_directory(temporary));
  std::ofstream(temporary / "block") << "block";
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.screen->status().warning);
  CHECK(page.screen->rows()[7].unapplied());
  CHECK(page.screen->rows()[1].unapplied());
  CHECK(page.config.Get("fm4_skip_title_screen") == "false");
  CHECK_FALSE(page.config.Get("fm4_mute_narrator"));
  CHECK(page.config.Get("fm4_quick_race_laps") == "12");
  CHECK_FALSE(page.config.dirty());
  CHECK(page.File() == original);
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "false");
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  REQUIRE(std::filesystem::remove(temporary / "block"));
  REQUIRE(std::filesystem::remove(temporary));

  SECTION("Discard and reopen keeps the last saved preference") {
    CHECK(page.screen->Handle(NavCommand::kBack) == MenuScreen::Result::kChanged);
    CHECK(page.screen->Handle(NavCommand::kClear) == MenuScreen::Result::kBack);
    page.screen = ui::CreateGameplayPage(page.config);
    CHECK(page.Value(7) == "OFF");
    CHECK(page.Value(1) == "ON");
    CHECK_FALSE(page.screen->rows()[7].unapplied());
    CHECK(page.File() == original);
    page.screen = ui::CreateRaceSettingsPage(page.config);
    page.Step(0, NavCommand::kRight);
    page.screen->Handle(NavCommand::kAccept);
    CHECK(page.config.Get("fm4_quick_race_laps") == "13");
    CHECK(page.config.Get("fm4_skip_title_screen") == "false");
    CHECK_FALSE(page.config.Get("fm4_mute_narrator"));
    CHECK(page.File() == "fm4_skip_title_screen = false\nfm4_quick_race_laps = 13\n");
  }

  SECTION("Retry saves the retained draft after the write problem is removed") {
    page.screen->Handle(NavCommand::kApply);
    CHECK_FALSE(page.screen->status().warning);
    CHECK_FALSE(page.screen->rows()[7].unapplied());
    CHECK_FALSE(page.screen->rows()[1].unapplied());
    CHECK_FALSE(page.config.dirty());
    CHECK(page.config.Get("fm4_skip_title_screen") == "true");
    CHECK(page.config.Get("fm4_mute_narrator") == "true");
    CHECK(page.config.Get("fm4_quick_race_laps") == "12");
    CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "false");
    CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
    config::HostConfig saved(page.path);
    REQUIRE(saved.Load());
    CHECK(saved.Get("fm4_skip_title_screen") == "true");
    CHECK(saved.Get("fm4_mute_narrator") == "true");
    auto reopened = ui::CreateGameplayPage(saved);
    CHECK(reopened->rows()[7].value() == "ON");
    CHECK_FALSE(reopened->rows()[7].unapplied());
  }
}
