// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>

#include "built_in_defaults.h"

TEST_CASE("FM4 defaults to scheduler placement on desktop Linux", "[defaults]") {
#if defined(__linux__) && !defined(__ANDROID__)
  CHECK(fm4_static_recomp::BuiltInDefault("gpu_recorder_own_core") == "false");
  CHECK(fm4_static_recomp::BuiltInDefault("linux_thread_cores") == "");
#else
  CHECK_FALSE(fm4_static_recomp::BuiltInDefault("gpu_recorder_own_core").has_value());
  CHECK_FALSE(fm4_static_recomp::BuiltInDefault("linux_thread_cores").has_value());
#endif
}
