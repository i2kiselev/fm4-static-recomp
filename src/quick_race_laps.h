// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>

namespace fm4_static_recomp {

// fm4_quick_race_laps: 0 keeps each track's own Quick Race lap count (Tracks.QuickRaceLapCount
// in gamedb.slt), 1 to kQuickRaceLapsMax replaces it on every track that has one.
inline constexpr int kQuickRaceLapsMax = 99;

int QuickRaceLapsSetting();

inline constexpr int kQuickRaceGridDefault = 12;
inline constexpr int kQuickRaceGridMax = 16;
inline constexpr int kQuickRaceGridRandom = -1;
inline constexpr int kQuickRaceGridReverse = -2;

int QuickRaceGridSizeSetting();
int QuickRaceGridPositionSetting();
// Returns a one-based place, 0 to keep the game order, or kQuickRaceGridReverse for the whole field.
int QuickRaceGridPosition(int setting, int cars, uint32_t mode, uint8_t order);
void SortQuickRaceGridByPi(uint8_t* grid, int cars);
int QuickRaceOpponents(int opponents, uint32_t mode, bool drag, int grid_size);

// The lap count race setup takes for a track whose database count is `track_laps`, in game
// mode `mode`. The Kinect modes (1, 0x22) read their own column and keep it; a track without
// a Quick Race count (0) keeps it.
int QuickRaceLaps(int track_laps, uint32_t mode, int setting);

}  // namespace fm4_static_recomp
