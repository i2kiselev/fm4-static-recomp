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
#include "quick_restart.h"
#include "ui/gameplay_page.h"
#include "ui/manufacturer_query.h"
#include "ui/hostui/menu.h"

REXCVAR_DEFINE_BOOL(fm4_skip_title_screen, false, "Forza Motorsport 4", "Test stand-in");

namespace {

namespace config = fm4_static_recomp::config;
namespace ui = fm4_static_recomp::ui;
using fm4_static_recomp::QuickRaceLaps;
using fm4_static_recomp::QuickRaceLapsQuery;
using fm4_static_recomp::AutoRestart;
using fm4_static_recomp::ConfiguredAutoRestart;
using fm4_static_recomp::ConfiguredQuickRestartButton;
using fm4_static_recomp::QuickRaceLapsSetting;
using fm4_static_recomp::QuickRestartTap;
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
  REQUIRE(page.screen->rows().size() == 9);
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
  page.Step(1, NavCommand::kLeft);
  page.Step(2, NavCommand::kRight);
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

TEST_CASE("ONLINE MENU ITEMS defaults to HIDDEN and saves SHOWN",
          "[gameplay_page]") {
  Page page("");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(page.screen->rows()[1].label == "ONLINE MENU ITEMS");
  REQUIRE(page.Value(1) == "HIDDEN");
  page.Step(1, NavCommand::kLeft);
  CHECK(page.Value(1) == "SHOWN");
  CHECK(page.screen->rows()[1].unapplied());
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "true");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_hide_online_items = false\n");
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "false");
  page.Step(1, NavCommand::kAccept);
  CHECK(page.Value(1) == "HIDDEN");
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
    CHECK(page.Value(1) == "SHOWN");
  }
  Page page("fm4_hide_online_items = sometimes\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "true");
}

TEST_CASE("Leaving online menu changes unapplied keeps saved and active settings", "[gameplay_page]") {
  Page page("fm4_hide_online_items = false\n");
  ui::ApplySavedGameplaySettings(page.config);
  REQUIRE(page.screen->rows().size() > 1);
  REQUIRE(page.screen->rows()[1].label == "ONLINE MENU ITEMS");
  REQUIRE(page.screen->SetFocus(1));
  page.screen->Handle(NavCommand::kRight);
  CHECK(page.screen->rows()[1].value() == "HIDDEN");
  CHECK(page.screen->rows()[1].unapplied());
  CHECK(page.File() == "fm4_hide_online_items = false\n");
  CHECK(rex::cvar::GetFlagByName("fm4_hide_online_items") == "false");
  auto reopened = ui::CreateGameplayPage(page.config);
  CHECK(reopened->rows()[1].value() == "SHOWN");
}

