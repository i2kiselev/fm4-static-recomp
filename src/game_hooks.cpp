// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
// Hooks the recompiled game calls (config/rexglue/analysis/main-xex.toml).

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include <rex/chrono/clock.h>
#include <rex/cvar.h>
#include <rex/graphics/xenos.h>
#include <rex/input/mnk/mnk_input_driver.h>
#include <rex/logging.h>
#include <rex/memory.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/runtime.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/user_profile.h>
#include <rex/system/xmemory.h>
#include <rex/thread.h>
#include <rex/ui/upscaler.h>

#include "ui/hostui/glyph_atlas.h"
#include "ui/hostui/native_menu.h"
#include "audio_gain.h"
#include "custom_music.h"
#include "car_dirt.h"
#include "code_image_check.h"
#include "fence_wait.h"
#include "game_hooks.h"
#include "game_language.h"
#include "ui/gameplay_page.h"
#include "guest_addresses.h"
#include "input/controller_layout.h"
#include "input/input_context.h"
#include "input/prompt_strings.h"
#include "main_menu.h"
#include "narrator_mute.h"
#include "menu_mouse.h"
#include "quick_race_laps.h"
#include "scripted_input.h"
#include "shadow_map.h"
#include "string_log.h"
#include "ultrawide.h"
#include "ui/brand_assets.h"
#include "ui/manufacturer_query.h"
#include "ui/saved_item_mask.h"

REXCVAR_DEFINE_BOOL(fm4_road_detail_blur, true, "Forza Motorsport 4",
                    "Blur the road detail texture with camera motion, as the game does; off "
                    "keeps the detail the game renders for a still camera");
REXCVAR_DEFINE_BOOL(fm4_car_dirt, true, "Forza Motorsport 4",
                    "The dirt cars gather in races; off leaves cars clean");
REXCVAR_DEFINE_BOOL(fm4_depth_of_field, true, "Forza Motorsport 4",
                    "Depth of field where the game uses it (showroom, pre-race and replay "
                    "cameras, photo mode); a change applies from the next screen");
REXCVAR_DEFINE_BOOL(fm4_upscaler_replay_blur, false, "Forza Motorsport 4",
                    "Keep the replay cameras' motion blur while a temporal upscaler (DLSS, "
                    "FSR 2/3) runs; off by default: the upscaler turns its smear around the "
                    "car's mirrors and exhaust pipes into ghosting");
REXCVAR_DEFINE_INT32(fm4_frame_rate, 120, "Forza Motorsport 4",
                     "Frame rate, 60 (the console's races) to 240, or down to 30 to test slow "
                     "processors: the guest vblank rate (fh1_guest_vblank_hz) in races, "
                     "menus and the showroom")
    .range(30, 240);
REXCVAR_DEFINE_BOOL(fm4_fast_loading, false, "Forza Motorsport 4",
                    "Diagnostics: run the guest vblank at 480 Hz during race loads and returns "
                    "to the menus. This can disrupt audio");
REXCVAR_DEFINE_INT32(fm4_debug_vblank_hz, 0, "Forza Motorsport 4",
                     "Diagnostics: override the normal guest vblank rate, for example 360 or "
                     "480 Hz, to measure throughput above the player frame-rate range; 0 is off. "
                     "fm4_fast_loading and fm4_console_rate take precedence")
    .range(0, 2000)
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_BOOL(fm4_guest_fence_wait, true, "Forza Motorsport 4",
                    "Windows and Linux: the game's GPU fence wait sleeps in short steps once "
                    "it lasts longer than 50 us instead of polling one core at 100 %; false "
                    "polls as the console code does")
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_STRING(fm4_aspect_ratio, "auto", "Forza Motorsport 4",
                      "The shape races and the other adapted views are drawn at: auto takes the "
                      "screen's own; 16:9, 16:10, 21:9 or 32:9 fit it with bars and shape a window")
    .allowed({"auto", "16:9", "16:10", "21:9", "32:9"})
    .lifecycle(rex::cvar::Lifecycle::kHotReload);
REXCVAR_DEFINE_INT32(fm4_menu_vblank_hz, 0, "Forza Motorsport 4",
                     "Diagnostics: vblanks per second the game's main loop sees outside races, "
                     "the nearest whole fraction of the guest vblank (0 = every vblank)");

// The GAMEPLAY page defines it, with its other settings.
REXCVAR_DECLARE(bool, fm4_hide_online_items);

REXCVAR_DEFINE_BOOL(fm4_console_rate, false, "Forza Motorsport 4",
                    "Diagnostics: the console's pacing, a 60 Hz guest vblank everywhere (races "
                    "at 60 fps, the showroom and other half-rate scenes at 30); overrides "
                    "fm4_frame_rate and fm4_menu_vblank_hz");

REXCVAR_DEFINE_BOOL(fm4_full_rate_scenes, true, "Forza Motorsport 4",
                    "Render the scenes the game draws at half the frame rate (showroom, "
                    "pre-race screen, Autovista) at the full rate; false is the game's own "
                    "half rate");

REXCVAR_DEFINE_INT32(fm4_shadow_map_size, 0, "Forza Motorsport 4",
                     "Size of the car shadow map in guest pixels, 512 (the console's, 4x "
                     "MSAA) to 768 (2x MSAA), before the resolution scale; 0 is 768 while a "
                     "temporal upscaler takes a 1x frame, else 512; applies from the next "
                     "scene load");

REXCVAR_DEFINE_INT32(fm4_ground_shadow_size, 0, "Forza Motorsport 4",
                     "Size of the races' ground shadow map in guest pixels, 256 (the "
                     "console's) to 768, before the resolution scale; 0 is 512 while a "
                     "temporal upscaler takes a 1x frame, else 256; applies from the next "
                     "scene load");

REXCVAR_DEFINE_INT32(fm4_reflection_cube_size, 256, "Forza Motorsport 4",
                     "Face size of the cars' reflection cube in guest pixels, 256 (the "
                     "console's) to 512, before the resolution scale; applies from the next "
                     "scene load");

REXCVAR_DEFINE_BOOL(fm4_skip_intro, false, "Forza Motorsport 4",
                    "Skip the startup disclaimer and the studio logo videos (the game's own "
                    "disablesplashintro developer option)");

REXCVAR_DEFINE_DOUBLE(fm4_ui_speed, 1.0, "Forza Motorsport 4",
                      "Speed of the menus' animations against real time (1 = the console's)");


REXCVAR_DEFINE_BOOL(fm4_hook_census, false, "Forza Motorsport 4",
                    "Diagnostics: log each midasm hook's first hit (Hook census: <name>), for "
                    "the render tests' check that a code image reaches the hooks 1.0 does");

REXCVAR_DEFINE_INT32(fm4_car_min_substeps, 0, "Forza Motorsport 4",
                     "A car's physics substeps per tick are at least this many (0: the game's own count)");
REXCVAR_DEFINE_STRING(fm4_physics_log, "", "Forza Motorsport 4",
                      "Diagnostics: a CSV file that receives every main loop time step, every "
                      "car's physics substep count and, ten times a simulated second, the "
                      "car's state");

// The render scenario settings below force values over the game's own; each
// one's console value leaves its values to the game.
REXCVAR_DEFINE_STRING(fm4_level_of_detail, "console", "Forza Motorsport 4",
                      "Car level of detail: console, high (slightly longer LOD distances and a "
                      "looser rank floor) or ultra (longer distances, LOD0 kept and used for the "
                      "player's car, LOD0 wheels). Applies from the next race load")
    .allowed({"console", "high", "ultra"});
REXCVAR_DEFINE_BOOL(fm4_full_rate_mirror, false, "Forza Motorsport 4",
                    "Draw the mirror every frame with up to 16 cars and the cones and barriers, "
                    "where the game halves its rate and draws 6 cars (12- and 16-car races)");
REXCVAR_DEFINE_BOOL(fm4_full_rate_bloom, false, "Forza Motorsport 4",
                    "Bloom every frame, where the game skips alternate frames (16-car races)");
REXCVAR_DEFINE_BOOL(fm4_soft_particles, false, "Forza Motorsport 4",
                    "Soft particles in races, as the game does in replays and photo mode");
REXCVAR_DEFINE_BOOL(fm4_scenery_shadows, false, "Forza Motorsport 4",
                    "Shadows of cones and barriers in races, as the game does in replays and "
                    "photo mode");
REXCVAR_DEFINE_STRING(fm4_reflection_updates, "console", "Forza Motorsport 4",
                      "Faces of the cars' reflection cube redrawn per frame: console (none in "
                      "16-car races and split screen), every_race (the console's rate there too) "
                      "or double")
    .allowed({"console", "every_race", "double"});
REXCVAR_DEFINE_STRING(fm4_showroom_msaa, "4x", "Forza Motorsport 4",
                      "MSAA of the showroom, menus, pre-race, replays and photo mode: 4x (the "
                      "game's, three tiles), 2x (two) or off (one)")
    .allowed({"4x", "2x", "off"});
REXCVAR_DEFINE_STRING(fm4_race_msaa, "2x", "Forza Motorsport 4",
                      "MSAA of races, the countdown and the results: 2x (the game's, two "
                      "tiles; 4x in races alone on track), 4x (three) or off (one)")
    .allowed({"4x", "2x", "off"});
REXCVAR_DEFINE_BOOL(fm4_crowds_every_race, false, "Forza Motorsport 4",
                    "Crowds in every race, where the game leaves them out (1- and 16-car races)");
REXCVAR_DEFINE_STRING(fm4_render_scenario_omit, "", "Forza Motorsport 4",
                      "Diagnostics: render scenario values left to the game, comma-separated: "
                      "tiling, lod_thresholds, focus_lod, other_lod, lod_distances, keep_lod0, "
                      "force_no_lod0, wheel_lod, mirror_collidables, collidable_shadows, crowds, "
                      "reflections, mirror_cars, mirror_half_rate, bloom_half_rate, "
                      "soft_particles");
REXCVAR_DEFINE_STRING(fm4_graphics_lod_thresholds, "", "Forza Motorsport 4",
                      "Diagnostics: the car LOD rank thresholds of fm4_level_of_detail high and "
                      "ultra as lod1,lod2,count (the console's are 2,4,6: the two nearest other "
                      "cars may use the best LOD, the next two the middle one, and both limits "
                      "drop by one once six cars are visible)");

namespace {

// One log line per hook function on its first hit, under fm4_hook_census; after it, a
// relaxed load (hot hooks run per string lookup or per car substep).
#define FM4_HOOK_CENSUS()                                        \
  do {                                                           \
    static std::atomic_flag fm4_hook_hit;                        \
    if (!fm4_hook_hit.test(std::memory_order_relaxed) &&         \
        !fm4_hook_hit.test_and_set(std::memory_order_relaxed)) { \
      NoteHookHit(__func__);                                     \
    }                                                            \
  } while (false)

void NoteHookHit(const char* hook) {
  if (REXCVAR_GET(fm4_hook_census)) {
    REXLOG_INFO("Hook census: {}", hook);
  }
}

std::atomic<bool> g_race_session{false};
std::atomic<float> g_window_aspect_scale{1.0f};
std::atomic<const fm4_static_recomp::AspectRatioChoice*> g_forced_aspect{nullptr};
std::atomic<uint32_t> g_output_width{0}, g_output_height{0};

// True while the output's shape has the views adapted. A 16:9 screen never is, whatever ASPECT
// RATIO says: its picture stays the stock one, hooks included.
bool ViewAdapts() { return g_window_aspect_scale.load(std::memory_order_relaxed) != 1.0f; }

float StoredAspectScale() {
  return fm4_static_recomp::AspectScale(g_forced_aspect.load(std::memory_order_relaxed),
                                        g_output_width.load(std::memory_order_relaxed),
                                        g_output_height.load(std::memory_order_relaxed));
}

void ApplyAspectRatio(std::string_view setting) {
  g_forced_aspect.store(fm4_static_recomp::ForcedAspectRatio(setting), std::memory_order_relaxed);
  g_window_aspect_scale.store(StoredAspectScale(), std::memory_order_relaxed);
}

// The saved settings, the GRAPHICS page and the dev tools each change fm4_aspect_ratio their own
// way: the views follow every one of them from here.
struct AspectRatioChanges {
  AspectRatioChanges() {
    rex::cvar::RegisterChangeCallback(
        "fm4_aspect_ratio", [](std::string_view, std::string_view value) { ApplyAspectRatio(value); });
  }
} const g_aspect_ratio_changes;

std::atomic<float> g_view_aspect_scale{1.0f};
std::atomic<float> g_race_aspect_scale{1.0f};
std::atomic<bool> g_race_view_seen{false};
std::atomic<bool> g_split_screen{false};
using fm4_static_recomp::SplitScreenMenu;
std::atomic<SplitScreenMenu> g_split_menu{SplitScreenMenu::kNone};
std::atomic<uint32_t> g_showroom_control{0};
std::atomic<uint32_t> g_showroom_background{0};
fm4_static_recomp::PaintExitView g_paint_exit_view;
std::atomic<bool> g_autovista_picker{false};
std::atomic<bool> g_autovista_walkaround{false};
std::atomic<uint32_t> g_showroom_view_seen{0};
using fm4_static_recomp::FreePlayPicker;
std::atomic<bool> g_splash_seen{false};
std::atomic<bool> g_replay_theater{false};
enum class CareerPage { kNone, kCareerMenu, kEventList, kWorldTour, kWorldTourStart, kRaceInfo, kRaceLoading, kRaceUnloading, kFreePlayLoading, kProfile, kProfileChild, kWorkshop, kWorkshopPicker, kUpgradeShop, kTuneSetup };
std::atomic<CareerPage> g_career_navigation{CareerPage::kNone};
std::atomic<CareerPage> g_career_event_seen{CareerPage::kNone};
std::atomic<CareerPage> g_career_event_layout{CareerPage::kNone};
std::atomic<bool> g_splash_layout{false};
std::atomic<FreePlayPicker> g_picker_seen{FreePlayPicker::kNone};
std::atomic<FreePlayPicker> g_picker_layout{FreePlayPicker::kNone};
std::atomic<bool> g_picker_carousel_wide{false};
void PublishPickerRows(const uint8_t* base, uint32_t scene, FreePlayPicker picker);
// Main loop ticks, for the UI placement's per-tick content extents.
std::atomic<uint64_t> g_ui_tick{0};
std::atomic<bool> g_advanced_camera{false};
std::atomic<uint32_t> g_upgrade_shop{0}, g_upgrade_car{0};
// Set when the switches below own gpu_pixel_shader_constant_override (none was given at launch).
std::atomic<bool> g_switches_own_override{false};
std::atomic<bool> g_applied_replay_blur{true};
// The main loop's measured milliseconds since the showroom's and the UI's last update.
std::atomic<uint32_t> g_showroom_pending_ms{0};
std::atomic<uint32_t> g_ui_pending_ms{0};

// The guest vblank paces the main loop, which waits for one each tick, and D3D
// flips each swap on one. Races and menus wake on every vblank, so the frame rate
// is the vblank rate; a fixed menu rate above the display's refresh fills a FIFO
// swapchain's queue (about 100 ms of lag at 60 Hz).
constexpr char kVblankHzOption[] = "fh1_guest_vblank_hz";
constexpr double kConsoleVblankHz = 60.0;
// Shader warm-up waits for the load markers even at the normal vblank rate.
constexpr double kLoadVblankHz = 480.0;
std::atomic<bool> g_race_load{false};
// A quit to the menus opens the loading screen while the race's cars still
// step, so only a car step after a tick without any ends a load.
std::atomic<bool> g_car_stepped{false};
std::atomic<bool> g_race_load_cars_stopped{false};
std::mutex g_race_load_mutex;
std::chrono::steady_clock::time_point g_race_load_start;

void EndRaceLoad(const char* reason, bool after_start_only = false) {
  if (!g_race_load.load(std::memory_order_relaxed)) {
    return;
  }
  const std::lock_guard lock(g_race_load_mutex);
  const auto elapsed = std::chrono::steady_clock::now() - g_race_load_start;
  // The menu's last ticks can still run just after the loading screen opens.
  if (!g_race_load.load(std::memory_order_relaxed) ||
      (after_start_only && elapsed < std::chrono::seconds(1))) {
    return;
  }
  g_race_load.store(false, std::memory_order_relaxed);
  REXLOG_INFO("Race load: finished after {:.2f} s ({})",
              std::chrono::duration<double>(elapsed).count(), reason);
}

// The PC OPTIONS entry of My Profile -> Options (the GRAPHICS and KEYBOARD
// tabs): an action and a string key of its own. The key is free in every string table (IDS_Graphics' hash, 0x7157,
// is LiveStrings' IDS_MatchmakingBlockedTitle).
constexpr uint32_t kGraphicsAction = 23;
constexpr uint32_t kGraphicsStringKey = 0x7158;
using fm4_guest::kMakeLocString;
using fm4_guest::kMakeMenuLabel;
using fm4_guest::kMenuAddItem;

std::mutex g_graphics_page_mutex;
fm4_static_recomp::GraphicsPageOpener g_graphics_page_opener;
std::mutex g_input_tick_mutex;
std::function<void()> g_input_tick;

// The prompt text source and the guest copies of the texts it made, kept for
// as long as the game may hold them.
std::mutex g_prompt_text_mutex;
std::function<std::optional<std::u16string>(uint16_t, std::u16string_view)> g_prompt_text_source;
std::unordered_map<std::u16string, uint32_t> g_prompt_texts;

std::mutex g_string_log_mutex;
fm4_static_recomp::StringShownLog g_string_log;

using fm4_guest::kStringLookup;
using fm4_guest::kTextAssign;
using fm4_guest::kRaceCameraAspectReturn;
using fm4_guest::kRaceVisibilityAspectReturn;
using fm4_guest::kTextSetupGetTextReturn;

// Scene text elements built from a prompt string (element data -> its key, the table's text,
// the text it shows), so a device switch can rewrite them while their scene is up.
struct LivePromptText {
  uint16_t key;
  std::u16string original;
  std::u16string shown;
  // The layout after a rewrite measures the text it replaced (ALIGN_TO lines hug that width),
  // so the element lays out once more on its next update.
  bool relayout = false;
};
std::mutex g_live_prompt_mutex;
std::unordered_map<uint32_t, LivePromptText> g_live_prompts;

// A text element's text is a wide string at +0x84 (a 16-byte inline buffer while the capacity
// is below 8, length at +0x94, capacity at +0x98); the element lays it out again while +0x119
// is set, as the game's own SetText does.
constexpr uint32_t kTextElementString = 0x84;
constexpr uint32_t kTextElementLength = 0x94;
constexpr uint32_t kTextElementCapacity = 0x98;
constexpr uint32_t kTextElementLayout = 0x119;

// A NUL-terminated big-endian UTF-16 copy of the text on the system heap.
uint32_t GuestText(std::u16string_view text) {
  const uint32_t address =
      rex::system::kernel_state()->memory()->SystemHeapAlloc(uint32_t(2 * (text.size() + 1)));
  uint8_t* const host = rex::system::kernel_state()->memory()->virtual_membase() + address;
  for (size_t i = 0; i <= text.size(); ++i) {
    const char16_t c = i < text.size() ? text[i] : u' ';
    host[2 * i] = uint8_t(c >> 8);
    host[2 * i + 1] = uint8_t(c);
  }
  return address;
}

std::u16string ReadGuestText(const uint8_t* base, uint32_t address) {
  std::u16string text;
  for (const uint8_t* at = base + address; text.size() < 4096; at += 2) {
    const char16_t c = char16_t(at[0] << 8 | at[1]);
    if (!c) {
      break;
    }
    text.push_back(c);
  }
  return text;
}

uint32_t LoadGuestWord(const uint8_t* base, uint32_t address);

std::u16string ReadElementText(const uint8_t* base, uint32_t element) {
  const uint32_t length = LoadGuestWord(base, element + kTextElementLength);
  const uint32_t capacity = LoadGuestWord(base, element + kTextElementCapacity);
  if (length > capacity) {
    return {};
  }
  const uint32_t data = capacity < 8 ? element + kTextElementString
                                     : LoadGuestWord(base, element + kTextElementString);
  std::u16string text;
  for (uint32_t i = 0; i < length; ++i) {
    const uint8_t* const at = base + data + 2 * i;
    text.push_back(char16_t(at[0] << 8 | at[1]));
  }
  return text;
}

// Calls a guest function from a hook on a copy of the live context, below the
// hooked frame's stack, leaving the hooked code's registers as they were.
uint32_t CallGuest(PPCContext& ctx, uint8_t* base, uint32_t stack, uint32_t address,
                   std::initializer_list<uint32_t> args) {
  PPCFunc* const function = rex::runtime::ResolveIndirectFunction(address);
  if (!function) {
    return 0;
  }
  const uint32_t saved_csr = ctx.fpscr.csr;
  PPCContext nested = ctx;
  nested.dispatch_address = 0;
  nested.lr = 0;
  nested.r1.u32 = stack - 0x70;
  PPCRegister* const registers[] = {&nested.r3, &nested.r4, &nested.r5,
                                    &nested.r6, &nested.r7, &nested.r8};
  size_t index = 0;
  for (uint32_t arg : args) {
    registers[index++]->u64 = arg;
  }
  function(nested, base);
  ctx.fpscr.csr = saved_csr;
  ctx.fpscr.setcsr(saved_csr);
  return nested.r3.u32;
}

// The settings fill the override layer of the game's render scenario manager, which
// its accessors consult before the stack of RenderScenarios\*.xml files, so they win in
// every scenario. Ids are CDynamicRenderSettings control ids.
struct ScenarioValue {
  uint32_t id;
  bool byte;
  uint32_t count;
  std::array<uint32_t, 3> words;
};

constexpr ScenarioValue Byte(uint32_t id, uint8_t value) { return {id, true, 1, {value}}; }

constexpr ScenarioValue Words(uint32_t id, uint32_t a, uint32_t b = 0, uint32_t c = 0,
                              uint32_t count = 1) {
  return {id, false, count, {a, b, c}};
}

constexpr ScenarioValue Floats(uint32_t id, float a, float b, float c) {
  return {id, false, 3,
          {std::bit_cast<uint32_t>(a), std::bit_cast<uint32_t>(b), std::bit_cast<uint32_t>(c)}};
}

constexpr ScenarioValue Float(uint32_t id, float value) {
  return {id, false, 1, {std::bit_cast<uint32_t>(value)}};
}

enum : uint32_t {
  kTilingScenario = 1,
  kUITilingScenario = 2,
  kCarLODThresholds = 7,
  kCarFocusLODMinMax = 8,
  kCarNonFocusLODMinMax = 9,
  kCarLODTransDist = 10,
  kCarKeepLOD0 = 11,
  kCarForceNoLOD0 = 12,
  kCarMinWheelLOD = 13,
  kCollidablesInMirror = 18,
  kCollidableShadows = 19,
  kCrowdLoad = 20,
  kEnvMapFrequencyScale = 29,
  kMaxCarsInMirror = 30,
  kHalfRateMirror = 31,
  kHalfRateBloom = 32,
  kSoftParticles = 33,
};

constexpr ScenarioValue kHighDetail[] = {
    Words(kCarLODThresholds, 3, 5, 7, 3),
    Floats(kCarLODTransDist, 20.0f, 35.0f, 70.0f),
};

// Other cars keep the game's LOD range (CarNonFocusLODMinMax 0..5), and the
// distances let them reach LOD3 as on the console: a car held at LOD2 or
// better far away keeps a projected shadow the game does not expect there,
// which then shows only its outline for a moment.
constexpr ScenarioValue kUltraDetail[] = {
    Words(kCarLODThresholds, 4, 6, 8, 3),
    Floats(kCarLODTransDist, 30.0f, 60.0f, 120.0f),
    Words(kCarMinWheelLOD, 0),
    Byte(kCarKeepLOD0, 1),
    Byte(kCarForceNoLOD0, 0),
    Words(kCarFocusLODMinMax, 0, 0, 0, 2),
};

constexpr ScenarioValue kFullRateMirror[] = {
    Byte(kHalfRateMirror, 0),
    Words(kMaxCarsInMirror, 16),
    Byte(kCollidablesInMirror, 1),
};
constexpr ScenarioValue kFullRateBloom[] = {Byte(kHalfRateBloom, 0)};
constexpr ScenarioValue kSoftParticlesOn[] = {Byte(kSoftParticles, 1)};
constexpr ScenarioValue kSceneryShadowsOn[] = {Byte(kCollidableShadows, 1)};
constexpr ScenarioValue kReflectionsEveryRace[] = {Float(kEnvMapFrequencyScale, 1.0f)};
constexpr ScenarioValue kReflectionsDouble[] = {Float(kEnvMapFrequencyScale, 2.0f)};
constexpr ScenarioValue kCrowdsEveryRace[] = {Byte(kCrowdLoad, 1)};

constexpr std::pair<std::string_view, uint32_t> kScenarioValueNames[] = {
    {"tiling", kTilingScenario},
    {"lod_thresholds", kCarLODThresholds},
    {"focus_lod", kCarFocusLODMinMax},
    {"other_lod", kCarNonFocusLODMinMax},
    {"lod_distances", kCarLODTransDist},
    {"keep_lod0", kCarKeepLOD0},
    {"force_no_lod0", kCarForceNoLOD0},
    {"wheel_lod", kCarMinWheelLOD},
    {"mirror_collidables", kCollidablesInMirror},
    {"collidable_shadows", kCollidableShadows},
    {"crowds", kCrowdLoad},
    {"reflections", kEnvMapFrequencyScale},
    {"mirror_cars", kMaxCarsInMirror},
    {"mirror_half_rate", kHalfRateMirror},
    {"bloom_half_rate", kHalfRateBloom},
    {"soft_particles", kSoftParticles},
};

// The ids fm4_render_scenario_omit names; read once, as the option is a
// launch option.
// fm4_graphics_lod_thresholds as three numbers, or nothing.
std::optional<std::array<uint32_t, 3>> LodThresholdsOverride() {
  static const std::optional<std::array<uint32_t, 3>> thresholds =
      []() -> std::optional<std::array<uint32_t, 3>> {
    std::array<uint32_t, 3> values;
    const std::string text = REXCVAR_GET(fm4_graphics_lod_thresholds);
    if (std::sscanf(text.c_str(), "%u,%u,%u", &values[0], &values[1], &values[2]) != 3) {
      return std::nullopt;
    }
    return values;
  }();
  return thresholds;
}

uint64_t OmittedScenarioMask() {
  static const uint64_t mask = [] {
    uint64_t omitted = 0;
    const std::string list = REXCVAR_GET(fm4_render_scenario_omit);
    size_t at = 0;
    while (at <= list.size()) {
      size_t end = list.find(',', at);
      if (end == std::string::npos) {
        end = list.size();
      }
      const std::string_view name = std::string_view(list).substr(at, end - at);
      for (const auto& [known, id] : kScenarioValueNames) {
        if (name == known) {
          omitted |= uint64_t(1) << id;
        }
      }
      at = end + 1;
    }
    return omitted;
  }();
  return mask;
}

constexpr uint64_t ValueMask(std::span<const ScenarioValue> values) {
  uint64_t mask = 0;
  for (const ScenarioValue& value : values) {
    mask |= uint64_t(1) << value.id;
  }
  return mask;
}

constexpr uint64_t kSettingsOwnedMask =
    ValueMask(kHighDetail) | ValueMask(kUltraDetail) | ValueMask(kFullRateMirror) |
    ValueMask(kFullRateBloom) | ValueMask(kSoftParticlesOn) | ValueMask(kSceneryShadowsOn) |
    ValueMask(kReflectionsEveryRace) | ValueMask(kCrowdsEveryRace);

using fm4_guest::kControlOffsetTable;
using fm4_guest::kScenarioManagerPointer;
constexpr uint32_t kOverrideValueOffset = 0x40;
constexpr uint32_t kOverrideMaskOffset = 0x60;

uint32_t LoadGuestWord(const uint8_t* address) {
  uint32_t word;
  std::memcpy(&word, address, sizeof(word));
  return std::byteswap(word);
}

void StoreGuestWord(uint8_t* address, uint32_t value) {
  value = std::byteswap(value);
  std::memcpy(address, &value, sizeof(value));
}

// Above 768 the variance map's colour and depth surfaces fit the 10 MB of
// EDRAM only without MSAA (1024 at 1x); sizes that lose the MSAA are not offered.
struct ShadowSizes {
  uint32_t variance;
  uint32_t ground;
};

std::atomic<ShadowSizes> g_race_shadow_sizes{};

ShadowSizes ConfiguredShadowSizes() {
  const auto* graphics = rex::system::kernel_state()->emulator()->graphics_system();
  const uint32_t scale = graphics ? graphics->draw_resolution_scale() : 1;
  const bool temporal = rex::ui::IsTemporalUpscalerActive();
  return {fm4_static_recomp::ShadowMapSize(REXCVAR_GET(fm4_shadow_map_size), scale, temporal),
          fm4_static_recomp::GroundShadowSize(REXCVAR_GET(fm4_ground_shadow_size), scale, temporal)};
}

// The cube's faces render with 4x MSAA: above 512 their colour and depth no
// longer fit the 10 MB of EDRAM.
uint32_t ReflectionCubeSize() {
  return uint32_t(std::clamp(REXCVAR_GET(fm4_reflection_cube_size), 256, 512));
}

// Guest physical memory for a texture the game would place in its shared
// memory, which has room for the console size only. One buffer for the
// session; a setup that needs more replaces it, and every setup rewrites the
// texture header, so nothing keeps the old address.
class SessionBuffer {
 public:
  uint32_t Get(uint32_t bytes, const char* name) {
    if (size_ >= bytes) {
      return address_;
    }
    auto* const memory = rex::system::kernel_state()->memory();
    if (address_) {
      memory->SystemHeapFree(address_);
    }
    address_ = memory->SystemHeapAlloc(bytes, 0x1000, rex::memory::kSystemHeapPhysical);
    size_ = address_ ? bytes : 0;
    REXLOG_INFO("{}: {} bytes at {:08X}", name, bytes, address_);
    return address_;
  }

