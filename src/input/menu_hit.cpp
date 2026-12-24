// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "input/menu_hit.h"

#include "ultrawide.h"

#include <set>
#include <map>
#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace fm4_static_recomp::input {
namespace {

// Exact window pixel edges can land a few float ULPs to either side in UI space.
constexpr float kEdgeTolerance = 0.001f;

constexpr float kUiWidth = 1280, kUiHeight = 720;

float CentreX(const MenuItem& item) { return (item.min_x + item.max_x) / 2; }
float CentreY(const MenuItem& item) { return (item.min_y + item.max_y) / 2; }

// A row's centre along a column: its bounds' centre, or, when its drawings reach much further than the rows'
// spacing, half that spacing below where the row itself sits (its anchor, the top of the row).
float RowCentre(const MenuItem& item, float spacing) {
  if (spacing > 0 && std::isfinite(item.anchor_y) && item.max_y - item.min_y > 1.5f * spacing) {
    return item.anchor_y - spacing / 2;
  }
  return CentreY(item);
}

// The spacing of a column's rows: the smallest gap between neighbouring shown rows' anchors, else centres.
float RowSpacing(const MenuList& list) {
  float spacing = 0;
  const MenuItem* last = nullptr;
  for (const MenuItem& item : list.items) {
    if (!item.shown) continue;
    if (last) {
      const bool anchors = std::isfinite(item.anchor_y) && std::isfinite(last->anchor_y);
      const float d = std::fabs(anchors ? item.anchor_y - last->anchor_y : CentreY(item) - CentreY(*last));
      if (d > 0 && (spacing == 0 || d < spacing)) spacing = d;
    }
    last = &item;
  }
  return spacing;
}

// Whether the shown items run left to right (a row) rather than top to bottom.
bool Horizontal(const MenuList& list) {
  const MenuItem* first = nullptr;
  for (const MenuItem& item : list.items) {
    if (!item.shown) continue;
    if (!first) {
      first = &item;
      continue;
    }
    return std::fabs(CentreX(item) - CentreX(*first)) > std::fabs(CentreY(item) - CentreY(*first));
  }
  return false;
}

}  // namespace

bool IsRow(const MenuList& list) { return list.grid_rows == 0 && Horizontal(list); }

std::optional<UiPoint> ToUi(float x, float y, const ContentRect& picture) {
  if (picture.width <= 0 || picture.height <= 0) return std::nullopt;
  const float u = (x - picture.left) / picture.width, v = (y - picture.top) / picture.height;
  if (u < 0 || u >= 1 || v < 0 || v >= 1) return std::nullopt;
  return UiPoint{u * kUiWidth - kUiWidth / 2, kUiHeight / 2 - v * kUiHeight};
}

bool HorizontalList(const MenuList& list) { return Horizontal(list); }

MenuUiProjection MenuProjection(ContentRect picture, float applied_aspect) {
  return {picture, std::max(1.f, applied_aspect), 1.f / std::min(1.f, applied_aspect)};
}

std::optional<UiPoint> ToUi(float x, float y, const MenuUiProjection& projection) {
  auto point = ToUi(x, y, projection.picture);
  if (point) {
    point->x *= projection.squeeze_x;
    point->y *= projection.squeeze_y;
  }
  return point;
}

UiRect ToWindowRect(UiRect box, const MenuUiProjection& projection) {
  const auto& p = projection.picture;
  const float cx = p.left + p.width / 2, cy = p.top + p.height / 2;
  const float sx = p.width / (kUiWidth * projection.squeeze_x);
  const float sy = p.height / (kUiHeight * projection.squeeze_y);
  return {cx + box.min_x * sx, cy - box.max_y * sy, cx + box.max_x * sx, cy - box.min_y * sy, box.highlight};
}

UiRect UpgradeCarView(float aspect) {
  const auto projection = MenuProjection({}, aspect);
  const auto inset = UpgradePreviewViewport(projection.squeeze_x);
  const int y = aspect < 1 ? PlaceUiViewportY(169, 312, 0, 720, {}, aspect).x : 169;
  return {(inset.x - 640) * projection.squeeze_x, (360 - y - 312) * projection.squeeze_y,
          (inset.x + inset.width - 640) * projection.squeeze_x, (360 - y) * projection.squeeze_y};
}