TEST_CASE("Online menu arrows stop at endpoints and accept cycles", "[gameplay_page]") {
  Page page("");
  page.Step(1, NavCommand::kRight);
  CHECK(page.Value(1) == "HIDDEN");
  page.Step(1, NavCommand::kLeft);
  CHECK(page.Value(1) == "SHOWN");
  page.Step(1, NavCommand::kLeft);
  CHECK(page.Value(1) == "SHOWN");
  page.Step(1, NavCommand::kAccept);
  CHECK(page.Value(1) == "HIDDEN");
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

TEST_CASE("Both fast modes lock the narrator to MUTED without overwriting the preference",
          "[gameplay_page][narrator]") {
  Page page("");
  const auto& narrator = page.screen->rows()[2];
  page.Step(3, NavCommand::kRight);
  CHECK(page.Value(2) == "MUTED");
  CHECK_FALSE(narrator.is_enabled());
  CHECK_FALSE(page.screen->SetFocus(2));
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  auto reopened = ui::CreateGameplayPage(page.config);
  CHECK(reopened->rows()[2].value() == "ON");
  CHECK(reopened->rows()[2].is_enabled());
  page.screen->Handle(NavCommand::kApply);
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0));
  page.Step(3, NavCommand::kRight);
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.Value(2) == "MUTED");
  CHECK_FALSE(narrator.is_enabled());
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  CHECK_FALSE(page.config.Get("fm4_mute_narrator"));
  page.Step(3, NavCommand::kAccept);
  CHECK(page.Value(2) == "ON");
  CHECK(narrator.is_enabled());
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
  page.screen->Handle(NavCommand::kApply);
  CHECK_FALSE(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("Disabling fast playback keeps a saved narrator mute", "[gameplay_page][narrator]") {
  Page page("fm4_fast_post_race = globe\nfm4_mute_narrator = true\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK_FALSE(page.screen->rows()[2].is_enabled());
  page.Step(3, NavCommand::kLeft);
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.screen->rows()[2].is_enabled());
  CHECK(page.Value(2) == "MUTED");
  CHECK(page.config.Get("fm4_mute_narrator") == "true");
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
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
    CHECK(page.Value(2) == "MUTED");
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
  CHECK(page.Value(3) == "GLOBE + XP BARS");
  CHECK_FALSE(page.screen->rows()[3].badge().empty());
  CHECK(page.Value(2) == "MUTED");
  CHECK_FALSE(page.screen->rows()[2].is_enabled());
  CHECK(fm4_static_recomp::ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("QUICK RESTART is off by default, its button and trigger greyed out", "[gameplay_page]") {
  Page page("");
  const auto& rows = page.screen->rows();
  CHECK(rows[4].label == "QUICK RESTART");
  CHECK(rows[5].label == "QUICK RESTART BUTTON");
  CHECK(rows[6].label == "QUICK RESTART TRIGGER");
  CHECK(page.Value(4) == "OFF");
  CHECK(page.Value(5) == "D-PAD LEFT");
  CHECK(page.Value(6) == "HOLD");
  CHECK_FALSE(rows[5].is_enabled());
  CHECK_FALSE(rows[6].is_enabled());
  CHECK(ConfiguredQuickRestartButton() == 0);
}

TEST_CASE("QUICK RESTART switched on saves its button and applies at once", "[gameplay_page]") {
  Page page("");
  page.Step(4, NavCommand::kRight);
  CHECK(page.Value(4) == "ON");
  CHECK(page.screen->rows()[4].unapplied());
  CHECK(ConfiguredQuickRestartButton() == 0);
  page.Step(5, NavCommand::kRight);
  CHECK(page.Value(5) == "D-PAD RIGHT");
  page.Step(5, NavCommand::kAccept);
  CHECK(page.Value(5) == "D-PAD LEFT");
  page.Step(6, NavCommand::kRight);
  CHECK(page.Value(6) == "TAP");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_quick_restart = \"dpad_left\"\nfm4_quick_restart_trigger = \"tap\"\n");
  CHECK(ConfiguredQuickRestartButton() == 0x0004);
  CHECK(QuickRestartTap());
}

TEST_CASE("QUICK RESTART switched off keeps the button for next time", "[gameplay_page]") {
  Page page("fm4_quick_restart = \"dpad_right\"\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(ConfiguredQuickRestartButton() == 0x0008);
  CHECK(page.Value(4) == "ON");
  page.Step(4, NavCommand::kLeft);
  CHECK(page.Value(4) == "OFF");
  CHECK(page.Value(5) == "D-PAD RIGHT");
  page.screen->Handle(NavCommand::kApply);
  CHECK(ConfiguredQuickRestartButton() == 0);
  page.Step(4, NavCommand::kRight);
  CHECK(page.Value(5) == "D-PAD RIGHT");
}

TEST_CASE("A saved QUICK RESTART button other than the D-pad sides is ignored", "[gameplay_page]") {
  Page page("fm4_quick_restart = \"x\"\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(ConfiguredQuickRestartButton() == 0);
  CHECK(page.Value(4) == "OFF");
}

TEST_CASE("AUTO RESTART ON DIRTY LAP is off by default and greyed out until QUICK RESTART is on",
          "[gameplay_page]") {
  Page page("");
  const auto& rows = page.screen->rows();
  CHECK(rows[7].label == "AUTO RESTART ON DIRTY LAP");
  CHECK(page.Value(7) == "OFF");
  CHECK_FALSE(rows[7].is_enabled());
  CHECK_FALSE(page.screen->SetFocus(7));  // greyed out: it can't be selected
  page.Step(4, NavCommand::kRight);  // QUICK RESTART on
  CHECK(rows[7].is_enabled());
  page.Step(7, NavCommand::kRight);
  CHECK(page.Value(7) == "HOT LAP");
  CHECK(rows[7].unapplied());
  CHECK(ConfiguredAutoRestart() == AutoRestart::kOff);
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() ==
        "fm4_auto_restart_dirty_lap = \"hot_lap\"\nfm4_quick_restart = \"dpad_left\"\n");
  CHECK(ConfiguredAutoRestart() == AutoRestart::kHotLap);
  page.Step(4, NavCommand::kLeft);  // QUICK RESTART off again: greyed out, its value kept
  CHECK_FALSE(rows[7].is_enabled());
  CHECK(page.Value(7) == "HOT LAP");
}

TEST_CASE("AUTO RESTART ON DIRTY LAP goes through HOT LAP, RACES and both", "[gameplay_page]") {
  Page page("fm4_quick_restart = \"dpad_left\"\n");
  ui::ApplySavedGameplaySettings(page.config);
  page.Step(7, NavCommand::kRight);
  CHECK(page.Value(7) == "HOT LAP");
  page.Step(7, NavCommand::kRight);
  CHECK(page.Value(7) == "RACES");
  page.Step(7, NavCommand::kRight);
  CHECK(page.Value(7) == "HOT LAP + RACES");
  page.screen->Handle(NavCommand::kApply);
  CHECK(ConfiguredAutoRestart() == AutoRestart::kAll);
  page.Step(7, NavCommand::kLeft);
  CHECK(page.Value(7) == "RACES");
}

TEST_CASE("A saved AUTO RESTART is applied at startup, a bad one ignored", "[gameplay_page]") {
  {
    Page page("fm4_auto_restart_dirty_lap = \"races\"\n");
    ui::ApplySavedGameplaySettings(page.config);
    CHECK(ConfiguredAutoRestart() == AutoRestart::kRaces);
    CHECK(page.Value(7) == "RACES");
  }
  Page page("fm4_auto_restart_dirty_lap = \"often\"\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(ConfiguredAutoRestart() == AutoRestart::kOff);
  CHECK(page.Value(7) == "OFF");
}

TEST_CASE("QUICK RESTART rows: the arrows stop at the ends and accept cycles", "[gameplay_page]") {
  Page page("");
  REQUIRE(page.screen->rows()[4].label == "QUICK RESTART");
  REQUIRE(page.screen->rows()[5].label == "QUICK RESTART BUTTON");
  REQUIRE(page.screen->rows()[6].label == "QUICK RESTART TRIGGER");
  REQUIRE(page.screen->rows()[7].label == "AUTO RESTART ON DIRTY LAP");
  page.Step(4, NavCommand::kLeft);
  CHECK(page.Value(4) == "OFF");
  CHECK_FALSE(page.screen->rows()[4].unapplied());
  page.Step(4, NavCommand::kAccept);
  CHECK(page.Value(4) == "ON");
  page.Step(4, NavCommand::kRight);
  CHECK(page.Value(4) == "ON");
  page.Step(4, NavCommand::kAccept);
  CHECK(page.Value(4) == "OFF");
  page.Step(4, NavCommand::kRight);
  CHECK(page.Value(4) == "ON");

  CHECK(page.Value(5) == "D-PAD LEFT");
  page.Step(5, NavCommand::kLeft);
  CHECK(page.Value(5) == "D-PAD LEFT");
  page.Step(5, NavCommand::kAccept);
  CHECK(page.Value(5) == "D-PAD RIGHT");
  page.Step(5, NavCommand::kRight);
  CHECK(page.Value(5) == "D-PAD RIGHT");
  page.Step(5, NavCommand::kAccept);
  CHECK(page.Value(5) == "D-PAD LEFT");
  page.Step(5, NavCommand::kRight);
  CHECK(page.Value(5) == "D-PAD RIGHT");

  page.Step(6, NavCommand::kLeft);
  CHECK(page.Value(6) == "HOLD");
  page.Step(6, NavCommand::kAccept);
  CHECK(page.Value(6) == "TAP");
  page.Step(6, NavCommand::kRight);
  CHECK(page.Value(6) == "TAP");
  page.Step(6, NavCommand::kAccept);
  CHECK(page.Value(6) == "HOLD");

  page.Step(7, NavCommand::kLeft);
  CHECK(page.Value(7) == "OFF");
  page.Step(7, NavCommand::kAccept);
  CHECK(page.Value(7) == "HOT LAP");
  page.Step(7, NavCommand::kAccept);
  CHECK(page.Value(7) == "RACES");
  page.Step(7, NavCommand::kRight);
  CHECK(page.Value(7) == "HOT LAP + RACES");
  page.Step(7, NavCommand::kRight);
  CHECK(page.Value(7) == "HOT LAP + RACES");
  page.Step(7, NavCommand::kAccept);
  CHECK(page.Value(7) == "OFF");

  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_quick_restart = \"dpad_right\"\n");
  CHECK(ConfiguredQuickRestartButton() == 0x0008);
  CHECK_FALSE(QuickRestartTap());
  CHECK(ConfiguredAutoRestart() == AutoRestart::kOff);
}

TEST_CASE("START ON THE MAIN MENU drafts and saves for the next start", "[gameplay_page][skip_title]") {
  Page page("");
  REQUIRE(page.screen->rows()[8].label == "START ON THE MAIN MENU");
  CHECK(page.Value(8) == "OFF");
  page.Step(8, NavCommand::kLeft);
  CHECK_FALSE(page.screen->rows()[8].unapplied());
  page.Step(8, NavCommand::kAccept);
  CHECK(page.Value(8) == "ON");
  CHECK(page.File().empty());
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "false");
  page.Step(8, NavCommand::kRight);
  CHECK(page.Value(8) == "ON");
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_skip_title_screen = true\n");
  CHECK_FALSE(page.screen->rows()[8].unapplied());
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "false");
  auto reopened = ui::CreateGameplayPage(page.config);
  CHECK(reopened->rows()[8].value() == "ON");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "true");
  page.Step(8, NavCommand::kAccept);
  CHECK(page.Value(8) == "OFF");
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
  CHECK(page.Value(8) == "ON");
  CHECK_FALSE(page.screen->rows()[8].badge().empty());
  page.Step(8, NavCommand::kLeft);
  page.Step(8, NavCommand::kRight);
  CHECK_FALSE(page.screen->rows()[8].unapplied());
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
  CHECK(page.Value(8) == "OFF");
  page.Step(8, NavCommand::kAccept);
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.File() == "fm4_skip_title_screen = true\n");
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "true");
}