 private:
  uint32_t address_ = 0;
  uint32_t size_ = 0;
};

// The override layer holds one value for every scenario, but the pre-race and
// race phases need different MSAA, so SHOWROOM MSAA and RACE MSAA rewrite the
// tiling in the scenario files themselves, each file as it is pushed (the
// Fm4ScenarioPush hook says why). A setting at the game's own choice writes the
// file's value back: 1-car races are 4x on the console, unlike the rest. The
// splitscreen files keep their 1280x360 tiling.
enum class TilingGroup { kShowroom, kRace };

struct ScenarioFile {
  uint32_t address;
  TilingGroup group;
  // Indexed by control id; only the ids the file sets.
  std::array<std::optional<uint32_t>, 3> tiling;
  // A race's start sequence ("*_321_and_PostRace") rather than the race after GO ("*_Race").
  bool countdown = false;
};

std::mutex g_scenario_files_mutex;
std::vector<ScenarioFile> g_scenario_files;
// The last render scenario pushed is a race one, and that one a start sequence (QUICK RESTART).
std::atomic<bool> g_race_view{false};
std::atomic<bool> g_race_countdown{false};

double SteadySeconds() {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// QUICK RESTART without the menus. The pause menu's "restart confirmed" handler and the pre-race
// screen's START RACE are run on the UI thread, from a text element's update, once each screen
// is up: the scene's name is set after its constructor, so the newest race menu scene is
// checked by name each time.
constexpr std::string_view kPauseMenuName = "925_PAUSE_MENU";
constexpr std::string_view kPreRaceName = "4_C_INI_PRERACE";
constexpr uint32_t kSceneName = 16;  // the scene's name
// The scene's "going to another screen" flag (set when the screen manager takes a request; a
// scene still opening refuses it, so the restart is asked again).
constexpr uint32_t kSceneNavigating = 272;
std::atomic<uint32_t> g_last_race_scene{0};
std::atomic<double> g_last_race_scene_time{0};
std::atomic<int> g_pause_restart{0};  // 0 off, 1 requested, 2 taken
std::atomic<bool> g_prerace_start{false};
// START RACE on the pre-race screen (UI thread): the scene called, when, how often, and whether it took it (its
// navigating flag set). The pad thread clears them for a new restart (RequestPreRaceStart).
std::atomic<uint32_t> g_prerace_called_scene{0};
std::atomic<double> g_prerace_called_at{0};
std::atomic<int> g_prerace_calls{0};
std::atomic<bool> g_prerace_taken{false};
std::atomic<int> g_pause_tries{0};  // the pause menu's refusals for this request

bool SceneIs(const uint8_t* base, uint32_t scene, std::string_view name) {
  return scene &&
         std::string_view(reinterpret_cast<const char*>(base + scene + kSceneName), name.size()) == name;
}

void RunQuickRestartRequests(PPCContext& ctx, uint8_t* base, uint32_t stack) {
  // Text elements update many times a frame: one look per 30 ms is plenty.
  static double last_look = 0;
  const double now = SteadySeconds();
  if (now - last_look < 0.03) return;
  last_look = now;
  const uint32_t scene = g_last_race_scene.load(std::memory_order_relaxed);
  if (g_prerace_start.load(std::memory_order_relaxed) && SceneIs(base, scene, kPreRaceName)) {
    // Once, and again only if the screen ignored it (still not going anywhere a while later); never again once
    // it has taken it.
    if (scene != g_prerace_called_scene.load(std::memory_order_acquire)) {
      g_prerace_called_scene.store(scene, std::memory_order_release);
      g_prerace_calls.store(0, std::memory_order_relaxed);
      g_prerace_taken.store(false, std::memory_order_relaxed);
    }
    if (base[scene + kSceneNavigating]) g_prerace_taken.store(true, std::memory_order_relaxed);
    const int calls = g_prerace_calls.load(std::memory_order_relaxed);
    if (!g_prerace_taken.load(std::memory_order_relaxed) &&
        (calls == 0 || (calls < 3 && now - g_prerace_called_at.load(std::memory_order_relaxed) > 0.4))) {
      g_prerace_calls.store(calls + 1, std::memory_order_relaxed);
      g_prerace_called_at.store(now, std::memory_order_relaxed);
      REXLOG_INFO("Quick restart: START RACE on the pre-race screen {:08X}", scene);
      CallGuest(ctx, base, stack, fm4_guest::kPreRaceStartRace, {scene});
      if (base[scene + kSceneNavigating]) g_prerace_taken.store(true, std::memory_order_relaxed);
    }
  }
  if (g_pause_restart.load(std::memory_order_relaxed) != 1 || !SceneIs(base, scene, kPauseMenuName)) {
    return;
  }
  CallGuest(ctx, base, stack, fm4_guest::kPauseMenuRestartConfirmed, {scene});
  if (base[scene + kSceneNavigating]) {
    REXLOG_INFO("Quick restart: RESTART on the pause menu {:08X}", scene);
    g_pause_restart.store(2, std::memory_order_relaxed);
  } else if (g_pause_tries.fetch_add(1, std::memory_order_relaxed) + 1 >= 8) {
    g_pause_restart.store(0, std::memory_order_relaxed);  // QuickRestart closes the menu again
  }
}

constexpr uint32_t kScenarioFileMaskOffset = 0x24;
constexpr uint32_t kTilingIds[] = {kTilingScenario, kUITilingScenario};

std::optional<TilingGroup> GroupOf(std::string_view name) {
  if (name.starts_with("Splitscreen")) {
    return std::nullopt;
  }
  if (name.ends_with("_Race") || name.ends_with("_321_and_PostRace")) {
    return TilingGroup::kRace;
  }
  if (name.ends_with("_PreRace") || name.ends_with("_Replay") || name == "PhotoMode" ||
      name.starts_with("UI_")) {
    return TilingGroup::kShowroom;
  }
  return std::nullopt;
}

uint8_t* ScenarioControlValue(uint8_t* membase, uint32_t file, uint32_t id) {
  return membase + file + LoadGuestWord(membase + kControlOffsetTable + 4 * id) + 4;
}

// Set while the game renders a car's garage thumbnail.
std::atomic<bool> g_thumbnail_render{false};

// The TilingScenario ids of the game's table: 4x MSAA in three tiles, 2x in two,
// none in one. A temporal upscaler does the anti-aliasing itself, so it gets
// one tile whatever the rows say; the rows keep the player's choice for later.
// A thumbnail keeps the game's own tiling: in one tile it loses the car's
// ground shadow, and the saved thumbnail keeps that for good.
std::optional<uint32_t> TilingChoice(TilingGroup group) {
  if (g_thumbnail_render.load(std::memory_order_relaxed)) {
    return std::nullopt;
  }
  if (rex::ui::IsTemporalUpscalerActive()) {
    return 2u;
  }
  const std::string& choice =
      group == TilingGroup::kRace ? REXCVAR_GET(fm4_race_msaa) : REXCVAR_GET(fm4_showroom_msaa);
  if (choice == (group == TilingGroup::kRace ? "2x" : "4x")) {
    return std::nullopt;
  }
  return choice == "4x" ? 0u : choice == "2x" ? 1u : 2u;
}

void ApplyScenarioFileTiling(uint8_t* membase, const ScenarioFile& file) {
  if (OmittedScenarioMask() & (uint64_t(1) << kTilingScenario)) {
    return;
  }
  const std::optional<uint32_t> choice = TilingChoice(file.group);
  for (const uint32_t id : kTilingIds) {
    if (file.tiling[id]) {
      StoreGuestWord(ScenarioControlValue(membase, file.address, id),
                     choice.value_or(*file.tiling[id]));
    }
  }
}

void ApplyRenderScenarioSettings() {
  std::array<std::span<const ScenarioValue>, 8> groups;
  size_t count = 0;
  const std::string& detail = REXCVAR_GET(fm4_level_of_detail);
  if (detail == "high") {
    groups[count++] = kHighDetail;
  } else if (detail == "ultra") {
    groups[count++] = kUltraDetail;
  }
  if (REXCVAR_GET(fm4_full_rate_mirror)) {
    groups[count++] = kFullRateMirror;
  }
  if (REXCVAR_GET(fm4_full_rate_bloom)) {
    groups[count++] = kFullRateBloom;
  }
  if (REXCVAR_GET(fm4_soft_particles)) {
    groups[count++] = kSoftParticlesOn;
  }
  if (REXCVAR_GET(fm4_scenery_shadows)) {
    groups[count++] = kSceneryShadowsOn;
  }
  const std::string& reflections = REXCVAR_GET(fm4_reflection_updates);
  if (reflections == "every_race") {
    groups[count++] = kReflectionsEveryRace;
  } else if (reflections == "double") {
    groups[count++] = kReflectionsDouble;
  }
  if (REXCVAR_GET(fm4_crowds_every_race)) {
    groups[count++] = kCrowdsEveryRace;
  }
  uint8_t* const membase = rex::system::kernel_state()->memory()->virtual_membase();
  const uint32_t manager_address = LoadGuestWord(membase + kScenarioManagerPointer);
  if (!manager_address) {
    return;
  }
  uint8_t* const manager = membase + manager_address;
  const uint64_t omitted = OmittedScenarioMask();
  uint64_t mask = 0;
  for (size_t group = 0; group < count; ++group) {
    for (const ScenarioValue& value : groups[group]) {
      if (omitted & (uint64_t(1) << value.id)) {
        continue;
      }
      mask |= uint64_t(1) << value.id;
      uint8_t* const target = manager + kOverrideValueOffset +
                              LoadGuestWord(membase + kControlOffsetTable + 4 * value.id);
      std::array<uint32_t, 3> words = value.words;
      if (value.id == kCarLODThresholds && LodThresholdsOverride()) {
        words = *LodThresholdsOverride();
      }
      if (value.byte) {
        *target = uint8_t(words[0]);
      } else {
        for (uint32_t i = 0; i < value.count; ++i) {
          StoreGuestWord(target + 4 * i, words[i]);
        }
      }
    }
  }
  for (uint32_t half = 0; half < 2; ++half) {
    uint8_t* const word = manager + kOverrideMaskOffset + 4 * half;
    const uint32_t owned = uint32_t(kSettingsOwnedMask >> (32 * half));
    StoreGuestWord(word, (LoadGuestWord(word) & ~owned) | uint32_t(mask >> (32 * half)));
  }
}

uint32_t LoadGuestWord(const uint8_t* base, uint32_t address) {
  return LoadGuestWord(base + address);
}

std::mutex g_physics_log_mutex;

std::FILE* PhysicsLog() {
  static std::FILE* const file = [] {
    const std::string path = REXCVAR_GET(fm4_physics_log);
    return path.empty() ? nullptr : std::fopen(path.c_str(), "w");
  }();
  return file;
}

void LogCarStep(uint32_t car, uint32_t substeps, uint32_t low_detail, double seconds) {
  g_car_stepped.store(true, std::memory_order_relaxed);
  if (g_race_load_cars_stopped.load(std::memory_order_relaxed)) {
    EndRaceLoad("first car step");
  }
  std::FILE* const log = PhysicsLog();
  if (!log) {
    return;
  }
  struct Clock {
    double time = 0, next_state = 0;
  };
  static std::unordered_map<uint32_t, Clock> clocks;
  const std::lock_guard lock(g_physics_log_mutex);
  Clock& clock = clocks[car];
  clock.time += seconds;
  std::fprintf(log, "c,%08X,%u,%u,%.6f,%.4f\n", car, low_detail, std::max(1u, substeps), seconds,
               clock.time);
  if (clock.time < clock.next_state) {
    return;
  }
  clock.next_state = clock.time + 0.1;
  const uint8_t* const state =
      rex::system::kernel_state()->memory()->virtual_membase() + car;
  std::fprintf(log, "s,%08X,%.4f", car, clock.time);
  for (uint32_t offset = 0; offset < 0x80; offset += 4) {
    uint32_t word;
    std::memcpy(&word, state + offset, sizeof(word));
    std::fprintf(log, ",%.5g", std::bit_cast<float>(std::byteswap(word)));
  }
  std::fputc('\n', log);
}

uint32_t CarMinSubsteps() {
  return static_cast<uint32_t>(std::max(0, REXCVAR_GET(fm4_car_min_substeps)));
}

bool ReplayBlur() {
  return REXCVAR_GET(fm4_upscaler_replay_blur) || !rex::ui::IsTemporalUpscalerActive();
}

void ApplyPixelShaderConstantOverride() {
  const bool replay_blur = ReplayBlur();
  g_applied_replay_blur.store(replay_blur, std::memory_order_relaxed);
  rex::cvar::SetFlagByName("gpu_pixel_shader_constant_override",
                           fm4_static_recomp::ComposePixelShaderConstantOverride(
                               REXCVAR_GET(fm4_road_detail_blur), REXCVAR_GET(fm4_car_dirt),
                               replay_blur));
}

void UpdateUltrawide() {
  static fm4_static_recomp::WideViewSwitch race_view, showroom_view;
  static float applied = 1.0f;
  static std::string letterbox;
  const auto navigation = g_career_navigation.load(std::memory_order_relaxed);
  const bool on = navigation != CareerPage::kWorldTourStart && !fm4_static_recomp::NativeMoviePlaying();
  g_ui_tick.fetch_add(1, std::memory_order_relaxed);
  race_view.Tick(g_race_view_seen.exchange(false, std::memory_order_relaxed) && on);
  const uint32_t seen = g_showroom_view_seen.exchange(0, std::memory_order_relaxed);
  const uint32_t control = g_showroom_control.load(std::memory_order_relaxed);
  showroom_view.Tick(seen == control, on && control != 0);
  const bool showroom = showroom_view.wide();
  static fm4_static_recomp::ShowroomOpening showroom_opening;
  const float window_scale = g_window_aspect_scale.load(std::memory_order_relaxed);
  const bool tall_walkaround = window_scale < 1.0f && g_autovista_walkaround.load(std::memory_order_relaxed);
  const bool loading_showroom = showroom_opening.Tick(on ? control : 0, seen, tall_walkaround);
  const auto picker_seen = g_picker_seen.exchange(FreePlayPicker::kNone, std::memory_order_relaxed);
  static constexpr const char* kCarouselWide = "fm4_manufacturer_carousel_wide";
  static const bool has_carousel_clip = !rex::cvar::GetFlagByName(kCarouselWide).empty();
  const bool unsupported = (picker_seen == FreePlayPicker::kManufacturer || picker_seen == FreePlayPicker::kTrack) && !has_carousel_clip;
  const auto picker = showroom || race_view.wide() || unsupported ? FreePlayPicker::kNone
                      : g_autovista_picker.load(std::memory_order_relaxed) ? FreePlayPicker::kAutovista : picker_seen;
  const bool splash = g_splash_seen.exchange(false, std::memory_order_relaxed) && window_scale != 1.0f;
  auto career_page = g_career_event_seen.exchange(CareerPage::kNone, std::memory_order_relaxed);
  if (career_page == CareerPage::kNone) career_page = navigation;
  const bool career_event = career_page != CareerPage::kNone && window_scale != 1.0f;
  // Replay Theater drops the Profile scene before the first replay camera submits a view.
  const bool replay_theater = window_scale != 1.0f && g_replay_theater.load(std::memory_order_relaxed);
  const bool split_menu = g_split_menu.load(std::memory_order_relaxed) != SplitScreenMenu::kNone;
  const float requested = on && (replay_theater || career_event || splash || loading_showroom || showroom || picker != FreePlayPicker::kNone || race_view.wide() || split_menu)
                              ? window_scale : 1.0f;
  g_career_event_layout.store(on && career_event ? career_page : CareerPage::kNone, std::memory_order_relaxed);
  g_splash_layout.store(splash && (on || window_scale < 1.0f), std::memory_order_relaxed);
  if (requested == 1.0f && applied == 1.0f) return;
  static const bool has_source_aspect = !rex::cvar::GetFlagByName("present_source_aspect").empty();
  static const bool has_hud_squeeze_y = !rex::cvar::GetFlagByName("fh1_hud_squeeze_y").empty();
  const auto outputs = fm4_static_recomp::UltrawideOutputsFor(requested, has_source_aspect, has_hud_squeeze_y);
  const float scale = outputs.scale;
  g_race_aspect_scale.store(race_view.wide() && !showroom ? scale : 1.0f, std::memory_order_relaxed);
  g_picker_layout.store(scale != 1.0f ? picker : FreePlayPicker::kNone, std::memory_order_relaxed);
  const bool workshop_picker = career_page == CareerPage::kWorkshopPicker || career_page == CareerPage::kUpgradeShop;
  const bool wide_carousel = fm4_static_recomp::PickerCarouselWide(picker, scale, has_carousel_clip) ||
                             (has_carousel_clip && workshop_picker && scale > 1.0f);
  if (wide_carousel != g_picker_carousel_wide.exchange(wide_carousel, std::memory_order_relaxed)) {
    rex::cvar::SetFlagByName(kCarouselWide, wide_carousel ? "true" : "false");
  }
  if (scale == applied) return;
  g_view_aspect_scale.store(scale, std::memory_order_relaxed);
  if (has_source_aspect) {
    rex::cvar::SetFlagByName("present_source_aspect", std::to_string(outputs.source_aspect));
  } else {
    if (applied == 1.0f) letterbox = rex::cvar::GetFlagByName("present_letterbox");
    rex::cvar::SetFlagByName("present_letterbox", outputs.legacy_stretch ? "false" : letterbox);
  }
  rex::cvar::SetFlagByName("fh1_hud_squeeze", std::to_string(outputs.squeeze_x));
  if (has_hud_squeeze_y) {
    rex::cvar::SetFlagByName("fh1_hud_squeeze_y", std::to_string(outputs.squeeze_y));
  }
  if ((applied == 1.0f) != (scale == 1.0f)) {
    REXLOG_INFO("Ultrawide: {} (x{:.3f})",
                scale == 1.0f ? "16:9 screens" : splash ? "start screen / main menu"
                : career_page == CareerPage::kProfile || career_page == CareerPage::kProfileChild ? "My Profile"
                : career_event ? "Career events" : showroom || loading_showroom ? "frontend showroom"
                : picker == FreePlayPicker::kAutovista ? "Autovista car picker"
                : picker == FreePlayPicker::kCar ? "Free Play car picker"
                : picker == FreePlayPicker::kManufacturer ? "Free Play manufacturer picker"
                : picker == FreePlayPicker::kTrack ? "track picker" : split_menu ? "split-screen menu" : "race view",
                scale);
  }
  applied = scale;
}
}  // namespace

void Fm4MainLoopStep(PPCRegister& r30, PPCRegister& f31) {
  FM4_HOOK_CENSUS();
  g_showroom_pending_ms.fetch_add(r30.u32, std::memory_order_relaxed);
  g_ui_pending_ms.fetch_add(r30.u32, std::memory_order_relaxed);
  if (!g_car_stepped.exchange(false, std::memory_order_relaxed) &&
      g_race_load.load(std::memory_order_relaxed)) {
    g_race_load_cars_stopped.store(true, std::memory_order_relaxed);
  }
  if (std::FILE* const log = PhysicsLog()) {
    const std::lock_guard lock(g_physics_log_mutex);
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    std::fprintf(log, "f,%u,%.6f,%lld\n", r30.u32, f31.f64,
                 static_cast<long long>(
                     std::chrono::duration_cast<std::chrono::microseconds>(now).count()));
    std::fflush(log);
  }
}

void Fm4PhysicsLogCar(PPCRegister& r30, PPCRegister& r31, PPCRegister& r28, PPCRegister& f31) {
  FM4_HOOK_CENSUS();
  // A floor on the count, not a higher CarPhysicsUpdateHz: it follows the step a tick really took,
  // whatever FRAME RATE asks for. Set r28 means the hard-coded 239 Hz, which the mod's ini never reaches.
  if ((r28.u32 & 0xFF) == 0) {
    r31.u32 = std::max(r31.u32, CarMinSubsteps());
  }
  LogCarStep(r30.u32, r31.u32, r28.u32 & 0xFF, f31.f64);
}

void Fm4PhysicsLogOtherCar(PPCRegister& r30, PPCRegister& r11, PPCRegister& f31) {
  FM4_HOOK_CENSUS();
  r11.u32 = std::max(r11.u32, CarMinSubsteps());
  LogCarStep(r30.u32, r11.u32, 2, f31.f64);
}

void Fm4LoadingScreen() {
  FM4_HOOK_CENSUS();
  const std::lock_guard lock(g_race_load_mutex);
  if (g_race_load.load(std::memory_order_relaxed)) {
    return;
  }
  g_race_load_start = std::chrono::steady_clock::now();
  g_race_load_cars_stopped.store(false, std::memory_order_relaxed);
  g_race_load.store(true, std::memory_order_relaxed);
  REXLOG_INFO("Race load: started (fast vblank {})", REXCVAR_GET(fm4_fast_loading));
}

void Fm4UiSceneStep(PPCRegister& f31) {
  FM4_HOOK_CENSUS();
  // A load that ends in a menu instead of a race.
  EndRaceLoad("menu", true);
  const uint32_t ms = g_ui_pending_ms.exchange(0, std::memory_order_relaxed);
  f31.f64 = std::min(ms, 100u) / 1000.0 * REXCVAR_GET(fm4_ui_speed);
}

namespace {

// FAST POST-RACE fast-forwards an animation the player only waits through by running the guest
// clock kFastForwardScale times as fast from its start to its end, so it plays through to its
// normal end state in a fraction of the time:
// - the World Tour globe's intro (the spin to the next event and the zoom down to its track),
//   on opening World Tour and, longer, after a finished race (POST_RACE_ANIMATE: the zoom out
//   from the track first): the scene's own animation, ended by the scene sending
//   READY_FOR_EVENT_SELECT to the screen. (After a race it sends READY_FOR_TROPHY partway,
//   before the spin, so that is not an end.) "globe" and "all".
// - the post-race XP bars (909_LEVEL_PROGRESS): 4 s, then 2 s for the bonuses, ended by the
//   screen's own last phase (3, which adds CONTINUE) or the screen closing. "all" only.
// One runs at a time; a watchdog puts the clock back if the end never comes.
constexpr double kFastForwardScale = 8.0;
constexpr auto kFastForwardWatchdog = std::chrono::seconds(3);
constexpr uint32_t kReadyForEventSelect = 0x2871B20D;  // hash of "READY_FOR_EVENT_SELECT"

enum class FastForward { kNone, kGlobe, kXpBars };

// A screen's popup over it (a level-up, a reward, a message): the clock is normal while there is one.
constexpr uint32_t kScreenPopup = 0xB4;
// The World Tour screen's list of what it has to present at READY_FOR_TROPHY: [begin, end).
constexpr uint32_t kWorldTourAwardsBegin = 0x2B0, kWorldTourAwardsEnd = 0x2B4;
// The XP screen's transition in plays at the normal speed.
constexpr auto kXpScreenSettle = std::chrono::milliseconds(400);

std::mutex g_fast_forward_mutex;
std::condition_variable g_fast_forward_wake;
std::thread g_fast_forward_monitor;
bool g_fast_forward_stop = false;
FastForward g_fast_forward = FastForward::kNone;
uint32_t g_fast_forward_screen = 0;  // the screen it plays on
bool g_fast_forward_running = false;  // the clock is fast now
std::chrono::steady_clock::time_point g_fast_forward_started, g_fast_forward_hold_until, g_fast_forward_deadline;

const char* FastForwardName(FastForward kind) {
  return kind == FastForward::kGlobe ? "World Tour intro" : "XP bars";
}

bool FastForwardWanted(FastForward kind) {
  const int mode = fm4_static_recomp::ui::FastPostRaceMode();
  return mode == 2 || (mode == 1 && kind == FastForward::kGlobe);
}

// Under g_fast_forward_mutex.
void EndFastForwardLocked(const char* why) {
  const FastForward kind = std::exchange(g_fast_forward, FastForward::kNone);
  g_fast_forward_running = false;
  rex::chrono::Clock::set_guest_time_scalar(1.0);
  const double real =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - g_fast_forward_started).count();
  REXLOG_INFO("Fast post-race: {} done in {:.2f} s ({})", FastForwardName(kind), real, why);
}

void EndFastForward(FastForward kind, const char* why, uint32_t screen = 0) {
  std::lock_guard lock(g_fast_forward_mutex);
  if (g_fast_forward != kind) return;
  if (screen && screen != g_fast_forward_screen) return;
  EndFastForwardLocked(why);
}

// One thread for every run: it holds the clock at normal while a popup is over the screen (that time does not count)
// and ends a run whose end never comes.
void FastForwardMonitor() {
  constexpr auto kLook = std::chrono::milliseconds(16);
  std::unique_lock lock(g_fast_forward_mutex);
  auto last = std::chrono::steady_clock::now();
  for (;;) {
    g_fast_forward_wake.wait(lock, [] { return g_fast_forward_stop || g_fast_forward != FastForward::kNone; });
    if (g_fast_forward_stop) return;
    g_fast_forward_wake.wait_for(lock, kLook, [] { return g_fast_forward_stop; });
    if (g_fast_forward_stop) return;
    const auto now = std::chrono::steady_clock::now();
    const auto step = now - last;
    last = now;
    if (g_fast_forward == FastForward::kNone) continue;
    const uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
    const bool popup = g_fast_forward_screen && LoadGuestWord(base, g_fast_forward_screen + kScreenPopup) != 0;
    const bool fast = !popup && now >= g_fast_forward_hold_until;
    if (fast != g_fast_forward_running) {
      g_fast_forward_running = fast;
      rex::chrono::Clock::set_guest_time_scalar(fast ? kFastForwardScale : 1.0);
    }
    if (popup) {
      g_fast_forward_deadline += std::chrono::duration_cast<std::chrono::steady_clock::duration>(step);
    } else if (now >= g_fast_forward_deadline) {
      EndFastForwardLocked("watchdog");
    }
  }
}

void StartFastForward(FastForward kind, uint32_t screen) {
  if (!FastForwardWanted(kind)) return;
  {
    std::lock_guard lock(g_fast_forward_mutex);
    if (g_fast_forward != FastForward::kNone || g_fast_forward_stop) return;
    const auto now = std::chrono::steady_clock::now();
    g_fast_forward = kind;
    g_fast_forward_screen = screen;
    g_fast_forward_started = now;
    g_fast_forward_hold_until = kind == FastForward::kXpBars ? now + kXpScreenSettle : now;
    g_fast_forward_deadline = g_fast_forward_hold_until + kFastForwardWatchdog;
    g_fast_forward_running = kind == FastForward::kGlobe;
    if (g_fast_forward_running) rex::chrono::Clock::set_guest_time_scalar(kFastForwardScale);
    if (!g_fast_forward_monitor.joinable()) g_fast_forward_monitor = std::thread(FastForwardMonitor);
  }
  g_fast_forward_wake.notify_one();
  REXLOG_INFO("Fast post-race: {} at {}x", FastForwardName(kind), kFastForwardScale);
}

}  // namespace

void fm4_static_recomp::StopFastPostRace() {
  {
    std::lock_guard lock(g_fast_forward_mutex);
    g_fast_forward_stop = true;
    if (g_fast_forward != FastForward::kNone) EndFastForwardLocked("shutdown");
  }
  g_fast_forward_wake.notify_one();
  if (g_fast_forward_monitor.joinable()) g_fast_forward_monitor.join();
}

void Fm4WorldTourSceneEvent(PPCRegister& r3, PPCRegister& r4) {
  FM4_HOOK_CENSUS();
  if (r4.u32 == kReadyForEventSelect) {
    EndFastForward(FastForward::kGlobe, "ready");
    return;
  }
  // Partway after a race, before the spin: with something to present, it plays at the normal speed.
  const uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  if (r4.u32 == LoadGuestWord(base, fm4_guest::kWorldTourReadyForTrophy) &&
      LoadGuestWord(base, r3.u32 + kWorldTourAwardsBegin) != LoadGuestWord(base, r3.u32 + kWorldTourAwardsEnd)) {
    EndFastForward(FastForward::kGlobe, "an award to show");
  }
}

void Fm4WorldTourIntroEnter(PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  StartFastForward(FastForward::kGlobe, r31.u32);
}

void Fm4WorldTourIntroPostRace(PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  StartFastForward(FastForward::kGlobe, r31.u32);
}

void Fm4WorldTourPostRaceAnimate(PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  StartFastForward(FastForward::kGlobe, r31.u32);
}

void Fm4XpScreenCreated(PPCRegister& r3) {
  FM4_HOOK_CENSUS();
  if (r3.u32) StartFastForward(FastForward::kXpBars, r3.u32);
}

void Fm4XpBarsDone(PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  EndFastForward(FastForward::kXpBars, "bars filled", r31.u32);
}

void Fm4XpScreenDestroyed(PPCRegister& r3) {
  FM4_HOOK_CENSUS();
  EndFastForward(FastForward::kXpBars, "screen closed", r3.u32);
}

void Fm4ShowroomCameraStep(PPCRegister& f1) {
  FM4_HOOK_CENSUS();
  EndRaceLoad("showroom", true);
  // At most the 1/60 s it replaces times six, so the first update after the
  // showroom opens does not jump the camera by the time spent elsewhere.
  const uint32_t ms = g_showroom_pending_ms.exchange(0, std::memory_order_relaxed);
  f1.f64 = std::min(ms, 100u) / 1000.0;
}

void Fm4AutovistaCameraUpdate(PPCRegister& r3) {
  FM4_HOOK_CENSUS();
  // Runs every tick while Autovista is open, and nowhere else (r3: its camera).
  fm4_static_recomp::menu_mouse::AutovistaTick(r3.u32);
  static auto last = std::chrono::steady_clock::time_point{};
  const auto now = std::chrono::steady_clock::now();
  if (now - last > std::chrono::seconds(1)) {
    fm4_static_recomp::MarkInputEvent("autovista");
  }
  last = now;
}

