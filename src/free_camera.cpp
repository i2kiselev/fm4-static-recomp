// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "free_camera.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

REXCVAR_DEFINE_BOOL(fm4_free_camera, false, "Forza Motorsport 4",
                    "Development: a free camera for testing and screenshots (F8, or freecam.txt in the "
                    "state folder; see src/free_camera.h)");

namespace fm4_static_recomp::free_camera {
namespace {

using Clock = std::chrono::steady_clock;
constexpr double kPi = 3.14159265358979323846;

// The scene camera (the camera SceneCameraUpdate 0x82684188 updates): +0x0C its controller, +0x80 eye,
// +0xA0 forward, +0xB0 up, +0xC0 the view matrix (right, up and forward as columns, then the
// translation), +0x100 the field of view. Photo mode's controller keeps its own eye at +0xA0 and forward
// at +0xB0, which the scene's draws are recorded from too.
constexpr uint32_t kController = 0x0C, kEye = 0x80, kForward = 0xA0, kUp = 0xB0, kView = 0xC0;
constexpr uint32_t kControllerEye = 0xA0, kControllerForward = 0xB0;

struct Pose {
  double x = 0, y = 0, z = 0, yaw = 0, pitch = 0;  // metres; degrees (yaw 0 looks along +z, y is up)
};

struct State {
  std::mutex mutex;
  std::filesystem::path folder;
  bool active = false;
  bool capture = false;  // take the game's camera pose on the next update
  Pose pose;
  uint32_t camera = 0;  // the scene camera it drives (the first one updated after it starts)
  Clock::time_point last_update{}, last_poll{}, last_pose_write{};
  std::filesystem::file_time_type command_time{};
  bool f8_down = false;
  double speed = 1.0;  // the keys' speed multiplier (DEV TOOLS > CAMERA SPEED)
};

State& GetState() {
  static State state;
  return state;
}

float LoadFloat(const uint8_t* p) {
  uint32_t v = (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}

void StoreFloat(uint8_t* p, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}

uint32_t LoadWord(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

// The view matrix for a pose (the scene camera's +0xC0 layout), and its right, up and forward.
void PoseView(const Pose& p, float* view) {
  const double yaw = p.yaw * kPi / 180, pitch = p.pitch * kPi / 180;
  const float f[3] = {float(std::sin(yaw) * std::cos(pitch)), float(std::sin(pitch)), float(std::cos(yaw) * std::cos(pitch))};
  const float r[3] = {float(std::cos(yaw)), 0, float(-std::sin(yaw))};
  const float u[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]};
  const float pos[3] = {float(p.x), float(p.y), float(p.z)};
  const float dr = r[0] * pos[0] + r[1] * pos[1] + r[2] * pos[2], du = u[0] * pos[0] + u[1] * pos[1] + u[2] * pos[2],
              df = f[0] * pos[0] + f[1] * pos[1] + f[2] * pos[2];
  const float out[16] = {r[0], u[0], f[0], 0, r[1], u[1], f[1], 0, r[2], u[2], f[2], 0, -dr, -du, -df, 1};
  std::memcpy(view, out, sizeof(out));
}

#ifdef _WIN32
bool GameHasFocus() {
  DWORD pid = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &pid);
  return pid == GetCurrentProcessId();
}
bool Key(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }
#endif

// freecam.txt: a command, read when the file changes.
void PollCommand(State& state, Clock::time_point now) {
  if (now - state.last_poll < std::chrono::milliseconds(200) || state.folder.empty()) return;
  state.last_poll = now;
  const auto file = state.folder / "freecam.txt";
  std::error_code ec;
  const auto time = std::filesystem::last_write_time(file, ec);
  if (ec || time == state.command_time) return;
  state.command_time = time;
  std::ifstream in(file);
  std::string word;
  in >> word;
  if (word == "off") {
    state.active = false;
    REXLOG_INFO("Free camera: off");
  } else if (word == "on") {
    Pose pose;
    const bool given = static_cast<bool>(in >> pose.x >> pose.y >> pose.z >> pose.yaw >> pose.pitch);
    if (given) state.pose = pose;
    if (!state.active) state.camera = 0;
    state.capture = !given && !state.active;
    state.active = true;
    REXLOG_INFO("Free camera: on ({})", given ? "at the pose asked" : "where the game's camera is");
  }
}

void WritePoseFile(State& state, Clock::time_point now) {
  if (now - state.last_pose_write < std::chrono::milliseconds(500) || state.folder.empty()) return;
  state.last_pose_write = now;
  char text[160];
  std::snprintf(text, sizeof(text), "%.2f %.2f %.2f %.1f %.1f\n", state.pose.x, state.pose.y, state.pose.z,
                state.pose.yaw, state.pose.pitch);
  std::ofstream(state.folder / "freecam_pose.txt", std::ios::trunc) << text;
}

void Fly(State& state, double dt) {
#ifdef _WIN32
  if (!GameHasFocus()) return;
  double speed = 15 * state.speed, turn = 70 * std::min(state.speed, 2.0);  // m/s, degrees/s
  if (Key(VK_SHIFT)) speed *= 5, turn *= 2;
  if (Key(VK_CONTROL)) speed /= 5, turn /= 3;
  Pose& p = state.pose;
  p.yaw += ((Key(VK_RIGHT) ? 1 : 0) - (Key(VK_LEFT) ? 1 : 0)) * turn * dt;
  p.pitch = std::clamp(p.pitch + ((Key(VK_UP) ? 1 : 0) - (Key(VK_DOWN) ? 1 : 0)) * turn * dt, -89.0, 89.0);
  const double yaw = p.yaw * kPi / 180;
  const double ahead = (Key('W') ? 1 : 0) - (Key('S') ? 1 : 0);
  const double side = (Key('D') ? 1 : 0) - (Key('A') ? 1 : 0);
  const double up = (Key('R') ? 1 : 0) - (Key('F') ? 1 : 0);
  p.x += (std::sin(yaw) * ahead + std::cos(yaw) * side) * speed * dt;
  p.z += (std::cos(yaw) * ahead - std::sin(yaw) * side) * speed * dt;
  p.y += up * speed * dt;
#endif
}

}  // namespace

double Speed() {
  State& state = GetState();
  std::lock_guard lock(state.mutex);
  return state.speed;
}

void SetSpeed(double speed) {
  State& state = GetState();
  std::lock_guard lock(state.mutex);
  state.speed = std::clamp(speed, 0.05, 20.0);
}

bool Command(const std::string& line, std::string* reply) {
  State& state = GetState();
  std::lock_guard lock(state.mutex);
  if (!REXCVAR_GET(fm4_free_camera)) {
    *reply = "the free camera is not enabled (--fm4_free_camera=true)";
    return false;
  }
  std::istringstream in(line);
  std::string word;
  in >> word;
  if (word == "off") {
    state.active = false;
  } else if (word == "on") {
    Pose pose;
    const bool given = static_cast<bool>(in >> pose.x >> pose.y >> pose.z >> pose.yaw >> pose.pitch);
    if (given) state.pose = pose;
    if (!state.active) state.camera = 0;
    state.capture = !given && !state.active;
    state.active = true;
  } else if (!word.empty()) {
    *reply = "cam: on [x y z yaw pitch] | off | (nothing: the pose)";
    return false;
  }
  char text[160];
  std::snprintf(text, sizeof(text), "%.2f %.2f %.2f %.1f %.1f", state.pose.x, state.pose.y, state.pose.z,
                state.pose.yaw, state.pose.pitch);
  *reply = state.active ? (state.capture ? std::string("on (taking the game's camera pose)") : std::string(text))
                        : std::string("off");
  return true;
}

void SetStateFolder(const std::filesystem::path& folder) {
  State& state = GetState();
  std::lock_guard lock(state.mutex);
  state.folder = folder;
  // A command file left by an earlier session is not a command for this one.
  std::error_code ec;
  const auto time = std::filesystem::last_write_time(folder / "freecam.txt", ec);
  if (!ec) state.command_time = time;
}

}  // namespace fm4_static_recomp::free_camera

