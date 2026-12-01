// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "dev_channel.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <string>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include "free_camera.h"
#include "scripted_input.h"

REXCVAR_DEFINE_BOOL(fm4_dev_tools, false, "Forza Motorsport 4",
                    "Development: the DEV TOOLS (a local control channel, \\\\.\\pipe\\fm4dev, for test "
                    "scripts; see src/dev_channel.h)");
REXCVAR_DEFINE_STRING(fm4_dev_pipe, "fm4dev", "Forza Motorsport 4",
                      "Development: the dev control channel's pipe name, \\\\.\\pipe\\<name> (another "
                      "name per copy when several run on one PC, e.g. for online tests)");

namespace fm4_static_recomp::dev_channel {
namespace {

// \\.\pipe\<fm4_dev_pipe>; a name with anything but letters, digits, '-' and '_' falls back to fm4dev.
std::wstring PipeName() {
  std::string name = REXCVAR_GET(fm4_dev_pipe);
  bool ok = !name.empty() && name.size() <= 64;
  for (const char c : name) {
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) {
      ok = false;
    }
  }
  if (!ok) name = "fm4dev";
  return L"\\\\.\\pipe\\" + std::wstring(name.begin(), name.end());
}

std::atomic<bool> g_listening{false};

uint8_t* Guest(uint32_t address) {
  return rex::system::kernel_state()->memory()->virtual_membase() + address;
}

bool ParseHex(const std::string& text, uint32_t* out) {
  char* end = nullptr;
  const unsigned long value = std::strtoul(text.c_str(), &end, 16);
  if (text.empty() || (end && *end)) return false;
  *out = uint32_t(value);
  return true;
}

uint32_t LoadWord(const uint8_t* p) {
  return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

std::string Run(const std::string& line) {
  std::istringstream in(line);
  std::string verb;
  in >> verb;
  std::string rest;
  std::getline(in, rest);
  if (!rest.empty() && rest[0] == ' ') rest.erase(0, 1);
  std::string error;
  if (verb == "ping") return "ok pong";
  if (verb == "press") {
    // the last token is the hold when it is a number
    std::string controls = rest;
    double hold = 0.15;
    const size_t space = rest.find_last_of(' ');
    if (space != std::string::npos) {
      char* end = nullptr;
      const double value = std::strtod(rest.c_str() + space + 1, &end);
      if (end && !*end && value > 0) {
        hold = value;
        controls = rest.substr(0, space);
      }
    }
    if (!QueuePress(controls, hold, &error)) return "error " + error;
    std::this_thread::sleep_for(std::chrono::duration<double>(hold + 0.05));
    return "ok";
  }
  if (verb == "shot") {
    if (rest.empty()) return "error shot <path.bmp>";
    return CaptureFrame(rest, &error) ? "ok " + rest : "error " + error;
  }
  if (verb == "cam") {
    std::string reply;
    return free_camera::Command(rest, &reply) ? "ok " + reply : "error " + reply;
  }
  if (verb == "cvar") {
    std::istringstream args(rest);
    std::string name, value;
    args >> name;
    std::getline(args, value);
    if (!value.empty() && value[0] == ' ') value.erase(0, 1);
    if (name.empty()) return "error cvar <name> [value]";
    if (!value.empty()) rex::cvar::SetFlagByName(name, value);
    return "ok " + rex::cvar::GetFlagByName(name);
  }
  if (verb == "peek" || verb == "peekf") {
    std::istringstream args(rest);
    std::string at;
    int words = 4;
    args >> at >> words;
    uint32_t address = 0;
    if (!ParseHex(at, &address) || words < 1 || words > 256) return "error peek <addr hex> [words 1-256]";
    std::string out = "ok";
    for (int i = 0; i < words; ++i) {
      const uint32_t w = LoadWord(Guest(address + i * 4));
      char text[32];
      if (verb == "peekf") {
        float f;
        std::memcpy(&f, &w, 4);
        std::snprintf(text, sizeof(text), " %.4f", f);
      } else {
        std::snprintf(text, sizeof(text), " %08X", w);
      }
      out += text;
    }
    return out;
  }
  if (verb == "poke") {
    std::istringstream args(rest);
    std::string at, word;
    args >> at;
    uint32_t address = 0, value = 0;
    if (!ParseHex(at, &address)) return "error poke <addr hex> <word hex> [...]";
    int n = 0;
    while (args >> word) {
      if (!ParseHex(word, &value)) return "error bad word " + word;
      uint8_t* p = Guest(address + n * 4);
      p[0] = uint8_t(value >> 24);
      p[1] = uint8_t(value >> 16);
      p[2] = uint8_t(value >> 8);
      p[3] = uint8_t(value);
      ++n;
    }
    return "ok " + std::to_string(n);
  }
  if (verb == "wait") {
    const int ms = std::atoi(rest.c_str());
    if (ms < 0 || ms > 600000) return "error wait <ms 0-600000>";
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    return "ok";
  }
  return "error commands: ping, press, shot, cam, cvar, peek, peekf, poke, wait";
}

#ifdef _WIN32
void Serve() {
  for (;;) {
    HANDLE pipe = CreateNamedPipeW(PipeName().c_str(), PIPE_ACCESS_DUPLEX,
                                   PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                                   64 * 1024, 64 * 1024, 0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) {
      REXLOG_ERROR("Dev channel: cannot create the pipe ({})", GetLastError());
      g_listening = false;
      return;
    }
    if (ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
      std::string buffer;
      char chunk[4096];
      DWORD got = 0;
      while (ReadFile(pipe, chunk, sizeof(chunk), &got, nullptr) && got) {
        buffer.append(chunk, got);
        size_t end;
        while ((end = buffer.find('\n')) != std::string::npos) {
          std::string line = buffer.substr(0, end);
          buffer.erase(0, end + 1);
          if (!line.empty() && line.back() == '\r') line.pop_back();
          if (line.empty()) continue;
          const std::string reply = Run(line) + "\n";
          DWORD written = 0;
          WriteFile(pipe, reply.data(), DWORD(reply.size()), &written, nullptr);
        }
      }
    }
    DisconnectNamedPipe(pipe);
    CloseHandle(pipe);
  }
}
#endif

}  // namespace

bool Listening() { return g_listening; }

void Start() {
  if (!REXCVAR_GET(fm4_dev_tools)) return;
#ifdef _WIN32
  g_listening = true;
  std::thread(Serve).detach();
  const std::wstring pipe = PipeName();
  REXLOG_INFO("Dev channel: listening on {}", std::string(pipe.begin(), pipe.end()));
#endif
}

}  // namespace fm4_static_recomp::dev_channel
