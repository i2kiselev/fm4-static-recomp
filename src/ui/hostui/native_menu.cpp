// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ui/hostui/native_menu.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace fm4_static_recomp::hostui {
namespace {

constexpr float kValueLeft = 571.0f;
constexpr float kSlotPitch = 200.0f;
constexpr float kRangeWidth = 213.0f;

std::string KeyColumns(const std::vector<std::string>& values, size_t slot, bool focused,
                       const TextWidth& width) {
  std::string text;
  for (size_t j = 0; j < values.size(); ++j) {
    if (j) {
      const float gap = kSlotPitch - width(text);
      text.append(std::max(2, int(std::round(gap / width(" ")))), ' ');
    }
    const bool active = focused && j == std::min(slot, values.size() - 1);
    text += active ? "[ " + values[j] + " ]" : values[j];
  }
  return text;
}

std::string SliderValue(const MenuSlider& slider, const TextWidth& width, NativeLayout& layout) {
  const auto [low, high] = slider.range();
  const int value = slider.get();
  const std::string_view track = width("—") > 0 ? "—" : "-";
  const float step = width(track);
  const int steps = int(kRangeWidth / step);
  const float position = high == low ? 0.0f : float(value - low) / float(high - low);
  const int thumb = std::clamp(int(std::round(position * steps)), 0, steps);
  const std::string left = std::to_string(low) + "   ";
  constexpr std::string_view handle = "II";
  layout.bar_start = kValueLeft + width(left) + width(handle) * 0.5f;
  layout.bar_end = layout.bar_start + steps * step;
  std::string text = left;
  for (int i = 0; i <= steps; ++i) text += i == thumb ? handle : track;
  return text + "   " + std::to_string(high) + "     " + std::to_string(value) + " FPS";
}

std::string HelpText(const MenuRow& row) {
  std::string help = row.description;
  for (const auto* note : {&row.note, &row.badge}) {
    const std::string extra = *note ? (*note)() : std::string();
    if (!extra.empty()) help += "\n\n" + extra;
  }
  if (row.unapplied && row.unapplied()) help += "\n\nNot applied yet.";
  for (size_t pos = 0; (pos = help.find("CHANGE ", pos)) != std::string::npos;) {
    help.replace(pos, 6, "SET");
  }
  return help;
}

}  // namespace

bool NativeShortcut::Request(double now) {
  const std::lock_guard lock(mutex_);
  if (active_ || deadline_) return true;
  if (!scene_ || now - seen_ > 0.12) return false;
  deadline_ = now + 0.25;
  return true;
}

NativeShortcut::Result NativeShortcut::Poll(double now, std::optional<uint32_t> scene) {
  const std::lock_guard lock(mutex_);
  const auto owner = scene_;
  if (scene) {
    scene_ = *scene;
    seen_ = now;
  }
  if (!deadline_ || (!scene && now < deadline_)) return Result::kNone;
  const auto deadline = std::exchange(deadline_, 0.0);
  return now < deadline && scene == owner ? Result::kDispatch : Result::kFallback;
}

void NativeShortcut::SetActive(bool active) {
  const std::lock_guard lock(mutex_);
  active_ = active;
  deadline_ = 0;
  scene_ = 0;
}

void NativeSession::Invalidate() {
  const std::lock_guard lock(mutex_);
  alive_ = false;
}

std::optional<NativeMenu::Details> NativeSession::Publish(const NativeMenu& view) {
  const std::lock_guard lock(mutex_);
  if (!alive_ || closing_) return std::nullopt;
  if (pending_ != view) {
    pending_ = view;
    changed_ = true;
  }
  // A tab or scroll can be queued while the previous rows are still on screen.
  return displayed_;
}

std::optional<NativeMenu::Details> NativeSession::ClosingDetails() {
  const std::lock_guard lock(mutex_);
  return alive_ && closing_ ? displayed_ : std::nullopt;
}

