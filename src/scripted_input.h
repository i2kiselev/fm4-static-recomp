// Portions copyright (c) 2026, Pinyon Shift contributors (BSD 3-Clause: see THIRD_PARTY_NOTICES.md).
// Copyright (c) 2026, i2kiselev (BSD 3-Clause: see LICENSE in the repository root).
#pragma once

#include <functional>
#include <string>

#include <rex/runtime.h>

namespace rex::ui {
class Presenter;
}

namespace fm4_static_recomp {

// When FM4_STATIC_RECOMP_INPUT_SCRIPT names a script, replaces the input system with
// a gamepad and a keyboard that play it, so a route runs without window focus.
// Each line is "<start seconds> <duration seconds> <control>..." from process
// start; controls are A B X Y START BACK UP DOWN LEFT RIGHT LB RB LS RS and
// RT= LT= (0..1), LX= LY= RX= RY= (-1..1), SET:<option>=<value>, which sets a
// runtime option once when the step starts, and KEY:<key> (Return, Down, W...),
// which a scripted keyboard holds instead. '#' starts a comment. The file is
// re-read when it changes, so steps can be appended while the game runs. A
// line "@<name>" makes the times of the lines after it count from an input
// event (MarkInputEvent); a bare "@" goes back to process start.
void ConfigureScriptedInput(rex::RuntimeConfig& config);

// Marks a point in the game that script lines after "@<name>" count their time
// from (the nth such line follows the nth mark), and that a recording started
// through FM4_STATIC_RECOMP_INPUT_RECORD restarts its time base at.
void MarkInputEvent(const std::string& name);

// With a script active, writes the guest output as a BMP whenever a file named
// "<script>.shot" appears holding the destination path. The capture does not
// depend on the window being visible.
void StartCaptureWatcher(std::function<rex::ui::Presenter*()> presenter);

// For the dev control channel (src/dev_channel.h), with scripted input active:
// presses the controls ("A", "DOWN", "LX=-1", "KEY:F6", ...) now for `hold` seconds; false and
// *error when a control is unknown or scripted input is off.
bool QueuePress(const std::string& controls, double hold, std::string* error);
// Writes the game's current frame to a BMP (the guest output, without host overlays).
bool CaptureFrame(const std::string& path, std::string* error);

}  // namespace fm4_static_recomp
