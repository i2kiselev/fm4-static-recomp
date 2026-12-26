// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "input/controller_layout.h"

#include <array>
#include <atomic>
#include <charconv>
#include <format>

#include "code_image_check.h"
#include "config/host_config.h"

namespace fm4_static_recomp::input {
namespace {

enum Action : uint8_t {
  kNone,
  kGas,
  kBrake,
  kHandbrake,
  kShiftUp,
  kShiftDown,
  kClutch,
  kRewind,
  kLookStraightBack,
  kLookForward,
  kLookBack,
  kLookLeft,
  kLookRight,
  kHeatDamage,
  kTelemetry,
};

// The table's columns this layout sets; the left stick (steering), BACK and START are the
// same in every layout.
constexpr std::array<PadControl, 17> kColumns = {
    PadControl::kRStickUp,     PadControl::kRStickDown,    PadControl::kRStickLeft,
    PadControl::kRStickRight,  PadControl::kRStickPress,   PadControl::kDpadUp,
    PadControl::kDpadDown,     PadControl::kDpadLeft,      PadControl::kDpadRight,
    PadControl::kA,            PadControl::kB,             PadControl::kX,
    PadControl::kY,            PadControl::kLeftShoulder,  PadControl::kRightShoulder,
    PadControl::kLeftTrigger,  PadControl::kRightTrigger};

constexpr std::array<std::array<Action, kColumns.size()>, kControllerLayoutCount> kLayouts = {{
    {{kLookForward, kLookBack, kLookLeft, kLookRight, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kHandbrake, kShiftUp, kShiftDown, kRewind, kClutch, kLookStraightBack, kBrake, kGas}},
    {{kLookForward, kLookBack, kLookLeft, kLookRight, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kShiftDown, kHandbrake, kShiftUp, kRewind, kClutch, kLookStraightBack, kBrake, kGas}},
    {{kLookForward, kLookBack, kLookLeft, kLookRight, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kShiftDown, kShiftUp, kHandbrake, kRewind, kClutch, kLookStraightBack, kBrake, kGas}},
    {{kLookForward, kLookBack, kLookLeft, kLookRight, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kHandbrake, kRewind, kShiftDown, kShiftUp, kClutch, kLookStraightBack, kBrake, kGas}},
    {{kLookForward, kLookBack, kLookLeft, kLookRight, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kHandbrake, kShiftDown, kRewind, kShiftUp, kClutch, kLookStraightBack, kBrake, kGas}},
    {{kLookForward, kLookBack, kLookLeft, kLookRight, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kClutch, kHandbrake, kRewind, kLookStraightBack, kShiftDown, kShiftUp, kBrake, kGas}},
    {{kLookForward, kLookBack, kLookLeft, kLookRight, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kLookStraightBack, kHandbrake, kRewind, kClutch, kShiftDown, kShiftUp, kBrake, kGas}},
    {{kLookForward, kLookBack, kLookLeft, kLookRight, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kGas, kHandbrake, kBrake, kRewind, kClutch, kLookStraightBack, kShiftDown, kShiftUp}},
    {{kLookForward, kLookBack, kLookLeft, kLookRight, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kGas, kBrake, kHandbrake, kRewind, kShiftDown, kShiftUp, kClutch, kLookStraightBack}},
    {{kClutch, kHandbrake, kNone, kNone, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kLookBack, kLookRight, kLookLeft, kRewind, kShiftDown, kShiftUp, kBrake, kGas}},
    {{kShiftDown, kShiftUp, kNone, kNone, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kLookBack, kLookRight, kLookLeft, kRewind, kClutch, kHandbrake, kBrake, kGas}},
    {{kGas, kBrake, kNone, kNone, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kLookBack, kLookRight, kLookLeft, kRewind, kShiftDown, kShiftUp, kClutch, kHandbrake}},
    {{kLookForward, kLookBack, kLookLeft, kLookRight, kHeatDamage, kTelemetry, kTelemetry, kNone, kNone, kHandbrake, kShiftUp, kShiftDown, kRewind, kLookStraightBack, kClutch, kGas, kBrake}},
}};

std::mutex g_layout_mutex;
PadLayout g_layout;
std::atomic<bool> g_dpad_steering{false};

std::string_view Label(Action action, PadControl control) {
  switch (action) {
    case kNone:
      return {};
    case kGas:
      return "Throttle";
    case kBrake:
      return "Brake";
    case kHandbrake:
      return "Handbrake";
    case kShiftUp:
      return "Gear up";
    case kShiftDown:
      return "Gear down";
    case kClutch:
      return "Clutch";
    case kRewind:
      return "Rewind";
    case kLookStraightBack:
      return "Look straight back";
    case kLookForward:
      return "Look forward";
    case kLookBack:
      return "Look back";
    case kLookLeft:
      return "Look left";
    case kLookRight:
      return "Look right";
    case kHeatDamage:
      return "Heat and damage";
    case kTelemetry:
      return control == PadControl::kDpadDown ? "Telemetry down" : "Telemetry up";
  }
  return {};
}

}  // namespace

LayoutRecord wheel_layout(1);
LayoutRecord controller_layout(0);

void LayoutRecord::Open(std::string_view guest_path) {
  constexpr std::string_view suffix = ":\\ForzaProfile";
  if (guest_path.size() != 16 + suffix.size() || !guest_path.ends_with(suffix)) return;
  uint64_t xuid;
  const auto end = guest_path.data() + 16;
  const auto result = std::from_chars(guest_path.data(), end, xuid, 16);
  if (result.ec != std::errc{} || result.ptr != end) return;
  std::lock_guard lock(mutex_);
  opened_ = xuid;
}

void LayoutRecord::Apply(const std::filesystem::path& user, uint64_t xuid, uint32_t player,
                         uint32_t device, PadLayout layout) {
  if (player != 0 || device != device_ || layout.id >= (device == 0 ? kControllerLayoutCount : 5)) return;
  std::lock_guard lock(mutex_);
  if (opened_ != xuid || !xuid) return;
  opened_ = 0;
  const auto id = std::format("{:016X}", xuid);
  const auto save = user / id / "4D530910/00000001/ForzaProfile/ForzaProfile";
  const auto hash = FileSha256(save);
  // A changed layout follows the profile write. An unchanged file cannot confirm a change.
  if (hash.empty() || (save == save_ && hash == hash_)) return;
  owner_ = xuid;
  save_ = save;
  hint_ = user / (device == 0 ? "controller-layout" : "wheel-layout") / (id + ".txt");
  actions_ = std::format("{} ", layout.id);
  if (device == 0) actions_ += layout.dpad_steering ? "1 " : "0 ";
  actions_ += std::format("{} {} {} {} ", int(layout.swap_gears), int(layout.swap_clutch),
                          int(layout.swap_camera), int(layout.rewind_on_back));
  hash_ = hash;
  config::WriteAtomically(hint_, actions_ + hash_);
}

void LayoutRecord::Finish() {
  std::lock_guard lock(mutex_);
  // Later autosaves can change the profile without rebuilding its controls.
  if (actions_.empty() || opened_ != owner_) return;
  opened_ = 0;
  const auto hash = FileSha256(save_);
  if (!hash.empty() && hash != hash_) config::WriteAtomically(hint_, actions_ + hash);
}

void SetControllerLayout(PadLayout layout) {
  std::lock_guard lock(g_layout_mutex);
  g_layout = layout;
}

PadLayout ControllerLayout() {
  std::lock_guard lock(g_layout_mutex);
  return g_layout;
}

void SetDpadSteering(bool on) { g_dpad_steering.store(on, std::memory_order_relaxed); }

bool DpadSteering() { return g_dpad_steering.load(std::memory_order_relaxed); }

std::string_view DrivingAction(PadLayout layout, PadControl control) {
  const auto back = layout.swap_camera ? "Look straight back" : "Camera";
  switch (control) {
    case PadControl::kLStickLeft:
      return "Steer left";
    case PadControl::kLStickRight:
      return "Steer right";
    case PadControl::kDpadLeft:
      return layout.dpad_steering ? "Steer left" : "Prev. page";
    case PadControl::kDpadRight:
      return layout.dpad_steering ? "Steer right" : "Next page";
    case PadControl::kBack:
      return layout.rewind_on_back ? "Rewind" : back;
    case PadControl::kStart:
      return "Pause";
    default:
      break;
  }
  const auto& actions = kLayouts[layout.id < kControllerLayoutCount ? layout.id : 0];
  for (size_t i = 0; i < kColumns.size(); ++i) {
    if (kColumns[i] != control) continue;
    const auto action = actions[i];
    if (layout.swap_gears && action == kShiftUp) return "Gear down";
    if (layout.swap_gears && action == kShiftDown) return "Gear up";
    if (layout.swap_clutch && action == kHandbrake) return "Clutch";
    if (layout.swap_clutch && action == kClutch) return "Handbrake";
    if (layout.swap_camera && action == kLookStraightBack) return "Camera";
    if (layout.rewind_on_back && action == kRewind) return back;
    return Label(action, control);
  }
  return {};
}

}  // namespace fm4_static_recomp::input
