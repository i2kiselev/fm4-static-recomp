// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <filesystem>
#include <string>

// A free camera for testing and screenshots (--fm4_free_camera=true): the game's view goes
// wherever it is put, in races, replays and photo mode (pause the race in PHOTO MODE to fly
// around a still track).
//
// Keyboard, while the game window has focus: F8 on or off (it starts where the game's camera
// is), W A S D move, R and F up and down, the arrow keys look around, Shift five times faster,
// Ctrl five times slower.
//
// For scripts, <state>\freecam.txt (read when it changes):
//   on                          start where the game's camera is
//   on <x> <y> <z> <yaw> <pitch> start there (metres, degrees; y is up, yaw 0 looks along +z)
//   off
// and while on, <state>\freecam_pose.txt holds "<x> <y> <z> <yaw> <pitch>" (twice a second).
namespace fm4_static_recomp::free_camera {

void SetStateFolder(const std::filesystem::path& folder);

// The same commands as freecam.txt ("on", "on x y z yaw pitch", "off"), plus "" for the pose, for the
// dev control channel. The reply is "x y z yaw pitch" (or "off"); false with an error in *reply.
bool Command(const std::string& line, std::string* reply);

// How fast the keys fly the camera: a multiplier (0.2 slow, 1 normal, 5 fast).
double Speed();
void SetSpeed(double speed);

}  // namespace fm4_static_recomp::free_camera