void Fm4SplashIntroOption(PPCRegister& r23) {
  FM4_HOOK_CENSUS();
  constexpr uint32_t kDisableSplashIntro = 0xB5C;
  if (REXCVAR_GET(fm4_skip_intro)) {
    rex::system::kernel_state()->memory()->virtual_membase()[r23.u32 + kDisableSplashIntro] = 1;
  }
}

// At the head of the fence wait's polling loop (Rev 1 822B0748): observes only, never jumps,
// so a wait still ends exactly where the game's own check ends it.
void Fm4GuestFenceWait() {
  FM4_HOOK_CENSUS();
#if defined(_WIN32) || defined(__linux__)
  if (!REXCVAR_GET(fm4_guest_fence_wait)) return;
  using Clock = std::chrono::steady_clock;
  const auto now_us = [] {
    return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now().time_since_epoch())
        .count();
  };
  thread_local fm4_static_recomp::FenceWaitBackoff backoff;
  if (!backoff.ShouldSleep(now_us())) return;
  rex::thread::WaitUntil(
      Clock::now() + std::chrono::microseconds(fm4_static_recomp::FenceWaitBackoff::kSleepUs));
  backoff.Slept(now_us());
#endif
}

void Fm4DepthOfFieldOption(PPCRegister& r4) {
  FM4_HOOK_CENSUS();
  if (!REXCVAR_GET(fm4_depth_of_field)) {
    r4.u64 = 0;
  }
}

// The viewport aspect helper's return (Rev 1 822B5E34): ASPECT RATIO applies to the race
// camera's projection and the CPU visibility record alike. Mirrors (384x128),
// menus' and thumbnails' views come from other callers or sizes.
void Fm4ViewportAspect(PPCContext& ctx, uint8_t* base, PPCRegister& r3, PPCRegister& f1) {
  FM4_HOOK_CENSUS();
  const uint32_t caller = uint32_t(ctx.lr);
  if ((caller != kRaceCameraAspectReturn && caller != kRaceVisibilityAspectReturn) ||
      !fm4_static_recomp::IsRaceAspectViewport(LoadGuestWord(base, r3.u32 + 8),
          LoadGuestWord(base, r3.u32 + 12), g_split_screen.load(std::memory_order_relaxed))) {
    return;
  }
  g_race_view_seen.store(true, std::memory_order_relaxed);
  const float scale = g_race_aspect_scale.load(std::memory_order_relaxed);
  if (scale != 1.0f) {
    f1.f64 = double(float(f1.f64) * scale);
  }
}

// The race camera's vertical field of view (radians), read by its slot publication (Rev 1
// 822CA758) for the camera and for the CPU visibility record: under Vert+ it widens so that, with
// the aspect widened by Fm4ViewportAspect, the horizontal view stays the 16:9 one.
void Fm4RaceCameraFov(PPCRegister& r31, PPCRegister& f1) {
  FM4_HOOK_CENSUS();
  const float scale = g_race_aspect_scale.load(std::memory_order_relaxed);
  if (scale >= 1.0f) {
    return;
  }
  uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  if (!fm4_static_recomp::IsRaceAspectViewport(LoadGuestWord(base, r31.u32 + 0x10),
          LoadGuestWord(base, r31.u32 + 0x14), g_split_screen.load(std::memory_order_relaxed))) {
    return;
  }
  f1.f64 = double(fm4_static_recomp::VertPlusFov(float(f1.f64), scale));
}

namespace {
std::optional<fm4_static_recomp::brand::Assets> g_brand_assets;
std::filesystem::path g_brand_archive;
std::once_flag g_brand_once;
std::atomic<bool> g_brand_expanding{false};

void EnsureBrandAssets() {
  std::call_once(g_brand_once, [] {
    const auto archive = fm4_static_recomp::hostui::UiArchive::Open(g_brand_archive);
    if (archive) g_brand_assets = fm4_static_recomp::brand::Expand(*archive);
  });
}
}

void fm4_static_recomp::SetBrandAssetArchive(const std::filesystem::path& archive_path) {
  // A runtime without the wide carousel clip never shows the expanded scenes.
  if (rex::cvar::GetFlagByName("fm4_manufacturer_carousel_wide").empty()) return;
  g_brand_archive = archive_path;
}

void Fm4BrandAssetAllocation(PPCRegister& r31, PPCRegister& r30, PPCRegister& r3) {
  using namespace fm4_static_recomp::brand;
  for (size_t i = 0; i < std::size(kMembers); ++i) {
    const auto& m = kMembers[i];
    if (r3.u32 != m.stock_size + 1 || r30.u32 != m.stock_size) continue;
    const uint8_t* base = rex::system::kernel_state()->memory()->virtual_membase();
    const uint8_t* resource = base + r31.u32;
    const uint32_t size = LoadGuestWord(resource + 0x78), capacity = LoadGuestWord(resource + 0x7c);
    if (size < m.name.size() || size > capacity || size > 1024 || resource[0x88] || resource[0x89]) return;
    const std::string_view path(reinterpret_cast<const char*>(base + LoadGuestWord(resource + 0x68)), size);
    const auto file = path.substr(path.find_last_of("/\\") + 1);
    if (!std::equal(file.begin(), file.end(), m.name.begin(), m.name.end(), [](char a, char b) {
      return (a >= 'A' && a <= 'Z' ? a + ('a' - 'A') : a) == b;
    })) return;
    // Cached picker members must agree even when the aspect changes between their reads.
    static const bool wide_workshop = g_window_aspect_scale.load(std::memory_order_relaxed) > 1.0f;
    if (i >= kWorkshopMemberStart && !wide_workshop) return;
    g_brand_expanding.store(true, std::memory_order_relaxed);
    EnsureBrandAssets();
    if (!g_brand_assets || (*g_brand_assets)[i].empty()) return;
    r3.u32 = m.expanded_size + 1;
    // This path reads the stock length from the resource, not r30; keep the capacity until the read returns.
    r30.u32 = m.expanded_size;
    return;
  }
}

void Fm4BrandAssetRead(PPCRegister& r31, PPCRegister& r30) {
  if (r30.u32 == fm4_static_recomp::kSavedItemSceneBytes && ViewAdapts()) {
    uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
    const uint8_t* resource = base + r31.u32;
    if (!resource[0x88] && !resource[0x89] && LoadGuestWord(resource + 0x90) == r30.u32 &&
        fm4_static_recomp::WidenSavedItemMask({base + LoadGuestWord(resource + 0x8c), r30.u32})) return;
  }
  using namespace fm4_static_recomp::brand;
  if (!g_brand_expanding.load(std::memory_order_relaxed)) return;
  for (size_t i = 0; i < std::size(kMembers); ++i) {
    const auto& m = kMembers[i];
    if (r30.u32 != m.expanded_size) continue;
    EnsureBrandAssets();
    if (!g_brand_assets) return;
    const auto& data = (*g_brand_assets)[i];
    if (data.empty()) continue;
    uint8_t* base = rex::system::kernel_state()->memory()->virtual_membase();
    uint8_t* resource = base + r31.u32;
    if (LoadGuestWord(resource + 0x90) != m.stock_size || resource[0x88] || resource[0x89]) return;
    uint8_t* buffer = base + LoadGuestWord(resource + 0x8c);
    if (fm4_static_recomp::hostui::Crc32({buffer, m.stock_size}) != m.stock_crc) return;
    std::memcpy(buffer, data.data(), data.size());
    buffer[data.size()] = 0;
    StoreGuestWord(resource + 0x90, m.expanded_size);
    REXLOG_INFO("Quick Race picker: expanded {} to {} bytes", m.name, data.size());
    return;
  }
}

namespace {
using fm4_static_recomp::hostui::NativeShortcut;
NativeShortcut g_pc_shortcut;
uint32_t g_race_options_scene = 0;
void VisitOptionsMenu(uint32_t scene);
void VisitTrackVariant(uint32_t scene);
constexpr uint32_t kRaceSettingsKey = 0x5043F650;
uint32_t g_track_scene = 0;
std::optional<uint32_t> g_return_variant;
std::atomic<uint32_t> g_active_variant{}, g_requested_variant{};
}
void Fm4CarPickerScene(PPCRegister& r3) {
  FM4_HOOK_CENSUS();
  const uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  const uint32_t frontend = LoadGuestWord(base, fm4_guest::kFrontendFlowPointer);
  const uint32_t flow = frontend ? LoadGuestWord(base, frontend + 0x10) : 0;
  g_replay_theater.store(flow == 24, std::memory_order_relaxed);
  static thread_local uint32_t home_scene = 0;
  static thread_local bool profile_on_stack = false;
  const bool split_screen = flow == fm4_static_recomp::kSplitScreenFlow;
  g_split_screen.store(split_screen, std::memory_order_relaxed);
  if (!split_screen) g_split_menu.store(SplitScreenMenu::kNone, std::memory_order_relaxed);
  const bool solo_free_play = fm4_static_recomp::IsSoloFreePlay(flow);
  const bool race_picker_flow = solo_free_play || split_screen || flow == fm4_static_recomp::kTestDriveFlow;
  if (!profile_on_stack && !g_race_options_scene && flow != 0 && flow != 2 && !race_picker_flow &&
      !(flow >= 10 && flow <= 17)) {
    VisitTrackVariant(0);
    home_scene = 0;
    g_advanced_camera = false;
    g_upgrade_shop = 0;
    fm4_static_recomp::menu_mouse::WorkshopScene(base, 0, 0, 0, false);
    g_career_navigation.store(CareerPage::kNone, std::memory_order_relaxed);
    return;
  }
  const uint32_t sentinel = LoadGuestWord(base, r3.u32 + 0x20);
  uint32_t scene = 0, previous_scene = 0;
  bool splash = false;
  uint32_t profile = 0, register_car = 0;
  const uint32_t background = g_showroom_background.load(std::memory_order_relaxed);
  auto navigation_page = flow == 12 ? CareerPage::kWorkshop : CareerPage::kNone;
  for (uint32_t node = LoadGuestWord(base, sentinel); node != sentinel;
       node = LoadGuestWord(base, node)) {
    const uint32_t candidate = LoadGuestWord(base, node + 8);
    if (base[candidate + 0x4D]) continue;
    if ((flow == 10 || flow == 12 || flow == 13) && candidate == background) {
      // Back can restore the background mode before the guest changes its flow.
      const auto control = fm4_static_recomp::FrontendShowroomControl(flow, LoadGuestWord(base, candidate + 0xBC8),
                                                                      LoadGuestWord(base, candidate + 0xBC4));
      g_showroom_control.store(control, std::memory_order_relaxed);
    }
    const auto table = LoadGuestWord(base, candidate);
    if (flow == 12 && table == fm4_guest::kPaintMenuVtable) navigation_page = CareerPage::kWorkshopPicker;
    if (flow == 10 && table == fm4_guest::kCareerMainMenuVtable) navigation_page = CareerPage::kCareerMenu;
    if (flow == 10 && (table == fm4_guest::kLiveryCatalogVtable || table == fm4_guest::kLoadSaveLiveryVtable ||
                       table == fm4_guest::kLoadSaveLiveryGroupVtable)) navigation_page = CareerPage::kWorkshop;
    if (flow == 15 && table == fm4_guest::kQuickUpgradeVtable) navigation_page = CareerPage::kWorkshopPicker;
    if (flow == 17 && table == fm4_guest::kRegisterCarVtable && base[candidate + 0x4C]) register_car = candidate;
    if ((flow == 16 || flow == 17) && table == fm4_guest::kLoadingCareerVtable) navigation_page = CareerPage::kRaceLoading;
    // The race camera expires before the returning track or event picker takes over.
    if ((solo_free_play || flow == 16) && table == fm4_guest::kUnloadingVtable) navigation_page = CareerPage::kRaceUnloading;
    if (solo_free_play && table == fm4_guest::kLoadingFreeplayVtable) navigation_page = CareerPage::kFreePlayLoading;
    if (flow == 17 && table == fm4_guest::kWorldTourVtable && base[candidate + 0x4C]) navigation_page = CareerPage::kWorldTour;
    if (flow == 17 && table == fm4_guest::kWorldTourStartPopupVtable && base[candidate + 0x4C]) {
      navigation_page = CareerPage::kWorldTourStart;
    }
    if (flow == 17 && table == fm4_guest::kRaceInfoVtable) navigation_page = CareerPage::kRaceInfo;
    if (flow == 17 && table == fm4_guest::kCalendarCarCheckVtable && scene &&
        LoadGuestWord(base, scene) == fm4_guest::kWorldTourVtable) navigation_page = CareerPage::kWorldTour;
    if (flow == 16 && table == fm4_guest::kCalendarCarCheckVtable && scene &&
        LoadGuestWord(base, scene) == fm4_guest::kCareerEventSelectVtable) navigation_page = CareerPage::kEventList;
    previous_scene = scene;
    scene = candidate;
    if (base[candidate + 0x4C] && LoadGuestWord(base, candidate) == fm4_guest::kSplashSceneVtable) splash = true;
    if (base[candidate + 0x4C] && LoadGuestWord(base, candidate) == fm4_guest::kMyProfileSceneVtable) profile = candidate;
  }
  const uint32_t active_table = scene && base[scene + 0x4C] && !base[scene + kSceneNavigating]
                                    ? LoadGuestWord(base, scene) : 0;
  g_advanced_camera = flow == 12 && (active_table == fm4_guest::kLiveryColorSelectVtable ||
                                     active_table == fm4_guest::kLiveryLayerSelectVtable ||
                                     active_table == fm4_guest::kLiveryLayerPositionVtable);
  const bool shop = flow == 14 && active_table == fm4_guest::kUpgradeShopVtable;
  g_upgrade_shop = shop ? scene : 0;
  if (!shop) g_upgrade_car = 0;
  const uint32_t previous_table = active_table && previous_scene ? LoadGuestWord(base, previous_scene) : 0;
  fm4_static_recomp::menu_mouse::WorkshopScene(base, scene, active_table, previous_table, shop && g_upgrade_car == scene);
  if (split_screen) {
    g_split_menu.store(scene ? fm4_static_recomp::SplitScreenMenuForScene(flow, LoadGuestWord(base, scene),
        fm4_guest::kSplitLobbyVtable, fm4_guest::kSplitOptionsVtable, base[scene + 0x4C] != 0) : SplitScreenMenu::kNone,
        std::memory_order_relaxed);
    if (splash) g_splash_seen.store(true, std::memory_order_relaxed);
  }
  // The race camera leaves before the returning event page is back on the stack.
  if ((flow == 16 || flow == 17) && navigation_page == CareerPage::kNone &&
      g_window_aspect_scale.load(std::memory_order_relaxed) < 1.0f) navigation_page = CareerPage::kRaceLoading;
  // Keep the underlying page across modal dialogs and presents without a guest scene update.
  g_career_navigation.store(navigation_page, std::memory_order_relaxed);
  if (flow >= 10 && flow <= 15 && scene && base[scene + 0x4C]) {
    constexpr std::array workshop_scenes{
        fm4_guest::kUpgradeShopVtable, fm4_guest::kQuickUpgradeVtable, fm4_guest::kTuneMenuVtable,
        fm4_guest::kBenchmarkVtable, fm4_guest::kLoadSaveTuneVtable, fm4_guest::kPaintMenuVtable,
        fm4_guest::kLiveryColorSelectVtable, fm4_guest::kLiveryLayerSelectVtable,
        fm4_guest::kLiveryLayerPositionVtable, fm4_guest::kLiveryVinylSelectVtable,
        fm4_guest::kLiveryCatalogVtable, fm4_guest::kTintAmountVtable, fm4_guest::kLoadSaveLiveryVtable,
        fm4_guest::kLoadSaveLiveryGroupVtable};
    const auto table = LoadGuestWord(base, scene);
    if (flow == 14 && table == fm4_guest::kUpgradeConfirmVtable && previous_scene &&
        base[previous_scene + 0x4C] && LoadGuestWord(base, previous_scene) == fm4_guest::kUpgradeShopVtable) {
      g_career_event_seen.store(CareerPage::kUpgradeShop, std::memory_order_relaxed);
    } else if (std::find(workshop_scenes.begin(), workshop_scenes.end(), table) != workshop_scenes.end()) {
      const auto page = table == fm4_guest::kTuneMenuVtable ? CareerPage::kTuneSetup
                      : table == fm4_guest::kUpgradeShopVtable ? CareerPage::kUpgradeShop
                      : table == fm4_guest::kQuickUpgradeVtable || table == fm4_guest::kPaintMenuVtable
                        ? CareerPage::kWorkshopPicker : CareerPage::kWorkshop;
      g_career_event_seen.store(page, std::memory_order_relaxed);
    }
  }
  VisitTrackVariant(flow == 5 && active_table == fm4_guest::kTrackPickerSceneVtable &&
                    scene == g_track_scene && !LoadGuestWord(base, scene + 0xB4) &&
                    !LoadGuestWord(base, scene + 0xBC) ? scene : 0);
  // Media popups change the flow while retaining the profile; settings replace the scene itself.
  profile_on_stack = profile != 0;
  if (scene && ((flow == 10 && scene == profile) || scene == g_race_options_scene) &&
      base[scene + 0x4C] && !base[scene + kSceneNavigating] &&
      !LoadGuestWord(base, scene + 0xB4) && !LoadGuestWord(base, scene + 0xBC)) {
    VisitOptionsMenu(scene);
  } else {
    VisitOptionsMenu(0);
  }
  if (scene && base[scene + 0x4C]) {
    if (profile) {
      g_career_event_seen.store(scene == profile ? CareerPage::kProfile : CareerPage::kProfileChild, std::memory_order_relaxed);
    } else if (flow == 10) {
      constexpr std::array pages{fm4_guest::kProfileControllerVtable, fm4_guest::kProfileHudVtable,
          fm4_guest::kProfileAudioVtable, fm4_guest::kProfileVideoVtable, fm4_guest::kProfileMultiscreenVtable,
          fm4_guest::kProfileHeadTrackingVtable, fm4_guest::kTeamCreditsVtable};
      if (std::find(pages.begin(), pages.end(), LoadGuestWord(base, scene)) != pages.end())
        g_career_event_seen.store(CareerPage::kProfileChild, std::memory_order_relaxed);
    }
  }
  if (scene && base[scene + 0x4C] && (flow == 16 || flow == 17)) {
    const auto table = LoadGuestWord(base, scene);
    if (flow == 16 && table == fm4_guest::kCareerEventSelectVtable) g_career_event_seen.store(CareerPage::kEventList, std::memory_order_relaxed);
    if (flow == 17 && table == fm4_guest::kWorldTourVtable) g_career_event_seen.store(CareerPage::kWorldTour, std::memory_order_relaxed);
  }
  // The flow changes before the outgoing main-menu tile leaves the stack.
  if (flow == 0) home_scene = splash ? scene : 0;
  else if ((flow != 2 && !solo_free_play && flow != 10) || scene != home_scene || !splash) home_scene = 0;
  if (home_scene) g_splash_seen.store(true, std::memory_order_relaxed);
  if (scene && (race_picker_flow || flow == 10 || flow == 11 || flow == 16 || flow == 17)) {
    if (register_car) scene = register_car;
    // Search keeps the picker visible behind its filters.
    if (previous_scene && LoadGuestWord(base, scene) == fm4_guest::kPopupFilterVtable) scene = previous_scene;
    // The action sheet leaves My Cars visible underneath. Its own scene has no carousel rows.
    if (flow == 10 && previous_scene && LoadGuestWord(base, scene) == fm4_guest::kPopupMenuSceneVtable &&
        LoadGuestWord(base, previous_scene) == fm4_guest::kMyCarsSceneVtable) scene = previous_scene;
    const uint32_t table = LoadGuestWord(base, scene);
    const bool initialized = base[scene + 0x4C] != 0;
    const auto picker = race_picker_flow ? fm4_static_recomp::RacePickerForScene(
        flow, table, split_screen ? fm4_guest::kLobbyCarSelectVtable : fm4_guest::kCarPickerSceneVtable,
        fm4_guest::kManufacturerPickerSceneVtable,
        fm4_guest::kTrackPickerSceneVtable, fm4_guest::kEnvironmentPickerSceneVtable, initialized)
        : (flow == 16 || flow == 17) ? fm4_static_recomp::EventPickerForScene(
            flow, table, fm4_guest::kCareerRaceSelectVtable, fm4_guest::kRegisterCarVtable, initialized)
        : fm4_static_recomp::CareerCarsPickerForScene(
            flow, table, fm4_guest::kMyCarsSceneVtable, fm4_guest::kHomespaceSelectSceneVtable,
            fm4_guest::kManufacturerPickerSceneVtable, fm4_guest::kCarPickerSceneVtable, initialized);
    if (picker != FreePlayPicker::kNone) {
      if (ViewAdapts()) PublishPickerRows(base, scene, picker);
      g_picker_seen.store(picker, std::memory_order_relaxed);
    }
  }
}

void Fm4ShowroomBackgroundMode(PPCRegister& r3, PPCRegister& r4) {
  FM4_HOOK_CENSUS();
  const uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  const uint32_t frontend = LoadGuestWord(base, fm4_guest::kFrontendFlowPointer);
  const uint32_t flow = frontend ? LoadGuestWord(base, frontend + 0x10) : 0;
  g_showroom_background.store(r3.u32, std::memory_order_relaxed);
  g_autovista_picker.store(flow == 2 && r4.u32 == 3, std::memory_order_relaxed);
  g_autovista_walkaround.store(flow == 2 && r4.u32 == 15, std::memory_order_relaxed);
  const uint32_t owner = LoadGuestWord(base, r3.u32 + 0xBC4);
  g_paint_exit_view.SetBackground(flow, LoadGuestWord(base, r3.u32 + 0xBC8), r4.u32, owner);
  const uint32_t control = fm4_static_recomp::FrontendShowroomControl(flow, r4.u32, owner);
  g_showroom_control.store(control, std::memory_order_release);
}

void Fm4ShowroomViewAspect(PPCRegister& r30, PPCRegister& r31, PPCRegister& f31) {
  FM4_HOOK_CENSUS();
  const uint32_t control = g_showroom_control.load(std::memory_order_acquire);
  if (!control && !g_paint_exit_view.pending()) return;
  uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  const uint32_t slot = r31.u32;
  const auto x = LoadGuestWord(base, slot + 0x60), y = LoadGuestWord(base, slot + 0x64);
  const auto width = LoadGuestWord(base, slot + 0x68), height = LoadGuestWord(base, slot + 0x6C);
  const auto owner = LoadGuestWord(base, slot + 0x5C);
  const auto page = g_career_event_layout.load(std::memory_order_relaxed);
  const float scale = g_view_aspect_scale.load(std::memory_order_relaxed);
  const uint8_t mode = base[slot + 0x78];
  const bool exiting_paint = g_paint_exit_view.Submit(owner, x, y, width, height, mode);
  const bool workshop = control && owner == control && !mode &&
      ((page == CareerPage::kWorkshop && x == 0 && y == 0 && width == 1280 && height == 719) ||
       ((page == CareerPage::kUpgradeShop || (scale < 1.0f && page == CareerPage::kCareerMenu)) &&
        fm4_static_recomp::IsUpgradePreviewSlot(x, y, width, height, scale)));
  if (workshop || fm4_static_recomp::IsShowroomAspectSlot(control, owner, x, y, width, height, mode)) {
    g_showroom_view_seen.store(control, std::memory_order_relaxed);
  } else if (!exiting_paint) {
    return;
  }
  if (scale == 1.0f) return;
  f31.f64 = double(float(f31.f64) * scale);
  if (scale < 1.0f) {
    // The FOV setter has run; projection and the visibility volume both read this field.
    constexpr float kRadiansPerDegree = std::numbers::pi_v<float> / 180.0f;
    const float fov = std::bit_cast<float>(LoadGuestWord(base, slot + 0x50));
    const float adapted = fm4_static_recomp::VertPlusFov(fov * kRadiansPerDegree, scale);
    StoreGuestWord(base + r30.u32 + 0x104, std::bit_cast<uint32_t>(adapted / kRadiansPerDegree));
  }
}

// Motion blur rebuilds the camera's projection with a fixed 9/16 for its X scale (Rev 1
// 82882838, in f28): the widened race camera's is 9/16 divided by its widening.
void Fm4MotionBlurAspect(PPCRegister& f28) {
  FM4_HOOK_CENSUS();
  const float scale = g_race_aspect_scale.load(std::memory_order_relaxed);
  if (scale != 1.0f) {
    f28.f64 = double(float(f28.f64) / scale);
  }
}

void Fm4PresentInterval(PPCRegister& r4) {
  FM4_HOOK_CENSUS();
  // Set every frame in races and on the pre-race screen.
  static uint32_t last = 0;
  if (r4.u32 != last) {
    last = r4.u32;
    REXLOG_INFO("Present interval: {}", last);
  }
  if (r4.u32 > 1 && REXCVAR_GET(fm4_full_rate_scenes)) {
    r4.u64 = 1;
  }
}

void Fm4ShadowMapSetup(PPCRegister& r4, PPCRegister& r5) {
  FM4_HOOK_CENSUS();
  // The race and its results reuse shadow draws recorded before the start.
  // Even a restart can retain some of them if it skips pre-race setup.
  auto sizes = g_race_shadow_sizes.load(std::memory_order_relaxed);
  if (!g_race_view.load(std::memory_order_relaxed) || !sizes.variance) {
    sizes = ConfiguredShadowSizes();
    g_race_shadow_sizes.store(sizes, std::memory_order_relaxed);
  }
  const auto [size, ground] = sizes;
  REXLOG_INFO("Shadow map setup: variance {} grey {}, settings {} / {}", r4.u32, r5.u32, size,
              ground);
  // Only the races' 256 map: the showroom-type scenes already draw it at 512.
  if (r5.u32 == 256) {
    r5.u64 = ground;
  }
  if (r4.u32 == 512) {
    r4.u64 = size;
  }
}

bool Fm4ShadowMapKeepHeader(PPCRegister& r30, PPCRegister& r8) {
  FM4_HOOK_CENSUS();
  if (r30.u32 <= 512) {
    return false;
  }
  r8.u64 = 0;
  return true;
}

void Fm4ShadowMapMemory(PPCRegister& r4, PPCRegister& r26) {
  FM4_HOOK_CENSUS();
  constexpr uint32_t kConsoleBytes = 512 * 512 * 4;
  if (r26.u32 <= kConsoleBytes) {
    return;
  }
  static SessionBuffer buffer;
  if (const uint32_t address = buffer.Get(r26.u32, "Shadow map")) {
    r4.u64 = address;
    r26.u64 = 0;
  }
}

void Fm4ShadowPassSetup(PPCRegister& r3, PPCRegister& r4, PPCRegister& r6) {
  FM4_HOOK_CENSUS();
  REXLOG_INFO("Shadow pass setup: {} (memory {:08X}, {:08X})", r3.u32, r4.u32, r6.u32);
  const auto sizes = g_race_shadow_sizes.load(std::memory_order_relaxed);
  const uint32_t size = sizes.variance ? sizes.variance : ConfiguredShadowSizes().variance;
  if (r3.u32 != 512 || size == 512) {
    return;
  }
  r3.u64 = size;
  // The pass also places a size x size 32-bit texture at r4, with only the
  // console size free there before r6.
  static SessionBuffer buffer;
  if (r4.u32) {
    if (const uint32_t address = buffer.Get(r3.u32 * r3.u32 * 4, "Shadow pass texture")) {
      r4.u64 = address;
    }
  }
}

void Fm4ShadowPassMsaa(PPCRegister& r30, PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  constexpr uint64_t kEdramBytes = 0xA00000;
  if (r30.u32 != 0) {
    return;
  }
  const uint8_t* const entry =
      rex::system::kernel_state()->memory()->virtual_membase() + r31.u32;
  const uint64_t width = LoadGuestWord(entry + 0xD0);
  const uint64_t height = LoadGuestWord(entry + 0xD4);
  if (LoadGuestWord(entry + 0xD8) == 4 && width * height * 2 * 8 <= kEdramBytes) {
    r30.u64 = 1;
  }
}

bool Fm4DeferMaterialUpdate(PPCContext&, uint8_t* base, PPCRegister& r19, PPCRegister& r10) {
  FM4_HOOK_CENSUS();
  return r10.s32 > 0 && LoadGuestWord(base, r19.u32 + 0xA0) == 0;
}

void Fm4ReflectionCubeSetup(PPCRegister& r4) {
  FM4_HOOK_CENSUS();
  const uint32_t size = ReflectionCubeSize();
  REXLOG_INFO("Reflection cube setup: {}, setting {}", r4.u32, size);
  if (r4.u32 == 256 && size != 256) {
    r4.u64 = size;
  }
}

void Fm4ReflectionCubeMemory(PPCRegister& r3, PPCRegister& r26, PPCRegister& r30,
                             PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  if (r26.u32 <= 256) {
    return;
  }
  // A cube above the shared memory's 1.5 MB asks the game's heap for its own
  // (kept at +0x13C0); when that fails, as it does in races, the game falls
  // back to the shared memory and overruns what follows it.
  const uint8_t* const renderer =
      rex::system::kernel_state()->memory()->virtual_membase() + r31.u32;
  if (LoadGuestWord(renderer + 0x13C0) == r3.u32) {
    return;
  }
  REXLOG_INFO("Reflection cube: {} bytes, the game's heap had no room", r30.u32);
  static SessionBuffer buffer;
  if (const uint32_t address = buffer.Get(r30.u32, "Reflection cube")) {
    r3.u64 = address;
  }
}

