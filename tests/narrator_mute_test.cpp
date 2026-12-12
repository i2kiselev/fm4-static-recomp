// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <latch>
#include <regex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <rex/cvar.h>

#include "narrator_mute.h"
#include "test_game_root.h"

using fm4_static_recomp::ShouldMuteNarratorEvent;

namespace {
struct Setting {
  Setting() { rex::cvar::SetFlagByName("fm4_mute_narrator", "false"); }
  ~Setting() { rex::cvar::SetFlagByName("fm4_mute_narrator", "false"); }
};

uint32_t EventId(std::string_view name) {
  uint32_t hash = 0xFFFFFFFF;
  for (const unsigned char c : name) {
    const uint32_t lower = c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
    hash = std::rotl(hash ^ lower, 7);
  }
  return hash;
}
}  // namespace

TEST_CASE("Narrator playback follows the current setting without a game or bank owner", "[narrator]") {
  Setting setting;
  CHECK_FALSE(ShouldMuteNarratorEvent(0x7FE338E6));
  REQUIRE(rex::cvar::SetFlagByName("fm4_mute_narrator", "true"));
  CHECK(ShouldMuteNarratorEvent(0x7FE338E6));
  CHECK(ShouldMuteNarratorEvent(0xB829DD71));
  CHECK(ShouldMuteNarratorEvent(0x16CAF328));
  CHECK_FALSE(ShouldMuteNarratorEvent(0));
  CHECK_FALSE(ShouldMuteNarratorEvent(0xFFFFFFFF));
  REQUIRE(rex::cvar::SetFlagByName("fm4_mute_narrator", "false"));
  CHECK_FALSE(ShouldMuteNarratorEvent(0x7FE338E6));
}

TEST_CASE("Every disc narrator event is muted without muting other UI events", "[narrator][disc]") {
  Setting setting;
  std::ifstream file(TestGameRoot() / "Media/audio/UI/ui4audio.xml", std::ios::binary);
  if (!file) SKIP("Media/audio/UI/ui4audio.xml not found");
  const std::string xml((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  const std::regex event(R"event(<event\s+play="([^"]+)")event");
  REQUIRE(EventId("VO_UI_CareerMain") == 0x7FE338E6);
  REQUIRE(rex::cvar::SetFlagByName("fm4_mute_narrator", "true"));
  size_t narrator = 0;
  size_t other = 0;
  for (auto it = std::sregex_iterator(xml.begin(), xml.end(), event); it != std::sregex_iterator(); ++it) {
    const std::string name = (*it)[1];
    const bool voice = name.starts_with("VO_");
    INFO(name);
    CHECK(ShouldMuteNarratorEvent(EventId(name)) == voice);
    if (voice) ++narrator; else ++other;
  }
  CHECK(narrator == 142);
  CHECK(other > 100);
  for (const auto name : {"Autovista", "Jeremy_Clarkson", "CarBowlingPoints", "Accept", "Spinner", "Voice_Accept"}) {
    INFO(name);
    CHECK_FALSE(ShouldMuteNarratorEvent(EventId(name)));
  }
}

TEST_CASE("Concurrent narrator dispatch cannot retain an earlier toggle or require shutdown", "[narrator]") {
  Setting setting;
  std::latch started{4};
  std::atomic<bool> stop{false};
  std::atomic<size_t> reads{0};
  std::atomic<bool> unrelated_muted{false};
  std::vector<std::thread> readers;
  const auto stop_readers = [&] {
    stop.store(true);
    for (auto& reader : readers) reader.join();
  };
  try {
    for (int i = 0; i < 4; ++i) {
      readers.emplace_back([&] {
        ShouldMuteNarratorEvent(0x7FE338E6);
        reads.fetch_add(1);
        started.count_down();
        while (!stop.load()) {
          ShouldMuteNarratorEvent(0x7FE338E6);
          if (ShouldMuteNarratorEvent(0)) unrelated_muted.store(true);
          reads.fetch_add(1);
        }
      });
    }
    started.wait();
    for (int i = 0; i < 1000; ++i) {
      rex::cvar::SetFlagByName("fm4_mute_narrator", i % 2 ? "false" : "true");
    }
  } catch (...) {
    stop_readers();
    throw;
  }
  stop_readers();
  CHECK(reads.load() > 0);
  CHECK_FALSE(unrelated_muted.load());
  CHECK_FALSE(ShouldMuteNarratorEvent(0x7FE338E6));
  REQUIRE(rex::cvar::SetFlagByName("fm4_mute_narrator", "true"));
  CHECK(ShouldMuteNarratorEvent(0x7FE338E6));
}
