// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include <catch2/catch_test_macros.hpp>

#include <cstdint>

#include "quick_restart.h"

namespace {

using fm4_static_recomp::QuickRestart;
using fm4_static_recomp::QuickRestartButton;

constexpr uint16_t kLeft = 0x0004, kRight = 0x0008, kStart = 0x0010, kA = 0x1000, kB = 0x2000;
constexpr double kStep = 0.01;

// A race being driven, with the pad read every 10 ms; the fields are what the game shows.
struct Race {
  explicit Race(bool tap = false) {
    quick.set_trigger(kLeft);
    quick.set_tap(tap);
  }

  // Runs for `seconds`, ORing up the buttons pressed in that time.
  uint16_t Run(double seconds) {
    uint16_t pressed = 0;
    for (const double end = frame.now + seconds; frame.now < end - kStep / 2; frame.now += kStep) {
      pressed = uint16_t(pressed | quick.Update(frame));
    }
    return pressed;
  }

  QuickRestart quick;
  QuickRestart::Frame frame{.now = 100, .driving = true, .race_view = true};
};

// START goes in; the pause menu opens and its restart handler runs; the race reloads.
void PauseAndReload(Race& race) {
  CHECK(race.Run(0.2) & kStart);
  race.frame.driving = false;  // the pause menu
  race.Run(0.05);
  CHECK(race.quick.wants_direct());
  race.frame.direct_done = true;
  race.Run(0.05);
  CHECK(race.quick.wants_start());
  race.frame.direct_done = false;
  race.frame.race_view = false;  // loading, the pre-race screen
  race.Run(1.0);
  race.frame.race_view = true;
  race.frame.countdown = true;
  race.frame.driving = true;
  race.Run(0.05);
}

}  // namespace

TEST_CASE("Only the two D-pad sides name a button", "[quick_restart]") {
  CHECK(QuickRestartButton("dpad_left") == kLeft);
  CHECK(QuickRestartButton("dpad_right") == kRight);
  CHECK(QuickRestartButton("off") == 0);
  CHECK(QuickRestartButton("x") == 0);
  CHECK(QuickRestartButton("") == 0);
}

TEST_CASE("Off presses nothing", "[quick_restart]") {
  Race race;
  race.quick.set_trigger(0);
  CHECK_FALSE(race.quick.enabled());
  race.frame.pad = kLeft;
  CHECK(race.Run(2.0) == 0);
  CHECK_FALSE(race.quick.holding());
}

TEST_CASE("HOLD requires two seconds before restarting", "[quick_restart]") {
  Race race;
  race.frame.now = 0.0;
  race.frame.pad = kLeft;
  CHECK(race.quick.Update(race.frame) == 0);
  CHECK(race.quick.fade_seconds() == 1.95);
  race.frame.now = 1.9999;
  CHECK(race.quick.Update(race.frame) == 0);
  REQUIRE(race.quick.holding());
  race.frame.now = 2.0;
  CHECK(race.quick.Update(race.frame) == 0);
  CHECK(race.quick.running());
  race.frame.now += kStep;
  PauseAndReload(race);
  CHECK_FALSE(race.quick.running());
  // Still held: nothing starts again until it is let go.
  CHECK(race.Run(5.0) == 0);
  CHECK_FALSE(race.quick.holding());
  race.frame.pad = 0;
  race.frame.countdown = false;
  race.Run(QuickRestart::kGoOnScreen + 0.1);
  race.frame.pad = kLeft;
  race.Run(0.05);
  CHECK(race.quick.holding());
}

TEST_CASE("HOLD let go during the fade cancels", "[quick_restart]") {
  Race race;
  race.frame.pad = kLeft;
  race.Run(0.2);
  CHECK(race.quick.holding());
  race.frame.pad = 0;
  CHECK(race.Run(1.0) == 0);
  CHECK_FALSE(race.quick.holding());
  CHECK_FALSE(race.quick.running());
}