void LayoutGrid(MenuList& list, int shown_columns, float pitch_x, float pitch_y, float scale_x, float scale_y) {
  if (list.grid_rows == 10 && shown_columns == 31 && pitch_x == 20 && pitch_y == 26) {
    list.grid_highlight = Highlight::kEvent;
  }
  list.grid_categories = IsBadgeOrCarGrid(list.grid_rows, shown_columns, pitch_x, pitch_y);
  if (list.grid_categories) {
    pitch_x *= scale_x;
    pitch_y *= scale_y;
    // Change Badge covers the previous rows up to the player card, even when tall layouts lift those rows.
    list.grid_header = 308 - 146;
  }
  for (MenuItem& item : list.items) {
    if (!item.shown) continue;
    const float x = CentreX(item), y = CentreY(item);
    item.min_x = x - pitch_x / 2, item.max_x = x + pitch_x / 2;
    item.min_y = y - pitch_y / 2, item.max_y = y + pitch_y / 2;
  }
}

int ItemAt(const MenuList& list, UiPoint point) {
  // A grid's cells are laid edge to edge: the one the point is in.
  if (list.grid_rows > 0) {
    point.x += kEdgeTolerance;
    for (int i = 0; i < int(list.items.size()); ++i) {
      const MenuItem& item = list.items[size_t(i)];
      if (item.shown && point.x >= item.min_x && point.x < item.max_x && point.y > item.min_y &&
          point.y <= item.max_y) {
        return i;
      }
    }
    return -1;
  }
  const bool horizontal = Horizontal(list);
  const int count = int(list.items.size());
  // A column's rows are one width, the widest row's, with a margin: pointing anywhere along a row
  // (its label, its slider, its value) picks it. Labels set to the left of a row's start (AUDIO's, right-aligned
  // text the measure has no width for) reach further left: the longest is about 200 units.
  constexpr float kRowMargin = 48, kLabelReach = 220;
  float row_left = 0, row_right = 0;
  bool any = false;
  for (const MenuItem& item : list.items) {
    if (!item.shown) continue;
    row_left = any ? std::min(row_left, item.min_x) : item.min_x;
    row_right = any ? std::max(row_right, item.max_x) : item.max_x;
    any = true;
  }
  const float spacing = horizontal ? 0 : RowSpacing(list);
  const auto centre_of = [&](const MenuItem& item) { return horizontal ? CentreX(item) : RowCentre(item, spacing); };
  for (int i = 0; i < count; ++i) {
    const MenuItem& item = list.items[size_t(i)];
    if (!item.shown) continue;
    float lo = horizontal ? item.min_x : item.min_y, hi = horizontal ? item.max_x : item.max_y;
    const float centre = centre_of(item);
    // At most half the pitch to the nearest shown neighbour each way (the end items too), when that
    // is nearer than the item's own edge: drawings that overlap the next row don't count.
    float pitch = 0;
    for (int step : {-1, 1}) {
      for (int j = i + step; j >= 0 && j < count; j += step) {
        const MenuItem& other = list.items[size_t(j)];
        if (!other.shown) continue;
        const float d = std::fabs(centre - centre_of(other));
        if (d > 0 && (pitch == 0 || d < pitch)) pitch = d;
        break;
      }
    }
    if (pitch > 0) {
      lo = std::max(lo, centre - pitch / 2);
      hi = std::min(hi, centre + pitch / 2);
    }
    const float along = horizontal ? point.x : point.y, across = horizontal ? point.y : point.x;
    const float across_lo = horizontal ? item.min_y : row_left - kLabelReach;
    const float across_hi = horizontal ? item.max_y : row_right + kRowMargin;
    if (along >= lo && along <= hi && across >= across_lo && across <= across_hi) return i;
  }
  return -1;
}

int ListUnder(const std::vector<const MenuList*>& lists, UiPoint point) {
  int first = -1;
  for (int i = 0; i < int(lists.size()); ++i) {
    if (!lists[size_t(i)] || ItemAt(*lists[size_t(i)], point) < 0) continue;
    if (first < 0) first = i;
    const auto& items = lists[size_t(i)]->items;
    if (std::any_of(items.begin(), items.end(), [&](const MenuItem& item) {
          return item.shown && point.x >= item.min_x && point.x <= item.max_x;
        })) {
      return i;
    }
  }
  return first;
}