void Fm4ScenarioFileLoaded(PPCRegister& r1, PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  uint8_t* const membase = rex::system::kernel_state()->memory()->virtual_membase();
  // The loader's std::string: 16 bytes inline or a pointer, then size and capacity.
  const uint8_t* const string = membase + r1.u32 + 96;
  const uint32_t size = LoadGuestWord(string + 16);
  const uint8_t* const text =
      LoadGuestWord(string + 20) >= 16 ? membase + LoadGuestWord(string) : string;
  const std::string_view name(reinterpret_cast<const char*>(text), size);
  const std::optional<TilingGroup> group = GroupOf(name);
  if (!group) {
    return;
  }
  ScenarioFile file{r31.u32, *group, {}};
  file.countdown = name.find("321") != std::string_view::npos;
  const uint32_t mask = LoadGuestWord(membase + r31.u32 + kScenarioFileMaskOffset);
  for (const uint32_t id : kTilingIds) {
    if (mask & (1u << id)) {
      file.tiling[id] = LoadGuestWord(ScenarioControlValue(membase, r31.u32, id));
    }
  }
  REXLOG_INFO("Render scenario {}: {} MSAA, tiling {} / UI {}", name,
              *group == TilingGroup::kRace ? "race" : "showroom",
              file.tiling[kTilingScenario] ? int(*file.tiling[kTilingScenario]) : -1,
              file.tiling[kUITilingScenario] ? int(*file.tiling[kUITilingScenario]) : -1);
  ApplyScenarioFileTiling(membase, file);
  const std::lock_guard lock(g_scenario_files_mutex);
  g_scenario_files.push_back(file);
}

void Fm4ScenarioPush(PPCRegister& r4) {
  FM4_HOOK_CENSUS();
  uint8_t* const membase = rex::system::kernel_state()->memory()->virtual_membase();
  const uint32_t address = LoadGuestWord(membase + r4.u32);
  const std::lock_guard lock(g_scenario_files_mutex);
  for (const ScenarioFile& file : g_scenario_files) {
    if (file.address == address) {
      g_race_view.store(file.group == TilingGroup::kRace, std::memory_order_relaxed);
      g_race_countdown.store(file.group == TilingGroup::kRace && file.countdown,
                             std::memory_order_relaxed);
      ApplyScenarioFileTiling(membase, file);
      if (file.tiling[kTilingScenario]) {
        REXLOG_INFO("Render scenario {:08X} pushed: {} MSAA, tiling {}{}", address,
                    file.group == TilingGroup::kRace ? "race" : "showroom",
                    LoadGuestWord(ScenarioControlValue(membase, address, kTilingScenario)),
                    rex::ui::IsTemporalUpscalerActive() ? " (temporal upscaler)" : "");
      }
      return;
    }
  }
}

// The clip rectangle (left, top, right, bottom at r1 + 0xE0) of a recorded
// command buffer, made from the viewport at r1 + 0x380 without its origin: put
// the origin back, as the viewport's own draws have it.
void Fm4CommandBufferClipRect(PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  uint8_t* const membase = rex::system::kernel_state()->memory()->virtual_membase();
  const uint8_t* const viewport = membase + r1.u32 + 0x380;
  uint8_t* const rect = membase + r1.u32 + 0xE0;
  const uint32_t x = LoadGuestWord(viewport);
  const uint32_t y = LoadGuestWord(viewport + 4);
  StoreGuestWord(rect, x);
  StoreGuestWord(rect + 4, y);
  StoreGuestWord(rect + 8, x + LoadGuestWord(viewport + 8));
  StoreGuestWord(rect + 12, y + LoadGuestWord(viewport + 12));
}

namespace {
// Fm4ControllerLayoutApplied runs just before the build Fm4DpadSteeringTelemetry sits in.
std::atomic<bool> g_first_player_layout_build{false};
}  // namespace

// The keys tabs name each pad button by what the first player's pad layout makes it do.
void Fm4ControllerLayoutApplied(PPCRegister& r4, PPCRegister& r5, PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  const uint8_t* const player =
      rex::system::kernel_state()->memory()->virtual_membase() + r31.u32;
  const uint32_t index = LoadGuestWord(player + 0x1C);
  REXLOG_INFO("Controller layout: player {} device {} layout {}", index, r5.u32, r4.u32);
  const bool first_player = index == 0 && r5.u32 == 0;
  g_first_player_layout_build.store(first_player, std::memory_order_relaxed);
  if (index != 0 || r5.u32 > 1) return;
  auto* const kernel = rex::system::kernel_state();
  const auto* flags = kernel->memory()->virtual_membase() + rex::runtime::current_ppc_context()->r6.u32;
  const fm4_static_recomp::input::PadLayout layout{r4.u32, flags[0] != 0, flags[1] != 0,
                                                  flags[2] != 0, flags[3] != 0, flags[4] != 0};
  if (first_player) {
    fm4_static_recomp::input::SetControllerLayout(layout);
    fm4_static_recomp::input::SetDpadSteering(false);
  }
  auto& record = first_player ? fm4_static_recomp::input::controller_layout
                              : fm4_static_recomp::input::wheel_layout;
  record.Apply(kernel->emulator()->user_data_root(), kernel->user_profile()->xuid(), index, r5.u32,
               layout);
}

// D-PAD STEERING (only then is this reached) takes all four D-pad buttons from the layout
// but steers with left/right alone: up/down keep the layout's Telemetry for the keyboard's
// telemetry keys; the pad's own D-pad up/down stay unused while driving (fm4_app.h).
bool Fm4DpadSteeringTelemetry(PPCRegister& r26) {
  FM4_HOOK_CENSUS();
  constexpr uint32_t kDpadUp = 8;
  constexpr uint32_t kDpadDown = 9;
  if (r26.u32 == kDpadUp) {
    REXLOG_INFO("Controller layout: D-pad steering, D-pad up/down keep Telemetry for the keyboard");
    if (g_first_player_layout_build.load(std::memory_order_relaxed)) {
      fm4_static_recomp::input::SetDpadSteering(true);
    }
  }
  return r26.u32 == kDpadUp || r26.u32 == kDpadDown;
}

namespace {

// From a thumbnail's render until the game has saved it, every resolve is read
// back: the readback rules miss some of the captures the CPU lights the car
// from (re-rendered past a run's first frames, or into a range no longer new).
// It reads the result later than the render ends.
enum class ThumbnailReadback { kNone, kPending, kSaved };
std::atomic<ThumbnailReadback> g_thumbnail_readback{ThumbnailReadback::kNone};

// The render draws the final car on the first tick its studio track and car are
// ready, but the car's ambient light is still the one the CPU computed from
// captures of the studio before its streaming thread filled it in: a flat white
// car. The console's timing always gets a fresh capture in first; a streaming
// thread that starts late here does not (1 launch in 10; every launch with the
// thread held back 500 ms, none with 3 ticks or more of this wait).
constexpr int kThumbnailSettleTicks = 12;
std::atomic<int> g_thumbnail_ready_ticks{0};

void UpdateThumbnailReadbacks() {
  const bool all =
      g_thumbnail_readback.load(std::memory_order_relaxed) != ThumbnailReadback::kNone;
  static bool applied = false;
  if (applied != all) {
    applied = all;
    rex::cvar::SetFlagByName("fh1_readback_all_resolves_hold", all ? "true" : "false");
    REXLOG_INFO("Thumbnail readbacks {}", all ? "all" : "back to the rules");
  }
}

void SetThumbnailRender(bool render) {
  g_thumbnail_render.store(render, std::memory_order_relaxed);
  REXLOG_INFO("Thumbnail render {}", render ? "started" : "done");
  // The scene's tiling is read every frame, so the thumbnail's own applies at once.
  {
    uint8_t* const membase = rex::system::kernel_state()->memory()->virtual_membase();
    const std::lock_guard lock(g_scenario_files_mutex);
    for (const ScenarioFile& file : g_scenario_files) {
      ApplyScenarioFileTiling(membase, file);
    }
  }
  if (render) {
    g_thumbnail_ready_ticks.store(0, std::memory_order_relaxed);
    g_thumbnail_readback.store(ThumbnailReadback::kPending, std::memory_order_relaxed);
    UpdateThumbnailReadbacks();
  }
}

}  // namespace

void Fm4ThumbnailRenderStart() {
  FM4_HOOK_CENSUS();
  SetThumbnailRender(true);
}

void Fm4ThumbnailSettle(PPCRegister& r3) {
  FM4_HOOK_CENSUS();
  if (g_thumbnail_ready_ticks.fetch_add(1, std::memory_order_relaxed) < kThumbnailSettleTicks) {
    r3.u64 = 0;
  }
}

void Fm4ThumbnailRenderDone() {
  FM4_HOOK_CENSUS();
  SetThumbnailRender(false);
}

namespace {
std::atomic<uint32_t> g_fm4_music_manager{0};

int FindMusicSlot(uint32_t stream) {
  const uint32_t manager = g_fm4_music_manager.load(std::memory_order_acquire);
  if (!manager) return -1;
  const auto* base = rex::system::kernel_state()->memory()->virtual_membase();
  for (size_t slot = 0; slot < 4; ++slot) {
    if (LoadGuestWord(base + manager + 0x4C + 4 * slot) == stream) return static_cast<int>(slot);
  }
  return -1;
}
}

void Fm4MusicUpdate(PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  g_fm4_music_manager.store(r31.u32, std::memory_order_release);
  if (!fm4_static_recomp::CustomMusicEnabled()) return;
  const auto* base = rex::system::kernel_state()->memory()->virtual_membase();
  std::array<fm4_static_recomp::MusicStream, 4> streams{};
  for (size_t slot = 0; slot < streams.size(); ++slot) {
    auto& stream = streams[slot];
    stream.object = LoadGuestWord(base + r31.u32 + 0x4C + 4 * slot);
    if (!stream.object) continue;
    stream.playback = LoadGuestWord(base + stream.object + 0x0C);
    stream.volume = std::bit_cast<float>(LoadGuestWord(base + stream.object + 0x1C));
    stream.paused = base[stream.object + 0x14] != 0;
  }
  fm4_static_recomp::ObserveMusicStreams(r31.u32, streams);
}

void Fm4MusicStreamGain(PPCRegister& r31, PPCRegister& f1) {
  FM4_HOOK_CENSUS();
  if (!fm4_static_recomp::CustomMusicEnabled() && !fm4_static_recomp::NativeMoviePlaying()) return;
  const int slot = FindMusicSlot(r31.u32);
  if (slot >= 0 && fm4_static_recomp::NativeMusicSlotMuted(slot)) f1.f64 = 0.0;
}

void Fm4MusicStreamPlaying(PPCRegister& r31, PPCRegister& r3) {
  FM4_HOOK_CENSUS();
  if (!fm4_static_recomp::CustomMusicEnabled()) return;
  const int slot = FindMusicSlot(r31.u32);
  bool playing = false;
  if (slot >= 0 && fm4_static_recomp::CustomMusicPlaying(slot, r31.u32, playing)) {
    r3.u64 = playing ? 1 : 0;
  }
}

void Fm4MusicMovieStarted(PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  fm4_static_recomp::SetNativeMoviePlaying(r31.u32, true);
}

void Fm4MusicMovieStopped(PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  fm4_static_recomp::SetNativeMoviePlaying(r31.u32, false);
}

void Fm4MainLoopSession(PPCRegister& r11) {
  FM4_HOOK_CENSUS();
  const bool race = r11.u32 != 0;
  g_race_session.store(race, std::memory_order_relaxed);
  fm4_static_recomp::input::GameInputContext().SetRaceSession(race);
  fm4_static_recomp::SetCustomMusicRaceSession(race);
  fm4_static_recomp::UpdateCustomMusic();
  {
    const std::lock_guard lock(g_input_tick_mutex);
    if (g_input_tick) {
      g_input_tick();
    }
  }
  // The menus light their car from captures the CPU reads and keep the result, so a
  // capture read before its asynchronous readback lands tints the car for good.
  static bool held = false;
  if (held == race) {
    held = !race;
    rex::cvar::SetFlagByName("fh1_async_readbacks_hold", held ? "true" : "false");
    REXLOG_INFO("Async readbacks {} ({})", held ? "held" : "released", race ? "race" : "menus");
  }
  // The game opens a thumbnail's file and writes it within one tick.
  ThumbnailReadback saved = ThumbnailReadback::kSaved;
  g_thumbnail_readback.compare_exchange_strong(saved, ThumbnailReadback::kNone,
                                               std::memory_order_relaxed);
  UpdateThumbnailReadbacks();
  // Every tick, so the values are in place before a race loads its cars.
  ApplyRenderScenarioSettings();
  // No cvar change tells when the presenter starts or stops a temporal upscaler.
  if (g_switches_own_override.load(std::memory_order_relaxed) &&
      ReplayBlur() != g_applied_replay_blur.load(std::memory_order_relaxed)) {
    ApplyPixelShaderConstantOverride();
  }
  UpdateUltrawide();
}

namespace {
using fm4_static_recomp::hostui::NativeMenu;
using fm4_static_recomp::hostui::NativeSession;
using fm4_static_recomp::hostui::NativeTransition;

constexpr uint32_t kPcRowKey = 0x5043F600, kPcButtonKey = 0x5043F640;
constexpr uint32_t kPcList = 0x190, kListView = 0x6C, kChoices = 0x18, kChoiceSize = 0x38;
constexpr uint32_t kPcHelpBar = 0x057B753E;  // FM4's hash of COMPONENT_HELP_BUTTON_BAR
constexpr uint32_t kPcCategory = 0x941D, kPcOption = 0x500C;
constexpr uint32_t kSlotSize = 0x94, kSlotRequest = 0x2C;

std::atomic<uint32_t> g_pc_scene{}, g_pc_category{}, g_pc_status{};
std::atomic<bool> g_pc_keyboard{};
thread_local bool t_build_pc_headers = false;
thread_local bool t_pc_select = false;

std::optional<NativeTransition> g_pc_transition;
bool g_race_settings_pending = false;
std::shared_ptr<NativeSession> g_pc_session;
NativeMenu g_pc_view;
std::vector<uint32_t> g_pc_rows;
uint32_t g_pc_build = 0;
std::string g_pc_footer;

size_t PcRowCount() {
  return g_pc_session->race_settings ? NativeSession::kRaceSettingsRows : g_pc_view.rows.size();
}

void OpenPcPage(std::shared_ptr<NativeSession> session = {}) {
  const std::lock_guard lock(g_graphics_page_mutex);
  if (g_graphics_page_opener) g_graphics_page_opener(session);
}

uint32_t PcVirtual(uint8_t* base, uint32_t object, uint32_t slot) {
  return LoadGuestWord(base, LoadGuestWord(base, object) + slot);
}

void VisitOptionsMenu(uint32_t scene) {
  const auto action = g_pc_shortcut.Poll(SteadySeconds(), scene);
  if (action == NativeShortcut::Result::kFallback) return OpenPcPage();
  if (action != NativeShortcut::Result::kDispatch) return;
  auto* base = rex::system::kernel_state()->memory()->virtual_membase();
  auto& ctx = *rex::runtime::current_ppc_context();
  uint32_t selection = kGraphicsAction;
  if (scene == g_race_options_scene) {
    // Race menus take a row index. Resolve the action as the game does when restoring focus.
    const auto list = LoadGuestWord(base, scene + 0x164) + kListView;
    const auto model = CallGuest(ctx, base, ctx.r1.u32, PcVirtual(base, list, 4), {list});
    selection = CallGuest(ctx, base, ctx.r1.u32, PcVirtual(base, model, 0x14), {model, kGraphicsAction, 0});
    if (selection == UINT32_MAX) return OpenPcPage();
  }
  const uint32_t select = PcVirtual(base, scene, 0);
  t_pc_select = true;
  CallGuest(ctx, base, ctx.r1.u32, select, {scene, 2, 0, selection});
  if (std::exchange(t_pc_select, false)) OpenPcPage();
}

NativeTransition PcOwner(const uint8_t* base, uint32_t manager, uint32_t owner) {
  const auto slots = LoadGuestWord(base, manager + 0x38);
  const auto begin = LoadGuestWord(base, slots);
  if (owner >= (LoadGuestWord(base, slots + 4) - begin) / kSlotSize) return {};
  const auto slot = begin + kSlotSize * owner;
  if (!LoadGuestWord(base, slot + 4)) return {};
  const auto entry = LoadGuestWord(base, LoadGuestWord(base, slot) + 4);
  return {owner, slot, entry, LoadGuestWord(base, entry + 0xC)};
}

bool PcQueued(const uint8_t* base, const NativeTransition& expected, const NativeTransition& current) {
  return current.slot && LoadGuestWord(base, current.slot + 0xC) &&
         expected.Matches(current, LoadGuestWord(base, current.slot + 0x10) >> 16);
}

void InterruptPcTransition() {
  g_pc_transition.reset();
  g_return_variant.reset();
  g_pc_shortcut.SetActive(false);
  if (!std::exchange(g_race_settings_pending, false)) OpenPcPage();
}

void PcSceneDestroyed(uint32_t scene) {
  if (scene == g_track_scene) {
    g_track_scene = 0;
    g_return_variant.reset();
  }
  if (scene == g_race_options_scene) g_race_options_scene = 0;
  if (g_pc_transition && scene == g_pc_transition->scene) InterruptPcTransition();
  if (scene == g_pc_scene.load()) {
    t_build_pc_headers = false;
    g_pc_session->Invalidate();
    g_pc_scene = 0;
    g_pc_category = 0;
    g_pc_status = 0;
    g_pc_shortcut.SetActive(false);
    OpenPcPage(std::exchange(g_pc_session, {}));
  }
}

std::u16string PcText(std::string_view value) {
  std::u16string text;
  for (auto c : fm4_static_recomp::hostui::DecodeUtf8(value)) {
    if (c <= 0xFFFF) {
      text.push_back(char16_t(c));
    } else {
      c -= 0x10000;
      text.push_back(char16_t(0xD800 + (c >> 10)));
      text.push_back(char16_t(0xDC00 + (c & 1023)));
    }
  }
  return text;
}

// The guest copies the localized strings into its text elements. Keep a buffer per field instead
// of retaining every value the player has entered, in particular live camera and status text.
uint32_t PcString(size_t field, const std::string& value) {
  struct Field {
    uint32_t address = 0;
    std::string text;
  };
  static std::array<Field, 72> fields;
  auto& slot = fields[field];
  if (!slot.address || slot.text != value) {
    const auto text = PcText(value);
    const auto address = GuestText(text.empty() ? u" " : text);
    if (slot.address) rex::system::kernel_state()->memory()->SystemHeapFree(slot.address);
    slot.address = address;
    slot.text = value;
  }
  return slot.address;
}

uint32_t PcStringLookup(uint32_t key) {
  if (key == kRaceSettingsKey) {
    static const uint32_t title = GuestText(u"RACE SETTINGS");
    return title;
  }
  if (!g_pc_scene.load()) return 0;
  if (key >= kPcButtonKey && key < kPcButtonKey + 4) {
    const auto slot = key - kPcRowKey;
    switch (key - kPcButtonKey) {
      case 0: return PcString(slot, g_pc_view.save_on_accept ? "SAVE" : "SET");
      case 1: return PcString(slot, g_pc_view.save_on_accept || g_pc_view.capturing ? "CANCEL" : "BACK");
      case 2: return PcString(slot, g_pc_view.clear);
      default: return PcString(slot, "SAVE & APPLY");
    }
  }
  const auto field = key - kPcRowKey;
  if (field / 4 >= g_pc_view.rows.size()) return 0;
  const auto& row = g_pc_view.rows[field / 4];
  return PcString(field, field % 4 == 0 ? row.label : field % 4 == 1 ? row.help : row.value);
}

void PcHeader(PPCContext& ctx, uint8_t* base, uint32_t stack, uint32_t element) {
  if (g_pc_view.category.empty()) return;
  if (element != g_pc_category && element != g_pc_status) return;
  const auto address = element == g_pc_category ? PcString(68, g_pc_view.category) : PcString(69, g_pc_view.status);
  const auto wanted = ReadGuestText(base, address);
  if (ReadElementText(base, element) == wanted) return;
  CallGuest(ctx, base, stack, kTextAssign, {element + kTextElementString, address, uint32_t(wanted.size())});
  base[element + kTextElementLayout] = 1;
}

void PcFooter(PPCContext& ctx, uint8_t* base, uint32_t stack, uint32_t scene) {
  const auto& view = g_pc_view;
  const auto state = std::string(view.capturing ? (view.details.keyboard ? "click" : "capture") : "open") +
                     view.clear + (view.can_apply ? "apply" : "");
  if (g_pc_footer == state) return;
  const auto bar = CallGuest(ctx, base, stack, fm4_guest::kFindUiComponent, {scene, kPcHelpBar});
  if (!bar) return;
  const auto source = LoadGuestWord(base, bar + 0x13C);
  if (!source) return;
  auto count = (LoadGuestWord(base, source + 0x1C) - LoadGuestWord(base, source + kChoices)) / kChoiceSize;
  while (count) CallGuest(ctx, base, stack, fm4_guest::kPromptSourceRemove, {source, --count});
  const auto add = [&](uint32_t button) {
    const uint32_t temp = stack - 0x100;
    std::memset(base + temp + 0x50, 0, 8);
    CallGuest(ctx, base, temp, kMakeLocString, {temp + 0x50, fm4_guest::kHelpButtonsTable, kPcButtonKey + button});
    CallGuest(ctx, base, temp, kMakeMenuLabel, {temp + 0x54, temp + 0x50});
    CallGuest(ctx, base, temp, fm4_guest::kAddHelpButton, {bar, button, temp + 0x54});
    for (auto offset : {0x54, 0x50}) {
      const auto object = LoadGuestWord(base, temp + offset);
      if (object) CallGuest(ctx, base, temp, PcVirtual(base, object, 8), {object});
    }
  };
  if (!view.capturing) {
    add(0);
    if (!view.clear.empty()) add(2);
    if (view.can_apply) add(3);
  }
  if (!view.capturing || !view.details.keyboard) add(1);
  const auto list = bar + kListView;
  CallGuest(ctx, base, stack, PcVirtual(base, list, 0x28), {list});
  g_pc_footer = state;
}

void PcOptionsFrame(PPCContext& ctx, uint8_t* base, uint32_t stack) {
  if (g_pc_shortcut.Poll(SteadySeconds()) == NativeShortcut::Result::kFallback) OpenPcPage();
  if (g_pc_transition) {
    const auto manager = CallGuest(ctx, base, stack, fm4_guest::kGetScreenManager, {});
    const auto owner = PcOwner(base, manager, g_pc_transition->owner);
    if (!PcQueued(base, *g_pc_transition, owner)) InterruptPcTransition();
  }
  const auto scene = g_pc_scene.load();
  if (!scene || g_pc_rows.size() != PcRowCount() || base[scene + kSceneNavigating]) return;
  t_build_pc_headers = false;
  if (g_pc_session->TakeClose()) {
    const auto manager = CallGuest(ctx, base, stack, fm4_guest::kGetScreenManager, {});
    CallGuest(ctx, base, stack, PcVirtual(base, manager, 0x38), {manager, LoadGuestWord(base, scene + 0x114)});
    return;
  }
  NativeMenu next;
  if (!g_pc_session->Take(next)) return;
  const auto index = uint32_t(next.details.focus);
  const auto& old = g_pc_view.rows[index];
  const auto& now = next.rows[index];
  const bool update_help = old.label != now.label || old.help != now.help;
  const bool update_rows = g_pc_view.rows != next.rows || g_pc_view.choice != next.choice ||
                           g_pc_view.single != next.single;
  g_pc_view = std::move(next);
  g_pc_keyboard = g_pc_view.details.keyboard;
  PcFooter(ctx, base, stack, scene);
  const auto component = LoadGuestWord(base, scene + kPcList);
  const auto list = component + kListView;
  const bool moved = LoadGuestWord(base, component + 0x158) != index;
  if (!moved && !update_rows) return;
  const auto row = g_pc_rows[index];
  const auto choices = LoadGuestWord(base, row + 4) + kChoices;
  // During the refresh RESET ALL has just one choice. Restore the vector end so
  // all three owned entries are available to later rows and the guest destructor.
  const auto end = LoadGuestWord(base, choices + 4);
  if (g_pc_view.single) StoreGuestWord(base + choices + 4, LoadGuestWord(base, choices) + kChoiceSize);
  CallGuest(ctx, base, stack, PcVirtual(base, row, 0x30), {row, g_pc_view.choice, 0});
  if (moved) {
    // Select already dispatches the help event and refreshes the list.
    CallGuest(ctx, base, stack, PcVirtual(base, list, 0x14), {list, index});
  } else {
    // Scrolling can replace the selected row without moving it. Replay just
    // the scene's event 1 handler so the highlight stays on the current row.
    if (update_help) {
      CallGuest(ctx, base, stack, PcVirtual(base, scene, 0), {scene, 1, component + 8, index});
    }
    CallGuest(ctx, base, stack, PcVirtual(base, list, 0x28), {list});
  }
  if (g_pc_view.single) StoreGuestWord(base + choices + 4, end);
}
}  // namespace

uint32_t fm4_static_recomp::QuickRaceTrackScene() { return g_active_variant.load(); }
void fm4_static_recomp::RequestRaceSettings(uint32_t scene) { g_requested_variant = scene; }

bool fm4_static_recomp::RequestNativeOptions() { return g_pc_shortcut.Request(SteadySeconds()); }
bool fm4_static_recomp::AdvancedCameraUp() { return g_advanced_camera.load(); }
bool fm4_static_recomp::NativeOptionsOpen() { return g_pc_scene.load() != 0; }
bool fm4_static_recomp::NativeOptionsKeyboard() { return g_pc_keyboard.load(); }
float fm4_static_recomp::NativeOptionsAspectScale() { return g_view_aspect_scale.load(); }

// The screen manager has just called the scene factory. r29 is this slot's request,
// r25 the owning stack and scene + 0xC the ID assigned by the factory dispatcher.
void Fm4PcOptionsCreate(PPCContext&, uint8_t* base, PPCRegister& r3, PPCRegister& r25,
                        PPCRegister& r29) {
  if (!g_pc_transition || r25.u32 != g_pc_transition->owner) return;
  const auto slot = r29.u32 - kSlotRequest;
  if (slot != g_pc_transition->slot) return InterruptPcTransition();
  const auto entry = LoadGuestWord(base, LoadGuestWord(base, slot) + 4);
  const NativeTransition current{r25.u32, slot, entry, LoadGuestWord(base, entry + 0xC)};
  const auto scene_id = LoadGuestWord(base, r3.u32 + 0xC) >> 16;
  if (!g_pc_transition->Matches(current, scene_id)) return InterruptPcTransition();
  g_pc_transition.reset();
  g_pc_view = {};
  g_pc_footer.clear();
  g_pc_rows.clear();
  g_pc_build = 0;
  g_pc_keyboard = false;
  g_pc_session = std::make_shared<NativeSession>(std::exchange(g_race_settings_pending, false));
  g_pc_scene = r3.u32;
  t_build_pc_headers = true;
  OpenPcPage(g_pc_session);
}

// Repeat the regular two-value HUD constructor for each visible row. Skip every profile read.
bool Fm4PcOptionsFilter(PPCRegister& r3, PPCRegister& r4) {
  if (r3.u32 != g_pc_scene.load()) return false;
  r3.u64 = r4.u32 != 1;
  return true;
}

void Fm4PcOptionsLabel(PPCRegister& r30, PPCRegister& r5) {
  if (r30.u32 == g_pc_scene.load()) r5.u64 = kPcRowKey + g_pc_build * 4;
}

void Fm4PcOptionsHelp(PPCRegister& r30, PPCRegister& r5) {
  if (r30.u32 == g_pc_scene.load()) r5.u64 = kPcRowKey + g_pc_build * 4 + 1;
}

void Fm4PcOptionsTitle(PPCRegister& r31, PPCRegister& r5) {
  if (r31.u32 == g_pc_scene.load()) r5.u64 = g_pc_session->race_settings ? kRaceSettingsKey : kGraphicsStringKey;
}

bool Fm4PcOptionsLoad(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r30,
                      PPCRegister& r28, PPCRegister& r31) {
  if (r30.u32 != g_pc_scene.load()) return false;
  const auto row = r28.u32;
  const auto source = LoadGuestWord(base, row + 4);
  const auto choices = LoadGuestWord(base, source + kChoices);
  for (uint32_t i = 0; i < 2; ++i) {
    const auto text = LoadGuestWord(base, choices + i * kChoiceSize + 0xC);
    StoreGuestWord(base + text + 8, kPcRowKey + g_pc_build * 4 + 2 + i);
  }
  CallGuest(ctx, base, r1.u32, fm4_guest::kAppendSpinnerChoice, {source + kChoices, choices});
  // Appending can move the vector. Give the copy its own ID and value or selecting
  // the top of a range highlights the first entry's arrows.
  const auto last = LoadGuestWord(base, source + kChoices) + 2 * kChoiceSize;
  StoreGuestWord(base + last + 8, 2);
  StoreGuestWord(base + last + 0x2C, 2);
  StoreGuestWord(base + row + 0xC, g_pc_build);
  g_pc_rows.push_back(row);
  r31.u64 = 0;
  return true;
}

void Fm4PcOptionsNext(PPCRegister& r30, PPCRegister& r22) {
  if (r30.u32 == g_pc_scene.load() && r22.u32 == 1) {
    r22.u64 = ++g_pc_build < PcRowCount() ? 0 : 15;
  }
}

bool Fm4PcOptionsInput(PPCRegister& r3) { return r3.u32 == g_pc_scene.load(); }
bool Fm4PcOptionsSave(PPCRegister& r3) { return r3.u32 == g_pc_scene.load(); }
bool Fm4PcOptionsReset(PPCRegister& r3) { return r3.u32 == g_pc_scene.load(); }

void Fm4RaceMenuSceneCreated(PPCRegister& r3) {
  FM4_HOOK_CENSUS();
  g_last_race_scene.store(r3.u32, std::memory_order_relaxed);
  g_last_race_scene_time.store(SteadySeconds(), std::memory_order_relaxed);
  fm4_static_recomp::input::GameInputContext().RaceMenuSceneCreated(r3.u32);
  REXLOG_INFO("Race menu scene created {:08X}", r3.u32);
}

