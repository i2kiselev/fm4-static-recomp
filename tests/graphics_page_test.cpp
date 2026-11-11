// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/ui/upscaler.h>

#include "ui/graphics_page.h"

// The GPU's and the game hooks' settings, which this binary does not link.
REXCVAR_DEFINE_INT32(anisotropic_override, 3, "GPU", "Test stand-in");
REXCVAR_DEFINE_INT32(resolution_scale, 1, "GPU", "Test stand-in");
REXCVAR_DEFINE_INT32(fm4_frame_rate, 120, "Forza Motorsport 4", "Test stand-in");
REXCVAR_DEFINE_STRING(swap_post_effect, "none", "GPU", "Test stand-in");
REXCVAR_DEFINE_STRING(fm4_showroom_msaa, "4x", "Forza Motorsport 4", "Test stand-in");
REXCVAR_DEFINE_STRING(fm4_race_msaa, "2x", "Forza Motorsport 4", "Test stand-in");
REXCVAR_DEFINE_STRING(fm4_aspect_ratio, "auto", "Forza Motorsport 4", "Test stand-in");

namespace {

namespace config = fm4_static_recomp::config;
namespace ui = fm4_static_recomp::ui;
using fm4_static_recomp::hostui::MenuRow;
using fm4_static_recomp::hostui::MenuScreen;
using fm4_static_recomp::hostui::NavCommand;
using fm4_static_recomp::hostui::PadNavigator;

std::filesystem::path TempFile(const char* name) {
  return std::filesystem::temp_directory_path() / ("fm4_graphics_page_test_" + std::string(name));
}

rex::ui::UpscalerInfo Upscaler(const char* id, bool available, const char* reason = "") {
  rex::ui::UpscalerInfo info;
  info.id = id;
  info.kind = rex::ui::UpscalerKind::kTemporal;
  info.available = available;
  info.unavailable_reason = reason;
  return info;
}

// The presenter lists FSR 1 among its spatial effects, on any GPU.
rex::ui::UpscalerInfo Fsr1() {
  rex::ui::UpscalerInfo info;
  info.id = "fsr";
  info.kind = rex::ui::UpscalerKind::kSpatial;
  info.available = true;
  return info;
}

// FSR 1, 2 and 3 run, DLSS does not: the page on an AMD GPU.
ui::GraphicsPageServices Services() {
  ui::GraphicsPageServices services;
  services.draw_resolution_scale = [] { return 1u; };
  services.output_size = [] { return std::optional(std::pair{2560u, 1440u}); };
  services.upscalers = [] {
    return std::vector{Fsr1(), Upscaler("dlss", false, "needs an NVIDIA RTX GPU"),
                       Upscaler("fsr3", true), Upscaler("fsr2", true)};
  };
  return services;
}

// Every upscaler runs: the page on an NVIDIA RTX GPU.
ui::GraphicsPageServices NvidiaServices() {
  auto services = Services();
  services.upscalers = [] {
    return std::vector{Fsr1(), Upscaler("dlss", true), Upscaler("fsr3", true),
                       Upscaler("fsr2", true)};
  };
  return services;
}

const MenuRow* Find(const MenuScreen& screen, const char* label) {
  const auto& rows = screen.rows();
  const auto it = std::find_if(rows.begin(), rows.end(),
                               [label](const MenuRow& row) { return row.label == label; });
  return it == rows.end() ? nullptr : &*it;
}

// The cvars are the runtime's, shared by every test: each test starts from no upscaler.
struct Upscaling {
  Upscaling(const char* effect, bool active) {
    rex::cvar::SetFlagByName("present_effect", effect);
    rex::ui::SetTemporalUpscalerActive(active);
  }
  ~Upscaling() {
    rex::cvar::SetFlagByName("present_effect", "bilinear");
    rex::ui::SetTemporalUpscalerActive(false);
  }
};

// Puts the named cvars back as they were.
struct CvarsRestored {
  explicit CvarsRestored(std::vector<std::string> names) : names(std::move(names)) {
    for (const std::string& name : this->names) {
      values.push_back(rex::cvar::GetFlagByName(name));
    }
  }
  ~CvarsRestored() {
    for (size_t i = 0; i < names.size(); ++i) {
      rex::cvar::SetFlagByName(names[i], values[i]);
    }
  }
  std::vector<std::string> names;
  std::vector<std::string> values;
};

// Steps the row until it shows `label`.
void Choose(const MenuRow& row, const std::string& label) {
  for (int i = 0; i < 16 && row.value() != label; ++i) {
    row.adjust(fm4_static_recomp::hostui::kAdjustCycle);
  }
  REQUIRE(row.value() == label);
}

// The label of the row the focus reaches from `from` by `command`.
std::string FocusAfter(MenuScreen& page, const char* from, NavCommand command) {
  const auto& rows = page.rows();
  const auto it = std::find_if(rows.begin(), rows.end(),
                               [from](const MenuRow& row) { return row.label == from; });
  REQUIRE(page.SetFocus(size_t(it - rows.begin())));
  page.Handle(command);
  return rows[page.focus()].label;
}

// Runs the page's per-frame update while it applies, at most `frames` times.
void Settle(MenuScreen& page, int frames = 64) {
  for (int i = 0; i < frames && page.status().busy; ++i) {
    page.Update(false);
  }
}

}  // namespace