TEST_CASE("Title preference discards and ignores malformed saved values", "[gameplay_page][skip_title]") {
  Page page("fm4_skip_title_screen = maybe\n");
  ui::ApplySavedGameplaySettings(page.config);
  CHECK(page.Value(8) == "OFF");
  CHECK(rex::cvar::GetFlagByName("fm4_skip_title_screen") == "false");
  page.Step(8, NavCommand::kLeft);
  CHECK_FALSE(page.screen->rows()[8].unapplied());
  page.Step(8, NavCommand::kRight);
  CHECK(page.Value(8) == "ON");
  auto reopened = ui::CreateGameplayPage(page.config);
  CHECK(reopened->rows()[8].value() == "OFF");
  CHECK(page.File() == "fm4_skip_title_screen = maybe\n");
}

TEST_CASE("Yes saves the edited lap count and leaves, while Cancel keeps editing", "[gameplay_page][confirm]") {
  Page page("");
  page.Step(0, NavCommand::kRight);
  page.screen->Handle(NavCommand::kBack);
  CHECK(page.screen->Handle(NavCommand::kRight) == MenuScreen::Result::kNone);
  CHECK(page.screen->Handle(NavCommand::kApply) == MenuScreen::Result::kNone);
  CHECK(page.screen->Handle(NavCommand::kBack) == MenuScreen::Result::kChanged);
  CHECK(page.File().empty());
  CHECK(page.Value(0) == "1");
  page.screen->Handle(NavCommand::kClose);
  CHECK(page.screen->Handle(NavCommand::kAccept) == MenuScreen::Result::kBack);
  CHECK(page.File() == "fm4_quick_race_laps = 1\n");
}