TEST_CASE("TAP restarts from one press", "[quick_restart]") {
  Race race(true);
  race.frame.pad = kLeft;
  race.Run(0.03);
  race.frame.pad = 0;
  CHECK(race.quick.holding());
  CHECK(race.quick.fade_seconds() == 0.3);
  // Let go: the fade goes on all the same.
  CHECK(race.Run(QuickRestart::kTapFade - 0.08) == 0);
  CHECK(race.quick.holding());
  PauseAndReload(race);
  CHECK_FALSE(race.quick.running());
}

TEST_CASE("Nothing during a start sequence, until GO has gone, or off the track",
          "[quick_restart]") {
  Race race;
  race.frame.countdown = true;
  race.frame.pad = kLeft;
  CHECK(race.Run(2.0) == 0);
  race.frame.countdown = false;
  CHECK(race.Run(QuickRestart::kGoOnScreen - 0.1) == 0);
  CHECK_FALSE(race.quick.holding());
  race.frame.pad = 0;
  race.Run(0.2);
  race.frame.pad = kLeft;
  race.Run(0.05);
  CHECK(race.quick.holding());

  Race menu;
  menu.frame.driving = false;
  menu.frame.pad = kLeft;
  CHECK(menu.Run(2.0) == 0);
  menu.frame.driving = true;
  menu.frame.race_view = false;  // a replay, photo mode
  CHECK(menu.Run(2.0) == 0);
  CHECK_FALSE(menu.quick.holding());
}

TEST_CASE("A pause menu whose restart never runs is closed with B", "[quick_restart]") {
  Race race;
  race.frame.pad = kLeft;
  race.Run(QuickRestart::kHoldSeconds);
  CHECK(race.Run(0.2) & kStart);
  race.frame.driving = false;
  race.Run(0.05);
  CHECK(race.quick.wants_direct());
  const uint16_t pressed = race.Run(1.2);
  CHECK(pressed & kB);
  CHECK_FALSE(pressed & kA);
  CHECK_FALSE(race.quick.running());
}

TEST_CASE("A pre-race screen still up after START RACE gets A", "[quick_restart]") {
  Race race;
  race.frame.pad = kLeft;
  race.Run(QuickRestart::kHoldSeconds);
  race.Run(0.2);
  race.frame.driving = false;
  race.Run(0.05);
  race.frame.direct_done = true;
  race.Run(0.05);
  race.frame.direct_done = false;
  race.frame.race_view = false;
  CHECK_FALSE(race.Run(1.0) & kA);
  race.frame.prerace_stuck = true;
  CHECK(race.Run(1.0) & kA);
  race.frame.prerace_stuck = false;
  race.frame.race_view = true;
  race.frame.driving = true;
  race.Run(0.05);
  CHECK_FALSE(race.quick.running());
}

TEST_CASE("A restart that lands on another menu gives the player the screen back", "[quick_restart]") {
  Race race;
  race.frame.pad = kLeft;
  race.Run(QuickRestart::kHoldSeconds);
  race.Run(0.2);
  race.frame.driving = false;
  race.Run(0.05);
  race.frame.direct_done = true;
  race.Run(0.05);
  race.frame.direct_done = false;
  race.frame.race_view = false;  // loading
  race.Run(1.0);
  CHECK(race.quick.running());
  race.frame.menu_waiting = true;  // a message box instead of the pre-race screen
  CHECK_FALSE(race.Run(0.05) & kA);
  CHECK_FALSE(race.quick.running());
}

TEST_CASE("The button stays off the game until it is let go after a restart", "[quick_restart]") {
  Race race;
  race.frame.pad = kLeft;
  race.Run(QuickRestart::kHoldSeconds);
  race.Run(0.2);
  CHECK(race.quick.running());
  race.frame.driving = false;
  race.Run(0.05);
  race.frame.direct_done = true;
  race.Run(0.05);
  race.frame.direct_done = false;
  race.frame.race_view = false;
  race.Run(1.0);
  race.frame.race_view = true;
  race.frame.driving = true;
  race.Run(0.05);
  CHECK(race.quick.releasing());  // still held
  race.frame.pad = 0;
  race.Run(0.05);
  CHECK_FALSE(race.quick.releasing());
}