std::optional<UiRect> GridHover(const MenuList& list, UiPoint point) {
  const int cell = ItemAt(list, point);
  if (cell < 0 || EntryOf(list, cell) == list.focus) return std::nullopt;
  const auto& item = list.items[size_t(cell)];
  return UiRect{item.min_x, item.min_y, item.max_x, item.max_y, list.grid_highlight};
}

UiRect PromptBox(const Prompt& prompt, bool label_only) {
  // As the bar lays them out: the label's element starts 10 units after the icon's edge.
  constexpr float kPad = 8, kLabelGap = 10;
  const float half = prompt.icon / 2, text = prompt.x + half + kLabelGap;
  const float left = label_only ? text - kPad : prompt.x - half - kPad;
  return {left, prompt.y - half - kPad, text + prompt.label + kPad, prompt.y + half + kPad};
}

bool PromptHit(const Prompt& prompt, UiPoint point) { return PromptBox(prompt).Contains(point); }

void RewindBar::Observe(uint32_t id, UiRect label, float opacity) {
  // The HUD parks the actions below the screen while rewinding and dims Further to half opacity
  // at the start of the race. Each label starts 19 units to the right of its icon's centre.
  const float y = (label.min_y + label.max_y) / 2;
  const bool shown = opacity == 1 && y >= -360 && y < kBottomRowY && label.min_x < label.max_x;
  const auto prompt = [&](uint32_t button) {
    return shown ? Prompt{label.min_x - 19, y, 18, label.max_x - label.min_x, button} : Prompt{};
  };
  if (id == kResume) resume_ = prompt(0x1000);
  if (id == kFurther) further_ = prompt(0x20);
  if (id == kCancel) cancel_ = prompt(0x2000);
}

const Prompt* RewindBar::At(UiPoint point) const {
  for (const Prompt* p : {&resume_, &further_, &cancel_}) {
    if (p->buttons && PromptHit(*p, point)) return p;
  }
  return nullptr;
}

bool ClickChooses(const MenuList& list) {
  return std::any_of(list.items.begin(), list.items.end(),
                     [](const MenuItem& item) { return item.shown && !item.slider && !item.spinner; });
}

bool ValuesOnly(const MenuList& list) {
  const auto shown_value = [](const MenuItem& item) { return item.shown && (item.slider || item.spinner); };
  return std::any_of(list.items.begin(), list.items.end(), shown_value) && !ClickChooses(list);
}

uint32_t PromptButtons(std::string_view icon_path) {
  const size_t slash = icon_path.find_last_of("\\/");
  const std::string_view name = slash == std::string_view::npos ? icon_path : icon_path.substr(slash + 1);
  struct Entry {
    std::string_view prefix;
    uint32_t buttons;
  };
  // Longest first where one name starts another (Back_Button_D before Back_Button).
  static constexpr Entry kEntries[] = {
      {"A_Button", 0x1000},   {"B_Button", 0x2000},       {"X_Button", 0x4000},       {"Y_Button", 0x8000},
      {"Start_Button", 0x10}, {"Back_Button", 0x20},      {"LBumper", 0x100},         {"RBumper", 0x200},
      {"L_Thumbstick", 0x40}, {"RThumbstick", 0x80},      {"LTrigger", kLeftTriggerBit},
      {"RTrigger", kRightTriggerBit},
  };
  for (const Entry& entry : kEntries) {
    if (name.substr(0, entry.prefix.size()) == entry.prefix) return entry.buttons;
  }
  return 0;
}

bool IsTabHeader(const MenuList& list) {
  if (list.items.size() != 3) return false;
  int texts = 0;
  for (const MenuItem& item : list.items) {
    if (!item.shown) continue;
    if (item.max_x - item.min_x > 1 || item.max_y - item.min_y > 1) return false;  // text anchors only
    ++texts;
  }
  if (texts < 2) return false;
  const MenuItem& a = list.items[0].shown ? list.items[0] : list.items[1];
  const MenuItem& b = list.items[2].shown ? list.items[2] : list.items[1];
  return std::fabs(a.min_y - b.min_y) < 1 && b.min_x > a.min_x;  // one row, left to right
}