TEST_CASE("The launcher's schema offers the upscaler, its sharpness and the DLSS preset while DLSS "
          "is chosen",
          "[graphics_page]") {
  const auto path = TempFile("schema.json");
  REQUIRE(ui::WriteGraphicsSchema(path));
  std::stringstream text;
  text << std::ifstream(path).rdbuf();
  const std::string schema = text.str();
  const auto at = [&schema](const char* label) {
    return schema.find(std::string("{\"label\":\"") + label + "\"");
  };
  REQUIRE(at("UPSCALER") != std::string::npos);
  REQUIRE(at("DLSS PRESET") != std::string::npos);
  REQUIRE(at("SHARPNESS") != std::string::npos);
  CHECK(at("RESOLUTION SCALE") < at("UPSCALER"));
  CHECK(at("UPSCALER") < at("DLSS PRESET"));
  CHECK(at("DLSS PRESET") < at("SHARPNESS"));
  REQUIRE(at("HUD") != std::string::npos);
  CHECK(at("SHARPNESS") < at("HUD"));
  CHECK(at("HUD") < at("GRAPHICS PRESET"));
  CHECK(at("FRAME RATE") < at("ASPECT RATIO"));
  REQUIRE(at("ASPECT RATIO") < at("STRETCH TO FILL"));
  REQUIRE(at("STRETCH TO FILL") < at("VSYNC"));
  const auto stretch = schema.substr(at("STRETCH TO FILL"), at("VSYNC") - at("STRETCH TO FILL"));
  CHECK(stretch.find("\"key\":\"present_letterbox\",\"string\":false") != std::string::npos);
  CHECK(stretch.find("{\"label\":\"OFF\",\"value\":\"true\"}") != std::string::npos);
  CHECK(stretch.find("{\"label\":\"ON\",\"value\":\"false\"}") != std::string::npos);
  CHECK(stretch.find("\"default\":\"true\"") != std::string::npos);
  CHECK(schema.substr(schema.find("\"presets\":[")).find("present_letterbox") == std::string::npos);
  CHECK(schema.find("\"key\":\"fm4_aspect_ratio\"") != std::string::npos);
  CHECK(schema.find("{\"label\":\"AUTO\",\"value\":\"auto\"}") != std::string::npos);
  CHECK(schema.find("{\"label\":\"21:9\",\"value\":\"21:9\"}") != std::string::npos);
  CHECK(schema.find("\"default\":\"auto\",\"description") != std::string::npos);
  // No preset chooses it.
  CHECK(schema.substr(schema.find("\"presets\":[")).find("fm4_aspect_ratio") == std::string::npos);
  CHECK(schema.find("\"key\":\"present_effect\"") != std::string::npos);
  CHECK(schema.find("{\"label\":\"OFF\",\"value\":\"bilinear\"}") != std::string::npos);
  CHECK(schema.find("{\"label\":\"30 %\",\"value\":\"30\"}") != std::string::npos);
  const std::string preset = schema.substr(at("DLSS PRESET"), at("SHARPNESS") - at("DLSS PRESET"));
  CHECK(preset.find("\"key\":\"present_dlss_preset\"") != std::string::npos);
  CHECK(preset.find("\"default\":\"auto\"") != std::string::npos);
  CHECK(preset.find("\"shown_when\":{\"present_effect\":\"dlss\"}") != std::string::npos);
  CHECK(schema.find("shown_when") == schema.rfind("shown_when"));
  CHECK(schema.find("FULLSCREEN") == std::string::npos);
  CHECK(schema.find("\"fullscreen\"") == std::string::npos);
  std::filesystem::remove(path);
}

TEST_CASE("The in-game page has FULLSCREEN, UPSCALER and SHARPNESS and leaves the DLSS preset to the launcher",
          "[graphics_page]") {
  config::HostConfig config(TempFile("rows.toml"));
  const auto page = ui::CreateGraphicsPage(config, Services());
  CHECK(Find(*page, "FULLSCREEN"));
  CHECK(Find(*page, "UPSCALER"));
  CHECK(Find(*page, "SHARPNESS"));
  CHECK_FALSE(Find(*page, "DLSS PRESET"));
}

TEST_CASE("FULLSCREEN reflects actual window state and does not save to graphics config",
          "[graphics_page]") {
  const auto path = TempFile("fullscreen_test.toml");
  std::filesystem::remove(path);
  config::HostConfig config(path);

  bool fullscreen_state = true;
  ui::GraphicsPageServices services = Services();
  services.is_fullscreen = [&] { return fullscreen_state; };
  services.set_fullscreen = [&](bool fs) { fullscreen_state = fs; };

  const auto page = ui::CreateGraphicsPage(config, services);
  const MenuRow* row = Find(*page, "FULLSCREEN");
  REQUIRE(row);
  CHECK(row->value() == "ON");
  // OFF, ON: right stops at ON, left goes to OFF, accept switches.
  row->adjust(+1);
  CHECK(fullscreen_state == true);
  row->adjust(-1);
  CHECK(fullscreen_state == true);
  CHECK(page->status().text == "UNSAVED CHANGES");
  CHECK(row->value() == "OFF");
  row->adjust(fm4_static_recomp::hostui::kAdjustCycle);
  CHECK(fullscreen_state == true);
  CHECK(row->value() == "ON");

  page->Handle(NavCommand::kApply);
  CHECK_FALSE(config.Get("fullscreen").has_value());
  row->adjust(-1);
  page->Handle(NavCommand::kBack);
  CHECK(page->Handle(NavCommand::kClear) == MenuScreen::Result::kBack);
  CHECK(fullscreen_state);
  CHECK_FALSE(std::filesystem::exists(path));
  const auto reopened = ui::CreateGraphicsPage(config, services);
  const auto& window = *Find(*reopened, "FULLSCREEN");
  window.adjust(-1);
  fullscreen_state = false;
  reopened->Update(false);
  CHECK_FALSE(window.unapplied());
  fullscreen_state = true;
  CHECK(window.value() == "ON");
  window.adjust(-1);
  CHECK(reopened->Handle(NavCommand::kApply) == MenuScreen::Result::kChanged);
  CHECK_FALSE(fullscreen_state);
  CHECK_FALSE(window.unapplied());
  CHECK_FALSE(std::filesystem::exists(path));
}

TEST_CASE("UPSCALER steps past an upscaler the GPU cannot run", "[graphics_page]") {
  const auto path = TempFile("step.toml");
  std::filesystem::remove(path);
  config::HostConfig config(path);
  const Upscaling upscaling("bilinear", false);
  const auto page = ui::CreateGraphicsPage(config, Services());
  const MenuRow& row = *Find(*page, "UPSCALER");
  CHECK(row.value() == "OFF");
  row.adjust(+1);
  CHECK(row.value() == "FSR 1");
  row.adjust(+1);
  CHECK(row.value() == "FSR 2");
  row.adjust(+1);
  CHECK(row.value() == "FSR 3");
  // DLSS cannot run here, so FSR 3 is the last: right stops, accept rolls over to OFF.
  row.adjust(+1);
  CHECK(row.value() == "FSR 3");
  row.adjust(fm4_static_recomp::hostui::kAdjustCycle);
  CHECK(row.value() == "OFF");
  row.adjust(-1);
  CHECK(row.value() == "OFF");
  Choose(row, "FSR 3");
  CHECK(rex::cvar::GetFlagByName("present_effect") == "bilinear");
  page->Handle(NavCommand::kApply);
  CHECK(config.Get("present_effect").value_or("") == "fsr3");
  Settle(*page);
  CHECK(rex::cvar::GetFlagByName("present_effect") == "fsr3");
  std::filesystem::remove(path);
}