// The scene camera's update (SceneCameraUpdate 0x82684188, game thread), after its controller (photo
// mode, chase, replay...) updated it and SceneCameraTakePose copied the controller's pose in: the
// scene's views are built from it next, so the free camera's pose put here is what everything draws.
void Fm4SceneCameraUpdated(PPCRegister& r30) {
  using namespace fm4_static_recomp::free_camera;
  if (!REXCVAR_GET(fm4_free_camera)) return;
  State& state = GetState();
  std::lock_guard lock(state.mutex);
  const auto now = Clock::now();
#ifdef _WIN32
  const bool f8 = GameHasFocus() && Key(VK_F8);
  if (f8 && !state.f8_down) {
    state.active = !state.active;
    state.capture = state.active;
    state.camera = 0;
    REXLOG_INFO("Free camera: {} (F8)", state.active ? "on" : "off");
  }
  state.f8_down = f8;
#endif
  PollCommand(state, now);
  if (!state.active) return;
  if (!state.camera) {
    state.camera = r30.u32;
    REXLOG_INFO("Free camera: drives scene camera {:08X}", state.camera);
  }
  if (r30.u32 != state.camera) return;
  uint8_t* const membase = rex::system::kernel_state()->memory()->virtual_membase();
  uint8_t* const c = membase + r30.u32;
  if (state.capture) {
    const double fx = LoadFloat(c + kForward), fy = LoadFloat(c + kForward + 4), fz = LoadFloat(c + kForward + 8);
    state.pose = Pose{LoadFloat(c + kEye), LoadFloat(c + kEye + 4), LoadFloat(c + kEye + 8),
                      std::atan2(fx, fz) * 180 / kPi, std::asin(std::clamp(fy, -1.0, 1.0)) * 180 / kPi};
    state.capture = false;
    state.last_update = now;
  }
  const double dt = std::min(std::chrono::duration<double>(now - state.last_update).count(), 0.1);
  state.last_update = now;
  Fly(state, dt);
  float view[16];
  PoseView(state.pose, view);
  // The controller the pose came from: written only when it holds the scene camera's eye and forward
  // (photo mode's layout; another controller keeps other things there).
  const uint32_t controller = LoadWord(c + kController);
  uint8_t* const k = controller ? membase + controller : nullptr;
  bool same = k != nullptr;
  for (int i = 0; same && i < 3; ++i) {
    same = std::abs(LoadFloat(k + kControllerEye + i * 4) - LoadFloat(c + kEye + i * 4)) < 0.01f &&
           std::abs(LoadFloat(k + kControllerForward + i * 4) - LoadFloat(c + kForward + i * 4)) < 0.01f;
  }
  const float eye[3] = {float(state.pose.x), float(state.pose.y), float(state.pose.z)};
  const float forward[3] = {view[2], view[6], view[10]}, up[3] = {view[1], view[5], view[9]};
  for (int i = 0; i < 3; ++i) {
    StoreFloat(c + kEye + i * 4, eye[i]);
    StoreFloat(c + kForward + i * 4, forward[i]);
    StoreFloat(c + kUp + i * 4, up[i]);
    if (same) {
      StoreFloat(k + kControllerEye + i * 4, eye[i]);
      StoreFloat(k + kControllerForward + i * 4, forward[i]);
    }
  }
  for (int i = 0; i < 16; ++i) StoreFloat(c + kView + i * 4, view[i]);
  WritePoseFile(state, now);
}