int TabClick(const MenuList& list, UiPoint point) {
  if (!IsTabHeader(list)) return 0;
  constexpr float kHalfHeight = 18;
  const MenuItem& current = list.items[1];
  const float y = current.shown ? current.min_y : (list.items[0].shown ? list.items[0].min_y : list.items[2].min_y);
  if (std::fabs(point.y - y) > kHalfHeight) return 0;
  // The slots are evenly spaced; the current tab is the middle one. A neighbour's side of the row (past half
  // way from the current name, when its slot has a name: names grow away from their anchors) or the arrow
  // beyond it changes tab; the current name does nothing.
  const float centre = current.min_x;
  const MenuItem& known = list.items[2].shown ? list.items[2] : list.items[0];
  const float spacing = std::fabs(known.min_x - centre);
  if (spacing < 1) return 0;
  if (point.x < centre - 1.5f * spacing) return -1;  // the Q arrow
  if (point.x > centre + 1.5f * spacing) return 1;   // the E arrow
  if (list.items[0].shown && point.x < centre - spacing / 2) return -1;
  if (list.items[2].shown && point.x > centre + spacing / 2) return 1;
  return 0;
}

void ConsiderControlImage(MenuItem& item, UiRect image) {
  const float width = image.max_x - image.min_x, height = image.max_y - image.min_y;
  auto& box = item.control;
  if (item.spinner) {
    // The arrows are the two tall icons. A text anchor can extend past both.
    if (width > 0 && width < height && height <= 24 && (box.max_x <= box.min_x || image.min_x < box.min_x)) {
      box = image;
    }
  } else if (item.slider && width >= 100 && height >= 6 && height <= 24) {
    // The 2-high highlight lines span the whole row. A full fill can be wider than its 12-high frame.
    const float best = box.max_y - box.min_y;
    if (height > best || (height == best && width > box.max_x - box.min_x)) box = image;
  }
}

ReplayAction ReplayHit(UiRect row, UiRect icon, UiPoint point, int wheel) {
  if (!wheel && icon.Contains(point)) return ReplayAction::kApply;
  // The row slides up from behind the icons. Keep the strip out of its hit area.
  if (row.max_x <= row.min_x || point.y <= icon.max_y || !row.Contains(point)) return ReplayAction::kNone;
  if (wheel) return wheel > 0 ? ReplayAction::kPrevious : ReplayAction::kNext;
  constexpr float kArrowWidth = 24;
  if (point.x < row.min_x + kArrowWidth) return ReplayAction::kPrevious;
  if (point.x > row.max_x - kArrowWidth) return ReplayAction::kNext;
  return ReplayAction::kApply;
}

int SpinnerClick(const MenuItem& item, UiPoint point) {
  const auto& arrow = item.control;
  point.x += kEdgeTolerance;
  point.y -= kEdgeTolerance;
  return point.x >= arrow.min_x && point.x < arrow.max_x && point.y > arrow.min_y && point.y <= arrow.max_y ? -1 : 1;
}

bool OnSliderBar(const MenuItem& item, UiPoint point) {
  constexpr float kSlack = 12;
  return item.slider && item.control.max_x > item.control.min_x && point.x >= item.control.min_x - kSlack &&
         point.x <= item.control.max_x + kSlack;
}

float SliderTarget(const MenuItem& item, float x) {
  const auto& track = item.control;
  if (x <= track.min_x + kEdgeTolerance) return 0;
  if (x >= track.max_x - kEdgeTolerance) return 1;
  return (x - track.min_x) / (track.max_x - track.min_x);
}

double SliderSteps(double value, double low, double high, double step, float target) {
  // The guest adds our count to floor(float(value / step)), then clamps the result to the range.
  const double start = std::floor(float(value / step));
  if (target <= 0) return value == low ? 0 : std::floor(low / step) - start;
  if (target >= 1) return value == high ? 0 : std::ceil(high / step) - start;
  return std::round((low + double(target) * (high - low)) / step) - start;
}

const MenuItem* DraggedSlider(const MenuList& list, int slot, uint32_t id, int entry) {
  if (entry < 0 || list.focus != entry || EntryOf(list, slot) != entry) return nullptr;
  const auto& item = list.items[size_t(slot)];
  return item.shown && item.slider && item.id == id && item.control.max_x > item.control.min_x ? &item : nullptr;
}

