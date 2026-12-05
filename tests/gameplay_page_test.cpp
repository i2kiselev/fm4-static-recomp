// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>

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
#include "ui/gameplay_page.h"
#include "ui/hostui/menu.h"

namespace {

namespace config = fm4_static_recomp::config;
namespace ui = fm4_static_recomp::ui;
using fm4_static_recomp::QuickRaceLaps;
using fm4_static_recomp::QuickRaceLapsQuery;
using fm4_static_recomp::QuickRaceLapsSetting;
using fm4_static_recomp::hostui::MenuScreen;
using fm4_static_recomp::hostui::NavCommand;

const std::string kTrackList =
    "SELECT Tracks.id AS Id, Tracks.DisplayName AS DisplayName, Length, RibbonIndex, "
    "MiniRibbonPath, EnvironmentTimeOfDay.Description AS TODName, QuickRaceLapCount FROM "
    "Tracks INNER JOIN Environments ON Tracks.EnvironmentId=Environments.ID WHERE "
    "Tracks.EnvironmentId=%d AND Active=1 AND RibbonConfiguration!=%d ORDER BY MPSortOrder, Id";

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
    rex::cvar::SetFlagByName("fm4_quick_race_laps", "0");
    rex::cvar::SetFlagByName("fm4_hide_online_items", "false");
    rex::cvar::SetFlagByName("fm4_mute_narrator", "false");
    rex::cvar::SetFlagByName("fm4_fast_post_race", "off");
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
  REQUIRE(page.screen->rows().size() == 4);
  CHECK(page.screen->rows()[2].label == "WORLD TOUR NARRATOR");
  CHECK(page.Value(2) == "ON");
  page.Step(2, NavCommand::kRight);
  CHECK(page.Value(2) == "MUTED");
  CHECK(rex::cvar::GetFlagByName("fm4_mute_narrator") == "false");
  CHECK(page.File().empty());
  page.screen->Handle(NavCommand::kApply);
  CHECK(rex::cvar::GetFlagByName("fm4_mute_narrator") == "true");
  CHECK(page.File() == "fm4_mute_narrator = true\n");
  page.Step(2, NavCommand::kAccept);
  CHECK(page.Value(2) == "ON");
  page.screen->Handle(NavCommand::kApply);
  CHECK(rex::cvar::GetFlagByName("fm4_mute_narrator") == "false");
  CHECK(page.File().find("fm4_mute_narrator") == std::string::npos);
}