TEST_CASE("A change waits for SAVE & APPLY, then the page says it is applied", "[graphics_page]") {
  const auto path = TempFile("draft.toml");
  std::filesystem::remove(path);
  config::HostConfig config(path);
  const CvarsRestored restored({"anisotropic_override"});
  rex::cvar::SetFlagByName("anisotropic_override", "-1");
  const auto page = ui::CreateGraphicsPage(config, Services());
  const MenuRow& row = *Find(*page, "ANISOTROPIC FILTERING");
  CHECK(page->status().text.empty());
  row.adjust(+1);
  CHECK(row.value() == "2X");
  CHECK(row.unapplied());
  CHECK(rex::cvar::GetFlagByName("anisotropic_override") == "-1");
  CHECK(page->status().text == "UNSAVED CHANGES");
  row.adjust(-1);
  CHECK_FALSE(row.unapplied());
  CHECK(page->status().text.empty());
  row.adjust(+1);
  page->Handle(NavCommand::kApply);
  CHECK(config.Get("anisotropic_override").value_or("") == "2");
  CHECK(page->status().busy);
  Settle(*page);
  CHECK(rex::cvar::GetFlagByName("anisotropic_override") == "2");
  CHECK_FALSE(row.unapplied());
  CHECK(page->status().text == "SETTINGS APPLIED. YOU CAN CONTINUE.");
  row.adjust(+1);
  CHECK(page->status().text == "UNSAVED CHANGES");
  std::filesystem::remove(path);
}

TEST_CASE("Cancel keeps a graphics draft and only No discards it", "[graphics_page][confirm]") {
  config::HostConfig config(TempFile("leave.toml"));
  const CvarsRestored restored({"anisotropic_override"});
  rex::cvar::SetFlagByName("anisotropic_override", "-1");
  const auto page = ui::CreateGraphicsPage(config, Services());
  CHECK(page->Handle(NavCommand::kBack) == MenuScreen::Result::kBack);
  const auto& row = *Find(*page, "ANISOTROPIC FILTERING");
  row.adjust(+1);
  CHECK(page->Handle(NavCommand::kClose) == MenuScreen::Result::kChanged);
  CHECK(page->Handle(NavCommand::kBack) == MenuScreen::Result::kChanged);
  CHECK(row.unapplied());
  CHECK(page->Handle(NavCommand::kBack) == MenuScreen::Result::kChanged);
  CHECK(page->Handle(NavCommand::kClear) == MenuScreen::Result::kBack);
  page->Update(true);
  CHECK(rex::cvar::GetFlagByName("anisotropic_override") == "-1");
}

TEST_CASE("Saving a tab change waits for graphics and continues once", "[graphics_page][confirm]") {
  const auto path = TempFile("save-tab.toml");
  std::filesystem::remove(path);
  config::HostConfig config(path);
  const CvarsRestored restored({"fm4_frame_rate"});
  rex::cvar::SetFlagByName("fm4_frame_rate", "60");
  const auto page = ui::CreateGraphicsPage(config, Services());
  page->Slide(1);
  REQUIRE(page->RequestLeave(3) == MenuScreen::Result::kChanged);
  CHECK(page->Slide(2) == MenuScreen::Result::kNone);
  CHECK(page->RequestLeave(4) == MenuScreen::Result::kNone);
  CHECK(page->Handle(NavCommand::kAccept) != MenuScreen::Result::kBack);
  CHECK(page->status().busy);
  CHECK(page->Handle(NavCommand::kBack) == MenuScreen::Result::kNone);
  CHECK(page->Update(false) == MenuScreen::Result::kBack);
  CHECK(page->destination() == 3);
  CHECK(page->Update(false) == MenuScreen::Result::kNone);
  CHECK(rex::cvar::GetFlagByName("fm4_frame_rate") == "61");
  std::filesystem::remove(path);
}

TEST_CASE("A failed graphics write keeps both the window and renderer unchanged", "[graphics_page][confirm]") {
  const auto path = TempFile("failed-save.toml");
  config::HostConfig config(path);
  REQUIRE(config.Load());
  const CvarsRestored restored({"fm4_frame_rate"});
  rex::cvar::SetFlagByName("fm4_frame_rate", "60");
  bool fullscreen = false;
  auto services = Services();
  services.is_fullscreen = [&] { return fullscreen; };
  services.set_fullscreen = [&](bool value) { fullscreen = value; };
  const auto page = ui::CreateGraphicsPage(config, services);
  page->Slide(1);
  Find(*page, "FULLSCREEN")->adjust(+1);
  auto blocked = path;
  blocked += ".tmp";
  REQUIRE(std::filesystem::create_directory(blocked));
  std::ofstream(blocked / "occupied") << "block";
  page->Handle(NavCommand::kApply);
  std::filesystem::remove(blocked / "occupied");
  std::filesystem::remove(blocked);
  page->Update(false);
  CHECK_FALSE(fullscreen);
  CHECK(page->status().warning);
  CHECK_FALSE(config.dirty());
  CHECK_FALSE(config.Get("fm4_frame_rate"));
  CHECK(rex::cvar::GetFlagByName("fm4_frame_rate") == "60");
  CHECK(Find(*page, "FRAME RATE")->unapplied());
  page->Handle(NavCommand::kApply);
  Settle(*page);
  CHECK(fullscreen);
  CHECK(config.Get("fm4_frame_rate") == "61");
  CHECK_FALSE(config.Get("fullscreen"));
  std::filesystem::remove(path);
}

TEST_CASE("SAVE & APPLY sets the settings one at a time, the rest after the renderer takes the "
          "scale",
          "[graphics_page]") {
  config::HostConfig config(TempFile("sequence.toml"));
  const CvarsRestored restored({"resolution_scale", "anisotropic_override", "fm4_frame_rate"});
  rex::cvar::SetFlagByName("resolution_scale", "1");
  rex::cvar::SetFlagByName("anisotropic_override", "-1");
  rex::cvar::SetFlagByName("fm4_frame_rate", "60");
  auto renderer_scale = std::make_shared<uint32_t>(1);
  auto services = Services();
  services.draw_resolution_scale = [renderer_scale] { return *renderer_scale; };
  const auto page = ui::CreateGraphicsPage(config, services);
  Find(*page, "ANISOTROPIC FILTERING")->adjust(+1);
  Find(*page, "RESOLUTION SCALE")->adjust(+1);
  page->SetFocus(0);
  CHECK(page->Slide(+12) == MenuScreen::Result::kChanged);
  CHECK(Find(*page, "FRAME RATE")->unapplied());
  CHECK(rex::cvar::GetFlagByName("fm4_frame_rate") == "60");
  page->Handle(NavCommand::kApply);
  page->Update(false);
  CHECK(rex::cvar::GetFlagByName("resolution_scale") == "2");
  // Until the renderer draws at 2x nothing else is set, no row changes and the page stays.
  for (int i = 0; i < 8; ++i) {
    page->Update(false);
  }
  CHECK(rex::cvar::GetFlagByName("fm4_frame_rate") == "60");
  CHECK(rex::cvar::GetFlagByName("anisotropic_override") == "-1");
  CHECK(page->status().busy);
  CHECK(page->Handle(NavCommand::kBack) == MenuScreen::Result::kChanged);
  CHECK(page->Handle(NavCommand::kRight) == MenuScreen::Result::kNone);
  CHECK(page->status().text == "APPLYING SETTINGS");
  // A switch this long is the driver building the scale's pipelines.
  std::this_thread::sleep_for(std::chrono::milliseconds(3100));
  page->Update(false);
  CHECK(page->status().text == "BUILDING SHADERS FOR 2X, FIRST TIME ONLY");
  CHECK(page->status().busy);
  *renderer_scale = 2;
  page->Update(false);
  CHECK(rex::cvar::GetFlagByName("fm4_frame_rate") == "72");
  CHECK(rex::cvar::GetFlagByName("anisotropic_override") == "-1");
  page->Update(false);
  CHECK(rex::cvar::GetFlagByName("anisotropic_override") == "2");
  CHECK_FALSE(page->status().busy);
  CHECK(page->Handle(NavCommand::kBack) == MenuScreen::Result::kBack);
}

