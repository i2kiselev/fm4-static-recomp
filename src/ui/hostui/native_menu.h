// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <string_view>
#include <utility>

#include "ui/hostui/menu.h"

namespace fm4_static_recomp::hostui {

// A copy of the visible settings. Only the UI thread touches the live page and its services.
struct NativeMenu {
  struct Row {
    std::string label;
    std::string value;
    std::string help;
    bool enabled = true;
    bool operator==(const Row&) const = default;
  };

  struct Details {
    size_t tab = 0;
    size_t focus = 0;
    bool keyboard = false;
    std::vector<size_t> dividers;
    bool operator==(const Details&) const = default;
  };

  Details details;
  std::array<Row, 12> rows;
  std::string category;
  std::string status;
  std::string clear;
  uint32_t choice = 1;
  bool single = false;
  bool capturing = false;
  bool can_apply = false;
  bool save_on_accept = false;
  bool operator==(const NativeMenu&) const = default;
};

// F6 can arrive between two guest updates. Whichever callback sees expiry first owns fallback.
class NativeShortcut {
 public:
  enum class Result { kNone, kDispatch, kFallback };
  bool Request(double now);
  Result Poll(double now, std::optional<uint32_t> scene = {});
  void SetActive(bool active);

 private:
  std::mutex mutex_;
  bool active_ = false;
  uint32_t scene_ = 0;
  double seen_ = 0;
  double deadline_ = 0;
};

struct NativeTransition {
  uint32_t owner;
  uint32_t slot;
  uint32_t entry;
  uint32_t scene;
  static constexpr uint32_t kHudScene = 0x3A;
  bool operator==(const NativeTransition&) const = default;
  bool Matches(const NativeTransition& current, uint32_t target) const {
    return current == *this && target == kHudScene;
  }
};

// A guest address can be reused before the UI thread runs the previous open or close.
class NativeSession {
 public:
  // The guest builds the list before the UI thread publishes its first page.
  static constexpr size_t kRaceSettingsRows = 3;

  explicit NativeSession(bool race_settings = false) : race_settings(race_settings) {}
  const bool race_settings;

  bool alive() const { return alive_; }
  void Invalidate();
  void Close() { closing_ = true; }
  bool closing() const { return closing_; }
  bool TakeClose() { return closing_ && !std::exchange(close_sent_, true); }
  std::optional<NativeMenu::Details> Publish(const NativeMenu& view);
  bool Take(NativeMenu& view);
  std::optional<NativeMenu::Details> ClosingDetails();

 private:
  std::atomic<bool> alive_{true};
  std::atomic<bool> closing_{false};
  std::mutex mutex_;
  bool close_sent_ = false;
  std::optional<NativeMenu::Details> displayed_;
  bool changed_ = false;
  NativeMenu pending_;
};

using TextWidth = std::function<float(std::string_view)>;

struct NativeLayout {
  NativeMenu view;
  size_t first = 0;
  float bar_start = 0;
  float bar_end = 0;

  std::optional<NavCommand> FooterButton(float x) const;
};

NativeLayout LayoutNativeMenu(const MenuScreen& page, std::optional<size_t> first, bool keyboard,
                              const TextWidth& width);

}  // namespace fm4_static_recomp::hostui
