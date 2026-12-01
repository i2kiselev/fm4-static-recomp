// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <string>

namespace fm4_static_recomp::online {

// A PNG thumbnail at half size (each 2x2 block averaged), re-encoded: about a quarter of the bytes to put on and fetch
// from the public board. The original is returned when it can't be read or the result isn't smaller.
std::string ShrinkThumbnail(const std::string& png);

}  // namespace fm4_static_recomp::online