Active ChooseActive(const std::vector<Candidate>& candidates) {
  Active out;
  out.active.assign(candidates.size(), false);
  uint32_t newest = 0;
  for (const Candidate& c : candidates) newest = std::max(newest, c.frame);
  const auto current = [newest](const Candidate& c) { return c.frame != 0 && c.frame + 2 >= newest; };
  int list_top = -1;
  for (const Candidate& c : candidates) {
    if (c.list && current(c)) list_top = std::max(list_top, c.layer);
  }
  // A list inside a dialog's box is the dialog's own. (The layer byte is no stacking order: a message box
  // can have a lower one than the menu it covers.)
  constexpr float kSlack = 24;
  const auto inside = [&](const Candidate& list, const Candidate& bar) {
    return list.list && current(list) && list.min_x >= bar.min_x - kSlack && list.max_x <= bar.max_x + kSlack &&
           list.min_y >= bar.min_y;
  };
  const auto dialog_bar = [&](const Candidate& c) { return !c.list && current(c) && c.above_bottom_row; };
  const auto holds_list = [&](const Candidate& bar) {
    return std::any_of(candidates.begin(), candidates.end(), [&](const Candidate& l) { return inside(l, bar); });
  };
  bool dialog_list = false;
  for (const Candidate& c : candidates) {
    if (!dialog_bar(c)) continue;
    if (holds_list(c)) {
      dialog_list = true;
    } else {
      out.modal = true;
    }
  }
  for (size_t i = 0; i < candidates.size(); ++i) {
    const Candidate& c = candidates[i];
    if (!current(c)) continue;
    if (out.modal) {
      out.active[i] = dialog_bar(c) && !holds_list(c);
    } else if (dialog_list) {
      // Only the dialog: its prompts and the lists in its box.
      out.active[i] = c.list ? std::any_of(candidates.begin(), candidates.end(),
                                           [&](const Candidate& b) { return dialog_bar(b) && inside(c, b); })
                             : dialog_bar(c);
    } else {
      out.active[i] = c.list ? c.layer == list_top : true;
    }
  }
  if (!out.modal && !dialog_list) {
    // The layer byte is no stacking order between screens either (PARTY LOBBY can sit on a higher one than the
    // FIND RACE opened over it): of the current screens, one whose list overlaps a list of a screen opened later
    // is covered by it, whatever their layers, and the screen covering it takes its place.
    std::map<uint32_t, uint64_t> opened;
    for (const Candidate& c : candidates) {
      if (c.list && current(c) && c.screen) opened[c.screen] = std::max(opened[c.screen], c.opened);
    }
    std::set<uint32_t> covered, covering;
    constexpr float kOverlap = 8;
    for (const Candidate& a : candidates) {
      if (!a.list || !current(a) || !a.screen) continue;
      for (const Candidate& b : candidates) {
        if (!b.list || !current(b) || !b.screen || a.screen == b.screen) continue;
        const bool overlap = std::min(a.max_x, b.max_x) - std::max(a.min_x, b.min_x) > kOverlap &&
                             std::min(a.max_y, b.max_y) - std::max(a.min_y, b.min_y) > kOverlap;
        if (opened[a.screen] < opened[b.screen] && (b.covers_screen || overlap)) {
          covered.insert(a.screen);
          covering.insert(b.screen);
        }
      }
    }
    for (size_t i = 0; i < candidates.size(); ++i) {
      const Candidate& c = candidates[i];
      if (!current(c) || !c.screen) continue;
      if (covered.contains(c.screen)) {
        out.active[i] = false;  // its lists and its bottom bar: nothing of it is drawn any more
      } else if (c.list && covering.contains(c.screen)) {
        out.active[i] = true;
      }
    }
  }
  return out;
}

void DialogSpan(const std::vector<Prompt>& prompts, float& left, float& right, float* bottom) {
  right = 0;
  bool any = false;
  for (const Prompt& p : prompts) {
    if (p.y <= kBottomRowY) continue;
    const float end = p.x + p.icon / 2 + p.label;
    right = any ? std::max(right, end) : end;
    if (bottom) *bottom = any ? std::min(*bottom, p.y) : p.y;
    any = true;
  }
  left = any ? right - kDialogWidth : 0;
  if (!any) right = 0;
}

}  // namespace fm4_static_recomp::input