void Fm4RaceSubmenuSceneCreated(PPCRegister& r3) {
  FM4_HOOK_CENSUS();
  fm4_static_recomp::input::GameInputContext().RaceSubmenuSceneCreated(r3.u32);
  fm4_static_recomp::menu_mouse::RaceSubmenuCreated(r3.u32);
  REXLOG_INFO("Race submenu scene created {:08X}", r3.u32);
}

// The title screen / main menu (main_menu.h): made by its factory (0x824B4EB0's constructor call returns it in r3)
// and freed by its deleting destructor.
void Fm4TitleSceneCreated(PPCRegister& r3) {
  FM4_HOOK_CENSUS();
  fm4_static_recomp::main_menu::SplashCreated(r3.u32);
}

void Fm4TitleSceneDestroyed(PPCRegister& r3) {
  FM4_HOOK_CENSUS();
  fm4_static_recomp::main_menu::SplashDestroyed(r3.u32);
}

// The main menu's Back, about to sign out and go back to "Press A": EXIT TO DESKTOP asks instead.
bool Fm4MainMenuBack(PPCRegister& r30) {
  FM4_HOOK_CENSUS();
  return fm4_static_recomp::main_menu::BackPressed(r30.u32);
}

namespace {
fm4_static_recomp::input::RewindBar TakeRewindBar();
}

// The UI frame (the cursor's update, once a UI frame): the main menu's label and box. Shares its address with any
// other hook on the UI frame: one hook per address, so a merge with one calls both from it.
void Fm4MainMenuFrame(PPCContext& ctx, uint8_t* base, PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  PcOptionsFrame(ctx, base, r1.u32);
  fm4_static_recomp::menu_mouse::Frame(ctx, base, r1.u32, TakeRewindBar(),
                                        g_last_race_scene.load(std::memory_order_relaxed));
  fm4_static_recomp::main_menu::Frame(ctx, base, r1.u32);
}

// The screens' answer to a popup button (0x824E48B8(screen, id)): the EXIT TO DESKTOP box's YES / NO.
bool Fm4ScreenAnswer(PPCRegister& r3, PPCRegister& r4) {
  FM4_HOOK_CENSUS();
  return fm4_static_recomp::main_menu::ScreenAnswer(r3.u32, r4.u32);
}

void Fm4RaceMenuSceneDestroyed(PPCRegister& r3) {
  FM4_HOOK_CENSUS();
  uint32_t scene = r3.u32;
  PcSceneDestroyed(scene);
  g_last_race_scene.compare_exchange_strong(scene, 0, std::memory_order_relaxed);
  fm4_static_recomp::input::GameInputContext().RaceMenuSceneDestroyed(r3.u32);
  fm4_static_recomp::menu_mouse::RaceSubmenuDestroyed(r3.u32);
  REXLOG_INFO("Race menu scene destroyed {:08X}", r3.u32);
}

namespace {

thread_local uint32_t t_look_spring = 0;

}  // namespace

void Fm4CameraLookSpringStep(PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  t_look_spring = r31.u32 + 0x108;
}

bool Fm4AngleSpringCut(PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  // The game cuts any angle spring straight to its target once the gap reaches 60 degrees;
  // a fast mouse sweep opens such gaps, so the held look eases the whole way instead.
  return r31.u32 == t_look_spring && rex::input::mnk::IsHoldLookEngaged();
}

void Fm4QuickRaceSetupGrid(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r3,
                           PPCRegister& r5, PPCRegister& r25) {
  FM4_HOOK_CENSUS();
  const int grid = fm4_static_recomp::QuickRaceGridSizeSetting();
  if (!grid) return;
  const auto mode = LoadGuestWord(base, r25.u32 + 0x10);
  const bool drag = CallGuest(ctx, base, r1.u32, fm4_guest::kIsDragTrack, {r3.u32}) != 0;
  const int opponents = fm4_static_recomp::QuickRaceOpponents(int(r5.u32), mode, drag, grid);
  if (opponents != int(r5.u32)) {
    REXLOG_INFO("Quick Race grid: {} cars instead of {} on track {}", opponents + 1, r5.u32 + 1, r3.u32);
    r5.u64 = uint32_t(opponents);
  }
}

// The game's sort runs once per start, including restarts. After sorting the final field
// it inserts the player after r27 opponents, then assigns all the cars their grid slots.
void Fm4QuickRaceGridPosition(PPCContext&, uint8_t* base, PPCRegister& r3, PPCRegister& r24,
                              PPCRegister& r27, PPCRegister& r29, PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  const int setting = fm4_static_recomp::QuickRaceGridPositionSetting();
  if (!setting || r27.s32 != -1) return;
  const auto frontend = LoadGuestWord(base, fm4_guest::kFrontendFlowPointer);
  if (!frontend) return;
  // Check the original AI request. The count in the race setup already includes the game's cap.
  const int opponents = uint8_t(LoadGuestWord(base, r3.u32 + 0x6B4));
  if (opponents != fm4_static_recomp::kQuickRaceGridDefault - 1) return;
  const int place = fm4_static_recomp::QuickRaceGridPosition(
      setting, int(r29.u32), LoadGuestWord(base, frontend + 0x10), base[r24.u32 + 0x21D]);
  if (place == fm4_static_recomp::kQuickRaceGridReverse) {
    if (base[r24.u32 + 0x21F] || (base[r24.u32 + 0x204] > 1 && base[r24.u32 + 0x220])) return;
    fm4_static_recomp::SortQuickRaceGridByPi(base + r31.u32, int(r29.u32));
    REXLOG_INFO("Quick Race grid: lowest PI first for {} cars", r29.u32);
  } else if (place) {
    REXLOG_INFO("Quick Race position: {} of {}", place, r29.u32);
    r27.u64 = uint32_t(place - 1);
  }
}

// Quick Race setup, after it read the track's lap count from the database (r3; r29 = the
// game mode, which picked the column): the Race Settings count instead.
void Fm4QuickRaceSetupLaps(PPCRegister& r3, PPCRegister& r29) {
  FM4_HOOK_CENSUS();
  const int laps = fm4_static_recomp::QuickRaceLaps(int32_t(r3.u32), r29.u32,
                                                    fm4_static_recomp::QuickRaceLapsSetting());
  if (laps != int32_t(r3.u32)) {
    REXLOG_INFO("Quick Race laps: {} instead of {}", laps, int32_t(r3.u32));
    r3.u64 = uint32_t(laps);
  }
}

void Fm4ManufacturerNewCarsQuery(PPCContext&, uint8_t* base, PPCRegister& r1, PPCRegister& r5) {
  // QueryRecordSet saves LR at +0x78. Only the manufacturer count owns this stack buffer.
  if (LoadGuestWord(base, r1.u32 + 0x78) != fm4_guest::kManufacturerCountReturn) return;
  FM4_HOOK_CENSUS();
  fm4_static_recomp::UseSeenCarKey({reinterpret_cast<char*>(base + r5.u32), 256});
}

void Fm4QuickRacePrompt(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r3,
                        PPCRegister& r30, PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  const auto frontend = LoadGuestWord(base, fm4_guest::kFrontendFlowPointer);
  g_track_scene = 0;
  if (uint8_t(r3.u32) || !frontend || LoadGuestWord(base, frontend + 0x10) != 5) return;
  g_track_scene = r31.u32;
  fm4_static_recomp::main_menu::AddRaceSettingsPrompt(ctx, base, r1.u32, r30.u32, kRaceSettingsKey);
}

// Keep the database count intact in the carousel so DEFAULT works without rebuilding the list.
void Fm4QuickRaceTrackLaps(PPCRegister& r3, PPCRegister& r30) {
  FM4_HOOK_CENSUS();
  if (r30.u32 != g_track_scene || int32_t(r3.u32) <= 0) return;
  if (const int laps = fm4_static_recomp::QuickRaceLapsSetting()) r3.u64 = laps;
}

// Track Select normally resumes on the last track raced, not the one being browsed.
void Fm4QuickRaceReturn(PPCRegister& r4, PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  if (g_return_variant && r31.u32 - 4 == g_track_scene) {
    r4.u64 = *g_return_variant;
    g_return_variant.reset();
  }
}

bool Fm4SkipVblankCallback() {
  FM4_HOOK_CENSUS();
  // Runs on every vblank, so a new rate applies from the next one. A race waking
  // on every second vblank of one at twice its rate is no substitute: a frame then
  // flips on whichever vblank follows its swap, and frames whose swap falls near
  // the one in between alternate between half and one and a half frame periods.
  const bool fast_load =
      g_race_load.load(std::memory_order_relaxed) && REXCVAR_GET(fm4_fast_loading);
  const bool race = g_race_session.load(std::memory_order_relaxed);
  const bool console = REXCVAR_GET(fm4_console_rate);
  const int32_t debug_vblank_hz = REXCVAR_GET(fm4_debug_vblank_hz);
  const double vblank_hz = fast_load ? kLoadVblankHz
                           : console ? kConsoleVblankHz
                           : debug_vblank_hz > 0 ? double(debug_vblank_hz)
                                                : double(REXCVAR_GET(fm4_frame_rate));
  static double applied_hz = 0.0;
  if (vblank_hz != applied_hz) {
    applied_hz = vblank_hz;
    rex::cvar::SetFlagByName(kVblankHzOption, std::to_string(vblank_hz));
  }
  const int32_t rate = REXCVAR_GET(fm4_menu_vblank_hz);
  if (fast_load || race || console || rate <= 0) {
    return false;
  }
  // Counting vblanks cannot lose one to timer jitter the way a time schedule
  // does when the two rates are equal.
  static uint32_t vblank_index = 0;
  const uint32_t divisor = std::max(1u, uint32_t(std::lround(vblank_hz / rate)));
  return ++vblank_index % divisor != 0;
}

namespace fm4_static_recomp {

void InstallPixelShaderSwitches() {
  rex::cvar::SetFlagByName("gpu_wrap_seam_vertex_shaders", DirtVertexShaderList());
  rex::cvar::SetFlagByName("gpu_wrap_seam_pixel_shaders", DirtPixelShaderList());
  rex::cvar::SetFlagByName("gpu_wrap_seam_fix", "true");
  // An override given at launch is a diagnostic and wins over MOTION BLUR and CAR DIRT's OFF
  // and the replay blur's.
  const bool own_override =
      SwitchesOwnOverride(rex::cvar::GetFlagByName("gpu_pixel_shader_constant_override"));
  if (own_override) {
    g_switches_own_override.store(true, std::memory_order_relaxed);
    ApplyPixelShaderConstantOverride();
    for (const char* name : {"fm4_road_detail_blur", "fm4_car_dirt", "fm4_upscaler_replay_blur"}) {
      rex::cvar::RegisterChangeCallback(name, [](std::string_view, std::string_view) {
        ApplyPixelShaderConstantOverride();
      });
    }
  } else {
    REXLOG_INFO("fm4 switches: inactive, gpu_pixel_shader_constant_override is set");
  }
}

void SetPromptTextSource(
    std::function<std::optional<std::u16string>(uint16_t key, std::u16string_view text)> source) {
  const std::lock_guard lock(g_prompt_text_mutex);
  g_prompt_text_source = std::move(source);
}

void SetInputTick(std::function<void()> tick) {
  const std::lock_guard lock(g_input_tick_mutex);
  g_input_tick = std::move(tick);
}

void SetUltrawideWindowSize(uint32_t width, uint32_t height) {
  g_output_width.store(width, std::memory_order_relaxed);
  g_output_height.store(height, std::memory_order_relaxed);
  // The setting is read here as well: a value from the command line fires no change callback.
  ApplyAspectRatio(REXCVAR_GET(fm4_aspect_ratio));
}

void SetGraphicsPageOpener(GraphicsPageOpener opener) {
  const std::lock_guard lock(g_graphics_page_mutex);
  g_graphics_page_opener = std::move(opener);
}

bool PreRaceScreenStuck() {
  uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  const uint32_t scene = g_last_race_scene.load(std::memory_order_relaxed);
  if (!SceneIs(base, scene, kPreRaceName) || base[scene + kSceneNavigating] ||
      g_prerace_taken.load(std::memory_order_relaxed)) {
    return false;  // gone, or going: START RACE was taken
  }
  const double now = SteadySeconds();
  if (now - g_last_race_scene_time.load(std::memory_order_relaxed) < 0.7) return false;
  // Every direct call made and ignored for a while (or none could be made).
  return g_prerace_calls.load(std::memory_order_relaxed) >= 3 &&
         now - g_prerace_called_at.load(std::memory_order_relaxed) >= 0.7;
}

bool RaceMenuWaiting() {
  uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  const uint32_t scene = g_last_race_scene.load(std::memory_order_relaxed);
  // Not the pre-race screen, nor the pause menu the restart came from (it stays the newest scene while it closes).
  return scene && !SceneIs(base, scene, kPreRaceName) && !SceneIs(base, scene, kPauseMenuName) &&
         !base[scene + kSceneNavigating] &&
         SteadySeconds() - g_last_race_scene_time.load(std::memory_order_relaxed) >= 1.5;
}

bool RaceMenuSceneUp() {
  return g_last_race_scene.load(std::memory_order_relaxed) != 0;
}

bool PreRaceScreenUp() {
  const uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  return SceneIs(base, g_last_race_scene.load(std::memory_order_relaxed), kPreRaceName);
}

void RequestPauseMenuRestart(bool on) {
  if (on) g_pause_tries.store(0, std::memory_order_relaxed);
  g_pause_restart.store(on ? 1 : 0, std::memory_order_relaxed);
}

bool PauseMenuRestartDone() {
  return g_pause_restart.load(std::memory_order_relaxed) == 2;
}

void RequestPreRaceStart(bool on) {
  if (on) {  // a new restart: the screen may reuse the last address
    g_prerace_calls.store(0, std::memory_order_relaxed);
    g_prerace_taken.store(false, std::memory_order_relaxed);
    g_prerace_called_scene.store(0, std::memory_order_release);
  }
  g_prerace_start.store(on, std::memory_order_relaxed);
}

bool RaceViewActive() {
  return g_race_view.load(std::memory_order_relaxed);
}

bool RaceCountdownActive() {
  return g_race_countdown.load(std::memory_order_relaxed);
}

bool PlayerLapDirty(bool alone, bool against_ai) {
  constexpr uint32_t kDrivers = 0x310;   // vector of driver pointers: begin, end
  constexpr uint32_t kMaxDrivers = 32;
  constexpr uint32_t kLapState = 0x10;   // a driver's lap state
  constexpr uint32_t kController = 0x20;  // a driver's controller: the player's, or the AI's
  // The three reasons the lap is dirty, as the driver's IsLapClean reads them: 1.0 0x824A5BD8, Rev 1
  // 0x824A9140, whose lap state has them 0x10 further on.
  constexpr uint32_t kFlagsShift = fm4_guest::kCodeImage == "rev1" ? 0x10 : 0;
  constexpr uint32_t kOffTrack = 0x392E + kFlagsShift;
  constexpr uint32_t kWall = 0x3931 + kFlagsShift;
  constexpr uint32_t kContact = 0x3932 + kFlagsShift;
  rex::memory::Memory* const memory = rex::system::kernel_state()->memory();
  const uint8_t* const base = memory->virtual_membase();
  // Read on the input thread while the game may be tearing the race down: each pointer is
  // followed only into committed, readable guest pages.
  const auto readable = [memory](uint32_t address, uint32_t size) {
    for (const uint32_t at : {address, address + size - 1}) {
      if (at < address) return false;  // wrapped past 4 GB
      auto* const heap = memory->LookupHeap(at);
      uint32_t protect = 0;
      if (!heap || !heap->QueryProtect(at, &protect) ||
          !(protect & rex::memory::kMemoryProtectRead)) {
        return false;
      }
    }
    return true;
  };
  const uint32_t owner = LoadGuestWord(base, fm4_guest::kRaceDriversOwner);
  if (!owner || !readable(owner + kDrivers, 8)) return false;
  const uint32_t begin = LoadGuestWord(base, owner + kDrivers);
  const uint32_t end = LoadGuestWord(base, owner + kDrivers + 4);
  if (!begin || end <= begin || (end - begin) % 4 || (end - begin) / 4 > kMaxDrivers ||
      !readable(begin, end - begin)) {
    return false;  // no race
  }
  // The drivers are in race order: the player is found by their controller.
  bool dirty = false;
  bool player = false;
  bool ai = false;
  for (uint32_t at = begin; at < end; at += 4) {
    const uint32_t driver = LoadGuestWord(base, at);
    if (!driver || !readable(driver + kLapState, 4) || !readable(driver + kController, 4)) {
      return false;
    }
    const uint32_t controller = LoadGuestWord(base, driver + kController);
    if (!controller || !readable(controller, 4)) return false;
    if (LoadGuestWord(base, controller) != fm4_guest::kPlayerControllerVtable) {
      ai = true;
      continue;
    }
    player = true;
    const uint32_t lap = LoadGuestWord(base, driver + kLapState);
    if (!lap || !readable(lap + kOffTrack, kContact - kOffTrack + 1)) return false;
    dirty = dirty || base[lap + kOffTrack] || base[lap + kWall] || base[lap + kContact];
  }
  return player && dirty && (ai ? against_ai : alone);
}

namespace {

float LoadGuestFloat(const uint8_t* base, uint32_t address) {
  const uint32_t word = LoadGuestWord(base, address);
  float value;
  std::memcpy(&value, &word, sizeof(value));
  return value;
}

void StoreGuestFloat(uint8_t* base, uint32_t address, float value) {
  uint32_t word;
  std::memcpy(&word, &value, sizeof(word));
  word = std::byteswap(word);
  std::memcpy(base + address, &word, sizeof(word));
}

struct StartValue {
  uint32_t address;
  float original;
  float quick;
};

std::mutex g_quick_start_mutex;
std::vector<StartValue> g_quick_start_applied;

}  // namespace

bool SetQuickStartSequence(bool on) {
  uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  const std::lock_guard lock(g_quick_start_mutex);
  if (!on) {
    for (const StartValue& value : g_quick_start_applied) {
      if (std::fabs(LoadGuestFloat(base, value.address) - value.quick) > 0.001f) continue;  // not ours now
      StoreGuestFloat(base, value.address, value.original);
    }
    g_quick_start_applied.clear();
    return true;
  }
  if (!g_quick_start_applied.empty()) return true;
  const uint32_t controller = LoadGuestWord(base, fm4_guest::kStartControllerSlot);
  const uint32_t ai = LoadGuestWord(base, fm4_guest::kAiRevKeyframes);
  const uint32_t human = LoadGuestWord(base, fm4_guest::kHumanRevKeyframes);
  const uint32_t cams = LoadGuestWord(base, fm4_guest::kStartCams);
  if (!controller || !ai || !human || !cams) return false;  // no race has loaded them yet
  // 3.3 s instead of 8.5: the first camera's own 1.75 s fade in without the black hold before
  // it, short dips between the cameras, and the 3 coming up as the picture does. The rev
  // keyframes come forward with it.
  constexpr uint32_t kCamera = 0x1B0;
  const StartValue values[] = {
      {fm4_guest::kStartDuration, 8.5f, 3.3f},
      {controller + 8, 9.5f, 4.3f},
      {fm4_guest::kPreRaceCamsFade, 1.0f, 0.1f},
      {ai, 5.4f, 1.4f},
      {ai + 4, 0.5f, 0.2f},
      {human, 4.8f, 0.8f},
      {cams + 0x14, 0.75f, 0.0f},
      {cams + 0x30, 0.8f, 0.2f},
      {cams + kCamera + 0x30, 0.8f, 0.2f},
      {cams + 2 * kCamera + 0x10, 1.0f, 0.25f},
      {cams + 2 * kCamera + 0x30, 1.549999f, 0.2f},
  };
  // Every value must be the disc's, or nothing is touched (a modded 321Tuning.xml or
  // 321Cams.xml, or a mode whose start differs).
  for (const StartValue& value : values) {
    if (std::fabs(LoadGuestFloat(base, value.address) - value.original) > 0.001f) return false;
  }
  for (const StartValue& value : values) {
    StoreGuestFloat(base, value.address, value.quick);
    g_quick_start_applied.push_back(value);
  }
  return true;
}

void NoteGuestFileOpen(std::string_view guest_path) {
  input::controller_layout.Open(guest_path);
  input::wheel_layout.Open(guest_path);
  constexpr std::string_view kThumbnailFile = "\\thumbnails\\thumbnail_";
  // The garage opens saved thumbnails to show them too.
  if (g_thumbnail_render.load(std::memory_order_relaxed) ||
      g_thumbnail_readback.load(std::memory_order_relaxed) != ThumbnailReadback::kPending ||
      !std::ranges::search(guest_path, kThumbnailFile, [](char a, char b) {
         return std::tolower(static_cast<unsigned char>(a)) == b;
       })) {
    return;
  }
  g_thumbnail_readback.store(ThumbnailReadback::kSaved, std::memory_order_relaxed);
  REXLOG_INFO("Thumbnail saved: {}", guest_path);
}

}  // namespace fm4_static_recomp

// The end of the Options items in My Profile's menu builder (r30 = the Options
// category, r31 = the "MyProfile" table name): PC OPTIONS after them, added as
// the game adds each item, through the frame's own two temporaries, which the
// last item has just released.
void Fm4AddGraphicsOption(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r30,
                          PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  const uint32_t string_id = r1.u32 + 0xA0;
  const uint32_t label = r1.u32 + 0xA4;
  CallGuest(ctx, base, r1.u32, kMakeLocString, {string_id, r31.u32, kGraphicsStringKey});
  CallGuest(ctx, base, r1.u32, kMakeMenuLabel, {label, string_id});
  CallGuest(ctx, base, r1.u32, kMenuAddItem, {r30.u32, label, kGraphicsAction, 1, 0});
  // AddItem keeps the label's reference; the string id's is released.
  if (const uint32_t object = LoadGuestWord(base, string_id)) {
    const uint32_t release = LoadGuestWord(base, LoadGuestWord(base, object) + 8);
    CallGuest(ctx, base, r1.u32, release, {object});
  }
}

// The string table lookup (table, key): PC OPTIONS for the entry's key, and the
// strings that name pad buttons as the prompt text source rewrites them.
bool Fm4GraphicsOptionText(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r3,
                           PPCRegister& r4) {
  FM4_HOOK_CENSUS();
  const uint16_t key = uint16_t(r4.u32 & 0xFFFF);
  if (t_build_pc_headers && g_pc_scene && uint32_t(ctx.lr) == kTextSetupGetTextReturn) {
    if (r4.u32 == kPcCategory && !g_pc_category) g_pc_category = ctx.r31.u32;
    if (r4.u32 == kPcOption && !g_pc_status) g_pc_status = ctx.r31.u32;
    if (g_pc_category && g_pc_status) t_build_pc_headers = false;
  }
  if (const auto text = PcStringLookup(r4.u32)) {
    r3.u64 = text;
    return true;
  }
  if (key == kGraphicsStringKey) {
    static const uint32_t text = GuestText(u"PC OPTIONS");
    r3.u64 = text;
    return true;
  }
  // The nested lookup below runs this hook again.
  thread_local bool nested = false;
  if (nested) {
    return false;
  }
  // EXIT TO DESKTOP, its question and EXIT (main_menu), unless the game has a text of its own under these keys.
  if (key == fm4_static_recomp::kExitToDesktopStringKey || key == fm4_static_recomp::kExitToDesktopQuestionKey ||
      key == fm4_static_recomp::kExitStringKey) {
    nested = true;
    const uint32_t game = CallGuest(ctx, base, r1.u32, kStringLookup, {r3.u32, r4.u32});
    nested = false;
    static const uint32_t title = GuestText(u"EXIT TO DESKTOP");
    static const uint32_t question = GuestText(u"Exit Forza Motorsport 4 and return to the desktop?");
    static const uint32_t exit = GuestText(u"EXIT");
    const uint32_t text = key == fm4_static_recomp::kExitToDesktopStringKey ? title
                          : key == fm4_static_recomp::kExitStringKey       ? exit
                                                                           : question;
    r3.u64 = game && !ReadGuestText(base, game).empty() ? game : text;
    if (fm4_static_recomp::StringLogEnabled()) {
      const std::u16string shown = ReadGuestText(base, r3.u32);
      const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
      const std::lock_guard lock(g_string_log_mutex);
      if (g_string_log.Shown(shown, now)) REXLOG_INFO("{}", fm4_static_recomp::StringLogLine(shown));
    }
    return true;
  }
  const bool log = fm4_static_recomp::StringLogEnabled();
  std::function<std::optional<std::u16string>(uint16_t, std::u16string_view)> source;
  if (fm4_static_recomp::input::IsPromptStringKey(key)) {
    const std::lock_guard lock(g_prompt_text_mutex);
    source = g_prompt_text_source;
  }
  const bool save_warning = fm4_static_recomp::IsSaveWarningKey(key);
  const bool credits_only = fm4_static_recomp::IsCarTokenKey(key) && REXCVAR_GET(fm4_hide_online_items);
  bool hard_world_tour = false;
  if (key == fm4_static_recomp::kNoWorldTourEventsKey) {
    // The launcher replaces the database between runs. Both Hard variants in
    // config/pfp4-1.3.json use the same event levels, regardless of the save's origin.
    static const bool hard = [] {
      const auto path = rex::system::kernel_state()->emulator()->game_data_root() / "Media/db/gamedb.slt";
      std::error_code ec;
      if (std::filesystem::file_size(path, ec) != 6780928) return false;
      const auto hash = fm4_static_recomp::FileSha256(path);
      return hash == "02B3CFAD354FAF9D624181724581FD1BE1720099132DCA7790AFF2326D42D508" ||
             hash == "2FFA07CE6181B19D55AAA1D557055FC3A17190140AF4E15C69867CF9DAB36E67";
    }();
    hard_world_tour = hard;
  }
  if (!source && !log && !save_warning && !credits_only && !hard_world_tour) {
    return false;
  }
  nested = true;
  const uint32_t original = CallGuest(ctx, base, r1.u32, kStringLookup, {r3.u32, r4.u32});
  nested = false;
  r3.u64 = original;
  if (!original) {
    return true;
  }
  std::u16string found = ReadGuestText(base, original);
  if ((hard_world_tour && fm4_static_recomp::RewriteHardWorldTourMessage(found)) ||
      (save_warning && fm4_static_recomp::RewriteSaveWarning(found)) ||
      (credits_only && fm4_static_recomp::RemoveCarTokenOffer(key, found))) {
    const std::lock_guard lock(g_prompt_text_mutex);
    uint32_t& address = g_prompt_texts[found];
    if (!address) {
      address = GuestText(found);
    }
    r3.u64 = address;
  }
  if (log) {
    const double now = std::chrono::duration<double>(
                           std::chrono::steady_clock::now().time_since_epoch())
                           .count();
    const std::lock_guard lock(g_string_log_mutex);
    if (g_string_log.Shown(found, now)) {
      REXLOG_INFO("{}", fm4_static_recomp::StringLogLine(found));
    }
  }
  if (!source) {
    return true;
  }
  std::u16string shown = found;
  if (const auto text = source(key, found)) {
    const std::lock_guard lock(g_prompt_text_mutex);
    uint32_t& address = g_prompt_texts[*text];
    if (!address) {
      address = GuestText(*text);
      REXLOG_INFO("Prompt text {:04X}: {}", key, std::string(text->begin(), text->end()));
    }
    r3.u64 = address;
    shown = *text;
  }
  // A scene's static text: the element being built is the caller's r31.
  if (uint32_t(ctx.lr) == kTextSetupGetTextReturn) {
    const std::lock_guard lock(g_live_prompt_mutex);
    g_live_prompts[ctx.r31.u32] = {key, found, std::move(shown)};
  }
  return true;
}

namespace {

// PlayUiSound's queue: a few sounds at most, the same sound not twice within 40 ms (a held
// direction or the stick repeat would stack them). A sound not played within 150 ms (no text
// updating) is dropped rather than played late.
struct QueuedUiSound {
  uint32_t id_address;
  std::chrono::steady_clock::time_point queued;
};
std::mutex g_ui_sound_mutex;
std::vector<QueuedUiSound> g_ui_sounds;
std::atomic<bool> g_ui_sounds_waiting{false};  // looked at on every text update, without the lock
constexpr auto kUiSoundMaxAge = std::chrono::milliseconds(150);
std::unordered_map<uint32_t, std::chrono::steady_clock::time_point> g_ui_sound_last;

// Plays the queue on the UI thread through the manager, with no scene key: the game's own
// PlaySound looks its element's scene up first, for the scenes' sound overrides; the host menu
// is no scene, so it takes the defaults.
void PlayQueuedUiSounds(PPCContext& ctx, uint8_t* base, uint32_t stack) {
  if (!g_ui_sounds_waiting.load(std::memory_order_acquire)) {
    return;
  }
  std::vector<QueuedUiSound> sounds;
  {
    const std::lock_guard lock(g_ui_sound_mutex);
    sounds.swap(g_ui_sounds);
    g_ui_sounds_waiting.store(false, std::memory_order_release);
  }
  const uint32_t manager = LoadGuestWord(base, fm4_guest::kUiManagerPointer);
  if (!manager) {
    return;
  }
  const auto now = std::chrono::steady_clock::now();
  for (const QueuedUiSound& sound : sounds) {
    if (now - sound.queued > kUiSoundMaxAge) {
      continue;
    }
    if (const uint32_t id = LoadGuestWord(base, sound.id_address)) {
      CallGuest(ctx, base, stack, fm4_guest::kUiManagerPlaySound, {manager, 0, id});
    }
  }
}

}  // namespace

void fm4_static_recomp::PlayUiSound(uint32_t id_address) {
  const auto now = std::chrono::steady_clock::now();
  const std::lock_guard lock(g_ui_sound_mutex);
  // Sounds too old to play make way for this one.
  std::erase_if(g_ui_sounds, [&](const QueuedUiSound& s) { return now - s.queued > kUiSoundMaxAge; });
  auto& last = g_ui_sound_last[id_address];
  if (now - last < std::chrono::milliseconds(40) || g_ui_sounds.size() >= 4) {
    return;
  }
  last = now;
  g_ui_sounds.push_back({id_address, now});
  g_ui_sounds_waiting.store(true, std::memory_order_release);
}