TEST_CASE("A drafted upscaler already takes over the anti-aliasing rows", "[graphics_page]") {
  config::HostConfig config(TempFile("drafted_upscaler.toml"));
  const Upscaling upscaling("bilinear", false);
  const auto page = ui::CreateGraphicsPage(config, Services());
  Choose(*Find(*page, "UPSCALER"), "FSR 3");
  CHECK(Find(*page, "POST AA")->value() == "OFF (FSR 3)");
  CHECK_FALSE(Find(*page, "RACE MSAA")->is_enabled());
  CHECK(Find(*page, "SHARPNESS")->is_enabled());
  CHECK(Find(*page, "UPSCALER")->note() ==
        "Renders 1280x720, upscaled to 2560x1440 by FSR 3 (2.0x).");
}

TEST_CASE("Y applies, and START does not close while BACK is held for BACK+START",
          "[graphics_page]") {
  PadNavigator pad;
  pad.Poll(0, 0, 0, 0);
  CHECK(pad.Poll(PadNavigator::kButtonY, 0, 0, 10) == std::vector{NavCommand::kApply});
  CHECK(pad.Poll(PadNavigator::kBack, 0, 0, 20).empty());
  CHECK(pad.Poll(PadNavigator::kBack | PadNavigator::kStart, 0, 0, 30).empty());
  CHECK(pad.Poll(0, 0, 0, 40).empty());
  CHECK(pad.Poll(PadNavigator::kStart, 0, 0, 50) == std::vector{NavCommand::kClose});
}

TEST_CASE("UPSCALER says why a chosen upscaler does not run", "[graphics_page]") {
  config::HostConfig config(TempFile("reason.toml"));
  const Upscaling upscaling("dlss", false);
  const auto page = ui::CreateGraphicsPage(config, Services());
  const MenuRow& row = *Find(*page, "UPSCALER");
  CHECK(row.value() == "DLSS");
  CHECK(row.note() == "DLSS does not run here: needs an NVIDIA RTX GPU.");
}

TEST_CASE("While an upscaler runs, the notes give the render size, output size and factor",
          "[graphics_page]") {
  config::HostConfig config(TempFile("note.toml"));
  const Upscaling upscaling("fsr3", true);
  const auto page = ui::CreateGraphicsPage(config, Services());
  const std::string line = "Renders 1280x720, upscaled to 2560x1440 by FSR 3 (2.0x).";
  CHECK(Find(*page, "UPSCALER")->note() == line);
  CHECK(Find(*page, "RESOLUTION SCALE")->note() == line);
}

TEST_CASE("At the output size the notes name the upscaler's anti-aliasing mode", "[graphics_page]") {
  config::HostConfig config(TempFile("native.toml"));
  auto services = Services();
  services.output_size = [] { return std::optional(std::pair{1280u, 720u}); };
  {
    const Upscaling upscaling("dlss", true);
    const auto page = ui::CreateGraphicsPage(config, services);
    CHECK(Find(*page, "RESOLUTION SCALE")->note() == "Renders 1280x720, shown at that size with DLAA.");
  }
  const Upscaling upscaling("fsr3", true);
  const auto page = ui::CreateGraphicsPage(config, services);
  const std::string line = "Renders 1280x720, shown at that size with FSR 3 Native AA.";
  CHECK(Find(*page, "UPSCALER")->note() == line);
  CHECK(Find(*page, "RESOLUTION SCALE")->note() == line);
}

TEST_CASE("Without an upscaler the notes keep the plain stretch", "[graphics_page]") {
  config::HostConfig config(TempFile("stretch.toml"));
  const Upscaling upscaling("bilinear", false);
  const auto page = ui::CreateGraphicsPage(config, Services());
  CHECK(Find(*page, "RESOLUTION SCALE")->note() == "Renders 1280x720, stretched to 2560x1440.");
  CHECK(Find(*page, "UPSCALER")->note().empty());
}

TEST_CASE("An upscaler takes over POST AA and enables SHARPNESS", "[graphics_page]") {
  config::HostConfig config(TempFile("owned.toml"));
  const auto page = ui::CreateGraphicsPage(config, Services());
  const MenuRow& post_aa = *Find(*page, "POST AA");
  const MenuRow& sharpness = *Find(*page, "SHARPNESS");
  {
    const Upscaling upscaling("bilinear", false);
    CHECK(post_aa.is_enabled());
    CHECK_FALSE(sharpness.is_enabled());
  }
  {
    const Upscaling upscaling("dlss", true);
    CHECK(post_aa.value() == "OFF (DLSS)");
    CHECK_FALSE(post_aa.is_enabled());
    CHECK(sharpness.is_enabled());
    CHECK(sharpness.value() == "30 %");
  }
}

