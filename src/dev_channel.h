// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

// The dev control channel (--fm4_dev_tools=true): a local named pipe, \\.\pipe\fm4dev (another name per
// copy with --fm4_dev_pipe), taking one command per line and answering each when it is done, so test
// scripts drive the game without key files, log polling or window captures. tools/devctl.py is a client:
//   python tools/devctl.py ping "cam on" "shot C:/frame.bmp"
//   ping                          pong
//   press <controls> [seconds]    scripted input now ("A", "DOWN", "LX=-1 RT=1", "KEY:F6"), answered
//                                 after the hold (needs FM4_STATIC_RECOMP_INPUT_SCRIPT)
//   shot <path.bmp>               the game's current frame, written before the answer
//   cam [on [x y z yaw pitch] | off]   the free camera (--fm4_free_camera=true); answers the pose
//   cvar <name> [value]           read or set an option
//   peek <guest addr hex> [words] big-endian words; peekf for floats
//   poke <guest addr hex> <word hex> [...]
//   wait <ms>                     answered after that long
// Answers start with "ok" or "error". Windows only.
namespace fm4_static_recomp::dev_channel {

void Start();
// True while the pipe is up (DEV TOOLS shows it).
bool Listening();

}  // namespace fm4_static_recomp::dev_channel