// A text element's update, before it checks whether to lay its text out again: a prompt
// text built for the other device is rewritten, as the game's SetText would. The element
// is live here; one that no longer shows the text it was given is another element now.
// The UI thread also plays PlayUiSound's queue here.
void Fm4TextElementUpdate(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r30) {
  FM4_HOOK_CENSUS();
  PlayQueuedUiSounds(ctx, base, r1.u32);
  RunQuickRestartRequests(ctx, base, r1.u32);
  const uint32_t element = r30.u32;
  if (g_pc_scene.load()) PcHeader(ctx, base, r1.u32, element);
  LivePromptText live;
  {
    const std::lock_guard lock(g_live_prompt_mutex);
    const auto found = g_live_prompts.find(element);
    if (found == g_live_prompts.end()) {
      return;
    }
    live = found->second;
  }
  std::function<std::optional<std::u16string>(uint16_t, std::u16string_view)> source;
  {
    const std::lock_guard lock(g_prompt_text_mutex);
    source = g_prompt_text_source;
  }
  if (!source) {
    return;
  }
  const std::u16string wanted = source(live.key, live.original).value_or(live.original);
  if (wanted == live.shown) {
    if (live.relayout) {
      base[element + kTextElementLayout] = 1;
      const std::lock_guard lock(g_live_prompt_mutex);
      g_live_prompts[element].relayout = false;
    }
    return;
  }
  if (ReadElementText(base, element) != live.shown) {
    const std::lock_guard lock(g_live_prompt_mutex);
    g_live_prompts.erase(element);
    return;
  }
  uint32_t text;
  {
    const std::lock_guard lock(g_prompt_text_mutex);
    uint32_t& address = g_prompt_texts[wanted];
    if (!address) {
      address = GuestText(wanted);
    }
    text = address;
  }
  CallGuest(ctx, base, r1.u32, kTextAssign,
            {element + kTextElementString, text, uint32_t(wanted.size())});
  base[element + kTextElementLayout] = 1;
  const std::lock_guard lock(g_live_prompt_mutex);
  g_live_prompts[element].shown = wanted;
  g_live_prompts[element].relayout = true;
}

// Menu items that need Xbox LIVE or the Forza servers (they only say the service is
// unavailable), skipped while fm4_hide_online_items is set. The label the menu's builder made
// for the item, on its stack, is released as AddItem would have taken it over.
namespace {

bool SkipOnlineItem(PPCContext& ctx, uint8_t* base, uint32_t stack, uint32_t label_offset) {
  if (!REXCVAR_GET(fm4_hide_online_items)) {
    return false;
  }
  if (const uint32_t object = LoadGuestWord(base, stack + label_offset)) {
    const uint32_t release = LoadGuestWord(base, LoadGuestWord(base, object) + 8);
    CallGuest(ctx, base, stack, release, {object});
  }
  return true;
}

// With online play on, COMMUNITY is the way into RACE ONLINE: it stays, without the items that need the Forza servers.
bool OnlinePlayOn() { return rex::cvar::GetFlagByName("fm4_online_play") == "true"; }

// Where each builder keeps the item's label.
constexpr uint32_t kMainMenuLabel = 0x78;
constexpr uint32_t kCareerMenuLabel = 0xC0;

}  // namespace

bool Fm4HideOnlineItem() {
  FM4_HOOK_CENSUS();
  return REXCVAR_GET(fm4_hide_online_items);
}

bool Fm4MainMenuCommunityItem(PPCContext& ctx, uint8_t* base, PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  return !OnlinePlayOn() && SkipOnlineItem(ctx, base, r1.u32, kMainMenuLabel);
}

bool Fm4CommunityClubItem(PPCContext& ctx, uint8_t* base, PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  return OnlinePlayOn() && SkipOnlineItem(ctx, base, r1.u32, 96);
}

bool Fm4CommunityRivalsItem(PPCContext& ctx, uint8_t* base, PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  return OnlinePlayOn() && SkipOnlineItem(ctx, base, r1.u32, 100);
}

bool Fm4CommunityLeaderboardsItem(PPCContext& ctx, uint8_t* base, PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  return OnlinePlayOn() && SkipOnlineItem(ctx, base, r1.u32, 104);
}

bool Fm4CommunityAuctionHouseItem(PPCContext& ctx, uint8_t* base, PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  return OnlinePlayOn() && SkipOnlineItem(ctx, base, r1.u32, 108);
}

bool Fm4CommunityStorefrontItem(PPCContext& ctx, uint8_t* base, PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  return OnlinePlayOn() && SkipOnlineItem(ctx, base, r1.u32, 112);
}

bool Fm4CommunityMessageCenterItem(PPCContext& ctx, uint8_t* base, PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  return OnlinePlayOn() && SkipOnlineItem(ctx, base, r1.u32, 120);
}

bool Fm4MainMenuMarketplaceItem(PPCContext& ctx, uint8_t* base, PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  return SkipOnlineItem(ctx, base, r1.u32, kMainMenuLabel);
}

bool Fm4CareerRivalsItem(PPCContext& ctx, uint8_t* base, PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  return SkipOnlineItem(ctx, base, r1.u32, kCareerMenuLabel);
}

bool Fm4CareerBuyTuningItem(PPCContext& ctx, uint8_t* base, PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  return SkipOnlineItem(ctx, base, r1.u32, kCareerMenuLabel);
}

bool Fm4CareerBuyDesignsItem(PPCContext& ctx, uint8_t* base, PPCRegister& r1) {
  FM4_HOOK_CENSUS();
  return SkipOnlineItem(ctx, base, r1.u32, kCareerMenuLabel);
}

namespace {
void AddRaceOptions(PPCContext& ctx, uint8_t* base, uint32_t stack, uint32_t scene, uint32_t table,
                    uint32_t string_id, uint32_t label) {
  const auto menu = LoadGuestWord(base, scene + 0x164);
  CallGuest(ctx, base, stack, kMakeLocString, {string_id, table, kGraphicsStringKey});
  CallGuest(ctx, base, stack, kMakeMenuLabel, {label, string_id});
  CallGuest(ctx, base, stack, PcVirtual(base, menu, 0x70), {menu, kGraphicsAction, label, 1});
  if (const auto object = LoadGuestWord(base, string_id)) {
    CallGuest(ctx, base, stack, PcVirtual(base, object, 8), {object});
  }
  g_race_options_scene = scene;
}

void OpenNativeOptions(PPCContext& ctx, uint8_t* base, uint32_t stack, uint32_t scene,
                       bool race_settings = false) {
  t_pc_select = false;
  if (g_pc_transition || g_pc_scene) return;
  const auto manager = CallGuest(ctx, base, stack, fm4_guest::kGetScreenManager, {});
  const auto owner = PcOwner(base, manager, LoadGuestWord(base, scene + 0x114));
  if (owner.scene == scene && !LoadGuestWord(base, owner.slot + 0xC)) {
    if (race_settings || scene == g_race_options_scene) {
      CallGuest(ctx, base, stack, PcVirtual(base, manager, 0x40),
                {manager, owner.owner, NativeTransition::kHudScene, 0, UINT32_MAX});
    } else if (LoadGuestWord(base, scene) == fm4_guest::kMyProfileSceneVtable) {
      CallGuest(ctx, base, stack, fm4_guest::kProfileDispatch, {scene, 18});
    }
    if (PcQueued(base, owner, PcOwner(base, manager, owner.owner))) {
      g_pc_transition = owner;
      g_race_settings_pending = race_settings;
      g_pc_shortcut.SetActive(true);
      if (race_settings) {
        const auto list = LoadGuestWord(base, scene + 0x160) + kListView;
        g_return_variant = CallGuest(ctx, base, stack, PcVirtual(base, list, 0x2C), {list});
        fm4_static_recomp::PlayUiSound(fm4_guest::kUiSoundAccept);
      }
      return;
    }
  }
  if (!race_settings) OpenPcPage();
}

void VisitTrackVariant(uint32_t scene) {
  g_active_variant = scene;
  if (g_requested_variant.exchange(0) != scene || !scene) return;
  auto* base = rex::system::kernel_state()->memory()->virtual_membase();
  auto& ctx = *rex::runtime::current_ppc_context();
  OpenNativeOptions(ctx, base, ctx.r1.u32, scene, true);
}
}  // namespace

void Fm4AddPauseOptions(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r30,
                        PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  AddRaceOptions(ctx, base, r1.u32, r31.u32, r30.u32, r1.u32 + 0x68, r1.u32 + 0x78);
}

void Fm4AddPreRaceOptions(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r29,
                          PPCRegister& r30, PPCRegister& r31) {
  FM4_HOOK_CENSUS();
  AddRaceOptions(ctx, base, r1.u32, r31.u32, r29.u32, r1.u32 + 0x8C, r1.u32 + 0x50);
  ++r30.u32;  // Pre-race selects BACKGROUNDSHIFT%dASSIST by row count.
}

// Action 23 skips both stock switches but still reaches the game's focus save.
void Fm4OpenRaceOptions(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r3,
                         PPCRegister& r29) {
  FM4_HOOK_CENSUS();
  if (r3.u32 == kGraphicsAction) OpenNativeOptions(ctx, base, r1.u32, r29.u32);
}

bool Fm4OpenGraphicsOption(PPCContext& ctx, uint8_t* base, PPCRegister& r1, PPCRegister& r3,
                           PPCRegister& r4) {
  FM4_HOOK_CENSUS();
  if (r4.u32 != kGraphicsAction) return false;
  OpenNativeOptions(ctx, base, r1.u32, r3.u32);
  return true;
}

REXCVAR_DEFINE_BOOL(fm4_audio_compatibility, false, "Forza Motorsport 4",
                    "Opt-in faster, result-preserving audio mixer math for processors without FMA")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);

// FMOD mixes in 256-sample blocks and starts, stops and re-seeks voices between them without a
// fade, so wherever that happens to a loud voice the mix steps at the block's first samples: the
// clicks while revving at the limiter and shifting, where the top engine layers and the turbo are
// restarted every few blocks (the same on a console). The render thread lays each mixed block out
// as 6 channels of 256 big-endian floats and hands it to 0x82C56B78 before submitting it; there,
// a step at a block's start well above the channel's own sample-to-sample movement is taken out:
// its first samples are bridged from the block before, and the offset that is left fades out over
// the next 128 samples. AUDIO POP FIX in the launcher's SETTINGS switches this and the decoder's
// loop crossfade (xma_loop_end_crossfade, see InstallAudioPopFix) together.
REXCVAR_DEFINE_BOOL(fm4_audio_pop_fix, true, "Forza Motorsport 4",
                    "Smooth the pops of the game's audio, heard on a console too: crossfade each "
                    "loop of a sound into its start, and the steps FMOD leaves at the start of a "
                    "mix block when it starts, stops or re-seeks a voice while revving and shifting");

namespace {
// Each block needs both the guest mixer and the submitting worker to wake in time.
void PrioritizeAudioThread() {
#if defined(_WIN32)
  static thread_local bool checked = false;
  if (checked) return;
  auto* thread = rex::thread::Thread::GetCurrentThread();
  if (thread->priority() < rex::thread::ThreadPriority::kAboveNormal) {
    thread->set_priority(rex::thread::ThreadPriority::kAboveNormal);
  }
  checked = true;
#endif
}

constexpr uint32_t kMixChannels = 6, kMixBlock = 256;

struct MixEdgeState {
  float y1 = 0, y2 = 0;  // the last two samples of the block before
  float rough = 0;       // the RMS second difference of the block before
  bool valid = false;
};
std::array<MixEdgeState, kMixChannels> g_mix_edges;

void DeclickBlockStart(float* x, MixEdgeState& state) {
  constexpr uint32_t kBridge = 4, kFade = 128;
  constexpr float kThreshold = 6.0f, kFloor = 0.003f;
  if (state.valid) {
    float prev2 = state.y2, prev1 = state.y1, peak = 0;
    for (uint32_t i = 0; i <= kBridge; i++) {
      peak = std::max(peak, std::fabs(x[i] - 2.0f * prev1 + prev2));
      prev2 = prev1;
      prev1 = x[i];
    }
    if (peak > kThreshold * state.rough && peak > kFloor) {
      // The step: where the block is once past the bridge, against where the block before was
      // heading (the trend of both sides averaged across the gap).
      constexpr float span = float(kBridge + 1);
      const float slope_before = state.y1 - state.y2, slope_after = x[kBridge + 1] - x[kBridge];
      const float step = x[kBridge] - state.y1 - span * 0.5f * (slope_before + slope_after);
      const float end = x[kBridge] - step;
      for (uint32_t i = 0; i < kBridge; i++) {
        const float u = float(i + 1) / span, u2 = u * u, u3 = u2 * u;
        x[i] = (2 * u3 - 3 * u2 + 1) * state.y1 + (u3 - 2 * u2 + u) * span * slope_before +
               (-2 * u3 + 3 * u2) * end + (u3 - u2) * span * slope_after;
      }
      for (uint32_t i = 0; i < kFade; i++) {
        const float t = float(i) / float(kFade);
        x[kBridge + i] -= step * (2 * t * t * t - 3 * t * t + 1);
      }
    }
  }
  float sum = 0;
  for (uint32_t i = 2; i < kMixBlock; i++) {
    const float e = x[i] - 2.0f * x[i - 1] + x[i - 2];
    sum += e * e;
  }
  state.rough = std::sqrt(sum / float(kMixBlock - 2));
  state.y1 = x[kMixBlock - 1];
  state.y2 = x[kMixBlock - 2];
  state.valid = true;
}
}  // namespace

bool Fm4NarratorEvent(PPCRegister& r5) {
  FM4_HOOK_CENSUS();
  return fm4_static_recomp::ShouldMuteNarratorEvent(r5.u32);
}

void Fm4AudioMixerThread() {
  FM4_HOOK_CENSUS();
  PrioritizeAudioThread();
}

void Fm4AudioMixBlock(PPCContext&, uint8_t* base, PPCRegister& r4) {
  FM4_HOOK_CENSUS();
  PrioritizeAudioThread();
  const uint32_t frame = r4.u32;
  if (REXCVAR_GET(fm4_audio_pop_fix) && frame) {
    for (uint32_t c = 0; c < kMixChannels; c++) {
      uint8_t* const samples = base + frame + c * kMixBlock * 4;
      std::array<float, kMixBlock> x;
      for (uint32_t i = 0; i < kMixBlock; i++) {
        x[i] = std::bit_cast<float>(LoadGuestWord(samples + 4 * i));
      }
      DeclickBlockStart(x.data(), g_mix_edges[c]);
      for (uint32_t i = 0; i < kMixBlock; i++) {
        StoreGuestWord(samples + 4 * i, std::bit_cast<uint32_t>(x[i]));
      }
    }
  } else {
    for (MixEdgeState& state : g_mix_edges) state.valid = false;
  }
}

namespace fm4_static_recomp {

void InstallAudioCompatibility() {
  rex::ppc::g_exact_single_fma.store(REXCVAR_GET(fm4_audio_compatibility), std::memory_order_relaxed);
  REXLOG_INFO("Audio compatibility: {}", REXCVAR_GET(fm4_audio_compatibility));
}

void InstallAudioPopFix() {
  // A launch option for the crossfade is a diagnostic and wins over AUDIO POP FIX.
  constexpr const char* kCrossfade = "xma_loop_end_crossfade";
  if (!rex::cvar::GetFlagInfo(kCrossfade)) {
    REXLOG_WARN("Audio pop fix: the runtime has no {}; AUDIO POP FIX smooths the mix blocks only",
                kCrossfade);
    return;
  }
  if (rex::cvar::GetFlagSource(kCrossfade) == rex::cvar::Source::kCommandLine) {
    REXLOG_INFO("Audio pop fix: {} comes from the command line", kCrossfade);
    return;
  }
  const std::string value = rex::cvar::GetFlagByName("fm4_audio_pop_fix");
  if (!rex::cvar::SetFlagByName(kCrossfade, value)) {
    REXLOG_ERROR("Audio pop fix: {} refused {}", kCrossfade, value);
  }
  REXLOG_INFO("Audio pop fix: {}", value);
}

}  // namespace fm4_static_recomp

bool Fm4AudioStableGain(PPCContext&, uint8_t* base, PPCRegister& r21, PPCRegister& r23,
                       PPCRegister& r27, PPCRegister& r28, PPCRegister& r31) {
  if (!rex::ppc::g_exact_single_fma.load(std::memory_order_relaxed)) return false;
  const uint32_t processed = fm4_static_recomp::ProcessStableAudioGain(
      base + r31.u32, base + r28.u32, base + uint32_t(r28.u32 + r27.u32), r21.u32, r23.u32);
  r21.u64 -= processed;
  r28.u64 += uint64_t(processed) * r23.u32 * 4;
  return r21.u32 == 0;
}

namespace {
float LoadGuestFloat(const uint8_t* base, uint32_t address) {
  return std::bit_cast<float>(LoadGuestWord(base, address));
}

void StoreGuestFloat(uint8_t* base, uint32_t address, float value) {
  const uint32_t word = std::byteswap(std::bit_cast<uint32_t>(value));
  std::memcpy(base + address, &word, 4);
}

// On a row-vector world matrix the selected column scales and its translation maps.
void MapUiMatrix(uint8_t* base, uint32_t matrix, fm4_static_recomp::XMap map, bool vertical) {
  const uint32_t column = matrix + (vertical ? 4 : 0);
  for (uint32_t row = 0; row < 3; ++row) {
    StoreGuestFloat(base, column + 0x10 * row, map.scale * LoadGuestFloat(base, column + 0x10 * row));
  }
  StoreGuestFloat(base, column + 0x30, map(LoadGuestFloat(base, column + 0x30)));
}

// A drawn quad's box on the canvas: its mesh's vertices (stride 0x20, position first) through a
// world matrix (the node's +7C, or the published copy at the element's +10, same X column).
// Renderer element E = Q[0]; mesh record = E[5C][E8] + 0x60 * E[98], vertex count at +0, vertex
// fetch constant at +48 (physical address, size in words).
fm4_static_recomp::UiBox ElementBox(uint8_t* base, uint32_t element, uint32_t matrix) {
  fm4_static_recomp::UiBox box;
  const uint32_t context = element ? LoadGuestWord(base, element + 0x5C) : 0;
  if (context == 0) return box;
  const uint32_t mesh = LoadGuestWord(base, context + 0xE8) + 0x60 * LoadGuestWord(base, element + 0x98);
  const uint32_t fetch0 = LoadGuestWord(base, mesh + 0x48), fetch1 = LoadGuestWord(base, mesh + 0x4C);
  const uint32_t physical = fetch0 & 0x1FFFFFFC;
  if ((fetch0 & 3) != 3 || physical == 0) return box;
  const uint32_t count = std::min({LoadGuestWord(base, mesh), ((fetch1 >> 2) & 0xFFFFFF) / 8, 64u});
  const uint8_t* vertices = rex::system::kernel_state()->memory()->TranslatePhysical<uint8_t*>(physical);
  float m[3][2];
  for (uint32_t row = 0; row < 3; ++row) {
    m[row][0] = LoadGuestFloat(base, matrix + 0x10 * row);
    m[row][1] = LoadGuestFloat(base, matrix + 0x10 * row + 4);
  }
  const float tx = LoadGuestFloat(base, matrix + 0x30), ty = LoadGuestFloat(base, matrix + 0x34);
  for (uint32_t i = 0; i < count; ++i) {
    const float x = LoadGuestFloat(vertices, 0x20 * i), y = LoadGuestFloat(vertices, 0x20 * i + 4),
                z = LoadGuestFloat(vertices, 0x20 * i + 8);
    const float wx = x * m[0][0] + y * m[1][0] + z * m[2][0] + tx;
    const float wy = x * m[0][1] + y * m[1][1] + z * m[2][1] + ty;
    box.x.Add(wx, wx);
    box.y.Add(wy, wy);
  }
  return box;
}

fm4_static_recomp::UiBox QuadBox(uint8_t* base, uint32_t node) {
  return ElementBox(base, LoadGuestWord(base, node), node + 0x7C);
}

constexpr std::string_view kPickerWarehouse = "game:\\media\\ui\\textures\\ui4\\buycar\\thumbnail_background.xds";
constexpr std::string_view kPickerSpotlight = "game:\\media\\ui\\textures\\ui4\\buycar\\manu_select_bg.xds";

std::string_view UiTexturePath(const uint8_t* base, uint32_t texture) {
  const uint32_t resource = texture ? LoadGuestWord(base, texture + 0x110) : 0;
  if (!resource) return {};
  const uint32_t name = LoadGuestWord(base, resource + 0x84) < 16 ? resource + 0x70 : LoadGuestWord(base, resource + 0x70);
  return {reinterpret_cast<const char*>(base + name), LoadGuestWord(base, resource + 0x80)};
}

std::string_view UiElementTexturePath(const uint8_t* base, uint32_t element) {
  const uint32_t material = element ? LoadGuestWord(base, element + 0x70) : 0;
  if (!material) return {};
  const uint32_t textures = LoadGuestWord(base, material + 0xDC);
  return textures == LoadGuestWord(base, material + 0xE0) ? std::string_view{} : UiTexturePath(base, LoadGuestWord(base, textures));
}

// A text's box on the canvas: the layout its element caches (alignment +DC/+E0, measured size
// +108/+10C, layout offset +110/+114; RE 8233F5A0) through a world matrix. Pending layout can retain stale bounds;
// culling against them would skip the native draw that measures the text.
fm4_static_recomp::UiBox TextBox(uint8_t* base, uint32_t element, uint32_t matrix) {
  if (base[element + kTextElementLayout]) return {};
  using fm4_static_recomp::TextSpan;
  fm4_static_recomp::XSpan lx = TextSpan(LoadGuestWord(base, element + 0xDC), LoadGuestFloat(base, element + 0x108),
                                         LoadGuestFloat(base, element + 0x110), false);
  fm4_static_recomp::XSpan ly = TextSpan(LoadGuestWord(base, element + 0xE0), LoadGuestFloat(base, element + 0x10C),
                                         LoadGuestFloat(base, element + 0x114), true);
  if (lx.empty() || ly.empty()) lx = ly = {0.0f, 0.0f};
  fm4_static_recomp::UiBox box;
  for (const float x : {lx.lo, lx.hi}) {
    for (const float y : {ly.lo, ly.hi}) {
      const float wx = x * LoadGuestFloat(base, matrix) + y * LoadGuestFloat(base, matrix + 0x10) +
                       LoadGuestFloat(base, matrix + 0x30);
      const float wy = x * LoadGuestFloat(base, matrix + 4) + y * LoadGuestFloat(base, matrix + 0x14) +
                       LoadGuestFloat(base, matrix + 0x34);
      box.x.Add(wx, wx);
      box.y.Add(wy, wy);
    }
  }
  return box;
}

// A wide view's UI placement state per Anark traversal: the open path from the root, each
// subtree's content box before placement, from the last tick (decides) and this one (grows), and
// the placements its children got when their parent was visited.
enum class PickerPanel { kNone, kGrid, kFilter };

struct UiPathEntry {
  uint32_t node = 0;
  uint32_t depth = 0;
  fm4_static_recomp::XMap map;  // placement of this node, its ancestors' included
  bool placed = false;          // this node or an ancestor took a placement
  bool native_picker_row = false;
  PickerPanel panel = PickerPanel::kNone;
  bool telemetry = false;
};
struct UiScene {
  uint64_t tick = 0;
  std::unordered_map<uint32_t, fm4_static_recomp::UiBox> last, current;
  std::unordered_map<uint32_t, fm4_static_recomp::UiPlacement> decided;
  std::vector<UiPathEntry> path;
};

enum class UiCaption : uint8_t { kNone, kBadge, kAffinity };

// A traversed quad's or text's renderer element: its node and the placement it took.
struct UiPlacedElement {
  uint32_t node;
  fm4_static_recomp::XMap map;
  fm4_static_recomp::XMap texture;
  bool native_picker_row;
  UiCaption caption;
};
thread_local UiCaption t_ui_caption;
thread_local float t_caption_scale;
thread_local uint32_t t_pending_ui_text;

// The UI placement's state, under one lock: scenes by traversal, and the renderer elements
// traversed this tick and the last, for the draw hooks.
struct UiPlacementState {
  std::mutex mutex;
  std::unordered_map<uint32_t, UiScene> scenes;
  uint64_t tick = 0;
  float scale = 1.0f;
  FreePlayPicker row_owner = FreePlayPicker::kNone;
  std::array<uint32_t, fm4_static_recomp::kExpandedPickerRows> picker_rows{};
  fm4_static_recomp::input::RewindBar rewind;
  std::unordered_map<uint32_t, UiPlacedElement> elements, last_elements;
};
UiPlacementState g_ui;

fm4_static_recomp::input::RewindBar TakeRewindBar() {
  const std::lock_guard lock(g_ui.mutex);
  return std::exchange(g_ui.rewind, {});
}

// Rewind uses HUD text nodes instead of the menus' CHelpButtonBar. Their Anark IDs survive translation.
void ObserveRewindLabel(uint8_t* base, uint32_t node) {
  using fm4_static_recomp::input::RewindBar;
  const uint32_t record = LoadGuestWord(base, node + 4);
  if (!record) return;
  const uint32_t id = LoadGuestWord(base, record);
  if (id != RewindBar::kResume && id != RewindBar::kFurther && id != RewindBar::kCancel) return;
  const auto box = TextBox(base, LoadGuestWord(base, node), node + 0x7C);
  g_ui.rewind.Observe(id, {box.x.lo, box.y.lo, box.x.hi, box.y.hi}, LoadGuestFloat(base, node + 0xE4));
}

void PublishPickerRows(const uint8_t* base, uint32_t scene, FreePlayPicker picker) {
  const uint32_t list = LoadGuestWord(base, scene + (picker == FreePlayPicker::kCar ? 0x16C : picker == FreePlayPicker::kTrack ? 0x160 : 0x164));
  decltype(g_ui.picker_rows) packets{};
  if (list) {
    const uint32_t begin = LoadGuestWord(base, list + 0x130);
    const uint32_t end = LoadGuestWord(base, list + 0x134);
    const auto count = fm4_static_recomp::PickerRowCount(picker, end - begin);
    // The native row controls keep the same Anark packets when the data and animation change.
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t row = LoadGuestWord(base, begin + 4 * i);
      const uint32_t handle = row ? LoadGuestWord(base, row + 0x54) : 0;
      const uint32_t native = handle ? LoadGuestWord(base, handle + 0x10) : 0;
      if (native) packets[i] = LoadGuestWord(base, native + 4);
    }
  }
  const std::lock_guard lock(g_ui.mutex);
  g_ui.row_owner = picker;
  g_ui.picker_rows = packets;
}

std::optional<UiPlacedElement> FindPlacedUiElement(uint32_t element, float scale) {
  const std::lock_guard lock(g_ui.mutex);
  if (g_ui.scale != scale) return {};
  if (const auto now = g_ui.elements.find(element); now != g_ui.elements.end()) return now->second;
  if (const auto last = g_ui.last_elements.find(element); last != g_ui.last_elements.end()) return last->second;
  return {};
}

// Places the children of a group that took no placement itself (child at +DC, sibling at +D8).
void PlaceUiChildren(const uint8_t* base, UiScene& scene, uint32_t node, bool vertical, bool car_preview) {
  std::vector<uint32_t> children;
  std::vector<fm4_static_recomp::UiSibling> siblings;
  for (uint32_t child = LoadGuestWord(base, node + 0xDC); child != 0 && children.size() < 1024;
       child = LoadGuestWord(base, child + 0xD8)) {
    const auto last = scene.last.find(child);
    const uint8_t kind = base[child + 0xA];
    children.push_back(child);
    auto box = last == scene.last.end() ? fm4_static_recomp::UiBox{} : last->second;
    if (car_preview && kind == 1) {
      const uint32_t record = LoadGuestWord(base, child + 4);
      if (record) box = fm4_static_recomp::PickerSiblingBounds(LoadGuestWord(base, record), box);
    }
    siblings.push_back({box, kind == 2 || kind == 9});
  }
  const auto placed = vertical ? fm4_static_recomp::PlaceUiSiblingsY(siblings)
                               : fm4_static_recomp::PlaceUiSiblings(siblings);
  for (size_t i = 0; i < children.size(); ++i) scene.decided[children[i]] = placed[i];
}

// The shop submits its car viewport even behind a category icon or a power graph.
// Only the live car hides the preview group's opaque backing.
void ObserveUpgradePreview(uint32_t shop, uint32_t node) {
  const uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  if (base[node + 0xA] != 1 || LoadGuestFloat(base, node + 0x6C) != -525 ||
      LoadGuestFloat(base, node + 0x70) != 191) return;
  const uint32_t group = LoadGuestWord(base, node + 4);
  if (!group || LoadGuestWord(base, group) != 0x0E82C3CC) return;
  for (uint32_t child = LoadGuestWord(base, node + 0xDC); child; child = LoadGuestWord(base, child + 0xD8)) {
    const uint32_t record = LoadGuestWord(base, child + 4);
    if (!record || LoadGuestWord(base, record) != 0x20C710BB) continue;
    g_upgrade_car = base[child + 8] && LoadGuestFloat(base, child + 0xE0) > 0.01f ? 0 : shop;
    return;
  }
}
}  // namespace