TEST_CASE("Saved narrator mute reaches playback at startup and rejects invalid values", "[gameplay_page][narrator]") {
  {
    Page page("fm4_mute_narrator = true\n");
    ui::ApplySavedGameplaySettings(page.config);
    CHECK(page.Value(2) == "MUTED");
    CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  }
  Page page("fm4_mute_narrator = maybe\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(page.Value(2) == "ON");
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("A narrator launch option wins over the saved value", "[gameplay_page][narrator]") {
  Page page("fm4_mute_narrator = true\n");
  rex::cvar::ResetToDefault("fm4_mute_narrator");
  REQUIRE(rex::cvar::SetFlagFromCommandLine("fm4_mute_narrator", "false"));
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(page.Value(2) == "ON");
  CHECK_FALSE(page.screen->rows()[2].badge().empty());
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("Narrator drafts discard and arrows stop without clearing applied confirmation", "[gameplay_page][narrator]") {
  Page page("");
  page.Step(2, NavCommand::kLeft);
  CHECK(page.Value(2) == "ON");
  CHECK_FALSE(page.screen->rows()[2].unapplied());
  page.Step(2, NavCommand::kRight);
  CHECK(page.Value(2) == "MUTED");
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  auto reopened = ui::CreateGameplayPage(page.config);
  CHECK(reopened->rows()[2].value() == "ON");
  page.screen->Handle(NavCommand::kApply);
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  page.Step(2, NavCommand::kRight);
  CHECK(page.Value(2) == "MUTED");
  CHECK_FALSE(page.screen->rows()[2].unapplied());
  CHECK(page.screen->status().text == "SETTINGS SAVED AND APPLIED.");
  page.Step(2, NavCommand::kAccept);
  CHECK(page.Value(2) == "ON");
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("A failed gameplay save cannot change narrator playback", "[gameplay_page][narrator]") {
  Page page("");
  page.Step(2, NavCommand::kRight);
  REQUIRE(std::filesystem::remove(page.path));
  REQUIRE(std::filesystem::create_directory(page.path));
  page.screen->Handle(NavCommand::kApply);
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  CHECK(page.screen->rows()[2].unapplied());
  CHECK(page.screen->status().warning);
}

TEST_CASE("Narrator apply preserves simultaneous lap and online menu drafts", "[gameplay_page][narrator]") {
  Page page("");
  page.Step(0, NavCommand::kRight);
  page.Step(1, NavCommand::kRight);
  page.Step(2, NavCommand::kRight);
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.config.Get("fm4_quick_race_laps") == "1");
  CHECK(page.config.Get("fm4_hide_online_items") == "true");
  CHECK(page.config.Get("fm4_mute_narrator") == "true");
  CHECK(QuickRaceLapsSetting() == 1);
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "true");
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

TEST_CASE("Track select's query gives the setting under the same column name",
          "[quick_race_laps]") {
  CHECK_FALSE(QuickRaceLapsQuery(kTrackList, 0));
  CHECK_FALSE(QuickRaceLapsQuery(
      "SELECT QuickRaceLapCount, QuickRaceLapCountKinect FROM Tracks WHERE Id=%d", 12));
  const auto query = QuickRaceLapsQuery(kTrackList, 12);
  REQUIRE(query);
  CHECK(*query ==
        "SELECT Tracks.id AS Id, Tracks.DisplayName AS DisplayName, Length, RibbonIndex, "
        "MiniRibbonPath, EnvironmentTimeOfDay.Description AS TODName, (CASE WHEN "
        "QuickRaceLapCount > 0 THEN 12 ELSE QuickRaceLapCount END) AS QuickRaceLapCount FROM "
        "Tracks INNER JOIN Environments ON Tracks.EnvironmentId=Environments.ID WHERE "
        "Tracks.EnvironmentId=%d AND Active=1 AND RibbonConfiguration!=%d ORDER BY "
        "MPSortOrder, Id");
}

TEST_CASE("QUICK RACE LAPS steps from DEFAULT to 99 and saves on apply", "[gameplay_page]") {
  Page page("");
  CHECK(page.screen->title() == "GAMEPLAY");
  CHECK(page.screen->rows()[0].label == "QUICK RACE LAPS");
  CHECK(page.Value() == "DEFAULT");
  page.screen->Handle(NavCommand::kLeft);
  CHECK(page.Value() == "DEFAULT");
  page.screen->Handle(NavCommand::kRight);
  page.screen->Handle(NavCommand::kRight);
  CHECK(page.Value() == "2");
  CHECK(page.screen->rows()[0].unapplied());
  CHECK(QuickRaceLapsSetting() == 0);
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_quick_race_laps = 2\n");
  CHECK(QuickRaceLapsSetting() == 2);
  CHECK_FALSE(page.screen->rows()[0].unapplied());
}

TEST_CASE("DEFAULT removes the saved count", "[gameplay_page]") {
  Page page("fm4_quick_race_laps = 1\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(QuickRaceLapsSetting() == 1);
  CHECK(page.Value() == "1");
  page.screen->Handle(NavCommand::kLeft);
  CHECK(page.Value() == "DEFAULT");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File().find("fm4_quick_race_laps") == std::string::npos);
  CHECK(QuickRaceLapsSetting() == 0);
}

TEST_CASE("A saved count out of range is ignored", "[gameplay_page]") {
  Page page("fm4_quick_race_laps = 150\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(QuickRaceLapsSetting() == 0);
}

TEST_CASE("ONLINE MENU ITEMS are shown by default and HIDDEN saves and applies",
          "[gameplay_page]") {
  Page page("");
  CHECK(page.screen->rows()[1].label == "ONLINE MENU ITEMS");
  CHECK(page.Value(1) == "SHOWN");
  page.Step(1, NavCommand::kRight);
  CHECK(page.Value(1) == "HIDDEN");
  CHECK(page.screen->rows()[1].unapplied());
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "false");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_hide_online_items = true\n");
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "true");
  page.Step(1, NavCommand::kAccept);
  CHECK(page.Value(1) == "SHOWN");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File().find("fm4_hide_online_items") == std::string::npos);  // SHOWN is the default: its line goes
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "false");
}

TEST_CASE("A saved online items setting is applied at startup, a bad one ignored",
          "[gameplay_page]") {
  {
    Page page("fm4_hide_online_items = true\n");
    ui::ApplySavedGameplaySettings(page.config);
    CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "true");
    CHECK(page.Value(1) == "HIDDEN");
  }
  Page page("fm4_hide_online_items = sometimes\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "false");
}