TEST_CASE("Every live and drafted upscaler and scale greys exactly the anti-aliasing rows or "
          "SHARPNESS",
          "[graphics_page]") {
  struct Case {
    const char* live;
    bool active;     // the live upscaler is upscaling
    bool nvidia;     // DLSS runs on this GPU
    const char* drafted;  // the UPSCALER row's drafted choice, or null
    uint32_t scale;       // the scale the renderer draws at
    const char* upscaling;  // the upscaler the rows should follow, or empty
  };
  const Case cases[] = {
      {"bilinear", false, false, nullptr, 1, ""},
      {"bilinear", false, false, "FSR 2", 1, "FSR 2"},
      {"bilinear", false, true, "DLSS", 1, "DLSS"},
      {"fsr3", true, false, nullptr, 1, "FSR 3"},
      {"fsr3", true, false, "OFF", 1, ""},
      {"fsr3", true, false, "FSR 2", 1, "FSR 2"},
      {"dlss", true, true, nullptr, 1, "DLSS"},
      {"dlss", true, true, "OFF", 1, ""},
      {"dlss", true, true, "FSR 3", 1, "FSR 3"},
      // Chosen in the file, but this GPU cannot run it, so nothing upscales.
      {"dlss", false, false, nullptr, 1, ""},
      {"dlss", false, false, "FSR 2", 1, "FSR 2"},
      // Chosen, but its runtime failed to start.
      {"fsr3", false, false, nullptr, 1, ""},
      // The output is 2560x1440: at 2x the upscaler runs at 1:1. A larger render (3x,
      // saved with the upscaler in the launcher) is downscaled without one, and choosing
      // an upscaler lowers the scale to 2x.
      {"bilinear", false, false, "FSR 2", 2, "FSR 2"},
      {"dlss", true, true, nullptr, 2, "DLSS"},
      {"fsr3", false, false, nullptr, 3, ""},
      {"bilinear", false, false, "FSR 2", 3, "FSR 2"},
      {"dlss", false, true, "FSR 3", 3, "FSR 3"},
  };
  for (const Case& c : cases) {
    CAPTURE(c.live, c.active, c.nvidia, c.drafted ? c.drafted : "-", c.scale);
    config::HostConfig config(TempFile("greying.toml"));
    const Upscaling live(c.live, c.active);
    const CvarsRestored restored(
        {"swap_post_effect", "fm4_showroom_msaa", "fm4_race_msaa", "resolution_scale"});
    rex::cvar::SetFlagByName("resolution_scale", std::to_string(c.scale));
    rex::cvar::SetFlagByName("swap_post_effect", "fxaa");
    rex::cvar::SetFlagByName("fm4_showroom_msaa", "2x");
    rex::cvar::SetFlagByName("fm4_race_msaa", "4x");
    auto services = c.nvidia ? NvidiaServices() : Services();
    services.draw_resolution_scale = [scale = c.scale] { return scale; };
    const auto page = ui::CreateGraphicsPage(config, services);
    if (c.drafted) {
      Choose(*Find(*page, "UPSCALER"), c.drafted);
    }
    const std::string upscaling = c.upscaling;
    const bool upscales = !upscaling.empty();
    CHECK(Find(*page, "SHARPNESS")->is_enabled() == upscales);
    const bool temporal = upscales && upscaling != "FSR 1";
    REQUIRE(Find(*page, "HUD"));
    CHECK(Find(*page, "HUD")->is_enabled() == temporal);
    CHECK(Find(*page, "UPSCALER")->is_enabled());
    CHECK(Find(*page, "RESOLUTION SCALE")->is_enabled());
    CHECK(Find(*page, "GRAPHICS PRESET")->is_enabled());
    for (const auto& [label, own] : {std::pair{"SHOWROOM MSAA", "2X"}, std::pair{"RACE MSAA", "4X"},
                                     std::pair{"POST AA", "FXAA"}}) {
      CAPTURE(label);
      const MenuRow& row = *Find(*page, label);
      CHECK(row.is_enabled() == !upscales);
      CHECK(row.value() == (upscales ? "OFF (" + upscaling + ")" : std::string(own)));
    }
    // The focus steps over the greyed rows.
    CHECK(FocusAfter(*page, "UPSCALER", NavCommand::kDown) ==
          (upscales ? "SHARPNESS" : "GRAPHICS PRESET"));
    CHECK(FocusAfter(*page, "GRAPHICS PRESET", NavCommand::kDown) ==
          (upscales ? "ANISOTROPIC FILTERING" : "SHOWROOM MSAA"));
    CHECK(FocusAfter(*page, "CROWDS", NavCommand::kDown) == (upscales ? "BLOOM" : "POST AA"));
    CHECK(FocusAfter(*page, "GRAPHICS PRESET", NavCommand::kUp) ==
          (temporal ? "HUD" : upscales ? "SHARPNESS" : "UPSCALER"));
    const std::string note = Find(*page, "RESOLUTION SCALE")->note();
    CAPTURE(note);
    if (upscales) {
      // DLSS at 1:1 goes by DLAA.
      CHECK((note.find(upscaling) != std::string::npos ||
             (upscaling == "DLSS" && note.find("DLAA") != std::string::npos)));
    } else {
      CHECK(note.find("upscaled to") == std::string::npos);
      CHECK(note.find("shown at that size with") == std::string::npos);
    }
  }
}

TEST_CASE("The native HUD choice applies live and survives switching to a spatial upscaler",
          "[graphics_page]") {
  const auto path = TempFile("native_hud.toml");
  std::filesystem::remove(path);
  config::HostConfig config(path);
  const CvarsRestored restored({"fh1_native_hud", "resolution_scale"});
  const Upscaling temporal("fsr3", true);
  rex::cvar::SetFlagByName("resolution_scale", "1");
  const auto page = ui::CreateGraphicsPage(config, Services());
  const MenuRow& hud = *Find(*page, "HUD");
  REQUIRE(hud.value() == "UPSCALED");
  Choose(hud, "NATIVE");
  page->Handle(NavCommand::kApply);
  Settle(*page);
  CHECK(rex::cvar::GetFlagByName("fh1_native_hud") == "true");
  const Upscaling spatial("fsr", false);
  const auto reopened = ui::CreateGraphicsPage(config, Services());
  CHECK_FALSE(Find(*reopened, "HUD")->is_enabled());
  CHECK(Find(*reopened, "HUD")->value() == "NATIVE");
  std::filesystem::remove(path);
}

TEST_CASE("FSR 1 upscales after MSAA and post AA, which stay, and SHARPNESS sets its sharpening",
          "[graphics_page]") {
  const auto path = TempFile("fsr1.toml");
  std::filesystem::remove(path);
  config::HostConfig config(path);
  const CvarsRestored restored({"swap_post_effect", "fm4_race_msaa", "resolution_scale",
                                "present_upscaler_sharpness", "present_fsr_sharpness_reduction"});
  rex::cvar::SetFlagByName("swap_post_effect", "fxaa");
  rex::cvar::SetFlagByName("fm4_race_msaa", "4x");
  {
    // Like the others, FSR 1 only upscales: choosing it lowers 3x to the 2x that fits 1440p.
    const Upscaling upscaling("bilinear", false);
    rex::cvar::SetFlagByName("resolution_scale", "3");
    auto services = Services();
    services.draw_resolution_scale = [] { return 3u; };
    const auto page = ui::CreateGraphicsPage(config, services);
    Choose(*Find(*page, "UPSCALER"), "FSR 1");
    CHECK(Find(*page, "RESOLUTION SCALE")->value() == "2X");
    CHECK(Find(*page, "UPSCALER")->note() ==
          "Resolution scale lowered to 2x: FSR 1 runs up to 2x on this 2560x1440 screen.");
  }
  const Upscaling upscaling("fsr", false);
  rex::cvar::SetFlagByName("resolution_scale", "1");
  const auto page = ui::CreateGraphicsPage(config, Services());
  CHECK(Find(*page, "UPSCALER")->note() ==
        "Renders 1280x720, upscaled to 2560x1440 by FSR 1 (2.0x).");
  CHECK(Find(*page, "POST AA")->value() == "FXAA");
  CHECK(Find(*page, "POST AA")->is_enabled());
  CHECK(Find(*page, "RACE MSAA")->value() == "4X");
  CHECK(Find(*page, "RACE MSAA")->is_enabled());
  CHECK(Find(*page, "SHARPNESS")->is_enabled());
  Choose(*Find(*page, "SHARPNESS"), "80 %");
  page->Handle(NavCommand::kApply);
  Settle(*page);
  CHECK(rex::cvar::GetFlagByName("present_upscaler_sharpness") == "80");
  CHECK(std::abs(std::stod(rex::cvar::GetFlagByName("present_fsr_sharpness_reduction")) - 0.4) <
        1e-6);
  std::filesystem::remove(path);
}

