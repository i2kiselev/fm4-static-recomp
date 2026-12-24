// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "ui/prompt_highlight.h"

#include "game_hooks.h"
#include "input/keycap.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <utility>
#include <vector>

namespace fm4_static_recomp::ui {

namespace {

constexpr uint32_t Rgba(uint32_t r, uint32_t g, uint32_t b, uint32_t a) { return r | g << 8 | b << 16 | a << 24; }
constexpr uint32_t kRed = Rgba(212, 46, 25, 0);  // the game's red (its menus' highlight line), alpha added
constexpr float kLineAlpha = 235, kGlowAlpha = 58;
constexpr float kLineHeight = 1.25f;  // UI units
constexpr float kLineAbove = 7;       // UI units from the prompt box's bottom up to the line
constexpr float kGlowUp = 5, kGlowDown = 2.5f;  // UI units the glow reaches above and below the line
constexpr float kEndFade = 20, kEndFadeShare = 0.4f;  // the taper at each end: units, at most this share of the width
constexpr int kEndSteps = 8, kGlowSteps = 5;
constexpr float kTileTopAlpha = 74, kTileBottomAlpha = 30;  // the veil on a hovered tile, top to bottom
constexpr double kOpenSeconds = 0.09;  // the line opens from its centre, easing out
// Allow even a 30 Hz menu to supply the next frame before repainting the same image.
constexpr auto kFrameGrace = std::chrono::milliseconds(40);
constexpr float kOpenFrom = 0.55f;     // of its width

float Smooth(float t) {
  t = std::clamp(t, 0.0f, 1.0f);
  return t * t * (3 - 2 * t);
}

std::unique_ptr<rex::ui::ImmediateTexture> CameraHint(rex::ui::ImmediateDrawer& drawer) {
  constexpr int size = 96;
  const auto mouse = input::RenderMouseButton(true, size);
  std::array<uint32_t, 2 * size * size> pixels{};
  for (int y = 0; y < size; ++y) {
    for (int x = 0; x < size; ++x) {
      const auto* p = &mouse.pixels[4 * (y * size + x)];
      if (p[3]) {
        pixels[y * 2 * size + size / 2 + x] =
            p[0] < 100 ? kRed | uint32_t(p[3]) << 24 : Rgba(p[0], p[1], p[2], p[3]);
      }

      const float u = x + 0.5f, v = y + 0.5f - size / 2;
      const float radius = std::hypot(u - 39, v);
      const bool arc = u >= 42 && v < 13 && radius >= 36 && radius < 44;
      const float along = 0.42f * (u - 67) + 0.91f * (35 - v);
      const float across = 0.91f * (u - 67) - 0.42f * (35 - v);
      const bool head = along >= 0 && along < 27 && std::abs(across) < along * 0.49f;
      if (arc || head) {
        const size_t i = y * 2 * size + size + x;
        pixels[i] = pixels[pixels.size() - 1 - i] = Rgba(245, 245, 245, 255);
      }
    }
  }
  return drawer.CreateTexture(2 * size, size, rex::ui::ImmediateTextureFilter::kLinear, false,
                              reinterpret_cast<const uint8_t*>(pixels.data()));
}

}  // namespace

PromptHighlight::PromptHighlight(rex::ui::WindowedAppContext& context, rex::ui::Presenter& presenter,
                                 rex::ui::ImmediateDrawer& drawer)
    : context_(context), presenter_(presenter), drawer_(drawer) {
  const uint8_t white[4] = {255, 255, 255, 255};
  white_ = drawer_.CreateTexture(1, 1, rex::ui::ImmediateTextureFilter::kNearest, false, white);
}

PromptHighlight::~PromptHighlight() {
  if (timer_) {
    if (auto timer = timer_->lock()) timer->Disarm();
  }
  if (registered_) presenter_.RemoveUIDrawerFromUIThread(this);
}

void PromptHighlight::Show(std::optional<input::UiRect> box, std::optional<input::UiRect> camera, bool rewind) {
  const auto now = Clock::now();
  if (box && box_ != box) shown_at_ = now;
  const bool was_empty = !box_ && !camera_;
  const bool leaving_rewind = rewind_ && !rewind;
  rewind_ = rewind;
  box_ = box;
  camera_ = camera;
  if (camera && !camera_hint_) camera_hint_ = CameraHint(drawer_);
  const bool needed = box_ || camera_ || rewind_;
  clear_pending_ = !needed;
  if (needed && !registered_) {
    presenter_.AddUIDrawerFromUIThread(this, kZOrder);
    registered_ = true;
  } else if (!needed && leaving_rewind) {
    presenter_.RemoveUIDrawerFromUIThread(this);
    registered_ = false;
  }
  if (rewind_ || !registered_) {
    deadline_.reset();
    return;
  }
  // Clear on the next frame, but keep the drawer across short gaps between targets.
  if (!needed || was_empty || !deadline_) deadline_ = now + kFrameGrace;
  ScheduleCheck();
}

void PromptHighlight::ScheduleCheck() {
  if (timer_) return;
  timer_ = rex::thread::QueueTimerOnce(
      [this, alive = std::weak_ptr<bool>(alive_), &context = context_](void*) {
        context.CallInUIThreadDeferred([this, alive] {
          if (!alive.expired()) CheckPaint();
        });
      },
      nullptr, *deadline_);
}

void PromptHighlight::CheckPaint() {
  timer_.reset();
  if (!deadline_) return;
  if (Clock::now() < *deadline_) {
    ScheduleCheck();
    return;
  }
  deadline_.reset();
  if (clear_pending_) {
    // Removing the last drawer can leave the old image on screen when the game stops presenting.
    presenter_.RequestUIPaintFromUIThread();
    clear_pending_ = false;
    deadline_ = Clock::now() + kFrameGrace;
    ScheduleCheck();
  } else if (box_ || camera_) {
    presenter_.RequestUIPaintFromUIThread();
  } else {
    presenter_.RemoveUIDrawerFromUIThread(this);
    registered_ = false;
  }
}

void PromptHighlight::Draw(rex::ui::UIDrawContext& context) {
  if (!white_) return;
  const auto rect = presenter_.GetPaintedGuestOutputRectFromUIThread();
  if (!rect || !rect->width || !rect->height) return;
  const auto projection = input::MenuProjection(
      {float(rect->x), float(rect->y), float(rect->width), float(rect->height)}, NativeOptionsAspectScale());
  const float scale = projection.picture.height / (720 * projection.squeeze_y);
  const auto submit = [&](const std::vector<rex::ui::ImmediateVertex>& vertices, const std::vector<uint16_t>& indices,
                          rex::ui::ImmediateTexture* texture = nullptr) {
    drawer_.Begin(context, float(context.render_target_width()), float(context.render_target_height()));
    rex::ui::ImmediateDrawBatch batch;
    batch.vertices = vertices.data();
    batch.vertex_count = int(vertices.size());
    batch.indices = indices.data();
    batch.index_count = int(indices.size());
    drawer_.BeginDrawBatch(batch);
    rex::ui::ImmediateDraw draw;
    draw.count = int(indices.size());
    draw.texture = texture ? texture : white_.get();
    drawer_.Draw(draw);
    drawer_.EndDrawBatch();
    drawer_.End();
  };
  if (camera_ && camera_hint_) {
    const auto view = input::ToWindowRect(*camera_, projection);
    const float x = view.min_x + 14 * scale, y = view.min_y + 12 * scale;
    const float right = x + 60 * scale, bottom = y + 30 * scale;
    constexpr uint32_t white = 0xFFFFFFFF;
    submit({{x, y, 0, 0, white}, {right, y, 1, 0, white}, {right, bottom, 1, 1, white}, {x, bottom, 0, 1, white}},
           {0, 1, 2, 0, 2, 3}, camera_hint_.get());
  }
  if (!box_) {
    clear_pending_ = false;
    if (camera_) deadline_.reset();
    return;
  }
  const auto pixels = input::ToWindowRect(*box_, projection);
  const auto now = Clock::now();
  const double since = std::chrono::duration<double>(now - shown_at_).count();
  const float open = float(std::clamp(since / kOpenSeconds, 0.0, 1.0));
  if (!rewind_ && open < 1) {
    deadline_ = now + kFrameGrace;
    ScheduleCheck();
  } else {
    deadline_.reset();
  }
  const float fade = std::min(1.0f, open * 2.5f);
  const float opened = 1 - (1 - open) * (1 - open) * (1 - open);
  const auto alpha = [&](uint32_t a) { return uint32_t(std::lround(a * fade)); };
  if (pixels.highlight == input::Highlight::kEvent) {
    // Keep the frame at cell size. Enlarging it like the selection would cover adjacent events.
    const float line = std::max(1.f, std::round(scale));
    std::vector<rex::ui::ImmediateVertex> vertices;
    std::vector<uint16_t> indices;
    const auto strip = [&](float l, float t, float r, float b, uint32_t color) {
      const auto i = uint16_t(vertices.size());
      vertices.insert(vertices.end(), {{l, t, 0, 0, color}, {r, t, 1, 0, color},
                                       {r, b, 1, 1, color}, {l, b, 0, 1, color}});
      indices.insert(indices.end(), {i, uint16_t(i + 1), uint16_t(i + 2), i, uint16_t(i + 2), uint16_t(i + 3)});
    };
    const uint32_t white = Rgba(255, 255, 255, alpha(255));
    for (int band = 0; band < 3; ++band) {
      const uint32_t color = band == 1 ? kRed | (alpha(255) << 24) : white;
      const float inset = (band - 1) * line;
      const float l = pixels.min_x + inset, r = pixels.max_x - inset;
      const float t = pixels.min_y + inset, b = pixels.max_y - inset;
      strip(l, t, r, t + line, color);
      strip(l, b - line, r, b, color);
      strip(l, t + line, l + line, b - line, color);
      strip(r - line, t + line, r, b - line, color);
    }
    submit(vertices, indices);
    return;
  }
  if (pixels.highlight == input::Highlight::kTile) {
    const float tx0 = pixels.min_x, tx1 = pixels.max_x, ty0 = pixels.min_y, ty1 = pixels.max_y;
    const uint32_t top = Rgba(255, 255, 255, alpha(uint32_t(kTileTopAlpha)));
    const uint32_t bottom = Rgba(255, 255, 255, alpha(uint32_t(kTileBottomAlpha)));
    submit({{tx0, ty0, 0, 0, top}, {tx1, ty0, 1, 0, top}, {tx1, ty1, 1, 1, bottom}, {tx0, ty1, 0, 1, bottom}},
           {0, 1, 2, 0, 2, 3});
    return;
  }
  const float middle = (pixels.min_x + pixels.max_x) / 2;
  const float half = (pixels.max_x - pixels.min_x) / 2 * (kOpenFrom + (1 - kOpenFrom) * opened);
  const float x0 = middle - half, x1 = middle + half;
  const float line_y = pixels.max_y - kLineAbove * scale, line = std::max(1.0f, kLineHeight * scale);
  const float end = std::min(kEndFade * scale, (x1 - x0) * kEndFadeShare);

  // Columns: a smooth taper at each end, flat between.
  std::vector<std::pair<float, float>> columns;  // x, strength
  for (int i = 0; i <= kEndSteps; ++i) {
    const float t = float(i) / kEndSteps;
    columns.push_back({x0 + end * t, Smooth(t)});
  }
  for (int i = kEndSteps; i >= 0; --i) {
    const float t = float(i) / kEndSteps;
    columns.push_back({x1 - end * t, Smooth(t)});
  }
  std::vector<rex::ui::ImmediateVertex> vertices;
  std::vector<uint16_t> indices;
  // One band across the columns, its top and bottom rows at these strengths (0..255 alpha before the taper).
  const auto band = [&](float top, float bottom, float top_alpha, float bottom_alpha) {
    const auto first = uint16_t(vertices.size());
    for (const auto& [px, strength] : columns) {
      vertices.push_back({px, top, 0, 0, kRed | alpha(uint32_t(std::lround(top_alpha * strength))) << 24});
      vertices.push_back({px, bottom, 0, 1, kRed | alpha(uint32_t(std::lround(bottom_alpha * strength))) << 24});
    }
    for (uint16_t c = 0; c + 1 < columns.size(); ++c) {
      const auto a0 = uint16_t(first + c * 2), b0 = uint16_t(a0 + 1), a1 = uint16_t(a0 + 2), b1 = uint16_t(a0 + 3);
      for (const uint16_t v : {a0, a1, b1, a0, b1, b0}) indices.push_back(v);
    }
  };
  // The glow: eased away from the line, above and below it.
  const auto eased = [](float t) { return kGlowAlpha * (1 - t) * (1 - t); };
  const float up = kGlowUp * scale, down = kGlowDown * scale;
  for (int i = kGlowSteps; i > 0; --i) {
    band(line_y - up * i / kGlowSteps, line_y - up * (i - 1) / kGlowSteps, eased(float(i) / kGlowSteps),
         eased(float(i - 1) / kGlowSteps));
  }
  for (int i = 0; i < kGlowSteps; ++i) {
    band(line_y + down * i / kGlowSteps, line_y + down * (i + 1) / kGlowSteps, eased(float(i) / kGlowSteps),
         eased(float(i + 1) / kGlowSteps));
  }
  band(line_y - line / 2, line_y + line / 2, kLineAlpha, kLineAlpha);  // the line
  submit(vertices, indices);
}

}  // namespace fm4_static_recomp::ui
