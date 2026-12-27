// Portions copyright (c) 2026, Pinyon Shift contributors (BSD 3-Clause: see THIRD_PARTY_NOTICES.md).
// Copyright (c) 2026, i2kiselev (BSD 3-Clause: see LICENSE in the repository root).
#pragma once

#include "custom_music.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/input/input_system.h>
#include <rex/input/mnk/mnk_input_driver.h>
#include <rex/input/sdl/joystick_probe.h>
#include <rex/kernel/xboxkrnl/io.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/system.h>
#include <rex/system/gpu_plugin.h>
#include <rex/system/xmemory.h>
#include <rex/ui/flags.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/overlay/achievement_notification.h>
#include <rex/ui/overlay/debug_overlay.h>
#include <rex/ui/vulkan/provider.h>
#include <rex/ui/window.h>
#include <rex/ui/window_listener.h>
#include <rex/ui/windowed_app_context.h>

#if defined(__linux__)
#include <SDL3/SDL_hints.h>
#endif

#include "built_in_defaults.h"
#include "code_image_check.h"
#include "config/host_config.h"
#include "disc2_install.h"
#include "file_open_log.h"
#include "game_hooks.h"
#include "main_menu.h"
#include "game_language.h"
#include "guest_addresses.h"
#include "input/controller_layout.h"
#include "input/controls.h"
#include "input/input_context.h"
#include "input/keyboard_ramp.h"
#include "input/menu_hit.h"
#include "input/pointer_cursor.h"
#include "ui/prompt_highlight.h"
#include "input/wheel_taps.h"
#include "menu_mouse.h"
#include "input/prompt_strings.h"
#include "input/prompt_swap.h"
#include "mixer_options.h"
#include "dev_channel.h"
#include "free_camera.h"
#include "ui/dev_tools_page.h"
#include "quick_restart.h"
#include "scripted_input.h"
#include "shader_cache/cache_writer.h"
#include "shader_cache/disc_shaders.h"
#include "tool_mode.h"
#include "ui/controls_page.h"
#include "ui/gameplay_page.h"
#include "ui/graphics_page.h"
#include "ui/guest_frame_stats.h"
#include "ui/hostui/host_ui.h"
#include "ui/hostui/ui_fonts.h"
#include "ui/wheel_page.h"
#include "wheel_settings.h"
#include "ui/quick_restart_screen.h"

REXCVAR_DECLARE(std::string, fm4_config_root);
REXCVAR_DECLARE(bool, fm4_dev_tools);

// Text to the Windows clipboard (DEV TOOLS > COPY CAMERA POSITION).
inline bool CopyToClipboard(const std::string& text) {
#ifdef _WIN32
  if (!OpenClipboard(nullptr)) return false;
  EmptyClipboard();
  HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
  bool ok = false;
  if (memory) {
    std::memcpy(GlobalLock(memory), text.c_str(), text.size() + 1);
    GlobalUnlock(memory);
    ok = SetClipboardData(CF_TEXT, memory) != nullptr;
    if (!ok) GlobalFree(memory);
  }
  CloseClipboard();
  return ok;
#else
  (void)text;
  return false;
#endif
}
REXCVAR_DECLARE(std::string, fm4_write_graphics_schema);
REXCVAR_DECLARE(std::string, fm4_dump_disc_shaders);
REXCVAR_DECLARE(std::string, fm4_build_shader_cache);
REXCVAR_DECLARE(std::string, fm4_shader_list_dir);
REXCVAR_DECLARE(std::string, fm4_export_ui_fonts);
REXCVAR_DECLARE(std::string, fm4_write_wheel_schema);
REXCVAR_DECLARE(bool, wheel_enabled);
REXCVAR_DECLARE(bool, fm4_show_fps);
REXCVAR_DECLARE(bool, controller_vibration);
REXCVAR_DECLARE(bool, fm4_log_keys);

// Alt+Enter, ahead of the GRAPHICS page and the keyboard driver: Enter alone is START and the
// menus' A. Upstream's SDK has no such key today; if a merge brings one, keep only one.
class FullscreenToggle final : public rex::ui::WindowInputListener {
 public:
  explicit FullscreenToggle(rex::ui::Window& window) : window_(window) {
    window_.AddInputListener(this, fm4_static_recomp::hostui::HostUi::kZOrder + 1);
  }
  ~FullscreenToggle() override { window_.RemoveInputListener(this); }

  void OnKeyDown(rex::ui::KeyEvent& e) override {
    if (e.virtual_key() != rex::ui::VirtualKey::kReturn || !e.is_alt_pressed()) {
      return;
    }
    e.set_handled(true);
    if (!e.prev_state()) {
      window_.SetFullscreen(!window_.IsFullscreen());
    }
  }

 private:
  rex::ui::Window& window_;
};

// Feeds the window's client size to ASPECT RATIO.
class UltrawideResize final : public rex::ui::WindowListener {
 public:
  explicit UltrawideResize(rex::ui::Window& window) : window_(window) {
    window_.AddListener(this);
    Update();
  }
  ~UltrawideResize() override { window_.RemoveListener(this); }

  void OnResize(rex::ui::UISetupEvent&) override { Update(); }

 private:
  void Update() {
    fm4_static_recomp::SetUltrawideWindowSize(window_.GetActualPhysicalWidth(),
                                              window_.GetActualPhysicalHeight());
  }

  rex::ui::Window& window_;
};

// fm4_log_keys: first in line, so it sees every key even when a later listener takes it.
class KeyLog final : public rex::ui::WindowInputListener {
 public:
  explicit KeyLog(rex::ui::Window& window) : window_(window) {
    window_.AddInputListener(this, fm4_static_recomp::hostui::HostUi::kZOrder + 2);
  }
  ~KeyLog() override { window_.RemoveInputListener(this); }

  void OnKeyDown(rex::ui::KeyEvent& e) override {
    if (!e.prev_state()) {
      Log(e, "down");
    }
  }
  void OnKeyUp(rex::ui::KeyEvent& e) override { Log(e, "up"); }

 private:
  static void Log(const rex::ui::KeyEvent& e, const char* what) {
    const auto binds = rex::input::mnk::KeybindOverrides();
    const std::string buttons =
        binds ? fm4_static_recomp::input::PadButtonsOfKey(*binds, e.virtual_key()) : "";
    const std::string name = rex::ui::VirtualKeyToString(e.virtual_key());
    REXLOG_INFO("Key log: {} (0x{:02X}) {} in {} -> {}", name.empty() ? "?" : name,
                uint32_t(e.virtual_key()), what,
                fm4_static_recomp::input::CurrentInputContext() ==
                        fm4_static_recomp::input::InputContext::kDriving
                    ? "driving"
                    : "menu",
                buttons.empty() ? "no pad button" : buttons);
  }

  rex::ui::Window& window_;
};

// The mouse in menus (#76): left click selects (A), right click goes back (B), the wheel moves
// through lists and grids (the game thread chooses the direction for the current menu). Behind PC
// OPTIONS, which handles the mouse itself while open. Rewind takes left clicks while the driving
// bindings stay in effect. The taps reach the game through the keyboard filter.
class MenuMouse final : public rex::ui::WindowInputListener, public rex::ui::WindowListener {
 public:
  // `picture`: where the game's picture is painted in the window (the presenter's rect), if known.
  MenuMouse(rex::ui::Window& window,
            std::function<std::optional<fm4_static_recomp::input::ContentRect>()> picture)
      : window_(window), picture_(std::move(picture)) {
    window_.AddInputListener(this, fm4_static_recomp::hostui::HostUi::kZOrder - 1);
    window_.AddListener(this);
    if (fm4_static_recomp::input::MenuMouseEnabled()) {
      fm4_static_recomp::input::InstallPointerCursor(window_.GetNativeWindowHandle(),
                                                      int(window_.GetActualPhysicalHeight()));
    }
  }
  ~MenuMouse() override {
    ReleaseCamera();
    window_.RemoveListener(this);
    window_.RemoveInputListener(this);
  }