TEST_CASE("A saved FSR 1 at a scale larger than the screen is idle, without taking the "
          "anti-aliasing",
          "[graphics_page]") {
  config::HostConfig config(TempFile("idle_fsr1.toml"));
  const Upscaling upscaling("fsr", false);
  const CvarsRestored restored({"resolution_scale"});
  rex::cvar::SetFlagByName("resolution_scale", "3");
  auto services = Services();
  services.draw_resolution_scale = [] { return 3u; };
  const auto page = ui::CreateGraphicsPage(config, services);
  CHECK(Find(*page, "UPSCALER")->value() == "FSR 1 (OFF AT 3X)");
  CHECK(Find(*page, "UPSCALER")->note() ==
        "FSR 1 runs up to 2x on this 2560x1440 screen: at 3x the picture is downscaled without "
        "it.");
  CHECK_FALSE(Find(*page, "SHARPNESS")->is_enabled());
  CHECK(Find(*page, "RACE MSAA")->is_enabled());
}

TEST_CASE("A preset chosen while an upscaler greys the anti-aliasing rows sets them for later",
          "[graphics_page]") {
  config::HostConfig config(TempFile("greyed_preset.toml"));
  const Upscaling upscaling("bilinear", false);
  const CvarsRestored restored({"swap_post_effect", "fm4_showroom_msaa", "fm4_race_msaa"});
  rex::cvar::SetFlagByName("swap_post_effect", "none");
  rex::cvar::SetFlagByName("fm4_showroom_msaa", "4x");
  rex::cvar::SetFlagByName("fm4_race_msaa", "2x");
  const auto page = ui::CreateGraphicsPage(config, Services());
  const MenuRow& upscaler = *Find(*page, "UPSCALER");
  Choose(upscaler, "FSR 3");
  Choose(*Find(*page, "GRAPHICS PRESET"), "EXPERIMENTAL");
  CHECK(Find(*page, "POST AA")->value() == "OFF (FSR 3)");
  CHECK(Find(*page, "RACE MSAA")->unapplied());
  Choose(upscaler, "OFF");
  CHECK(Find(*page, "POST AA")->value() == "FXAA EXTREME");
  CHECK(Find(*page, "SHOWROOM MSAA")->value() == "4X");
  CHECK(Find(*page, "RACE MSAA")->value() == "4X");
  CHECK(Find(*page, "GRAPHICS PRESET")->value() == "EXPERIMENTAL");
  page->Handle(NavCommand::kApply);
  Settle(*page);
  CHECK(rex::cvar::GetFlagByName("swap_post_effect") == "fxaa_extreme");
  CHECK(rex::cvar::GetFlagByName("fm4_race_msaa") == "4x");
  CHECK(rex::cvar::GetFlagByName("present_effect") == "bilinear");
}

TEST_CASE("A greyed row cannot take the focus, so neither the pad nor the mouse changes it", "[graphics_page]") {
  config::HostConfig config(TempFile("greyed_input.toml"));
  const Upscaling upscaling("fsr3", true);
  const auto page = ui::CreateGraphicsPage(config, Services());
  const auto& rows = page->rows();
  const size_t race_msaa = size_t(std::find_if(rows.begin(), rows.end(), [](const MenuRow& row) {
                                    return row.label == "RACE MSAA";
                                  }) -
                                  rows.begin());
  CHECK_FALSE(page->SetFocus(race_msaa));
  CHECK(page->rows()[page->focus()].label != "RACE MSAA");
  CHECK(page->Handle(NavCommand::kApply) == MenuScreen::Result::kChanged);
  CHECK_FALSE(page->status().busy);
  CHECK(page->status().text.empty());
}

TEST_CASE("A saved upscaler that cannot run at the saved scale says so on its row and the "
          "scale's",
          "[graphics_page]") {
  config::HostConfig config(TempFile("idle_upscaler.toml"));
  const Upscaling upscaling("dlss", false);
  const CvarsRestored restored({"resolution_scale"});
  rex::cvar::SetFlagByName("resolution_scale", "3");
  auto services = NvidiaServices();
  services.draw_resolution_scale = [] { return 3u; };
  const auto page = ui::CreateGraphicsPage(config, services);
  const MenuRow& upscaler = *Find(*page, "UPSCALER");
  const MenuRow& scale = *Find(*page, "RESOLUTION SCALE");
  const std::string idle =
      "DLSS runs up to 2x on this 2560x1440 screen: at 3x the picture is downscaled without it, "
      "with MSAA and post AA instead.";
  CHECK(upscaler.value() == "DLSS (OFF AT 3X)");
  CHECK(upscaler.note() == idle);
  CHECK(scale.note() == "Renders 3840x2160, downscaled to 2560x1440. " + idle);
  CHECK(Find(*page, "RACE MSAA")->is_enabled());
  CHECK_FALSE(Find(*page, "SHARPNESS")->is_enabled());
  // A screen smaller than 1280x720 leaves the upscaler no scale at all, and limits none.
  rex::cvar::SetFlagByName("resolution_scale", "1");
  services.draw_resolution_scale = [] { return 1u; };
  services.output_size = [] { return std::optional(std::pair{1024u, 576u}); };
  const auto small = ui::CreateGraphicsPage(config, services);
  CHECK(Find(*small, "UPSCALER")->value() == "DLSS (OFF AT 1X)");
  CHECK(Find(*small, "UPSCALER")->note() ==
        "DLSS does not run on this 1024x576 screen: at 1x the picture is downscaled without it, "
        "with MSAA and post AA instead.");
  Choose(*Find(*small, "RESOLUTION SCALE"), "4X");
}

