// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace fm4_static_recomp {

// fm4_language: the language FM4 shows, one of the text sets on Disc 1. The game picks its text
// and voice-over from the console's language and country settings; the country alone selects
// the regional sets (UK English, Mexican Spanish) and the ones without a console language
// (Czech, Hungarian).
struct GameLanguage {
  std::string_view code;
  uint32_t language;  // user_language
  uint32_t country;   // user_country
};

std::span<const GameLanguage> GameLanguages();

// Case-insensitive; null for a code the game has no text for.
const GameLanguage* FindGameLanguage(std::string_view code);

// "en-US, en-GB, ...", for the message that refuses an unknown code.
std::string GameLanguageCodes();

// Sets user_language and user_country from fm4_language, when it is given. False, with the
// valid codes logged, for a code the game has no text for: the start stops there.
bool ApplyGameLanguage();

bool IsCarTokenKey(uint16_t key);
bool RemoveCarTokenOffer(uint16_t key, std::u16string& text);

inline constexpr uint16_t kNoWorldTourEventsKey = 0x712C;
bool RewriteHardWorldTourMessage(std::u16string& text);

bool IsSaveWarningKey(uint16_t key);
bool RewriteSaveWarning(std::u16string& text);

}  // namespace fm4_static_recomp
