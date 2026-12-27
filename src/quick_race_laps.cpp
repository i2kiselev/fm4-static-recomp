// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "quick_race_laps.h"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstring>
#include <random>
#include <string_view>

#include <rex/cvar.h>

REXCVAR_DEFINE_INT32(fm4_quick_race_laps, 0, "Forza Motorsport 4",
                     "Experimental: Quick Race laps on every track, 1 to 99; 0 keeps each "
                     "track's own count")
    .range(0, fm4_static_recomp::kQuickRaceLapsMax);

REXCVAR_DEFINE_INT32(fm4_quick_race_grid_size, 0, "Forza Motorsport 4",
                     "Quick Race cars including the player, 2 to 16. 0 keeps the original grid")
    .range(0, fm4_static_recomp::kQuickRaceGridMax)
    .validator([](std::string_view value) {
      int cars;
      const auto end = value.data() + value.size();
      const auto result = std::from_chars(value.data(), end, cars);
      return result.ec == std::errc{} && result.ptr == end && cars != 1;
    });

REXCVAR_DEFINE_INT32(fm4_quick_race_grid_position, 0, "Forza Motorsport 4",
                     "Quick Race starting place, 1 to 16. 0 keeps the original order, "
                     "-1 draws a random place on every start and restart, -2 puts lowest PI first")
    .range(fm4_static_recomp::kQuickRaceGridReverse, fm4_static_recomp::kQuickRaceGridMax)
    .validator([](std::string_view value) {
      int position;
      const auto end = value.data() + value.size();
      const auto result = std::from_chars(value.data(), end, position);
      return result.ec == std::errc{} && result.ptr == end;
    });

namespace fm4_static_recomp {

int QuickRaceGridSizeSetting() { return REXCVAR_GET(fm4_quick_race_grid_size); }

int QuickRaceOpponents(int opponents, uint32_t mode, bool drag, int grid_size) {
  // Only replace the standard 11 AI. Special fields and modified rules keep their own count.
  if (mode != 5 || drag || opponents != kQuickRaceGridDefault - 1 ||
      grid_size < 2 || grid_size > kQuickRaceGridMax) {
    return opponents;
  }
  return grid_size - 1;
}

int QuickRaceGridPositionSetting() { return REXCVAR_GET(fm4_quick_race_grid_position); }

int QuickRaceGridPosition(int setting, int cars, uint32_t mode, uint8_t order) {
  // Standard Quick Race orders by performance index (1). Drag uses its own order (5).
  if (mode != 5 || order != 1 || cars < 2 || cars > kQuickRaceGridMax) return 0;
  if (setting == kQuickRaceGridRandom) {
    static thread_local std::mt19937 random(std::random_device{}());
    return std::uniform_int_distribution<int>(1, cars)(random);
  }
  return std::min(setting, cars);
}

void SortQuickRaceGridByPi(uint8_t* grid, int cars) {
  // The guest comparator reads its direction from shared race settings. Sort only the
  // temporary records, keeping the game's order for equal performance indices.
  struct Entry {
    uint32_t car, pi, setup;
  };
  static_assert(sizeof(Entry) == 12);
  std::array<Entry, kQuickRaceGridMax> entries;
  std::memcpy(entries.data(), grid, cars * sizeof(Entry));
  std::stable_sort(entries.begin(), entries.begin() + cars, [](const Entry& a, const Entry& b) {
    return std::bit_cast<float>(std::byteswap(a.pi)) < std::bit_cast<float>(std::byteswap(b.pi));
  });
  std::memcpy(grid, entries.data(), cars * sizeof(Entry));
}

int QuickRaceLapsSetting() { return REXCVAR_GET(fm4_quick_race_laps); }

int QuickRaceLaps(int track_laps, uint32_t mode, int setting) {
  if (setting <= 0 || track_laps <= 0 || mode == 1 || mode == 0x22) {
    return track_laps;
  }
  return setting;
}

}  // namespace fm4_static_recomp