TEST_CASE("With an upscaler chosen, RESOLUTION SCALE offers only the scales that fit the screen",
          "[graphics_page]") {
  config::HostConfig config(TempFile("fitting_scales.toml"));
  const CvarsRestored restored({"resolution_scale"});
  rex::cvar::SetFlagByName("resolution_scale", "3");
  auto services = NvidiaServices();
  services.draw_resolution_scale = [] { return 3u; };
  const auto steps = [](const MenuRow& row, int direction, int count) {
    std::vector<std::string> values;
    for (int i = 0; i < count; ++i) {
      row.adjust(direction);
      values.push_back(row.value());
    }
    return values;
  };
  {
    // Without an upscaler every scale, supersampling included.
    const Upscaling upscaling("bilinear", false);
    const auto page = ui::CreateGraphicsPage(config, services);
    CHECK(steps(*Find(*page, "RESOLUTION SCALE"), +1, 2) ==
          std::vector<std::string>{"4X", "4X"});
    CHECK(steps(*Find(*page, "RESOLUTION SCALE"), -1, 4) ==
          std::vector<std::string>{"3X", "2X", "1X", "1X"});
  }
  {
    // A saved 3x under DLSS steps down into the fitting 1x and 2x and stays there: nothing
    // above fits, so right stops.
    const Upscaling upscaling("dlss", false);
    const auto page = ui::CreateGraphicsPage(config, services);
    const MenuRow& scale = *Find(*page, "RESOLUTION SCALE");
    CHECK(steps(scale, +1, 1) == std::vector<std::string>{"3X"});
    CHECK(steps(scale, -1, 3) == std::vector<std::string>{"2X", "1X", "1X"});
    CHECK(steps(scale, +1, 2) == std::vector<std::string>{"2X", "2X"});
    CHECK(Find(*page, "UPSCALER")->value() == "DLSS");
  }
  {
    // On a 4K screen 3x fits too.
    const Upscaling upscaling("fsr3", true);
    auto uhd = services;
    uhd.output_size = [] { return std::optional(std::pair{3840u, 2160u}); };
    const auto page = ui::CreateGraphicsPage(config, uhd);
    CHECK(steps(*Find(*page, "RESOLUTION SCALE"), -1, 3) ==
          std::vector<std::string>{"2X", "1X", "1X"});
    CHECK(steps(*Find(*page, "RESOLUTION SCALE"), +1, 3) ==
          std::vector<std::string>{"2X", "3X", "3X"});
  }
}

TEST_CASE("Choosing an upscaler over a scale above the screen drafts the scale down and says so",
          "[graphics_page]") {
  config::HostConfig config(TempFile("lowered_scale.toml"));
  // FSR 3 saved, not running: DLSS is one step on.
  const Upscaling upscaling("fsr3", false);
  const CvarsRestored restored({"resolution_scale"});
  rex::cvar::SetFlagByName("resolution_scale", "4");
  auto services = NvidiaServices();
  services.draw_resolution_scale = [] { return 4u; };
  const auto page = ui::CreateGraphicsPage(config, services);
  const MenuRow& upscaler = *Find(*page, "UPSCALER");
  const MenuRow& scale = *Find(*page, "RESOLUTION SCALE");
  CHECK(upscaler.value() == "FSR 3 (OFF AT 4X)");
  upscaler.adjust(+1);
  CHECK(upscaler.value() == "DLSS");
  CHECK(scale.value() == "2X");
  CHECK(scale.unapplied());
  CHECK(upscaler.unapplied());
  CHECK(upscaler.note() == "Resolution scale lowered to 2x: DLSS runs up to 2x on this 2560x1440 "
                           "screen.");
  CHECK(Find(*page, "POST AA")->value() == "OFF (DLSS)");
  CHECK(rex::cvar::GetFlagByName("resolution_scale") == "4");
  // The next change drops the note; turning the upscaler off keeps the lowered scale.
  upscaler.adjust(fm4_static_recomp::hostui::kAdjustCycle);
  CHECK(upscaler.value() == "OFF");
  CHECK(scale.value() == "2X");
  CHECK(upscaler.note().empty());
  // Discarding leaves the saved 4x as it was.
  CHECK(page->Handle(NavCommand::kBack) == MenuScreen::Result::kChanged);
  CHECK(page->Handle(NavCommand::kClear) == MenuScreen::Result::kBack);
  CHECK(rex::cvar::GetFlagByName("resolution_scale") == "4");
}

TEST_CASE("Keys keep the focus in the middle of a long list", "[host_menu]") {
  using fm4_static_recomp::hostui::FirstVisibleRow;
  CHECK(FirstVisibleRow(30, 0, 13, 3, std::nullopt) == 0);
  CHECK(FirstVisibleRow(30, 0, 13, 10, std::nullopt) == 4);
  CHECK(FirstVisibleRow(30, 0, 13, 29, std::nullopt) == 17);
  CHECK(FirstVisibleRow(10, 0, 13, 9, std::nullopt) == 0);
}

TEST_CASE("Pointing at a row does not scroll the list", "[host_menu]") {
  using fm4_static_recomp::hostui::FirstVisibleRow;
  CHECK(FirstVisibleRow(30, 0, 13, 12, 0) == 0);
  CHECK(FirstVisibleRow(30, 0, 13, 16, 4) == 4);
  // A focus the kept list no longer shows (a key moved it) centres again.
  CHECK(FirstVisibleRow(30, 0, 13, 20, 4) == 14);
}

namespace {

// A GRAPHICS page over clean aspect settings: the row at AUTO, the window at the built-in 16:9.
struct AspectPage {
  config::HostConfig config{TempFile("aspect.toml")};
  CvarsRestored restored{{"fm4_aspect_ratio", "window_aspect_ratio"}};
  std::unique_ptr<MenuScreen> page;
  AspectPage() {
    std::filesystem::remove(config.path());
    REQUIRE(config.Load());
    rex::cvar::SetFlagByName("fm4_aspect_ratio", "auto");
    rex::cvar::SetFlagByName("window_aspect_ratio", "16:9");
    page = ui::CreateGraphicsPage(config, Services());
  }
  ~AspectPage() { std::filesystem::remove(config.path()); }
  const MenuRow& row() const {
    const MenuRow* found = Find(*page, "ASPECT RATIO");
    REQUIRE(found);
    return *found;
  }
  // SAVE & APPLY with the row at `label`, then what the page waits for.
  void Apply(const char* label) {
    Choose(row(), label);
    page->Handle(NavCommand::kApply);
    Settle(*page);
  }
};

}  // namespace

// A source never overwrites what a higher-priority one set, and SetFlagByName is the highest: the
// window's shape starts from its default whatever ran before.
TEST_CASE("A window shape given as a launch option is kept", "[graphics_page]") {
  config::HostConfig config(TempFile("aspect-launch.toml"));
  std::filesystem::remove(config.path());
  const CvarsRestored restored{{"fm4_aspect_ratio"}};
  rex::cvar::ResetToDefault("window_aspect_ratio");
  REQUIRE(rex::cvar::SetFlagFromCommandLine("window_aspect_ratio", "free"));
  rex::cvar::SetFlagByName("fm4_aspect_ratio", "auto");
  const auto page = ui::CreateGraphicsPage(config, Services());
  const MenuRow* row = Find(*page, "ASPECT RATIO");
  REQUIRE(row);
  Choose(*row, "21:9");
  page->Handle(NavCommand::kApply);
  Settle(*page);
  CHECK(rex::cvar::GetFlagByName("fm4_aspect_ratio") == "21:9");
  CHECK(rex::cvar::GetFlagByName("window_aspect_ratio") == "free");
  rex::cvar::ResetToDefault("window_aspect_ratio");
  std::filesystem::remove(config.path());
}