  void ReleaseCamera() {
    if (!camera_) return;
    camera_ = false;
    window_.SetRelativeMouseMode(false);
  }

  // ReXApp exits the process in OnClosing before later listeners get that event.
  bool OnCloseRequested(rex::ui::UIEvent&) override {
    ForgetPointer();
    return true;
  }
  void OnResize(rex::ui::UISetupEvent&) override { ForgetPointer(); }
  void OnLostFocus(rex::ui::UISetupEvent&) override { ForgetPointer(); }

  // The click that brings the window back to the front is not a menu click.
  void OnGotFocus(rex::ui::UISetupEvent&) override { state_.Focused(std::chrono::steady_clock::now()); }

  void OnMouseDown(rex::ui::MouseEvent& e) override {
    if (!InMenus()) return;
    if (fm4_static_recomp::menu_mouse::RewindUp() && e.button() != rex::ui::MouseEvent::Button::kLeft) return;
    if (camera_) return;
    if (!state_.ClickCounts(std::chrono::steady_clock::now())) return;
    const auto point = ToUi(e);
    if (!point) return;
    last_ = point;
    if (e.button() == rex::ui::MouseEvent::Button::kLeft) {
      fm4_static_recomp::input::SetMouseLast(true);
      // The game thread selects the item under the pointer (or presses A where there is no list).
      fm4_static_recomp::menu_mouse::PointerMoved(point);
      fm4_static_recomp::menu_mouse::LeftClick();
    } else if (e.button() == rex::ui::MouseEvent::Button::kRight) {
      fm4_static_recomp::input::SetMouseLast(true);
      fm4_static_recomp::menu_mouse::PointerMoved(point);  // where it is pressed: a drag over the car turns it
      if (fm4_static_recomp::menu_mouse::RightClick()) {
        // A press at the edge can leave the window before the first motion event arrives.
        camera_ = window_.SetRelativeMouseMode(true);
      }
    }
  }
  // The end of a slider drag.
  void OnMouseUp(rex::ui::MouseEvent& e) override {
    if (e.button() == rex::ui::MouseEvent::Button::kLeft) fm4_static_recomp::menu_mouse::LeftRelease();
    if (e.button() == rex::ui::MouseEvent::Button::kRight) {
      ReleaseCamera();
      fm4_static_recomp::menu_mouse::RightRelease();
    }
  }

  // The item under the pointer takes the focus (the game thread moves it there).
  void OnMouseMove(rex::ui::MouseEvent& e) override {
    if (!InMenus()) return;
    const auto point = ToUi(e);
    if (camera_) {
      const auto& picture = projection_->picture;
      fm4_static_recomp::menu_mouse::DragCamera(e.dx() * 1280 / picture.width, -e.dy() * 720 / picture.height);
      return;
    }
    if (point && last_ && std::fabs(point->x - last_->x) < 1 && std::fabs(point->y - last_->y) < 1) return;
    last_ = point;
    fm4_static_recomp::input::SetMouseLast(true);
    fm4_static_recomp::menu_mouse::PointerMoved(point);
  }

  void OnMouseWheel(rex::ui::MouseEvent& e) override {
    if (!InMenus() || fm4_static_recomp::menu_mouse::RewindUp()) return;
    const auto point = ToUi(e);
    if (!point) return;
    if (camera_) return;
    // Whole notches; a touchpad's small steps add up.
    wheel_ += e.scroll_y();
    const int notches = wheel_ / int(rex::ui::MouseEvent::kScrollPerDetent);
    wheel_ -= notches * int(rex::ui::MouseEvent::kScrollPerDetent);
    if (notches != 0) fm4_static_recomp::input::SetMouseLast(true);
    if (notches != 0) fm4_static_recomp::menu_mouse::WheelNotches(notches, state_.shift(), *point);
  }

 private:
  void ForgetPointer() {
    ReleaseCamera();
    wheel_ = 0;
    fm4_static_recomp::input::MenuWheelTaps().Clear();
    last_.reset();
    projection_.reset();
    fm4_static_recomp::menu_mouse::Reset();
  }

  std::optional<fm4_static_recomp::input::UiPoint> ToUi(const rex::ui::MouseEvent& e) {
    namespace input = fm4_static_recomp::input;
    const auto picture = picture_();
    if (!picture) {
      if (projection_) ForgetPointer();
      return std::nullopt;
    }
    const auto projection = input::MenuProjection(*picture, fm4_static_recomp::NativeOptionsAspectScale());
    if (projection_ && projection != *projection_) ForgetPointer();
    projection_ = projection;
    return input::ToUi(float(e.x()), float(e.y()), projection);
  }

  static bool InMenus() {
    return !fm4_static_recomp::NativeOptionsOpen() && fm4_static_recomp::input::MenuMouseEnabled() &&
           (fm4_static_recomp::input::CurrentInputContext() == fm4_static_recomp::input::InputContext::kMenu ||
            fm4_static_recomp::menu_mouse::RewindUp());
  }

  // First in line, so it sees every key: Shift held (for the wheel), and any
  // other key ends mouse hover.
  class KeyWatch final : public rex::ui::WindowInputListener {
   public:
    KeyWatch(rex::ui::Window& window, fm4_static_recomp::input::MenuMouseKeys& state)
        : window_(window), state_(state) {
      window_.AddInputListener(this, fm4_static_recomp::hostui::HostUi::kZOrder + 3);
    }
    ~KeyWatch() override { window_.RemoveInputListener(this); }
    void OnKeyDown(rex::ui::KeyEvent& e) override {
      if (state_.Key(IsShift(e.virtual_key()), true)) fm4_static_recomp::input::SetMouseLast(false);
    }
    void OnKeyUp(rex::ui::KeyEvent& e) override { state_.Key(IsShift(e.virtual_key()), false); }

   private:
    static bool IsShift(rex::ui::VirtualKey key) {
      return key == rex::ui::VirtualKey::kShift || key == rex::ui::VirtualKey::kLShift ||
             key == rex::ui::VirtualKey::kRShift;
    }
    rex::ui::Window& window_;
    fm4_static_recomp::input::MenuMouseKeys& state_;
  };

  rex::ui::Window& window_;
  std::function<std::optional<fm4_static_recomp::input::ContentRect>()> picture_;
  std::optional<fm4_static_recomp::input::MenuUiProjection> projection_;
  std::optional<fm4_static_recomp::input::UiPoint> last_;
  fm4_static_recomp::input::MenuMouseKeys state_;
  KeyWatch keys_{window_, state_};
  bool camera_ = false;
  int wheel_ = 0;
};