bool NativeSession::Take(NativeMenu& view) {
  const std::lock_guard lock(mutex_);
  if (!alive_ || closing_ || !std::exchange(changed_, false)) return false;
  view = pending_;
  displayed_ = view.details;
  return true;
}

NativeLayout LayoutNativeMenu(const MenuScreen& page, std::optional<size_t> first, bool keyboard,
                              const TextWidth& width) {
  NativeLayout layout;
  auto& view = layout.view;
  const auto& rows = page.rows();
  const auto& focused = rows[page.focus()];
  const auto status = page.status();
  view.details.keyboard = keyboard;
  view.capturing = page.capturing();
  view.can_apply = page.has_apply();
  view.save_on_accept = page.save_on_accept();

  if (rows.size() > view.rows.size()) {
    view.category = std::to_string(page.focus() + 1) + " / " + std::to_string(rows.size()) + "    ";
  }
  view.category += "CATEGORY";
  view.status = status.text;
  if (view.capturing) {
    view.status = keyboard ? "PRESS A KEY    CLICK TO CANCEL" : "PRESS A KEY";
    if (const auto pos = status.text.find("(CANCELS IN "); pos != std::string::npos) {
      view.status += "    " + status.text.substr(pos);
    }
  } else if (focused.slots && focused.clear_label) {
    const auto count = focused.slots().size();
    if (count) view.clear = focused.clear_label(std::min(page.slot(), count - 1));
  }
  if (view.status.empty()) {
    view.status = focused.slots ? "PRIMARY                                SECONDARY" : "ADJUSTABLE OPTION";
  }
  layout.first = FirstVisibleRow(rows.size(), 0, view.rows.size(), page.focus(), first);
  view.details.focus = page.focus() - layout.first;
  // Three native spinner positions expose both arrows, or just the one at a range endpoint.
  if (focused.slots) {
    view.single = focused.slots().size() == 1;
    view.choice = !view.single && page.slot() ? 2 : 0;
  } else if (focused.spinner_position) {
    view.choice = focused.spinner_position();
  } else if (focused.slider) {
    const auto [low, high] = focused.slider->range();
    const int value = focused.slider->get();
    view.choice = value == low ? 0 : value == high ? 2 : 1;
  }
  for (size_t i = 0; i < view.rows.size() && layout.first + i < rows.size(); ++i) {
    const auto& row = rows[layout.first + i];
    if (i && row.divider_above) view.details.dividers.push_back(i);
    auto& out = view.rows[i];
    out.label = row.label;
    if (row.heading) {
      out.label = "[ " + row.label + " ]";
      continue;
    }
    if (i == view.details.focus) out.help = HelpText(row);
    if (row.slots) {
      out.value = KeyColumns(row.slots(), page.slot(), i == view.details.focus, width);
    } else if (row.slider) {
      out.value = SliderValue(*row.slider, width, layout);
    } else if (row.value) {
      out.value = row.value();
    }
    out.enabled = row.is_enabled();
    if (row.unapplied && row.unapplied()) (row.slider ? out.label : out.value) += "  *";
  }
  return layout;
}

std::optional<NavCommand> NativeLayout::FooterButton(float x) const {
  if (x >= 1210 || view.capturing) return std::nullopt;
  if (view.save_on_accept) {
    if (x >= 1100) return NavCommand::kBack;
    if (x >= 1015) return NavCommand::kAccept;
    return std::nullopt;
  }
  float right = 1118.0f;
  if (x >= right) return NavCommand::kBack;
  if (view.can_apply) {
    right -= 134;
    if (x >= right) return NavCommand::kApply;
  }
  if (!view.clear.empty()) {
    right -= view.clear == "DEFAULT KEYS" ? 144 : 120;
    if (x >= right) return NavCommand::kClear;
  }
  if (x >= right - 78) return NavCommand::kAccept;
  return std::nullopt;
}

}  // namespace fm4_static_recomp::hostui