// Each Anark node after its inherited matrix is pushed (Rev 1 8233D04C in 8233CFF8; r30 = the
// traversal, its stack {matrix 0x40, opacity +40, dirty +44} at +2C, r31 = the node: kind +A,
// inherited opacity +E4, world +7C, flags +FB). In adapted race frames every group's children are
// placed together on the expanded axis from their content in the last tick: a placed node's world
// and its pushed matrix are mapped, its children recompute from that, and flags 10 (publish
// now) and 20 (rebuild next tick, so the mapping never accumulates) are set. Cameras stay.
void Fm4UltrawideUi(PPCRegister& r30, PPCRegister& r31) {
  if (const auto shop = g_upgrade_shop.load(std::memory_order_relaxed)) ObserveUpgradePreview(shop, r31.u32);
  using fm4_static_recomp::UiBox;
  using fm4_static_recomp::UiPlacement;
  const bool splash = g_splash_layout.load(std::memory_order_relaxed);
  // The first title draw after the attract movie can still use the previous tick's artwork.
  const float view_scale = g_view_aspect_scale.load(std::memory_order_relaxed);
  const bool hidden_title = splash && view_scale == 1.0f && fm4_static_recomp::NativeMoviePlaying();
  const float scale = hidden_title ? g_window_aspect_scale.load(std::memory_order_relaxed) : view_scale;
  const auto picker = g_picker_layout.load(std::memory_order_relaxed);
  const bool picker_layout = picker != FreePlayPicker::kNone;
  const std::lock_guard lock(g_ui.mutex);
  if (g_ui.scale != scale) {
    g_ui.scale = scale;
    g_ui.elements.clear();
    g_ui.last_elements.clear();
  }
  uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  if (scale == 1.0f) {
    if (g_race_session.load(std::memory_order_relaxed) && base[r31.u32 + 0xA] == 5) ObserveRewindLabel(base, r31.u32);
    g_ui.scenes.clear();
    return;
  }
  const bool vertical = scale < 1.0f;
  const uint32_t stack = r30.u32 + 0x2C;
  const uint32_t depth = LoadGuestWord(base, stack + 0x28);
  const uint32_t pushed = LoadGuestWord(base, stack + 0x20) + 0x48 * (depth - 1);
  const uint32_t node = r31.u32;
  UiScene& scene = g_ui.scenes[r30.u32];
  const uint64_t tick = g_ui_tick.load(std::memory_order_relaxed);
  if (g_ui.tick != tick) {
    g_ui.last_elements.swap(g_ui.elements);
    g_ui.elements.clear();
    g_ui.tick = tick;
  }
  if (scene.tick != tick) {
    scene.last.swap(scene.current);
    scene.current.clear();
    scene.decided.clear();
    scene.tick = tick;
  }
  while (!scene.path.empty() && scene.path.back().depth >= depth) scene.path.pop_back();
  const UiPathEntry parent = scene.path.empty() ? UiPathEntry{} : scene.path.back();
  const uint8_t kind = base[node + 0xA];
  const bool quad = kind == 2 || kind == 9;
  fm4_static_recomp::XMap own, texture;
  UiCaption caption = UiCaption::kNone;
  bool placed = parent.placed;
  bool native_picker_row = parent.native_picker_row;
  UiPlacement placement = UiPlacement::kUnknown;
  bool telemetry = false;
  if (parent.telemetry) {
    own = fm4_static_recomp::TelemetryChildMap(LoadGuestFloat(base, node + 0xAC),
        quad ? QuadBox(base, node).x : fm4_static_recomp::XSpan{}, scale);
    telemetry = own.identity();
  } else if (!vertical && kind == 1 && parent.node) {
    const uint32_t record = LoadGuestWord(base, node + 4);
    const uint32_t group = LoadGuestWord(base, parent.node + 4);
    if (record && group) {
      const uint32_t parent_id = LoadGuestWord(base, group), id = LoadGuestWord(base, record);
      if (depth == 4 && fm4_static_recomp::IsTelemetryPanel(parent_id, id)) {
        own = parent.map.Inverted();
        telemetry = placed = true;
      } else if (const auto map = fm4_static_recomp::RaceHudWidgetMap(parent_id, id, scale)) {
        own = parent.map.Inverted().Then(*map);
        placed = true;
      }
    }
  }
  if (!vertical && picker_layout && picker == g_ui.row_owner && kind == 1) {
    if (const auto native = fm4_static_recomp::NativePickerRowPlacement(g_ui.picker_rows, node, parent.map)) {
      own = *native;
      placed = true;
      native_picker_row = true;
    }
  }
  if (!vertical && picker == FreePlayPicker::kTrack && kind == 1 && parent.node &&
      fm4_static_recomp::IsTrackDividerOverlay(LoadGuestFloat(base, node + 0x6C),
          LoadGuestFloat(base, node + 0x70), LoadGuestFloat(base, node + 0x74),
          parent.map.Inverse(LoadGuestFloat(base, parent.node + 0xAC)),
          LoadGuestFloat(base, parent.node + 0xB0))) {
    // Both track pickers flatten their stationary lines into the list overlay at runtime.
    own = parent.map.Inverted();
    placed = true;
    native_picker_row = true;
  }
  if (!vertical && picker_layout && kind == 1 &&
      std::abs(LoadGuestFloat(base, node + 0x6C) + 525.0f) < 0.5f &&
      std::abs(LoadGuestFloat(base, node + 0x70) - 74.0f) < 0.5f) {
    const uint32_t child = LoadGuestWord(base, node + 0xDC);
    if (child && base[child + 0xA] == 1 && std::abs(LoadGuestFloat(base, child + 0x70) + 201.0f) < 0.5f) {
      // The list dividers are stationary. Anchor their group once, not each line to its nearest screen edge.
      own = parent.map.Inverted();
      placed = true;
      native_picker_row = true;
    }
  }
  if (picker == FreePlayPicker::kTrack && (quad || kind == 5)) {
    const float x = LoadGuestFloat(base, node + 0x6C), y = LoadGuestFloat(base, node + 0x70);
    if (fm4_static_recomp::IsTrackLayoutDescriptionAnchor(quad, x, y) ||
        (vertical && quad && fm4_static_recomp::IsTrackHeaderPlate(x, y))) {
      const auto column = vertical ? fm4_static_recomp::UiPlacementMapY(UiPlacement::kRight, {}, scale)
                                   : fm4_static_recomp::UiPlacementMap(UiPlacement::kRight, {}, scale);
      own = parent.map.Inverted().Then(vertical && quad && fm4_static_recomp::IsTrackPanelDivider(x, y)
                                           ? fm4_static_recomp::TrackPanelDividerMapY(scale) : column);
      placed = true;
    }
  }
  if (kind == 5 && picker == FreePlayPicker::kManufacturer) {
    const float x = LoadGuestFloat(base, node + 0xAC), y = LoadGuestFloat(base, node + 0xB0);
    const float stock_x = vertical ? x : parent.map.Inverse(x);
    const float stock_y = vertical ? parent.map.Inverse(y) : y;
    if (fm4_static_recomp::IsManufacturerHistoryAnchor(stock_x, stock_y)) {
      own = parent.map.Inverted().Then(fm4_static_recomp::ManufacturerHistoryMap(stock_x, stock_y, scale));
      placed = true;
    }
  }
  if (!vertical && quad && picker == FreePlayPicker::kAutovista) {
    auto box = QuadBox(base, node);
    box.x = {parent.map.Inverse(box.x.lo), parent.map.Inverse(box.x.hi)};
    if (fm4_static_recomp::IsAutovistaTile(box)) {
      own = parent.map.Inverted();
      native_picker_row = placed = true;
    }
  }
  const auto career = g_career_event_layout.load(std::memory_order_relaxed);
  const bool workshop_picker = career == CareerPage::kWorkshopPicker || career == CareerPage::kUpgradeShop;
  if (quad && (picker_layout || workshop_picker) && g_picker_carousel_wide.load(std::memory_order_relaxed)) {
    const float y = LoadGuestFloat(base, node + 0xB0);
    if (std::abs(y + 188.5f) < 1.0f || std::abs(y + 253.5f) < 1.0f) {
      auto box = QuadBox(base, node);
      if (!box.empty()) {
        box.x = {parent.map.Inverse(box.x.lo), parent.map.Inverse(box.x.hi)};
        const auto layout = fm4_static_recomp::PickerCarouselMap(box, scale);
        if (!layout.identity()) {
          own = parent.map.Inverted().Then(layout);
          placed = true;
          if (workshop_picker && fm4_static_recomp::IsPickerCarouselDivider(box)) native_picker_row = true;
        }
      }
    }
  }
  const bool workshop = workshop_picker || career == CareerPage::kWorkshop || career == CareerPage::kTuneSetup;
  if (!vertical && career == CareerPage::kWorkshop && depth == 5 && kind == 1 && parent.node &&
      std::abs(LoadGuestFloat(base, parent.node + 0x6C) - 22) < 0.5f &&
      std::abs(LoadGuestFloat(base, parent.node + 0x70) - 147) < 0.5f &&
      std::abs(LoadGuestFloat(base, node + 0x6C)) < 0.5f &&
      std::abs(LoadGuestFloat(base, node + 0x70) - 22) < 0.5f) {
    // The vinyl tabs scroll as a unit. At either end their combined text bounds are off-centre.
    own = parent.map.Inverted();
    placed = true;
  }
  if (!vertical && career == CareerPage::kWorkshop && kind == 1 && parent.node) {
    const float x = LoadGuestFloat(base, node + 0x6C), y = LoadGuestFloat(base, node + 0x70);
    const bool readout = depth == 4 && std::abs(x - 103) < 0.5f && std::abs(y + 259) < 0.5f;
    const bool tabs = (depth == 7 || depth == 8) && std::abs(y - 16) < 0.5f &&
        std::abs(LoadGuestFloat(base, parent.node + 0x6C)) < 0.5f &&
        std::abs(LoadGuestFloat(base, parent.node + 0x70) - (depth == 7 ? -22 : 7)) < 0.5f;
    // Missing neighbors or a single visible value must not pull the whole group to an edge.
    if (tabs || readout) {
      own = parent.map.Inverted();
      placed = true;
    }
  }
  if (!vertical && career == CareerPage::kWorkshop && quad && (depth == 6 || depth == 8) && scene.path.size() >= 2) {
    const uint32_t shelf = scene.path[scene.path.size() - 2].node;
    const bool values = depth == 6 && std::abs(LoadGuestFloat(base, shelf + 0x70) + 293) < 0.5f &&
                        std::abs(LoadGuestFloat(base, parent.node + 0x70) - 9) < 0.5f;
    const bool bumpers = depth == 8 && std::abs(LoadGuestFloat(base, shelf + 0x70) + 22) < 0.5f &&
                         std::abs(LoadGuestFloat(base, parent.node + 0x70)) < 0.5f;
    if (values || bumpers) {
      const auto span = QuadBox(base, node).x;
      if (!span.empty() && std::abs((span.hi - span.lo) / parent.map.scale - 1) < 0.1f) {
        const float centre = parent.map.Inverse((span.lo + span.hi) * 0.5f);
        const float edge = bumpers ? std::copysign((scale - 1) * fm4_static_recomp::kUiCanvasHalfWidth, centre) : 0;
        own = parent.map.Inverted().Then({scale, centre * (1 - scale) + edge});
        placed = true;
      }
    }
  }
  if (!vertical && career == CareerPage::kTuneSetup) {
    if (const auto map = fm4_static_recomp::TuneSetupMap(depth, kind, LoadGuestFloat(base, node + 0x6C),
                                                         LoadGuestFloat(base, node + 0x70), scale)) {
      own = parent.map.Inverted().Then(*map);
      placed = true;
    }
  }
  if (quad && !vertical && (picker_layout || workshop)) {
    const auto path = UiElementTexturePath(base, LoadGuestWord(base, node));
    const bool warehouse = UsesCarPickerBackdrop(picker) && path == kPickerWarehouse;
    if (warehouse || (picker != FreePlayPicker::kAutovista && path == kPickerSpotlight)) {
      const auto span = QuadBox(base, node).x;
      // The stats cover the rightmost 285 units. Keep four underneath to hide the texture's dark edge.
      const float covered = warehouse && picker == FreePlayPicker::kCar ? 281.0f : 0.0f;
      const auto backdrop = fm4_static_recomp::PlacePickerBackdrop(
          {parent.map.Inverse(span.lo), parent.map.Inverse(span.hi)}, scale, covered);
      if (!backdrop.geometry.identity()) {
        own = parent.map.Inverted().Then(backdrop.geometry);
        // The spotlight has an authored two-period mirror; a [0,1] clamp exposes its bright center.
        if (warehouse) texture = backdrop.texture;
        placed = true;
      }
    }
  }
  // The card and its bar have different parents. Sibling bounds change as profile rows animate in.
  if (vertical && (career == CareerPage::kCareerMenu || career == CareerPage::kProfile ||
                   career == CareerPage::kProfileChild)) {
    bool header = depth == 4 && kind == 1 && fm4_static_recomp::IsProfileCard(
        LoadGuestFloat(base, node + 0x6C), LoadGuestFloat(base, node + 0x70));
    if (depth == 5 && quad) {
      auto box = QuadBox(base, node);
      box.y = {parent.map.Inverse(box.y.lo), parent.map.Inverse(box.y.hi)};
      header = fm4_static_recomp::IsProfileHeader(box);
    }
    if (header) {
      own = parent.map.Inverted().Then(fm4_static_recomp::UiPlacementMapY(UiPlacement::kRight, {}, scale));
      placed = true;
    }
  }
  if (vertical && workshop_picker && quad) {
    auto box = QuadBox(base, node);
    box.y = {parent.map.Inverse(box.y.lo), parent.map.Inverse(box.y.hi)};
    if (const auto map = fm4_static_recomp::TallWorkshopPickerMap(box, scale)) {
      own = parent.map.Inverted().Then(*map);
      placed = true;
    }
  }
  // Independent anchors split the map tiles during zoom and detach class badges from event posters.
  if (vertical && !picker_layout && (career == CareerPage::kEventList ||
                                    career == CareerPage::kWorldTour || career == CareerPage::kRaceInfo)) {
    placed = true;
    if (quad) {
      const auto box = QuadBox(base, node);
      const auto path = UiElementTexturePath(base, LoadGuestWord(base, node));
      if (path.empty() || path.ends_with(R"(\common\title_gradient.xds)") ||
          path.ends_with(R"(\splash\menu_gradient.xds)") ||
          path.starts_with(R"(game:\media\ui\textures\ui4\world_tour\wt_vignette)")) {
        own = fm4_static_recomp::TallCareerPlate(box.y, scale);
      } else if (fm4_static_recomp::IsWorldTourPoster(path, box, 922)) {
        own = fm4_static_recomp::TallCareerPlate(box.y, scale);
        texture = fm4_static_recomp::TallCareerCrop(own);
      }
    }
  }
  // A new fade can cover the loading logo for several presents before sibling bounds exist.
  if (vertical && kind == 2 && depth >= 4 && depth <= 6 && !splash) {
    auto box = QuadBox(base, node);
    box.y = {parent.map.Inverse(box.y.lo), parent.map.Inverse(box.y.hi)};
    if (fm4_static_recomp::IsFullPickerFade(box) || fm4_static_recomp::IsWorldTourMapFade(box)) {
      const auto path = UiElementTexturePath(base, LoadGuestWord(base, node));
      if (path.empty() || path == R"(game:\media\ui\textures\ui4\dynamicloading\dynload_background_5.xds)") {
        const auto cover = fm4_static_recomp::TallCareerPlate(box.y, scale);
        own = parent.map.Inverted().Then(cover);
        if (!path.empty()) {
          MapUiMatrix(base, node + 0x7C, cover, false);
          MapUiMatrix(base, pushed, cover, false);
        }
        placed = true;
      }
    } else if (career == CareerPage::kProfile || career == CareerPage::kProfileChild) {
      if (const auto map = fm4_static_recomp::ProfileTransitionMap(
              depth, box, career == CareerPage::kProfileChild, scale)) {
        own = parent.map.Inverted().Then(*map);
        placed = true;
      }
    }
  }
  if (!vertical && quad && std::abs(LoadGuestFloat(base, node + 0xB0)) < 1.0f) {
    bool picker_fade = workshop || picker == FreePlayPicker::kCar || picker == FreePlayPicker::kManufacturer;
    // Both fades draw before the new scene is published, and other menus reuse their IDs.
    const bool unloading = career == CareerPage::kRaceUnloading;
    if (!picker_fade && kind == 2 && depth == 4 && (unloading || g_race_session.load(std::memory_order_relaxed))) {
      const auto record = LoadGuestWord(base, node + 4);
      picker_fade = record && fm4_static_recomp::IsRaceExitFade(LoadGuestWord(base, record), unloading);
    }
    // The upgrade menus traverse their first fade before the presenter receives the new page.
    const uint32_t frontend = !picker_fade && kind == 2 && depth == 4 &&
                                      (career == CareerPage::kNone || career == CareerPage::kCareerMenu)
                                  ? LoadGuestWord(base, fm4_guest::kFrontendFlowPointer) : 0;
    if (picker_fade || (frontend && fm4_static_recomp::IsUpgradeFlow(LoadGuestWord(base, frontend + 0x10)))) {
      auto box = QuadBox(base, node);
      if (!box.empty()) {
        box.x = {parent.map.Inverse(box.x.lo), parent.map.Inverse(box.x.hi)};
        if (fm4_static_recomp::IsFullPickerFade(box)) {
          own = parent.map.Inverted().Then(fm4_static_recomp::XMap{scale, 0.0f});
          placed = true;
        }
      }
    }
  }
  if (!vertical && (career == CareerPage::kProfile || career == CareerPage::kProfileChild)) {
    // The player card and saved thumbnail share the preview's centre, not the nearest screen edge.
    placed = true;
    const float x = LoadGuestFloat(base, node + 0x6C), y = LoadGuestFloat(base, node + 0x70);
    const auto stat = fm4_static_recomp::ProfileStatMap(depth, kind, x, y, scale);
    const float edge = (scale - 1) * fm4_static_recomp::kUiCanvasHalfWidth;
    const auto badge_root = [&](uint32_t n) {
      if (std::abs(LoadGuestFloat(base, n + 0x6C) + 525) >= 0.5f) return false;
      const float y = LoadGuestFloat(base, n + 0x70);
      return std::abs(y - 84) < 0.5f || std::abs(y - 186) < 0.5f;
    };
    const bool badge_grid = career == CareerPage::kProfileChild &&
        ((depth == 4 && kind == 1 && badge_root(node)) ||
         std::any_of(scene.path.begin(), scene.path.end(), [&](const UiPathEntry& entry) {
           return entry.depth == 4 && badge_root(entry.node);
         }));
    if (badge_grid) {
      const auto grid = fm4_static_recomp::ProfileRowSpan({-525, 575}, -edge, edge);
      if (depth == 4) {
        own = parent.map.Inverted().Then(grid);
      } else if (depth >= 9 && quad && std::any_of(scene.path.begin(), scene.path.end(), [&](const UiPathEntry& entry) {
                   return entry.depth == 6 && std::abs(LoadGuestFloat(base, entry.node + 0x70)) < 0.5f;
                 })) {
        const auto span = QuadBox(base, node).x;
        if (!span.empty() && (span.hi - span.lo) / parent.map.scale < 200) {
          const float centre = (span.lo + span.hi) / 2;
          own = {1 / parent.map.scale, centre * (1 - 1 / parent.map.scale)};
        }
      } else if (depth == 10 && kind == 5) {
        caption = UiCaption::kBadge;
      }
    } else if (career == CareerPage::kProfile && depth == 10 && kind == 5 && std::abs(x - 289) < 0.5f && std::abs(y + 17) < 0.5f) {
      // A recycled name has no measured width until the text draw.
      caption = UiCaption::kAffinity;
    } else if (!stat.identity()) {
      own = parent.map.Inverted().Then(stat);
    } else if (kind == 1) {
      own = fm4_static_recomp::ProfileGroupMap(depth, x, y, scale);
    } else if (quad) {
      const auto bounds = QuadBox(base, node);
      const fm4_static_recomp::XSpan stock{parent.map.Inverse(bounds.x.lo), parent.map.Inverse(bounds.x.hi)};
      const auto at = [](float a, float b) { return std::abs(a - b) < 1.f; };
      const bool title_rows = career == CareerPage::kProfileChild && (depth == 9 || depth == 10) &&
          std::any_of(scene.path.begin(), scene.path.end(), [&](const UiPathEntry& entry) {
            return entry.depth == 4 && at(LoadGuestFloat(base, entry.node + 0x6C), -525) &&
                   at(LoadGuestFloat(base, entry.node + 0x70), 146);
          });
      const auto photo = career == CareerPage::kProfileChild && depth == 5 && !stock.empty()
          ? fm4_static_recomp::ProfilePhotoMap(UiElementTexturePath(base, LoadGuestWord(base, node)), stock, scale)
          : std::nullopt;
      if (photo) {
        own = parent.map.Inverted().Then(*photo);
      } else if (career == CareerPage::kProfileChild && depth == 5 && at(stock.hi - stock.lo, 285) &&
          (at(stock.lo, 575) || at(stock.lo, 574)) && parent.node &&
          at(LoadGuestFloat(base, parent.node + 0x6C), 356) && at(LoadGuestFloat(base, parent.node + 0x70), 309)) {
        own = parent.map.Inverted().Then({1, edge});
      } else if (career == CareerPage::kProfileChild && depth == 5 && at(x, 574.5f) && at(y, 57) && at(stock.lo, 574)) {
        own = parent.map.Inverted().Then({1, edge});
      } else if (career == CareerPage::kProfile && depth == 10 && stock.lo >= 38 && stock.lo <= 43 &&
          stock.hi >= 304 && stock.hi <= 311) {
        own = parent.map.Inverted().Then(fm4_static_recomp::ProfileAffinityBarMap(edge));
      } else if (title_rows && at(stock.lo, -525) && stock.hi >= 325 && stock.hi <= 356) {
        own = parent.map.Inverted().Then(fm4_static_recomp::ProfileRowSpan(stock, -edge, edge));
      } else if (title_rows && stock.lo >= 285 && stock.hi <= 356 && stock.hi > 307) {
        own = parent.map.Inverted().Then({1, edge});
      } else if (depth == 5 && stock.lo >= 348 && stock.lo <= 356 && stock.hi <= 357 && bounds.y.hi - bounds.y.lo > 200) {
        own = parent.map.Inverted().Then({1, edge});
      } else if (const auto map = fm4_static_recomp::ProfileTransitionMap(
                     depth, {stock, bounds.y}, career == CareerPage::kProfileChild, scale)) {
        own = parent.map.Inverted().Then(*map);
      } else if (depth == 5 && std::abs(stock.hi - stock.lo - 1165) < 1.0f &&
          UiElementTexturePath(base, LoadGuestWord(base, node)) == kPickerWarehouse) {
        const auto backdrop = fm4_static_recomp::PlacePickerBackdrop(stock, scale);
        own = parent.map.Inverted().Then(backdrop.geometry);
        texture = backdrop.texture;
      } else if (depth == 6 && std::abs(x + 321) < 0.5f && std::abs(y) < 0.5f &&
                 UiElementTexturePath(base, LoadGuestWord(base, node)) == R"(game:\media\ui\textures\ui4\logos\forza\fm_credits_back.xds)") {
        own = parent.map.Inverted().Then(fm4_static_recomp::UiPlacementMap(UiPlacement::kLeft, {}, scale));
      } else if (depth == 5 && std::abs(x - 1270) < 0.5f && std::abs(y + 653) < 0.5f) {
        // The footer end cap is authored inside the left-anchored header.
        own = parent.map.Inverted().Then(fm4_static_recomp::UiPlacementMap(UiPlacement::kRight, {}, scale));
      } else if (depth == 5 && std::abs(x - 650) < 0.5f && std::abs(y + 122.5f) < 0.5f &&
                 std::abs(stock.hi - stock.lo - 1300) < 1) {
        // The badge grid's backing has transparent margins; stretching it exposes a repeated strip.
        own = {};
      } else if (career == CareerPage::kProfileChild && depth == 5 && std::abs(x + 517) < 0.5f && std::abs(y - 1) < 0.5f) {
        own = parent.map.Inverted().Then(fm4_static_recomp::UiPlacementMap(UiPlacement::kLeft, {}, scale));
      } else if (!stock.empty() && career == CareerPage::kProfileChild && depth <= 7 &&
                 stock.lo >= -540 && stock.lo <= -515 && stock.hi < 639) {
        const auto placement = stock.hi < -490 ? UiPlacement::kLeft : UiPlacement::kStretch;
        own = parent.map.Inverted().Then(fm4_static_recomp::UiPlacementMap(placement, stock, scale, true));
      } else if (!stock.empty() && career == CareerPage::kProfile &&
                 std::abs(stock.lo + 283) < 1 && (depth == 7 || depth == 11) && stock.hi > 0 && stock.hi < 400) {
        own = parent.map.Inverted().Then(fm4_static_recomp::ProfileRowSpan(stock, -edge, stock.hi > 300 ? edge : 0));
      } else if (!stock.empty() && stock.lo <= -285 && stock.hi >= 639 && stock.hi - stock.lo >= 920) {
        own = parent.map.Inverted().Then(fm4_static_recomp::PlacePickerBackdrop(stock, scale).geometry);
      }
    }
  }
  if (!vertical && career == CareerPage::kEventList) {
    const float x = LoadGuestFloat(base, node + 0x6C), y = LoadGuestFloat(base, node + 0x70);
    if (depth == 6 && kind == 1 && parent.node &&
        std::abs(LoadGuestFloat(base, parent.node + 0x6C) + 20) < 0.25f &&
        std::abs(LoadGuestFloat(base, parent.node + 0x70) - 3) < 0.25f) {
      const float stock_x = parent.map.Inverse(LoadGuestFloat(base, node + 0xAC));
      own = {1, parent.map.scale * fm4_static_recomp::CalendarColumnSpread(scale) * std::clamp((stock_x + 502) / 624, 0.f, 1.f)};
      placed = true;
    } else if (const auto map = fm4_static_recomp::CareerEventMap(depth, kind, x, y, scale)) {
      const bool description = depth == 5 && kind == 5 && std::abs(x + 135) < 0.25f && std::abs(y - 186) < 0.25f;
      if ((kind == 1 && map->scale > 1) || description) {
        const float zoom = fm4_static_recomp::CalendarZoom(scale);
        const fm4_static_recomp::XMap row = description ? fm4_static_recomp::XMap{1, -280 * (zoom - 1)}
                                                        : fm4_static_recomp::XMap{zoom, 180 * (1 - zoom)};
        MapUiMatrix(base, node + 0x7C, row, true);
        MapUiMatrix(base, pushed, row, true);
      }
      own = parent.map.Inverted().Then(*map);
      placed = true;
    }
  }
  if (g_autovista_walkaround.load(std::memory_order_relaxed)) {
    // The world-space markers and animated diagrams share the camera's centre, not a menu edge.
    placed = true;
    if (kind == 1) {
      own = fm4_static_recomp::AutovistaGroupMap(depth, LoadGuestFloat(base, node + 0x6C),
                                                 LoadGuestFloat(base, node + 0x70), scale);
    } else if (quad) {
      const auto box = QuadBox(base, node);
      if (!vertical && depth == 7 && std::abs(LoadGuestFloat(base, node + 0x6C) + 676) < 0.25f &&
          std::abs(box.x.hi - box.x.lo - 1220) < 1) {
        const float stretch = 1 + 2 * parent.map.offset / 1220;
        own = {stretch, box.x.hi * (1 - stretch)};
      }
      if (!box.empty() && std::abs(box.x.lo + 640) <= 1 && std::abs(box.x.hi - 640) <= 1) {
        if (!vertical) own = {scale, 0};
        else if (box.y.lo <= -359 && box.y.hi >= 359) own = {1 / scale, 0};
      }
    }
  }
  if (!vertical && workshop_picker) {
    const float x = LoadGuestFloat(base, node + 0x6C), y = LoadGuestFloat(base, node + 0x70);
    if (kind == 1 && depth == 4 && std::abs(x - 25) < 0.25f &&
        (std::abs(y + 189) < 0.25f || std::abs(y + 171) < 0.25f)) native_picker_row = true;
    auto map = fm4_static_recomp::WorkshopPickerMap(depth, kind, x, y, scale);
    if (career == CareerPage::kUpgradeShop && quad && parent.node && (depth == 7 || depth == 8)) {
      const float px = LoadGuestFloat(base, parent.node + 0x6C), py = LoadGuestFloat(base, parent.node + 0x70);
      if ((depth == 7 && std::abs(std::abs(px) - 880) < 0.25f && std::abs(py) < 0.25f) ||
          (depth == 8 && std::abs(px - 5) < 0.25f && std::abs(py + 20.5f) < 0.25f)) {
        auto box = QuadBox(base, node);
        box.x = {parent.map.Inverse(box.x.lo), parent.map.Inverse(box.x.hi)};
        map = depth == 8 ? fm4_static_recomp::UpgradeGridStrokeMap(box, scale)
                         : fm4_static_recomp::UpgradeEndBackingMap(box, px < 0, scale);
      }
    }
    if (career == CareerPage::kUpgradeShop && depth == 4 && quad &&
        std::abs(x - 640) < 0.25f && std::abs(y - 360) < 0.25f) {
      auto box = QuadBox(base, node);
      box.x = {parent.map.Inverse(box.x.lo), parent.map.Inverse(box.x.hi)};
      map = fm4_static_recomp::UpgradeMaskMap(box, scale);
    }
    if (map) {
      own = parent.map.Inverted().Then(*map);
      placed = true;
    }
  }
  if (!vertical && career == CareerPage::kRaceInfo && depth == 6 && quad) {
    auto box = QuadBox(base, node);
    box.x = {parent.map.Inverse(box.x.lo), parent.map.Inverse(box.x.hi)};
    if (const auto map = fm4_static_recomp::WorldTourSetupMap(UiElementTexturePath(base, LoadGuestWord(base, node)), box, scale)) {
      own = parent.map.Inverted().Then(*map);
      placed = true;
    } else if (parent.node && std::abs(LoadGuestFloat(base, parent.node + 0x6C) - 45) < 0.25f &&
               std::abs(LoadGuestFloat(base, parent.node + 0x70) - 10) < 0.25f &&
               std::abs(LoadGuestFloat(base, node + 0x6C) - 134) < 0.25f &&
               std::abs(LoadGuestFloat(base, node + 0x70) - 42) < 0.25f) {
      own = parent.map.Inverted();
      placed = true;
    }
  }
  if (!vertical && career == CareerPage::kFreePlayLoading && ((depth == 5 && kind == 1) || (depth == 6 && quad))) {
    const uint32_t record = LoadGuestWord(base, node + 4);
    if (const auto map = fm4_static_recomp::FreePlayLoadingMap(depth, record ? LoadGuestWord(base, record) : 0, scale)) {
      own = parent.map.Inverted().Then(*map);
      placed = true;
    }
  }
  if (!vertical && (career == CareerPage::kRaceLoading || career == CareerPage::kFreePlayLoading) && quad &&
      UiElementTexturePath(base, LoadGuestWord(base, node)) == R"(game:\media\ui\textures\ui4\dynamicloading\dynload_background_5.xds)") {
    const fm4_static_recomp::XMap cover{scale, 0};
    own = parent.map.Inverted().Then(cover);
    MapUiMatrix(base, node + 0x7C, cover, true);
    MapUiMatrix(base, pushed, cover, true);
    placed = true;
  }
  if (!vertical && career == CareerPage::kWorldTour) {
    placed = true;
    if (kind == 1 && parent.node && fm4_static_recomp::IsWorldTourTitleRail(depth, LoadGuestFloat(base, node + 0x70),
            LoadGuestFloat(base, parent.node + 0x6C), LoadGuestFloat(base, parent.node + 0x70))) {
      own = parent.map.Inverted().Then(fm4_static_recomp::UiPlacementMap(UiPlacement::kLeft, {}, scale));
    } else if (parent.map.identity()) {
      const auto record = kind == 1 && depth == 5 ? LoadGuestWord(base, node + 4) : 0;
      own = fm4_static_recomp::WorldTourNodeMap(depth, kind, LoadGuestFloat(base, node + 0x6C),
          LoadGuestFloat(base, node + 0x70), LoadGuestFloat(base, node + 0x74), quad ? QuadBox(base, node) : UiBox{},
          scale, record ? LoadGuestWord(base, record) : 0);
    }
  } else if (!vertical && kind == 2 && depth == 6 && (career == CareerPage::kNone || career == CareerPage::kCareerMenu)) {
    // The first opaque map fade arrives before the World Tour page is published.
    const auto record = LoadGuestWord(base, node + 4);
    if (record && LoadGuestWord(base, record) == 0x255157CC && fm4_static_recomp::IsWorldTourMapFade(QuadBox(base, node))) {
      own = {scale, 0};
      placed = true;
    }
  }
  // Career can already render scenery behind the last main-menu map.
  if (splash ||
      (vertical && kind == 2 && depth == 4 &&
       UiElementTexturePath(base, LoadGuestWord(base, node)) == R"(game:\media\ui\textures\ui4\splash\bg_splash.xds)")) {
    placed = true;
    if (quad && (!hidden_title || UiElementTexturePath(base, LoadGuestWord(base, node)).starts_with(
                                      R"(game:\media\ui\textures\ui4\splash\)"))) {
      const auto box = QuadBox(base, node);
      own = fm4_static_recomp::SplashQuadMap(box, scale);
      if (fm4_static_recomp::IsSplashImage(box)) texture = fm4_static_recomp::SplashImageTextureMap();
      if (vertical && !own.identity()) {
        // Scale both axes, but anchor only X to the right edge of the large 4.
        MapUiMatrix(base, node + 0x7C, own, false);
        MapUiMatrix(base, pushed, own, false);
        own.offset = 0;
      } else if (!vertical && fm4_static_recomp::IsFullPickerFade(box)) {
        own = fm4_static_recomp::SplashWorldMap(scale);
        // Cover from the left edge, preserving the map proportions and its horizon below the cards.
        const fm4_static_recomp::XMap cover_y{own.scale, (own.scale - 1.0f) * 90.0f};
        MapUiMatrix(base, node + 0x7C, cover_y, true);
        MapUiMatrix(base, pushed, cover_y, true);
      }
    }
  }
  if (!vertical) {
    const auto map = fm4_static_recomp::SplitScreenMenuMap(g_split_menu.load(std::memory_order_relaxed),
        depth, kind, LoadGuestFloat(base, node + 0x6C), LoadGuestFloat(base, node + 0x70),
        quad ? UiElementTexturePath(base, LoadGuestWord(base, node)) : std::string_view{}, scale);
    if (map) {
      own = parent.map.Inverted().Then(*map);
      placed = true;
    }
  }
  // The saved-item mask already covers 32:9. A second stretch widens the hole over the selected tile.
  if (!vertical && quad && depth == 5 && std::abs(LoadGuestFloat(base, node + 0x74) - 25) < 0.5f) {
    const auto box = QuadBox(base, node);
    if (std::abs(parent.map.Inverse(box.x.lo) + 1280) < 1 && std::abs(parent.map.Inverse(box.x.hi) - 1280) < 1) {
      own = parent.map.Inverted();
      placed = true;
    }
  }
  auto panel = parent.panel;
  if ((picker == FreePlayPicker::kCar || picker == FreePlayPicker::kManufacturer) && kind == 1 &&
      (depth == 4 || (depth == 5 && panel == PickerPanel::kNone))) {
    const uint32_t record = LoadGuestWord(base, node + 4);
    const uint32_t id = record ? LoadGuestWord(base, record) : 0;
    if (const auto map = fm4_static_recomp::PickerPreviewMap(depth, id, LoadGuestFloat(base, node + 0x6C), scale)) {
      own = parent.map.Inverted().Then(*map);
      placed = true;
    }
    // The scrolling cells and stationary separators are siblings, sometimes in separate layers.
    if (depth == 4 && (id == 0xCAE137FE || id == 0x7CDAFE42)) panel = PickerPanel::kGrid;
    if (depth == 4 && id == 0x69E3A9BE) panel = PickerPanel::kFilter;
    if (panel != PickerPanel::kNone) {
      const auto map = panel == PickerPanel::kGrid ? fm4_static_recomp::PickerGridMap(scale)
                                                   : fm4_static_recomp::PickerFilterMap(scale);
      own = parent.map.Inverted().Then(map);
      placed = true;
    }
  }
  if (!vertical && (picker == FreePlayPicker::kCar || picker == FreePlayPicker::kManufacturer) &&
      depth == 5 && (quad || kind == 5) && parent.node && panel == PickerPanel::kNone) {
    const uint32_t record = LoadGuestWord(base, parent.node + 4);
    if (const auto map = fm4_static_recomp::PickerFilterTitleMap(
            record ? LoadGuestWord(base, record) : 0, LoadGuestFloat(base, parent.node + 0x6C),
            LoadGuestFloat(base, node + 0x6C), scale)) {
      own = parent.map.Inverted().Then(*map);
      placed = true;
    }
  }
  if (parent.panel != PickerPanel::kNone) {
    own = {};
    bool keep_size = kind == 5;
    if (panel == PickerPanel::kGrid && depth == 8 && kind == 1) {
      // The thumbnail, badges and manufacturer artwork share a group separate from the highlight.
      const auto record = LoadGuestWord(base, node + 4);
      keep_size = record && LoadGuestWord(base, record) == 0xCC12FB41;
    }
    if (panel == PickerPanel::kFilter && (depth == 5 || depth == 6)) {
      const float x = LoadGuestFloat(base, node + 0x6C), y = LoadGuestFloat(base, node + 0x70);
      if (const auto map = fm4_static_recomp::PickerFilterControl(depth, kind, x, y, scale)) {
        own = parent.map.Inverted().Then(*map);
        keep_size = false;
      }
    }
    if (keep_size && parent.map.scale != 1) {
      const float centre = LoadGuestFloat(base, node + (vertical ? 0xB0 : 0xAC));
      own = {1 / parent.map.scale, centre * (1 - 1 / parent.map.scale)};
    }
  }
  if (depth == 5 && kind == 1 && g_race_session.load(std::memory_order_relaxed)) {
    const uint32_t record = LoadGuestWord(base, node + 4);
    const uint32_t id = record ? LoadGuestWord(base, record) : 0;
    if (const auto map = fm4_static_recomp::MoviePanelPlacement(
            id, LoadGuestFloat(base, node + 0x6C), LoadGuestFloat(base, node + 0x70), parent.map)) {
      own = *map;
      placed = true;
    }
  }
  if (!placed) {
    const auto decided = scene.decided.find(node);
    placement = decided == scene.decided.end() ? UiPlacement::kUnknown : decided->second;
    if (placement != UiPlacement::kUnknown && placement != UiPlacement::kContainer) {
      placed = true;
      const UiBox& box = scene.last[node];
      own = vertical ? fm4_static_recomp::UiPlacementMapY(placement, box.y, scale,
                                                          picker_layout && picker != FreePlayPicker::kTrack)
                     : fm4_static_recomp::UiPlacementMap(placement, box.x, scale,
                                                         picker_layout || workshop);
    } else {
      PlaceUiChildren(base, scene, node, vertical, depth == 3 && picker == FreePlayPicker::kCar);
    }
  }
  if (!vertical && quad && (career == CareerPage::kWorldTour || career == CareerPage::kRaceInfo)) {
    auto box = QuadBox(base, node);
    box.x = {own(box.x.lo), own(box.x.hi)};
    if (const auto map = fm4_static_recomp::WorldTourPosterArtworkMap(UiElementTexturePath(base, LoadGuestWord(base, node)), box, scale)) {
      own = own.Then(*map);
      placed = true;
    }
  }
  if (!own.identity()) {
    MapUiMatrix(base, node + 0x7C, own, vertical);
    MapUiMatrix(base, pushed, own, vertical);
    base[pushed + 0x44] = 1;
    base[node + 0xFB] |= 0x30;
  }
  // A scene's camera (kind 3) under a placed group (the pre-race menu's) would move with it, and
  // its view, the inverse of its world, would cancel the placement: it keeps its unplaced world.
  if (kind == 3 && !parent.map.identity()) {
    MapUiMatrix(base, node + 0x7C, parent.map.Inverted(), vertical);
    base[node + 0xFB] |= 0x30;
  }
  const UiPathEntry entry{node, depth, parent.map.Then(own), placed, native_picker_row, panel, telemetry};
  if (kind == 5 && g_race_session.load(std::memory_order_relaxed)) ObserveRewindLabel(base, node);
  if (quad || kind == 5) g_ui.elements[LoadGuestWord(base, node)] = {node, entry.map, texture, native_picker_row, caption};
  UiBox drawn;
  if (LoadGuestFloat(base, node + 0xE4) >= 0.01f) {
    if (quad) {
      const UiBox box = QuadBox(base, node);
      // A quad without area (a stray point) is not content.
      if (!box.empty() && box.x.hi - box.x.lo >= 0.5f && box.y.hi - box.y.lo >= 0.5f) {
        drawn = box;
      }
    } else if (kind == 5) {
      drawn = TextBox(base, LoadGuestWord(base, node), node + 0x7C);
    }
  }
  if (!drawn.empty()) {
    auto& span = vertical ? drawn.y : drawn.x;
    span = {entry.map.Inverse(span.lo), entry.map.Inverse(span.hi)};
    scene.current[node].Add(drawn);
    if (vertical && career == CareerPage::kProfile && depth == 5 && kind == 5) {
      drawn.y = fm4_static_recomp::TallProfileTextBounds(
          LoadGuestFloat(base, node + 0x6C), LoadGuestFloat(base, node + 0x70), drawn.y);
    }
    for (const UiPathEntry& ancestor : scene.path) scene.current[ancestor.node].Add(drawn);
  }
  scene.path.push_back(entry);
}