TEST_CASE("A dirty lap restarts with no button when AUTO RESTART is on", "[quick_restart]") {
  Race race;
  race.quick.set_auto(true);
  race.frame.dirty_lap = true;
  race.Run(0.03);
  CHECK(race.quick.holding());
  CHECK(race.quick.fade_seconds() == 0.3);
  // Committed as TAP is: no button held, the fade goes on.
  CHECK(race.Run(QuickRestart::kTapFade - 0.08) == 0);
  CHECK(race.quick.holding());
  PauseAndReload(race);
  CHECK_FALSE(race.quick.running());
  // The restarted lap is clean again: nothing more.
  race.frame.dirty_lap = false;
  race.frame.countdown = false;
  CHECK(race.Run(QuickRestart::kGoOnScreen + 1.0) == 0);
  CHECK_FALSE(race.quick.holding());
}

TEST_CASE("A dirty lap does nothing with AUTO RESTART off, in a countdown or off the track",
          "[quick_restart]") {
  Race race;
  race.frame.dirty_lap = true;
  CHECK(race.Run(2.0) == 0);
  CHECK_FALSE(race.quick.holding());

  // AUTO RESTART goes with QUICK RESTART: with no trigger set, nothing.
  Race no_quick;
  no_quick.quick.set_trigger(0);
  no_quick.quick.set_auto(true);
  no_quick.frame.dirty_lap = true;
  CHECK_FALSE(no_quick.quick.enabled());
  CHECK(no_quick.Run(2.0) == 0);
  CHECK_FALSE(no_quick.quick.holding());

  Race countdown;
  countdown.quick.set_auto(true);
  countdown.frame.dirty_lap = true;
  countdown.frame.countdown = true;
  CHECK(countdown.Run(2.0) == 0);
  CHECK_FALSE(countdown.quick.holding());

  Race menu;
  menu.quick.set_auto(true);
  menu.frame.dirty_lap = true;
  menu.frame.driving = false;
  CHECK(menu.Run(2.0) == 0);
  CHECK_FALSE(menu.quick.holding());
}

TEST_CASE("The button still works with AUTO RESTART on", "[quick_restart]") {
  Race race;
  race.quick.set_auto(true);
  race.frame.pad = kLeft;
  race.Run(0.2);
  CHECK(race.quick.holding());
  race.frame.pad = 0;  // HOLD let go: cancelled, as without AUTO RESTART
  race.Run(0.5);
  CHECK_FALSE(race.quick.holding());
  CHECK_FALSE(race.quick.running());
}

TEST_CASE("In rewind, where START does nothing, A resumes and START opens the pause menu", "[quick_restart]") {
  Race race(true);
  race.frame.pad = kLeft;
  race.Run(0.03);
  race.frame.pad = 0;
  race.Run(QuickRestart::kTapFade);
  // Rewind's RESUME FROM HERE / REWIND FURTHER / CANCEL: START does nothing, the race view stays.
  const uint16_t first = race.Run(0.9);
  CHECK(first & kStart);
  CHECK(first & kA);  // RESUME FROM HERE
  // Driving again: the next START opens the pause menu, and the restart goes on as usual.
  CHECK(race.Run(0.6) & kStart);
  race.frame.driving = false;
  race.Run(0.05);
  CHECK(race.quick.wants_direct());
}

TEST_CASE("A pause menu that opens at once gets no A", "[quick_restart]") {
  Race race(true);
  race.frame.pad = kLeft;
  race.Run(0.03);
  race.frame.pad = 0;
  race.Run(QuickRestart::kTapFade);
  const uint16_t pressed = race.Run(0.2);
  CHECK(pressed & kStart);
  race.frame.driving = false;
  CHECK_FALSE((pressed | race.Run(0.3)) & kA);
}

TEST_CASE("START that never opens a pause menu, even after A, gives up", "[quick_restart]") {
  Race race(true);
  race.frame.pad = kLeft;
  race.Run(0.03);
  race.frame.pad = 0;
  race.Run(QuickRestart::kTapFade);
  race.Run(9.0);  // the game never leaves the race view
  CHECK_FALSE(race.quick.running());
  CHECK(race.Run(1.0) == 0);
}