class Fm4App final : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& context) {
#if defined(_WIN32)
    // On laptops with an AMD integrated and an NVIDIA GPU, AMD's switchable graphics Vulkan
    // layer (older drivers) hides both GPUs from the loader, and the game finds none (issue
    // #28). Without it our device selection picks the discrete GPU; Godot does the same.
    constexpr const char* kAmdLayerOff = "DISABLE_LAYER_AMD_SWITCHABLE_GRAPHICS_1";
    size_t set_length = 0;
    if (getenv_s(&set_length, nullptr, 0, kAmdLayerOff) == 0 && !set_length) {
      _putenv_s(kAmdLayerOff, "1");
    }
#endif
    return std::unique_ptr<Fm4App>(new Fm4App(context, "fm4_static_recomp", PPCImageConfig));
  }

 protected:
  void OnConfigurePaths(rex::PathConfig& paths) override {
    const std::string configured = REXCVAR_GET(fm4_config_root);
    const std::filesystem::path config_root =
        configured.empty() ? paths.user_data_root.parent_path() / "config"
                           : std::filesystem::path(configured);
    graphics_config_ =
        std::make_unique<fm4_static_recomp::config::HostConfig>(config_root / "graphics.toml");
    controls_config_ =
        std::make_unique<fm4_static_recomp::config::HostConfig>(config_root / "controls.toml");
    gameplay_config_ =
        std::make_unique<fm4_static_recomp::config::HostConfig>(config_root / "gameplay.toml");
    wheel_config_ =
        std::make_unique<fm4_static_recomp::config::HostConfig>(config_root / "wheel.toml");
    fm4_static_recomp::free_camera::SetStateFolder(config_root.parent_path());
  }

  void OnPreSetup(rex::RuntimeConfig& config) override {
    const fm4_static_recomp::ToolMode mode = fm4_static_recomp::CurrentToolMode();
    if (mode == fm4_static_recomp::ToolMode::kInstall ||
        mode == fm4_static_recomp::ToolMode::kShaderCache ||
        mode == fm4_static_recomp::ToolMode::kUiFonts ||
        mode == fm4_static_recomp::ToolMode::kWheelProbe ||
        mode == fm4_static_recomp::ToolMode::kWheelSchema) {
      config.gpu_plugin.clear();
      config.audio_factory = nullptr;
      config.tool_mode = true;
      return;
    }
#if defined(__linux__)
    // SDL's PipeWire backend turns the game's 6-channel audio into "robotic static"; its PulseAudio
    // backend (pipewire-pulse) downmixes cleanly. Try that first, fall back to the others, and
    // keep a user's own SDL_AUDIO_DRIVER (the environment beats a normal-priority hint). Must be
    // an SDL hint: SDL snapshots the environment when the window starts, so setenv() is too late.
    SDL_SetHint(SDL_HINT_AUDIO_DRIVER, "pulseaudio,pipewire,alsa");
#endif
    config.gpu_plugin = "fh1";
    fm4_static_recomp::ConfigureScriptedInput(config);
    fm4_static_recomp::ApplyBuiltInDefaults(fm4_static_recomp::DefaultStage::kBeforeGpuPlugin);
    // The GPU settings are registered by the plugin, so it is loaded here
    // rather than by the app, and the saved values reach them before the GPU
    // is set up.
    config.graphics =
        rex::system::LoadGpuPlugin(config.gpu_plugin, rex::cvar::GetFlagByName("gpu_backend"));
    if (mode == fm4_static_recomp::ToolMode::kSchema) {
      return;
    }
    fm4_static_recomp::ApplyBuiltInDefaults(fm4_static_recomp::DefaultStage::kAfterGpuPlugin);
    if (graphics_config_->Load()) {
      fm4_static_recomp::ui::ApplySavedGraphicsSettings(*graphics_config_);
    } else {
      REXLOG_ERROR("Graphics settings: cannot read {}", graphics_config_->path().string());
    }
    // Count new guest images, independently of how often the host redraws its UI.
    guest_frame_count_.store(0, std::memory_order_relaxed);
    config.graphics->SetNativeGuestOutputRenderer(
        [](const rex::system::NativeGuestOutputRenderContext& context) {
          if (context.phase == rex::system::NativeGuestOutputPhase::kPresented) {
            guest_frame_count_.fetch_add(1, std::memory_order_relaxed);
          }
          return false;
        });
    fm4_static_recomp::SetBrandAssetArchive(game_data_root() / "Media" / "UI.zip");
    fm4_static_recomp::InstallPixelShaderSwitches();
    fm4_static_recomp::InstallAudioPopFix();
    fm4_static_recomp::InstallAudioCompatibility();
    rex::kernel::xboxkrnl::SetGuestFileOpenObserver([](std::string_view guest_path) {
      fm4_static_recomp::NoteGuestFileOpen(guest_path);
      fm4_static_recomp::LogFileOpen(guest_path);
    });
    if (controls_config_->Load()) {
      controls_ = fm4_static_recomp::input::LoadControls(*controls_config_);
    } else {
      REXLOG_ERROR("Controls: cannot read {}", controls_config_->path().string());
    }
    if (gameplay_config_->Load()) {
      fm4_static_recomp::ui::ApplySavedGameplaySettings(*gameplay_config_);
    } else {
      REXLOG_ERROR("Gameplay settings: cannot read {}", gameplay_config_->path().string());
    }
    if (wheel_config_->Load()) {
      fm4_static_recomp::ApplySavedWheelSettings(*wheel_config_);
    } else {
      REXLOG_ERROR("Wheel settings: cannot read {}", wheel_config_->path().string());
    }
  }

  bool WantsPresentation() const override {
    return fm4_static_recomp::CurrentToolMode() == fm4_static_recomp::ToolMode::kNone;
  }

  bool ConstructRuntime(const rex::PathConfig& paths) override {
    if (fm4_static_recomp::CurrentToolMode() == fm4_static_recomp::ToolMode::kWheelProbe) {
      return RunWheelProbe();
    }
    if (fm4_static_recomp::CurrentToolMode() == fm4_static_recomp::ToolMode::kWheelSchema) {
      const std::filesystem::path path = std::string(REXCVAR_GET(fm4_write_wheel_schema));
      if (fm4_static_recomp::WriteWheelSchema(path)) {
        REXLOG_INFO("Wheel schema written to {}", path.string());
        return true;
      }
      REXLOG_ERROR("Wheel schema: cannot write {}", path.string());
      return false;
    }
    if (fm4_static_recomp::CurrentToolMode() == fm4_static_recomp::ToolMode::kSchema) {
      const std::filesystem::path path = std::string(REXCVAR_GET(fm4_write_graphics_schema));
      if (fm4_static_recomp::ui::WriteGraphicsSchema(path)) {
        REXLOG_INFO("Graphics schema written to {}", path.string());
      } else {
        REXLOG_ERROR("Graphics schema: cannot write {}", path.string());
      }
      return true;
    }
    if (fm4_static_recomp::CurrentToolMode() == fm4_static_recomp::ToolMode::kUiFonts) {
      const std::filesystem::path out_dir = std::string(REXCVAR_GET(fm4_export_ui_fonts));
      std::string error;
      if (fm4_static_recomp::hostui::ExportUiFonts(
              paths.game_data_root / "Media" / "UI" / "Fonts.zip", out_dir, &error)) {
        REXLOG_INFO("UI fonts: exported {} to {}",
                    std::size(fm4_static_recomp::hostui::kUiFontMembers), out_dir.string());
      } else {
        REXLOG_ERROR("UI fonts: {}", error);
      }
      return true;
    }
    if (fm4_static_recomp::CurrentToolMode() == fm4_static_recomp::ToolMode::kNone &&
        !fm4_static_recomp::ApplyGameLanguage()) {
      return false;
    }
    if (!rex::ReXApp::ConstructRuntime(paths)) {
      return false;
    }
    if (fm4_static_recomp::CurrentToolMode() == fm4_static_recomp::ToolMode::kNone &&
        !GameFolderMatchesBuild(paths.game_data_root)) {
      return false;
    }
    if (fm4_static_recomp::CurrentToolMode() == fm4_static_recomp::ToolMode::kNone) {
      fm4_static_recomp::InstallMixerOptions(paths.game_data_root);
    }
    if (fm4_static_recomp::CurrentToolMode() == fm4_static_recomp::ToolMode::kShaderCache) {
      return RunShaderCacheTool();
    }
    return true;
  }

  bool ShouldStartModuleThread() override {
    // Frame replay owns captured guest memory; running the title concurrently
    // can overwrite it while the GPU replays the recorded commands.
    return rex::cvar::GetFlagByName("fh1_frame_replay").empty();
  }

  void LaunchModule() override {
    if (fm4_static_recomp::CurrentToolMode() == fm4_static_recomp::ToolMode::kNone) {
      rex::ReXApp::LaunchModule();
      return;
    }
    app_context().RequestDeferredQuit();
  }

  void OnPostSetup() override {
    fm4_static_recomp::InstallContentPackages(*runtime());
    if (fm4_static_recomp::CurrentToolMode() != fm4_static_recomp::ToolMode::kNone) {
      return;
    }
    if (rex::cvar::GetFlagByName("gpu_backend") == "vulkan" && runtime()->graphics_system()) {
      const auto* const provider = static_cast<const rex::ui::vulkan::VulkanProvider*>(
          runtime()->graphics_system()->provider());
      fm4_static_recomp::ApplyGpuVendorDefaults(provider->vulkan_device()->properties().vendorID);
    }
    if (rex::ui::Window* const window = this->window()) {
      window->SetCursorVisibility(rex::ui::Window::CursorVisibility::kAutoHidden);
      fullscreen_toggle_ = std::make_unique<FullscreenToggle>(*window);
      ultrawide_resize_ = std::make_unique<UltrawideResize>(*window);
      menu_mouse_ = std::make_unique<MenuMouse>(
          *window, [this]() -> std::optional<fm4_static_recomp::input::ContentRect> {
            rex::ui::Presenter* const presenter =
                runtime() && runtime()->graphics_system() ? runtime()->graphics_system()->presenter() : nullptr;
            const auto rect = presenter ? presenter->GetPaintedGuestOutputRectFromUIThread() : std::nullopt;
            if (!rect || rect->width <= 0 || rect->height <= 0) return std::nullopt;
            return fm4_static_recomp::input::ContentRect{float(rect->x), float(rect->y), float(rect->width),
                                                         float(rect->height)};
          });
      if (REXCVAR_GET(fm4_log_keys)) {
        key_log_ = std::make_unique<KeyLog>(*window);
      }
      fm4_static_recomp::ui::LimitFrameRateToDisplay(
          fm4_static_recomp::ui::DisplayRefreshHz(window->GetNativeWindowHandle()));
    }
    fm4_static_recomp::StartCaptureWatcher([this]() -> rex::ui::Presenter* {
      return runtime() && runtime()->graphics_system() ? runtime()->graphics_system()->presenter()
                                                       : nullptr;
    });
    fm4_static_recomp::dev_channel::Start();
    // EXIT TO DESKTOP on the main menu: YES in its box closes the window, as its close button does.
    fm4_static_recomp::main_menu::SetQuit([this] {
      if (rex::ui::Window* const window = this->window()) {
        window->app_context().CallInUIThreadDeferred([this] {
          if (rex::ui::Window* const window = this->window()) window->RequestClose();
        });
      }
    });
    fm4_static_recomp::SetGraphicsPageOpener([this](auto session) {
      if (rex::ui::Window* const window = this->window()) {
        window->app_context().CallInUIThreadDeferred([this, session] { OpenGraphicsPage(session); });
      } else if (session) {
        session->Close();
      }
    });
    // The prompt under the pointer is highlighted (menu_mouse finds it; drawn on the UI thread).
    fm4_static_recomp::menu_mouse::SetPromptHighlightListener(
        [this](std::optional<fm4_static_recomp::input::UiRect> box) {
          if (rex::ui::Window* const window = this->window()) {
            window->app_context().CallInUIThreadDeferred([this, box] { ShowPromptHighlight(box); });
          }
        });
    InstallKeyboard();
    fm4_static_recomp::InitializeCustomMusic();
    if (!REXCVAR_GET(controller_vibration)) {
      rex::cvar::SetFlagByName("pad_rumble_strength", "0");
    }
    SetGuestFrameStats([sampler = fm4_static_recomp::ui::GuestFrameStats{}]() mutable {
      const auto stats = sampler.Sample(guest_frame_count_.load(std::memory_order_relaxed),
                                        std::chrono::steady_clock::now());
      return rex::ui::FrameStats{
          .frame_time_ms = stats.frame_time_ms,
          .fps = stats.fps,
          .frame_count = stats.frame_count,
      };
    });
    if (REXCVAR_GET(fm4_show_fps)) {
      rex::ui::SetBuildLabel(" ");
      if (rex::ui::Window* const window = this->window()) {
        window->app_context().CallInUIThreadDeferred([] {
          rex::ui::TriggerBind("bind_debug_overlay");
        });
      }
    }
    rex::ui::RegisterBind("bind_toggle_fullscreen", "F11", "Toggle fullscreen", [this] {
      if (rex::ui::Window* const window = this->window()) {
        window->SetFullscreen(!window->IsFullscreen());
      }
    });
    // The SDK's pad_chord_game_menu runs the bind of this name.
    rex::ui::RegisterBind("bind_game_menu", "F6", "Toggle the GRAPHICS page", [this] {
      // A START pressed before BACK has already closed the page by itself.
      if (host_ui_ && host_ui_->is_closing()) {
        return;
      }
      if (host_ui_ && host_ui_->is_open()) {
        host_ui_->Leave();
      } else {
        if (!fm4_static_recomp::RequestNativeOptions()) OpenGraphicsPage();
      }
    });
  }

  bool OnWindowCloseRequested() override {
    // ReXApp hard-exits on window close before OnShutdown.
    fm4_static_recomp::input::controller_layout.Finish();
    fm4_static_recomp::input::wheel_layout.Finish();
    return true;
  }

  void OnShutdown() override {
    fm4_static_recomp::StopFastPostRace();
    rex::ui::UnregisterBind("bind_toggle_fullscreen");
    rex::ui::UnregisterBind("bind_game_menu");
    fm4_static_recomp::ShutdownCustomMusic();
    fm4_static_recomp::SetInputTick(nullptr);
    fm4_static_recomp::SetPromptTextSource(nullptr);
    fm4_static_recomp::main_menu::SetQuit(nullptr);
    fm4_static_recomp::SetGraphicsPageOpener(nullptr);
    if (auto* const input_system =
            runtime() ? static_cast<rex::input::InputSystem*>(runtime()->input_system()) : nullptr) {
      input_system->SetKeyboardStateFilter(nullptr);
      input_system->SetPadStateFilter(nullptr);
    }
    quick_restart_screen_.reset();
    host_ui_.reset();
    fullscreen_toggle_.reset();
    ultrawide_resize_.reset();
    fm4_static_recomp::menu_mouse::SetPromptHighlightListener(nullptr);
    prompt_highlight_.reset();
    menu_mouse_.reset();
    key_log_.reset();
  }

  // A registered dialog, even one with nothing to draw, moves presentation to
  // the UI thread, which repaints at the display rate on top of every guest
  // frame: ~290 presents of 120 frames, and a present held back (an external
  // frame limiter) no longer throttles the guest.
  std::unique_ptr<rex::ui::AchievementNotificationDialog> CreateAchievementNotificationDialog()
      override {
    return nullptr;
  }

 private:
  inline static std::atomic<uint64_t> guest_frame_count_{0};

  // The game code is recompiled from one code image's default.xex; the other image's would
  // run against it, so a game folder of another release is refused before the game starts.
  static bool GameFolderMatchesBuild(const std::filesystem::path& game_root) {
    const auto mismatch = fm4_static_recomp::CodeImageMismatch(
        fm4_static_recomp::FileSha256(game_root / "default.xex"), fm4_guest::kCodeImage,
        fm4_guest::kReleases);
    if (!mismatch) {
      return true;
    }
    REXLOG_ERROR("{}", *mismatch);
    rex::ShowSimpleMessageBox(rex::SimpleMessageBoxType::Error, *mismatch);
    return false;
  }

  void RaceSettingsBack(uint16_t buttons, uint32_t& held) {
    if (buttons & rex::input::X_INPUT_GAMEPAD_BACK) {
      held = fm4_static_recomp::QuickRaceTrackScene();
      return;
    }
    if (!held) return;
    const auto scene = held;
    held = 0;
    // The SDK masks both buttons of BACK+START and queues its bind before this release.
    app_context().CallInUIThreadDeferred([this, scene] {
      if (host_ui_ && (host_ui_->is_open() || host_ui_->is_closing())) return;
      fm4_static_recomp::RequestRaceSettings(scene);
    });
  }

  // The keyboard's bindings follow the input context each tick, and its
  // steering, pedals and look are smoothed while driving.
  void InstallKeyboard() {
    namespace input = fm4_static_recomp::input;
    auto* const input_system = static_cast<rex::input::InputSystem*>(runtime()->input_system());
    binding_switcher_ = std::make_unique<input::BindingSwitcher>(controls_);
    // Before the main loop's first tick, so the driver never reads its own keybind_* defaults.
    binding_switcher_->Update(input::InputContext::kMenu);
    // The driver's own default allows mouse look, which would hide the cursor in the
    // start menus until the first tick.
    rex::input::mnk::SetMouseLookActive(false);
    input::ApplyMouseLook(controls_.mouse_look);
    prompt_swap_ = CreatePromptSwap(controls_);
    // Never call the input system while holding controls_mutex_: it runs the keyboard filter
    // under its own device lock.
    fm4_static_recomp::SetInputTick([this, input_system] {
      const input::InputContext context = input::CurrentInputContext();
      rex::input::mnk::SetMouseLookActive(context == input::InputContext::kDriving &&
                                          !fm4_static_recomp::menu_mouse::RewindUp());
      // The keyboard is a synthetic device; a pad that has not moved never takes over.
      const auto device = input_system ? input_system->ActiveDevice(0) : std::nullopt;
      const bool keyboard = fm4_static_recomp::NativeOptionsOpen()
                                ? fm4_static_recomp::NativeOptionsKeyboard()
                                : device && device->synthetic;
      keyboard_prompts_.store(keyboard, std::memory_order_relaxed);
      fm4_static_recomp::main_menu::SetPadPrompts(!keyboard);
      const std::lock_guard lock(controls_mutex_);
      binding_switcher_->Update(context);
      if (input_system && prompt_swap_) {
        prompt_swap_->Update(keyboard, context, input::MouseLast(),
                             fm4_static_recomp::menu_mouse::TitleScreenUp(),
                             fm4_static_recomp::AdvancedCameraUp());
      }
    });
    fm4_static_recomp::SetPromptTextSource(
        [this](uint16_t key, std::u16string_view text) -> std::optional<std::u16string> {
          // The title screen with the mouse in use: a click starts the game (menu_mouse).
          if (input::MouseLast() && text == u"Press A to start the game.") return u"Click to start the game.";
          if (!keyboard_prompts_.load(std::memory_order_relaxed)) {
            return std::nullopt;
          }
          const std::lock_guard lock(controls_mutex_);
          return input::KeyboardText(key, text, controls_);
        });
    if (!input_system) {
      return;
    }
    ramp_rates_ = controls_.ramp;
    input_system->SetKeyboardStateFilter(
        [this, ramp = input::KeyboardRamp(controls_.ramp),
         last = std::chrono::steady_clock::now(),
         gate = fm4_static_recomp::menu_mouse::FocusBackGate{},
         race_back = uint32_t(0), back_is_ok = false](uint32_t user_index, rex::input::X_INPUT_GAMEPAD& pad) mutable {
          if (user_index != 0) {
            return;
          }
          const auto now = std::chrono::steady_clock::now();
          const double elapsed = std::chrono::duration<double>(now - last).count();
          last = now;
          {
            const std::lock_guard lock(ramp_mutex_);
            ramp.SetRates(ramp_rates_);
          }
          ramp.Apply(pad, elapsed, input::CurrentInputContext() == input::InputContext::kDriving,
                     rex::input::mnk::IsHoldLookEngaged());
          if (input::CurrentInputContext() == input::InputContext::kMenu && !fm4_static_recomp::NativeOptionsOpen()) {
            fm4_static_recomp::menu_mouse::GateFocusBack(gate, pad, rex::input::X_INPUT_GAMEPAD_B);
            fm4_static_recomp::menu_mouse::AutovistaSticks(pad, elapsed);
            const uint32_t taps = input::MenuWheelTaps().Buttons(elapsed);
            pad.buttons = uint16_t(pad.buttons | (taps & 0xFFFF));
            RaceSettingsBack(pad.buttons, race_back);
            if (taps & input::kLeftTriggerBit) pad.left_trigger = 255;
            if (taps & input::kRightTriggerBit) pad.right_trigger = 255;
            // Esc or a right click on a message box that only has OK: OK. The press stays the box's until
            // let go (still held when the box has closed, it would go back on the screen under it).
            constexpr uint16_t kA = rex::input::X_INPUT_GAMEPAD_A, kB = rex::input::X_INPUT_GAMEPAD_B;
            if (!(pad.buttons & kB)) {
              if (back_is_ok) fm4_static_recomp::menu_mouse::DialogAnswered();
              back_is_ok = false;
            } else if (back_is_ok || fm4_static_recomp::menu_mouse::DialogTakesOnlyOk()) {
              const bool box = fm4_static_recomp::menu_mouse::DialogTakesOnlyOk();
              back_is_ok = true;
              pad.buttons = uint16_t((pad.buttons & ~kB) | (box ? kA : 0));
            }
          } else if (fm4_static_recomp::menu_mouse::RewindUp()) {
            pad.buttons = uint16_t(pad.buttons | input::MenuWheelTaps().Buttons(elapsed));
          } else {
            input::MenuWheelTaps().Clear();
            fm4_static_recomp::menu_mouse::Reset();
          }
        });
    // D-PAD STEERING: the game leaves the pad's D-pad up/down unused while driving; the
    // telemetry they are kept on (Fm4DpadSteeringTelemetry) is for the keyboard alone. And
    // QUICK RESTART, which reads its button from the pad and presses through it.
    input_system->SetPadStateFilter(
        [this, quick = QuickRestartState(), last_buttons = uint16_t(0),
         race_back = uint32_t(0), gate = fm4_static_recomp::menu_mouse::FocusBackGate{}](
            uint32_t user_index, rex::input::X_INPUT_GAMEPAD& pad) mutable {
          if (user_index != 0) {
            return;
          }
          const bool pressed = (pad.buttons & ~last_buttons) != 0;
          const bool stick = std::abs(int(pad.thumb_lx)) > 16384 || std::abs(int(pad.thumb_ly)) > 16384;
          if (pressed || stick) input::SetMouseLast(false);
          last_buttons = pad.buttons;
          if (input::CurrentInputContext() == input::InputContext::kMenu && !fm4_static_recomp::NativeOptionsOpen()) {
            fm4_static_recomp::menu_mouse::GateFocusBack(gate, pad);
            RaceSettingsBack(pad.buttons, race_back);
          }
          const bool driving = input::CurrentInputContext() == input::InputContext::kDriving;
          if (input::DpadSteering() && driving) {
            pad.buttons = uint16_t(pad.buttons & ~(rex::input::X_INPUT_GAMEPAD_DPAD_UP |
                                                   rex::input::X_INPUT_GAMEPAD_DPAD_DOWN));
          }
          // The title screen passed with A on the first pad, as the player would press it; the main menu
          // keeps the pad's B, and its BACK button asks to exit to the desktop (main_menu.h).
          fm4_static_recomp::main_menu::FilterPad(pad);
          UpdateQuickRestart(quick, driving, pad);
        });
  }

  struct QuickRestartState {
    fm4_static_recomp::QuickRestart machine;
    bool direct = false;         // RequestPauseMenuRestart asked
    bool start = false;          // RequestPreRaceStart asked
    bool short_start = false;    // the short start sequence is set (SetQuickStartSequence)
    double trigger_seen = -1e9;  // the button last seen down, on any of the player's pads
  };

  // QUICK RESTART, on each read of one of the player's pads (the filter runs once per pad): the
  // button (D-pad left or right) is read from them, and START, B or A pressed into them. The
  // GAMEPLAY page can switch it, change its button or its trigger at any time.
  void UpdateQuickRestart(QuickRestartState& state, bool driving, rex::input::X_INPUT_GAMEPAD& pad) {
    fm4_static_recomp::QuickRestart& quick = state.machine;
    const uint16_t trigger = fm4_static_recomp::ConfiguredQuickRestartButton();
    quick.set_trigger(trigger);
    quick.set_tap(fm4_static_recomp::QuickRestartTap());
    // AUTO RESTART ON DIRTY LAP goes with QUICK RESTART: only while it is on.
    using fm4_static_recomp::AutoRestart;
    const AutoRestart auto_restart =
        trigger != 0 ? fm4_static_recomp::ConfiguredAutoRestart() : AutoRestart::kOff;
    quick.set_auto(auto_restart != AutoRestart::kOff);
    const double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    // The full intro again for normal starts: put back at the next pre-race screen, before its
    // START RACE, never during the restarted race. Put back once that race's start sequence has
    // ended on the short values, the game never lets START pause it again.
    // In the front-end menus (no race menu scene, no race view) too: a race started from them keeps its intro.
    if (state.short_start && !quick.running() && !fm4_static_recomp::RaceViewActive() &&
        (fm4_static_recomp::PreRaceScreenUp() || !fm4_static_recomp::RaceMenuSceneUp())) {
      state.short_start = false;
      fm4_static_recomp::SetQuickStartSequence(false);
    }
    if (!quick.enabled() && !quick.running()) {
      return;
    }
    // Held on any pad: a second pad of the player's, read in turn, does not let go of it.
    if (pad.buttons & trigger) state.trigger_seen = seconds;
    const uint16_t held = seconds - state.trigger_seen < 0.05 ? trigger : 0;
    // Only the race itself: not under the PC OPTIONS page.
    const bool racing = driving && !(host_ui_ && host_ui_->is_open());
    const bool was_running = quick.running();
    const bool was_holding = quick.holding();
    pad.buttons = uint16_t(pad.buttons | quick.Update({
                                             seconds,
                                             racing,
                                             fm4_static_recomp::RaceViewActive(),
                                             fm4_static_recomp::RaceCountdownActive(),
                                             held,
                                             fm4_static_recomp::PauseMenuRestartDone(),
                                             fm4_static_recomp::PreRaceScreenStuck(),
                                             fm4_static_recomp::RaceMenuWaiting(),
                                             auto_restart != AutoRestart::kOff && driving &&
                                                 fm4_static_recomp::PlayerLapDirty(
                                                     auto_restart != AutoRestart::kRaces,
                                                     auto_restart != AutoRestart::kHotLap),
                                         }));
    // While it runs (and until let go), the button is not the game's: held into the pause menu or the pre-race
    // screen it would move their focus.
    if (quick.running() || quick.releasing()) pad.buttons = uint16_t(pad.buttons & ~trigger);
    if (quick.wants_start() != state.start) {
      state.start = quick.wants_start();
      fm4_static_recomp::RequestPreRaceStart(state.start);
    }
    if (quick.wants_direct() != state.direct) {
      state.direct = quick.wants_direct();
      fm4_static_recomp::RequestPauseMenuRestart(state.direct);
    }
    // The screen fades to black over the hold, so it is black before the pause menu opens; let
    // go early (HOLD) and it fades straight back.
    if (quick.holding() && !was_holding) SetQuickRestartScreen(true, quick.fade_seconds());
    if (was_holding && !quick.holding() && !quick.running()) SetQuickRestartScreen(false);
    if (quick.running() == was_running) {
      return;
    }
    REXLOG_INFO("Quick restart {}", quick.running() ? "started" : "finished");
    // The restart gets the short start sequence; normal starts keep the full intro (see above).
    if (quick.running()) {
      SetQuickRestartScreen(true, 0.25, true);
      state.short_start = fm4_static_recomp::SetQuickStartSequence(true);
      if (!state.short_start) {
        REXLOG_WARN("Quick restart: start sequence values are not the disc's; full intro kept");
      }
    } else {
      SetQuickRestartScreen(false);
    }
  }

  // QUICK RESTART's screen: black fading in over fade seconds, and with loading the game's
  // loading screen fading in over it; off, it fades out quickly as the race comes back.
  void SetQuickRestartScreen(bool on, double fade = 0.0, bool loading = false) {
    rex::ui::Window* const window = this->window();
    if (!window) return;
    window->app_context().CallInUIThreadDeferred([this, on, fade, loading] {
      if (!quick_restart_screen_) {
        rex::ui::Presenter* const presenter =
            runtime() && runtime()->graphics_system() ? runtime()->graphics_system()->presenter()
                                                      : nullptr;
        if (!presenter || !immediate_drawer()) return;
        quick_restart_screen_ = std::make_unique<fm4_static_recomp::ui::QuickRestartScreen>(
            *presenter, *immediate_drawer(), game_data_root());
      }
      if (!on) {
        quick_restart_screen_->Hide(0.0, 0.15);
      } else if (loading) {
        quick_restart_screen_->ShowLoading(fade);
      } else {
        quick_restart_screen_->Show(fade);
      }
    });
  }

  // The keys the KEYBOARD tab saved, at once: the keyboard driver's binds
  // at the next tick, the keycaps, the button texts, the ramp times and the menu's own keys.
  bool ApplyControls() {
    namespace input = fm4_static_recomp::input;
    if (!controls_config_->Load()) {
      REXLOG_ERROR("Controls: cannot read {}", controls_config_->path().string());
      return false;
    }
    input::Controls controls = input::LoadControls(*controls_config_);
    std::unique_ptr<input::PromptSwap> swap = CreatePromptSwap(controls);
    {
      const std::lock_guard lock(ramp_mutex_);
      ramp_rates_ = controls.ramp;
    }
    input::ApplyMouseLook(controls.mouse_look);
    {
      const std::lock_guard lock(controls_mutex_);
      // The old keycaps stay registered with the texture cache until taken back.
      if (prompt_swap_) {
        prompt_swap_->Update(false, input::CurrentInputContext());
      }
      controls_ = std::move(controls);
      binding_switcher_ = std::make_unique<input::BindingSwitcher>(controls_);
      prompt_swap_ = std::move(swap);
    }
    if (host_ui_) {
      host_ui_->SetMenuKeys(CurrentMenuKeys());
    }
    REXLOG_INFO("Controls: applied {}", controls_config_->path().string());
    return true;
  }

  fm4_static_recomp::hostui::MenuKeys CurrentMenuKeys() const {
    using fm4_static_recomp::input::PadControl;
    const auto& menu = controls_.menu.keys;
    return {.up = menu[size_t(PadControl::kDpadUp)],
            .down = menu[size_t(PadControl::kDpadDown)],
            .left = menu[size_t(PadControl::kDpadLeft)],
            .right = menu[size_t(PadControl::kDpadRight)],
            .accept = menu[size_t(PadControl::kA)],
            .back = menu[size_t(PadControl::kB)],
            .apply = menu[size_t(PadControl::kY)],
            .clear = menu[size_t(PadControl::kX)],
            .previous_tab = menu[size_t(PadControl::kLeftShoulder)],
            .next_tab = menu[size_t(PadControl::kRightShoulder)]};
  }

  // The keycaps for the game's button icons, from its own icons and font.
  std::unique_ptr<fm4_static_recomp::input::PromptSwap> CreatePromptSwap(
      const fm4_static_recomp::input::Controls& controls) {
    namespace hostui = fm4_static_recomp::hostui;
    const auto ui_root = game_data_root() / "Media" / "UI";
    const auto textures = hostui::UiArchive::Open(ui_root / "Textures.zip");
    const auto fonts = hostui::UiArchive::Open(ui_root / "Fonts.zip");
    // The help bar's font (fontmap.xml: B_Swiss_721_Medium).
    const auto font_data = fonts ? fonts->Read("b_vector_aa.dt") : std::nullopt;
    const auto font = font_data ? hostui::VectorFont::Parse(*font_data) : std::nullopt;
    if (!textures || !font) {
      REXLOG_WARN("Prompt icons: cannot read Textures.zip or Fonts.zip; keeping the pad icons");
      return nullptr;
    }
    const auto started = std::chrono::steady_clock::now();
    auto icons = fm4_static_recomp::input::LoadPromptTextures(*textures);
    const size_t count = icons.size();
    auto swap = std::make_unique<fm4_static_recomp::input::PromptSwap>(std::move(icons), *font,
                                                                       controls);
    REXLOG_INFO("Prompt icons: {} of {} icons, keycaps drawn in {} ms", count,
                fm4_static_recomp::input::kPromptTextureNames.size(),
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - started)
                    .count());
    return swap;
  }

  // The launcher's wheel set-up reads the lines and ends the probe by closing stdin.
  static bool RunWheelProbe() {
    static std::atomic<bool> stdin_open{true};
    std::thread([] {
      while (std::getchar() != EOF) {
      }
      stdin_open.store(false);
    }).detach();
    return rex::input::sdl::RunJoystickProbe(stdout, [] { return stdin_open.load(); }) == 0;
  }

  // Returning false makes the process exit with a failure code.
  bool RunShaderCacheTool() {
    namespace shader_cache = fm4_static_recomp::shader_cache;
    const std::span<const uint8_t> image(
        runtime()->memory()->TranslateVirtual<const uint8_t*>(PPCImageConfig.image_base),
        PPCImageConfig.image_size);
    size_t files = 0;
    std::string error;
    const auto scanned = shader_cache::ScanDisc(game_data_root(), image, &error, &files);
    if (!scanned) {
      REXLOG_ERROR("Shader cache: {}", error);
      return false;
    }
    const std::vector<shader_cache::DiscShader>& shaders = *scanned;
    const size_t pixel = size_t(std::count_if(shaders.begin(), shaders.end(),
                                              [](const auto& shader) { return shader.pixel; }));
    REXLOG_INFO("Disc shaders: {} distinct ({} vertex, {} pixel) from {} files", shaders.size(),
                shaders.size() - pixel, pixel, files);
    const std::string dump = REXCVAR_GET(fm4_dump_disc_shaders);
    if (!dump.empty() && !shader_cache::WriteDump(shaders, dump)) {
      REXLOG_ERROR("Disc shaders: cannot write the dump to {}", dump);
      return false;
    }
    const std::string shareable = REXCVAR_GET(fm4_build_shader_cache);
    if (shareable.empty()) {
      return true;
    }
    const auto result = shader_cache::WriteShaderCache(
        shaders, std::string(REXCVAR_GET(fm4_shader_list_dir)), shareable, &error);
    if (!result) {
      REXLOG_ERROR("Shader cache: {}", error);
      return false;
    }
    if (!result->shaders_written && !result->pipelines_added && !result->pipelines_skipped) {
      REXLOG_INFO("Shader cache: already complete, nothing to add ({} of {} shaders, {} not on the "
                  "disc; {} pipelines)",
                  result->shaders_needed - result->shaders_missing, result->shaders_needed,
                  result->shaders_missing, result->pipelines_listed);
      return true;
    }
    const std::string pipelines =
        result->cache_version
            ? fmt::format("pipelines skipped: list version {:08X}, cache version {:08X}",
                          result->list_version, result->cache_version)
        : result->pipelines_skipped
            ? fmt::format("pipelines skipped: list version {:08X}, tool {:08X}",
                          result->list_version, shader_cache::kPipelineStorageVersion)
            : fmt::format("{} of {} pipelines added", result->pipelines_added,
                          result->pipelines_listed);
    REXLOG_INFO("Shader cache: {} of {} shaders ({} not on the disc), {}", result->shaders_written,
                result->shaders_needed, result->shaders_missing, pipelines);
    return true;
  }

  void ShowPromptHighlight(std::optional<fm4_static_recomp::input::UiRect> box) {
    if (!menu_mouse_) return;
    const auto camera = fm4_static_recomp::menu_mouse::CameraView();
    const bool rewind = fm4_static_recomp::menu_mouse::RewindUp();
    if (!fm4_static_recomp::menu_mouse::CameraHeld()) menu_mouse_->ReleaseCamera();
    if (!prompt_highlight_) {
      if (!box && !camera && !rewind) return;
      rex::ui::Presenter* const presenter =
          runtime() && runtime()->graphics_system() ? runtime()->graphics_system()->presenter() : nullptr;
      if (!presenter || !immediate_drawer()) return;
      prompt_highlight_ = std::make_unique<fm4_static_recomp::ui::PromptHighlight>(
          app_context(), *presenter, *immediate_drawer());
    }
    prompt_highlight_->Show(box, camera, rewind);
  }

  void OpenGraphicsPage(std::shared_ptr<fm4_static_recomp::hostui::NativeSession> session = {}) {
    if (host_ui_) host_ui_->CloseDetachedNativeMenu();
    if (session && (!session->alive() || session->closing())) return;
    if (!session && fm4_static_recomp::NativeOptionsOpen()) return;
    if (host_ui_ && (host_ui_->is_open() || host_ui_->is_closing())) {
      if (session) session->Close();
      return;
    }
    rex::ui::Presenter* const presenter =
        runtime() && runtime()->graphics_system() ? runtime()->graphics_system()->presenter()
                                                  : nullptr;
    if (!presenter || !immediate_drawer() || !window() || !graphics_config_) {
      REXLOG_WARN("Graphics page: presentation is not ready");
      if (session) session->Close();
      return;
    }
    if (!host_ui_) {
      host_ui_ = std::make_unique<fm4_static_recomp::hostui::HostUi>(
          *this, *presenter, *immediate_drawer(), *window(),
          static_cast<rex::input::InputSystem*>(runtime()->input_system()), game_data_root(),
          CurrentMenuKeys());
      // The game's own menu sounds, played through its UI.
      host_ui_->set_sound([](fm4_static_recomp::hostui::MenuSound sound) {
        using fm4_static_recomp::hostui::MenuSound;
        uint32_t id = 0;
        switch (sound) {
          case MenuSound::kMove: id = fm4_guest::kUiSoundMove; break;
          case MenuSound::kChange: id = fm4_guest::kUiSoundSpinner; break;
          case MenuSound::kEnd: id = fm4_guest::kUiSoundSpinnerEnd; break;
          case MenuSound::kSlideUp: id = fm4_guest::kUiSoundSliderUp; break;
          case MenuSound::kSlideDown: id = fm4_guest::kUiSoundSliderDown; break;
          case MenuSound::kSlideEnd: id = fm4_guest::kUiSoundSliderEnd; break;
          case MenuSound::kTabLeft: id = fm4_guest::kUiSoundTabLeft; break;
          case MenuSound::kTabRight: id = fm4_guest::kUiSoundTabRight; break;
          case MenuSound::kAccept: id = fm4_guest::kUiSoundAccept; break;
          case MenuSound::kBack: id = fm4_guest::kUiSoundCancel; break;
          case MenuSound::kError: id = fm4_guest::kUiSoundError; break;
        }
        if (id) fm4_static_recomp::PlayUiSound(id);
      });
    }
    if (session && session->race_settings) {
      if (!host_ui_->Open({{"RACE SETTINGS", [this] {
                              return fm4_static_recomp::ui::CreateRaceSettingsPage(*gameplay_config_);
                            }}}, 0, session)) session->Close();
      return;
    }
    fm4_static_recomp::ui::GraphicsPageServices services;
    services.is_fullscreen = [this] {
      return window() && window()->IsFullscreen();
    };
    services.set_fullscreen = [this](bool fs) {
      if (auto* const window = this->window()) {
        window->SetFullscreen(fs);
      }
    };
    services.display_refresh_hz = [hz = fm4_static_recomp::ui::DisplayRefreshHz(
                                       window()->GetNativeWindowHandle())] { return hz; };
    services.draw_resolution_scale = [this]() -> uint32_t {
      auto* graphics = runtime() ? runtime()->graphics_system() : nullptr;
      return graphics ? graphics->draw_resolution_scale() : 0;
    };
    services.output_size = [this]() -> std::optional<std::pair<uint32_t, uint32_t>> {
      const uint32_t width = window() ? window()->GetActualPhysicalWidth() : 0;
      const uint32_t height = window() ? window()->GetActualPhysicalHeight() : 0;
      if (!width || !height) {
        return std::nullopt;
      }
      return std::pair{width, height};
    };
    services.upscalers = [presenter] { return presenter->GetUpscalers(); };
    namespace ui = fm4_static_recomp::ui;
    std::vector<fm4_static_recomp::hostui::MenuTab> tabs = {
        {"GRAPHICS",
         [this, services] { return ui::CreateGraphicsPage(*graphics_config_, services); }},
        {"KEYBOARD", [this] {
           ui::ControlsPageServices keys;
           keys.controller_layout = [] { return fm4_static_recomp::input::ControllerLayout(); };
           keys.apply = [this] { return ApplyControls(); };
           return ui::CreateControlsPage(*controls_config_, std::move(keys));
         }},
        {"MOUSE", [this] {
           ui::ControlsPageServices mouse;
           mouse.apply = [this] { return ApplyControls(); };
           return ui::CreateMousePage(*controls_config_, std::move(mouse));
         }},
        {"GAMEPLAY", [this] { return ui::CreateGameplayPage(*gameplay_config_); }}};
    if (REXCVAR_GET(wheel_enabled)) {
      tabs.push_back({"WHEEL", [this] { return ui::CreateWheelPage(*wheel_config_); }});
    }
    if (REXCVAR_GET(fm4_dev_tools)) {
      tabs.push_back({"DEV TOOLS", [] {
                        ui::DevToolsServices dev;
                        dev.camera = [](const std::string& command, std::string* reply) {
                          return fm4_static_recomp::free_camera::Command(command, reply);
                        };
                        dev.camera_speed = [] { return fm4_static_recomp::free_camera::Speed(); };
                        dev.set_camera_speed = [](double speed) { fm4_static_recomp::free_camera::SetSpeed(speed); };
                        dev.copy_to_clipboard = [](const std::string& text) { return CopyToClipboard(text); };
                        dev.channel_listening = [] { return fm4_static_recomp::dev_channel::Listening(); };
                        return ui::CreateDevToolsPage(std::move(dev));
                      }});
    }
    if (fm4_static_recomp::menu_mouse::CameraHeld()) fm4_static_recomp::menu_mouse::Reset();
    if (!host_ui_->Open(std::move(tabs), 0, session) && session) session->Close();
  }

  std::unique_ptr<fm4_static_recomp::config::HostConfig> graphics_config_;
  std::unique_ptr<fm4_static_recomp::config::HostConfig> controls_config_;
  std::unique_ptr<fm4_static_recomp::config::HostConfig> gameplay_config_;
  std::unique_ptr<fm4_static_recomp::config::HostConfig> wheel_config_;
  // The keyboard filter's ramp times, apart from controls_mutex_: the filter runs under the
  // input system's device lock.
  std::mutex ramp_mutex_;
  fm4_static_recomp::input::RampRates ramp_rates_{};
  // Guards the three below: the input tick and the button texts read them on guest threads,
  // the KEYBOARD tab replaces them on the UI thread.
  mutable std::mutex controls_mutex_;
  fm4_static_recomp::input::Controls controls_ = fm4_static_recomp::input::DefaultControls();
  std::unique_ptr<fm4_static_recomp::input::BindingSwitcher> binding_switcher_;
  std::unique_ptr<fm4_static_recomp::input::PromptSwap> prompt_swap_;
  std::atomic<bool> keyboard_prompts_{false};
  std::unique_ptr<fm4_static_recomp::hostui::HostUi> host_ui_;
  std::unique_ptr<fm4_static_recomp::ui::QuickRestartScreen> quick_restart_screen_;
  std::unique_ptr<FullscreenToggle> fullscreen_toggle_;
  std::unique_ptr<UltrawideResize> ultrawide_resize_;
  std::unique_ptr<fm4_static_recomp::ui::PromptHighlight> prompt_highlight_;
  std::unique_ptr<MenuMouse> menu_mouse_;
  std::unique_ptr<KeyLog> key_log_;
};