TEST_CASE("ASPECT RATIO sits under FULLSCREEN and steps AUTO through the four shapes",
          "[graphics_page]") {
  AspectPage aspect;
  const auto& rows = aspect.page->rows();
  const auto at = [&rows](const char* label) {
    return std::find_if(rows.begin(), rows.end(),
                        [label](const MenuRow& row) { return row.label == label; });
  };
  REQUIRE(at("FULLSCREEN") != rows.end());
  CHECK(at("ASPECT RATIO") == at("FULLSCREEN") + 1);
  const MenuRow& row = aspect.row();
  CHECK(row.value() == "AUTO");
  CHECK_FALSE(row.description.empty());
  for (const char* label : {"16:9", "16:10", "21:9", "32:9"}) {
    row.adjust(+1);
    CHECK(row.value() == label);
  }
  // Right stops at the last shape; accept rolls over to the first, and from there to the next.
  row.adjust(+1);
  CHECK(row.value() == "32:9");
  row.adjust(fm4_static_recomp::hostui::kAdjustCycle);
  CHECK(row.value() == "AUTO");
  row.adjust(fm4_static_recomp::hostui::kAdjustCycle);
  CHECK(row.value() == "16:9");
  row.adjust(-1);
  row.adjust(-1);
  CHECK(row.value() == "AUTO");
}

TEST_CASE("Stretch saves the inverted letterbox flag and respects launch options", "[graphics_page]") {
  AspectPage aspect;
  const CvarsRestored restored{{"present_letterbox"}};
  rex::cvar::ResetToDefault("present_letterbox");
  const auto* stretch = Find(*aspect.page, "STRETCH TO FILL");
  REQUIRE(stretch);
  CHECK(stretch->value() == "OFF");
  stretch->adjust(+1);
  CHECK(stretch->value() == "ON");
  CHECK(rex::cvar::GetFlagByName("present_letterbox") == "true");
  aspect.page->Handle(NavCommand::kApply);
  Settle(*aspect.page);
  CHECK(rex::cvar::GetFlagByName("present_letterbox") == "false");
  REQUIRE(aspect.config.Load());
  CHECK(aspect.config.Get("present_letterbox").value_or("") == "false");
  rex::cvar::ResetToDefault("present_letterbox");
  ui::ApplySavedGraphicsSettings(aspect.config);
  CHECK(stretch->value() == "ON");
  rex::cvar::ResetToDefault("present_letterbox");
  REQUIRE(rex::cvar::SetFlagFromCommandLine("present_letterbox", "true"));
  ui::ApplySavedGraphicsSettings(aspect.config);
  CHECK(stretch->value() == "OFF");
  CHECK_FALSE(stretch->badge().empty());
  rex::cvar::ResetToDefault("present_letterbox");
}

TEST_CASE("Stretch previews the full output for the upscaler before applying", "[graphics_page]") {
  AspectPage aspect;
  const Upscaling upscaling("fsr3", true);
  const CvarsRestored restored{{"present_letterbox"}};
  rex::cvar::SetFlagByName("present_letterbox", "true");
  const auto* stretch = Find(*aspect.page, "STRETCH TO FILL");
  REQUIRE(stretch);
  Choose(aspect.row(), "21:9");
  const auto& scale = *Find(*aspect.page, "RESOLUTION SCALE");
  scale.adjust(+1);
  CHECK(scale.value() == "1X");
  stretch->adjust(+1);
  scale.adjust(+1);
  CHECK(scale.value() == "2X");
  stretch->adjust(-1);
  CHECK(Find(*aspect.page, "UPSCALER")->value() == "FSR 3 (OFF AT 2X)");
  CHECK(Find(*aspect.page, "RACE MSAA")->enabled());
  CHECK_FALSE(stretch->unapplied());
}

TEST_CASE("ASPECT RATIO is saved and applied", "[graphics_page]") {
  AspectPage aspect;
  aspect.row().adjust(+1);
  CHECK(aspect.row().value() == "16:9");
  CHECK(aspect.row().unapplied());
  aspect.page->Handle(NavCommand::kApply);
  CHECK(aspect.config.Get("fm4_aspect_ratio").value_or("") == "16:9");
  Settle(*aspect.page);
  CHECK(rex::cvar::GetFlagByName("fm4_aspect_ratio") == "16:9");
  CHECK_FALSE(aspect.row().unapplied());
}

TEST_CASE("A forced ratio shapes the window; auto and 16:9 leave it the built-in 16:9",
          "[graphics_page]") {
  AspectPage aspect;
  // The row's shown label, the cvar's value and the window's shape.
  for (const auto& [label, value, window] :
       std::array<std::array<const char*, 3>, 5>{{{"21:9", "21:9", "21:9"},
                                                   {"16:10", "16:10", "16:10"},
                                                   {"32:9", "32:9", "32:9"},
                                                   {"AUTO", "auto", "16:9"},
                                                   {"16:9", "16:9", "16:9"}}}) {
    aspect.Apply(label);
    CHECK(rex::cvar::GetFlagByName("fm4_aspect_ratio") == value);
    CHECK(rex::cvar::GetFlagByName("window_aspect_ratio") == window);
  }
}

TEST_CASE("The saved row is applied at start; an unknown value changes nothing", "[graphics_page]") {
  const auto path = TempFile("aspect-saved.toml");
  const CvarsRestored restored{{"fm4_aspect_ratio", "window_aspect_ratio"}};
  rex::cvar::SetFlagByName("fm4_aspect_ratio", "auto");
  rex::cvar::SetFlagByName("window_aspect_ratio", "16:9");
  config::HostConfig config(path);
  const auto saved = [&](const char* line) {
    {
      std::ofstream file(path);
      file << line << '\n';
    }
    REQUIRE(config.Load());
    ui::ApplySavedGraphicsSettings(config);
  };
  saved("fm4_aspect_ratio = \"16:10\"");
  CHECK(rex::cvar::GetFlagByName("fm4_aspect_ratio") == "16:10");
  CHECK(rex::cvar::GetFlagByName("window_aspect_ratio") == "16:10");
  saved("fm4_aspect_ratio = \"4:3\"");
  CHECK(rex::cvar::GetFlagByName("fm4_aspect_ratio") == "16:10");
  std::filesystem::remove(path);
}