namespace {
// Whether a UI element drawn now lies wholly off the canvas, before any placement: from its node's
// world and the placement it took when traversed (the element's published copy can lag a tick),
// else from the published copy at +10 (a scene the game keeps drawing without re-traversing it).
// Off-canvas UI was outside the 16:9 frame; the squeeze would bring it into view.
bool OffUiCanvas(uint32_t element, bool text, float scale) {
  uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  const auto placed = FindPlacedUiElement(element, scale);
  if (text && placed && placed->caption != UiCaption::kNone) {
    t_ui_caption = placed->caption;
    if (t_ui_caption == UiCaption::kBadge) {
      t_caption_scale = placed->map.scale;
      return false;
    }
    t_caption_scale = scale;
  }
  const uint32_t matrix = placed ? placed->node + 0x7C : element + 0x10;
  if (text && base[element + kTextElementLayout]) {
    t_pending_ui_text = element;
    return false;
  }
  auto box = text ? TextBox(base, element, matrix) : ElementBox(base, element, matrix);
  auto& span = scale < 1.0f ? box.y : box.x;
  if (placed && !span.empty()) span = {placed->map.Inverse(span.lo), placed->map.Inverse(span.hi)};
  const bool wide_picker_row = placed && placed->native_picker_row &&
                               g_picker_carousel_wide.load(std::memory_order_relaxed);
  if (!text && placed && scale > 1.0f && fm4_static_recomp::IsPickerTitleFade(
          g_picker_layout.load(std::memory_order_relaxed), box,
          LoadGuestFloat(base, placed->node + 0x6C), LoadGuestFloat(base, placed->node + 0x70))) {
    return true;
  }
  if (!fm4_static_recomp::OffUiCanvasSpan(box, scale, wide_picker_row)) return false;
  const float limit = scale < 1 ? 360 / scale : 640 * scale;
  if (!text && span.hi >= -limit && span.lo <= limit &&
      g_career_event_layout.load(std::memory_order_relaxed) == CareerPage::kWorldTour) {
    const auto mat = LoadGuestWord(base, element + 0x70);
    const auto first = mat ? LoadGuestWord(base, mat + 0xDC) : 0;
    if (first && first != LoadGuestWord(base, mat + 0xE0)) {
      const auto res = LoadGuestWord(base, LoadGuestWord(base, first) + 0x110);
      constexpr std::string_view dir = R"(game:\media\ui\textures\ui4\world_tour\wt-)";
      if (res && LoadGuestWord(base, res + 0x80) >= dir.size() &&
          std::memcmp(base + LoadGuestWord(base, res + 0x70), dir.data(), dir.size()) == 0) return false;
    }
  }
  return true;
}
}  // namespace

namespace {
struct PosterDraw {
  uint32_t element;
  fm4_static_recomp::XMap u, v_offset;
  bool shade;
};
thread_local PosterDraw t_poster_draw{};

void DrawWorldTourPosterEdges(uint8_t* base, uint32_t stack, uint32_t element, uint32_t texture, float scale) {
  const uint32_t resource = LoadGuestWord(base, texture + 0x110);
  const uint32_t length = resource ? LoadGuestWord(base, resource + 0x80) : 0;
  if (length <= fm4_static_recomp::kWorldTourPosterPrefix.size()) return;
  const std::string_view path(reinterpret_cast<const char*>(base + LoadGuestWord(base, resource + 0x70)), length);
  if (!path.starts_with(fm4_static_recomp::kWorldTourPosterPrefix)) return;
  const uint32_t context = LoadGuestWord(base, element + 0x5C);
  const uint32_t mesh = LoadGuestWord(base, context + 0xE8) + 0x60 * LoadGuestWord(base, element + 0x98);
  if (LoadGuestWord(base, mesh + 4) != 1) return;
  const auto box = ElementBox(base, element, element + 0x10);
  const uint32_t renderer = LoadGuestWord(base, stack + 0x104), material = LoadGuestWord(base, element + 0x70);
  const uint32_t draw = LoadGuestWord(base, LoadGuestWord(base, renderer) + 0x1C);
  // The recorder retains the stock mesh and texture handle, but copies these world/material packets by value.
  const uint32_t copy = stack - 0x200, tint = stack - 0x100;
  for (const bool right : {false, true}) {
    const auto wing = fm4_static_recomp::WorldTourPosterWing(path, box, scale, right);
    if (!wing) return;
    std::memcpy(base + copy, base + element, 0xAC);
    StoreGuestWord(base + copy + 0x70, tint);
    MapUiMatrix(base, copy + 0x10, *wing, false);
    const auto replay = [&] {
      CallGuest(*rex::runtime::current_ppc_context(), base, copy - 0x20, draw, {renderer, copy, 2});
    };
    const auto black = [&] {
      for (const auto offset : {0x70, 0x74, 0x78, 0x80, 0x84, 0x88}) StoreGuestFloat(base, tint + offset, 0);
    };
    std::memcpy(base + tint, base + material, 0xE4);
    // Some posters are translucent. An untextured backing keeps the satellite map out of their softened edges.
    StoreGuestWord(base + tint + 0xE0, LoadGuestWord(base, tint + 0xDC));
    StoreGuestWord(base + tint + 0xD8, 0);
    black();
    const float opacity = LoadGuestFloat(base, element + 0x9C);
    // Before the texture-stage hook Anark has stored the combined scene, material and element opacity here.
    const float fade = std::clamp(LoadGuestFloat(base, material + 0x7C), 0.f, 1.f);
    StoreGuestFloat(base, copy + 0x9C, opacity * fm4_static_recomp::PosterBackingOpacityScale(fade));
    t_poster_draw.element = copy;
    replay();
    std::memcpy(base + tint, base + material, 0xE4);
    StoreGuestWord(base + tint + 0xD8, 0);
    for (unsigned i = 0; i < fm4_static_recomp::kPosterTapCount; ++i) {
      const auto tap = fm4_static_recomp::PosterEdgeTap(right, i, fade);
      StoreGuestFloat(base, copy + 0x9C, opacity * tap.opacity_scale);
      t_poster_draw = {copy, tap.u, tap.v_offset, false};
      replay();
    }
    StoreGuestFloat(base, copy + 0x9C, opacity);
    StoreGuestWord(base + tint + 0xD8, LoadGuestWord(base, material + 0xD8));
    black();
    t_poster_draw = {copy, fm4_static_recomp::PosterShadeU(right), {}, true};
    replay();
    t_poster_draw = {};
  }
}

}  // namespace

// The UI geometry submit for one renderer element (Rev 1 8233E140, before its prologue): in
// adapted race frames it skips quads lying wholly off the canvas along the expanded axis.
bool Fm4UltrawideUiDraw(PPCRegister& r4) {
  if (t_poster_draw.element && r4.u32 == t_poster_draw.element) return false;
  const float scale = g_view_aspect_scale.load(std::memory_order_relaxed);
  return scale != 1.0f && OffUiCanvas(r4.u32, false, scale);
}

void Fm4CarPickerWarehouseTexture(PPCRegister& r1, PPCRegister& r27, PPCRegister& r31) {
  if (t_poster_draw.element && r27.u32 == t_poster_draw.element) {
    auto* base = rex::system::kernel_state()->memory()->virtual_membase();
    const uint32_t matrix = r1.u32 + 0x130;
    if (t_poster_draw.shade) {
      MapUiMatrix(base, matrix, t_poster_draw.u, false);
      StoreGuestWord(base + r1.u32 + 0x180, static_cast<uint32_t>(rex::graphics::xenos::ClampMode::kClampToBorder));
      MapUiMatrix(base, matrix, {0, 0.125f}, true);
      return;
    }
    StoreGuestWord(base + r1.u32 + 0x184, static_cast<uint32_t>(rex::graphics::xenos::ClampMode::kClampToEdge));
    for (uint32_t row = 0; row < 4; ++row) {
      const auto at = matrix + row * 16;
      StoreGuestFloat(base, at + 4, LoadGuestFloat(base, at + 4) + t_poster_draw.v_offset.scale * LoadGuestFloat(base, at) +
                                        (row == 3 ? t_poster_draw.v_offset.offset : 0));
    }
    MapUiMatrix(base, matrix, t_poster_draw.u, false);
    return;
  }
  const float scale = g_view_aspect_scale.load(std::memory_order_relaxed);
  const bool splash = g_splash_layout.load(std::memory_order_relaxed);
  if (scale == 1.0f) return;
  const auto page = g_career_event_layout.load(std::memory_order_relaxed);
  if (scale < 1.0f && !splash) {
    if (page == CareerPage::kWorldTour || page == CareerPage::kRaceInfo) {
      const auto placed = FindPlacedUiElement(r27.u32, scale);
      if (placed && !placed->texture.identity()) {
        auto* const base = rex::system::kernel_state()->memory()->virtual_membase();
        MapUiMatrix(base, r1.u32 + 0x130, placed->texture, false);
      }
    }
    return;
  }
  if (page == CareerPage::kWorldTour || page == CareerPage::kRaceInfo) {
    auto* const base = rex::system::kernel_state()->memory()->virtual_membase();
    DrawWorldTourPosterEdges(base, r1.u32, r27.u32, r31.u32, scale);
    if (page == CareerPage::kWorldTour && UiTexturePath(base, r31.u32).starts_with(
            R"(game:\media\ui\textures\ui4\world_tour\season_event_bckgd_)")) {
      const auto placed = FindPlacedUiElement(r27.u32, scale);
      if (placed && placed->map.scale > 1.0f) {
        const float height = 1.0f / placed->map.scale;
        MapUiMatrix(base, r1.u32 + 0x130, {height, (1.0f - height) * 0.5f}, true);
      }
    }
  }
  if (!splash && !UsesCarPickerBackdrop(g_picker_layout.load(std::memory_order_relaxed)) &&
      page != CareerPage::kProfile && page != CareerPage::kProfileChild) return;
  uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  if (!splash && UiTexturePath(base, r31.u32) != kPickerWarehouse) return;
  const auto placed = FindPlacedUiElement(r27.u32, scale);
  if (!placed || placed->texture.identity()) return;
  FM4_HOOK_CENSUS();
  MapUiMatrix(base, r1.u32 + 0x130, placed->texture, !splash);
}

void Fm4SplashRailDraw(PPCRegister& r27, PPCRegister& r4, PPCRegister& r6, PPCRegister& r8, PPCRegister& r10) {
  const bool lobby = g_split_menu.load(std::memory_order_relaxed) == SplitScreenMenu::kLobby;
  const bool splash = g_splash_layout.load(std::memory_order_relaxed);
  if (!lobby && !splash) return;
  const float scale = g_view_aspect_scale.load(std::memory_order_relaxed);
  uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  const auto box = ElementBox(base, r27.u32, r27.u32 + 0x10);
  fm4_static_recomp::XMap map;
  if (lobby) {
    // The lobby overwrites these draw packets after Anark has placed their nodes.
    map = fm4_static_recomp::SplitScreenLobbyDrawMap(UiElementTexturePath(base, r27.u32), box, scale);
  } else if (splash && std::abs(std::bit_cast<float>(uint32_t(r10.u64)) + 238.0f) < 2.0f) {
    map = fm4_static_recomp::SplashRailDrawMap(box, scale);
  }
  if (map.identity()) return;
  // Only the upload's by-value X components change: the guest measures its original rail on the next layout.
  const auto map_x = [&](PPCRegister& xy, float offset) {
    const float x = std::bit_cast<float>(uint32_t(xy.u64 >> 32));
    xy.u64 = (uint64_t(std::bit_cast<uint32_t>(map.scale * x + offset)) << 32) | uint32_t(xy.u64);
  };
  map_x(r4, 0); map_x(r6, 0); map_x(r8, 0); map_x(r10, map.offset);
}

// The UI text draw (Rev 1 822FA110, before its prologue): the same for the measured text bounds.
bool Fm4UltrawideUiText(PPCRegister& r4) {
  t_pending_ui_text = 0;
  t_ui_caption = UiCaption::kNone;
  const float scale = g_view_aspect_scale.load(std::memory_order_relaxed);
  return scale != 1.0f && OffUiCanvas(r4.u32, true, scale);
}

namespace {
void DimUnavailablePcOption(uint8_t* base, uint32_t stack, uint32_t element) {
  // The spinner slides horizontally. Labels and values keep their authored baselines,
  // one unit apart. Check the text too so a slide or another panel can't tint a neighbour.
  const float y = LoadGuestFloat(base, stack + 0xC4);
  const int index = int(std::round((175.0f - y) / 35.0f));
  if (index < 0 || size_t(index) >= g_pc_view.rows.size()) return;
  const auto& row = g_pc_view.rows[index];
  if (row.enabled) return;
  const float offset = 175.0f - index * 35.0f - y;
  const bool label = std::abs(offset) < 0.25f;
  if (!label && std::abs(offset - 1.0f) >= 0.25f) return;
  if (ReadElementText(base, element) != PcText(label ? row.label : row.value)) return;

  // Match the overlay's disabled white while preserving the scene fade in this draw only.
  const uint32_t alpha = base[stack + 0x124] * 90 / 255;
  StoreGuestWord(base + stack + 0x124, (alpha << 24) | 0xFFFFFF);
}
}  // namespace

// A recycled column's traversal matrix can still belong to the previous caption. Use the published draw origin.
void Fm4BadgeCaptionDraw(PPCRegister& r1, PPCRegister& r11) {
  const bool pc_options = g_pc_scene.load() != 0;
  if (!pc_options && !t_pending_ui_text && t_ui_caption == UiCaption::kNone) return;
  uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  const uint32_t matrix = r1.u32 + 0x90;
  if (pc_options) DimUnavailablePcOption(base, r1.u32, r11.u32 - 0x10);
  if (t_pending_ui_text) {
    // Native layout has now measured the text. Collapse only this packet if it would leak into the margins.
    const float scale = g_view_aspect_scale.load(std::memory_order_relaxed);
    if (scale != 1.0f && OffUiCanvas(t_pending_ui_text, true, scale)) {
      for (const auto offset : {0, 4, 0x10, 0x14}) StoreGuestFloat(base, matrix + offset, 0);
      return;
    }
  }
  if (t_ui_caption == UiCaption::kAffinity) {
    const auto ink = TextBox(base, r11.u32 - 0x10, matrix).x;
    const auto map = fm4_static_recomp::ProfileAffinityNameMap(
        t_caption_scale, LoadGuestFloat(base, matrix + 0x30), ink);
    MapUiMatrix(base, matrix, map, false);
  } else if (t_ui_caption == UiCaption::kBadge && t_caption_scale > 1) {
    const auto map = fm4_static_recomp::BadgeCaptionMap(t_caption_scale, LoadGuestFloat(base, matrix + 0x30));
    MapUiMatrix(base, matrix, map, false);
  }
}

namespace {
// A UI control's viewport query in progress on this thread (Fm4UltrawideUiViewportQuery to
// Fm4UltrawideUiViewport): its element and the placement taken out of its projection.
struct UiViewportQuery {
  uint32_t element = 0;
  float scale = 1.0f;
  fm4_static_recomp::XMap map;
};
thread_local UiViewportQuery t_ui_viewport_query;
}  // namespace

// A UI control's viewport query (Rev 1 822A2FB8 in 822A2EE8, before 8233F228 projects the element
// at r31 through its world matrix, copied to r1+90, into the base viewport and clamps it there):
// undo the element's placement so a control moved past the 16:9 edge is not clamped and refitted.
void Fm4UltrawideUiViewportQuery(PPCRegister& r1, PPCRegister& r31) {
  UiViewportQuery& query = t_ui_viewport_query;
  const float scale = g_view_aspect_scale.load(std::memory_order_relaxed);
  query = {r31.u32, scale, {}};
  if (scale == 1.0f) return;
  const auto placed = FindPlacedUiElement(r31.u32, scale);
  if (!placed || placed->map.identity()) return;
  uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
  const uint32_t matrix = r1.u32 + 0x90;
  const bool vertical = scale < 1.0f;
  const uint32_t translation = vertical ? 0x34 : 0x30;
  // The element's published matrix can lag its node by a tick: undo only a placement it carries.
  if (std::abs(LoadGuestFloat(base, matrix + translation) -
               LoadGuestFloat(base, placed->node + 0x7C + translation)) > 0.01f) {
    return;
  }
  query.map = placed->map;
  MapUiMatrix(base, matrix, query.map.Inverted(), vertical);
}

// After the projection (Rev 1 822A2FCC; r3 = the 24-byte integer viewport x, y, width, height,
// r28 = the query engine, its base viewport at +1C): the viewport's centre is placed like the
// element and squeezed as the HUD draws are, keeping its size. The SDK squeezes the control's
// draws and scissor about this viewport's centre.
void Fm4UltrawideUiViewport(PPCRegister& r3, PPCRegister& r28, PPCRegister& r31) {
  UiViewportQuery& query = t_ui_viewport_query;
  const float scale = g_view_aspect_scale.load(std::memory_order_relaxed);
  // Autovista also uses this query to cut UV rectangles from its 1280x720 infographic texture.
  const bool authored = g_autovista_walkaround.load(std::memory_order_relaxed) && query.map.identity();
  if (!authored && query.element == r31.u32 && query.scale == scale && scale != 1.0f) {
    uint8_t* const base = rex::system::kernel_state()->memory()->virtual_membase();
    const bool vertical = scale < 1.0f;
    const uint32_t offset = vertical ? 4 : 0;
    const uint32_t result = r3.u32 + offset;
    const uint32_t viewport = LoadGuestWord(base, r28.u32 + 0x1C) + offset;
    const auto place = vertical ? fm4_static_recomp::PlaceUiViewportY : fm4_static_recomp::PlaceUiViewportX;
    const auto x = LoadGuestWord(base, result), width = LoadGuestWord(base, result + 8);
    if (!vertical && g_career_event_layout.load(std::memory_order_relaxed) == CareerPage::kUpgradeShop &&
        x == 115 && width == 880 && LoadGuestWord(base, result + 4) == 169 && LoadGuestWord(base, result + 12) == 312) {
      const auto inset = fm4_static_recomp::UpgradePreviewViewport(scale);
      StoreGuestWord(base + result, uint32_t(inset.x));
      StoreGuestWord(base + result + 8, uint32_t(inset.width));
    } else {
      const auto placed = place(int32_t(x), int32_t(width), LoadGuestWord(base, viewport),
                                LoadGuestWord(base, viewport + 8), query.map, scale);
      StoreGuestWord(base + result, uint32_t(placed.x));
    }
  }
  query = {};
}