TEST_CASE("Leaving online menu changes unapplied keeps saved and active settings", "[gameplay_page]") {
  Page page("");
  REQUIRE(page.screen->rows().size() > 1);
  REQUIRE(page.screen->rows()[1].label == "ONLINE MENU ITEMS");
  REQUIRE(page.screen->SetFocus(1));
  page.screen->Handle(NavCommand::kRight);
  CHECK(page.screen->rows()[1].value() == "HIDDEN");
  CHECK(page.screen->rows()[1].unapplied());
  CHECK(page.File().empty());
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "false");
  auto reopened = ui::CreateGameplayPage(page.config);
  CHECK(reopened->rows()[1].value() == "SHOWN");
}

TEST_CASE("Online menu arrows stop at endpoints and accept cycles", "[gameplay_page]") {
  Page page("");
  page.Step(1, NavCommand::kLeft);
  CHECK(page.Value(1) == "SHOWN");
  page.Step(1, NavCommand::kRight);
  CHECK(page.Value(1) == "HIDDEN");
  page.Step(1, NavCommand::kRight);
  CHECK(page.Value(1) == "HIDDEN");
  page.Step(1, NavCommand::kAccept);
  CHECK(page.Value(1) == "SHOWN");
}

TEST_CASE("FAST POST-RACE steps OFF, GLOBE, GLOBE + XP BARS and saves on apply", "[gameplay_page]") {
  Page page("");
  CHECK(page.screen->rows()[3].label == "FAST POST-RACE");
  CHECK(page.Value(3) == "OFF");
  page.Step(3, NavCommand::kLeft);
  CHECK(page.Value(3) == "OFF");
  CHECK_FALSE(page.screen->rows()[3].unapplied());
  page.Step(3, NavCommand::kRight);
  CHECK(page.Value(3) == "GLOBE");
  CHECK(page.screen->rows()[3].unapplied());
  CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "off");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_fast_post_race = globe\n");
  CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "globe");
  page.Step(3, NavCommand::kRight);
  page.Step(3, NavCommand::kRight);
  CHECK(page.Value(3) == "GLOBE + XP BARS");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_fast_post_race = all\n");
  CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "all");
}

TEST_CASE("FAST POST-RACE OFF removes the saved value", "[gameplay_page]") {
  Page page("fm4_fast_post_race = globe\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "globe");
  CHECK(page.Value(3) == "GLOBE");
  page.Step(3, NavCommand::kLeft);
  CHECK(page.Value(3) == "OFF");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File().find("fm4_fast_post_race") == std::string::npos);
  CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "off");
}

TEST_CASE("A saved FAST POST-RACE is applied at startup, a bad one ignored", "[gameplay_page]") {
  {
    Page page("fm4_fast_post_race = all\n");
    ui::ApplySavedGameplaySettings(page.config);
    CHECK(rex::cvar::GetFlagByName("fm4_fast_post_race") == "all");
    CHECK(page.Value(3) == "GLOBE + XP BARS");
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
  page.Step(3, NavCommand::kLeft);
  CHECK(page.Value(3) == "OFF");
  CHECK_FALSE(page.screen->rows()[3].unapplied());
  page.Step(3, NavCommand::kAccept);
  CHECK(page.Value(3) == "GLOBE");
  page.Step(3, NavCommand::kAccept);
  CHECK(page.Value(3) == "GLOBE + XP BARS");
  page.Step(3, NavCommand::kRight);
  CHECK(page.Value(3) == "GLOBE + XP BARS");
  page.Step(3, NavCommand::kAccept);
  CHECK(page.Value(3) == "OFF");
  page.Step(3, NavCommand::kAccept);
  page.Step(3, NavCommand::kAccept);
  page.screen->Handle(NavCommand::kApply);
  CHECK(ui::FastPostRaceMode() == 2);
  page.Step(3, NavCommand::kLeft);
  page.screen->Handle(NavCommand::kApply);
  CHECK(ui::FastPostRaceMode() == 1);
  page.Step(3, NavCommand::kLeft);
  page.screen->Handle(NavCommand::kApply);
  CHECK(ui::FastPostRaceMode() == 0);
}

TEST_CASE("A saved FAST POST-RACE sets what the guest's threads get, a bad one leaves it off",
          "[gameplay_page]") {
  {
    Page page("fm4_fast_post_race = globe\n");
    ui::ApplySavedGameplaySettings(page.config);
    CHECK(ui::FastPostRaceMode() == 1);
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
  CHECK(page.Value(3) == "GLOBE + XP BARS");
  CHECK_FALSE(page.screen->rows()[3].badge().empty());
}