TEST_CASE("A failed title preference save preserves the saved config and a retryable draft", "[gameplay_page][skip_title]") {
  const std::string original = "fm4_skip_title_screen = false\nfm4_quick_race_laps = 12\n";
  Page page(original);
  ui::ApplySavedGameplaySettings(page.config);
  page.Step(8, NavCommand::kRight);
  page.Step(2, NavCommand::kRight);
  auto temporary = page.path;
  temporary += ".tmp";
  REQUIRE(std::filesystem::create_directory(temporary));
  std::ofstream(temporary / "block") << "block";
  page.screen->Handle(NavCommand::kApply);
  CHECK(page.screen->status().warning);
  CHECK(page.screen->rows()[8].unapplied());
  CHECK(page.screen->rows()[2].unapplied());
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
    CHECK(page.Value(8) == "OFF");
    CHECK(page.Value(2) == "ON");
    CHECK_FALSE(page.screen->rows()[8].unapplied());
    CHECK(page.File() == original);
    page.Step(0, NavCommand::kRight);
    page.screen->Handle(NavCommand::kApply);
    CHECK(page.config.Get("fm4_quick_race_laps") == "13");
    CHECK(page.config.Get("fm4_skip_title_screen") == "false");
    CHECK_FALSE(page.config.Get("fm4_mute_narrator"));
    CHECK(page.File() == "fm4_skip_title_screen = false\nfm4_quick_race_laps = 13\n");
  }

  SECTION("Retry saves the retained draft after the write problem is removed") {
    page.screen->Handle(NavCommand::kApply);
    CHECK_FALSE(page.screen->status().warning);
    CHECK_FALSE(page.screen->rows()[8].unapplied());
    CHECK_FALSE(page.screen->rows()[2].unapplied());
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
    CHECK(reopened->rows()[8].value() == "ON");
    CHECK_FALSE(reopened->rows()[8].unapplied());
  }
}
