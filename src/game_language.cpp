// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "game_language.h"

#include <array>
#include <cctype>

#include <rex/cvar.h>
#include <rex/logging.h>

REXCVAR_DEFINE_STRING(fm4_language, "", "Forza Motorsport 4",
                      "The game's language: en-US, en-GB, fr, de, it, es, es-MX, pl, ru, ja, ko, "
                      "zh-TW, pt-BR, cs, hu or nl; empty keeps user_language and user_country");

namespace fm4_static_recomp {
namespace {

// Each pair checked against the StringTables and VO files the game opens with it. Czech and
// Hungarian come from the country under English; Simplified Chinese, Swedish, Turkish and
// Norwegian fall back to US English, so they are not offered.
constexpr std::array kLanguages = {
    GameLanguage{"en-US", 1, 103}, GameLanguage{"en-GB", 1, 35}, GameLanguage{"fr", 4, 34},
    GameLanguage{"de", 3, 24},     GameLanguage{"it", 6, 50},    GameLanguage{"es", 5, 31},
    GameLanguage{"es-MX", 5, 71},  GameLanguage{"pl", 11, 82},   GameLanguage{"ru", 12, 88},
    GameLanguage{"ja", 2, 53},     GameLanguage{"ko", 7, 56},    GameLanguage{"zh-TW", 8, 101},
    GameLanguage{"pt-BR", 9, 13},  GameLanguage{"cs", 1, 23},    GameLanguage{"hu", 1, 42},
    GameLanguage{"nl", 16, 74},
};

bool EqualsIgnoringCase(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

}  // namespace

std::span<const GameLanguage> GameLanguages() {
  return kLanguages;
}

const GameLanguage* FindGameLanguage(std::string_view code) {
  for (const auto& language : kLanguages) {
    if (EqualsIgnoringCase(language.code, code)) {
      return &language;
    }
  }
  return nullptr;
}

bool ApplyGameLanguage() {
  const std::string code = REXCVAR_GET(fm4_language);
  if (code.empty()) {
    return true;
  }
  const GameLanguage* const language = FindGameLanguage(code);
  if (!language) {
    REXLOG_ERROR("Language: the game has no text for fm4_language={}; use one of {}", code,
                 GameLanguageCodes());
    return false;
  }
  rex::cvar::SetFlagByName("user_language", std::to_string(language->language));
  rex::cvar::SetFlagByName("user_country", std::to_string(language->country));
  REXLOG_INFO("Language: {} (user_language {}, user_country {})", language->code,
              language->language, language->country);
  return true;
}

std::string GameLanguageCodes() {
  std::string codes;
  for (const auto& language : kLanguages) {
    if (!codes.empty()) {
      codes += ", ";
    }
    codes += language.code;
  }
  return codes;
}

bool IsSaveWarningKey(uint16_t key) {
  switch (key) {
    case 0x83F6:  // Main, saving content
    case 0x10C2:  // InGame, ghost
    case 0x8BA0:
    case 0xE0D0:  // InGame, replay
    case 0x426D:  // InGame, leaderboard
    case 0x5EAC:
    case 0x3DCE:  // Storefront, download and save
      return true;
    default:
      return false;
  }
}

bool RewriteSaveWarning(std::u16string& text) {
  // Livery and multiplayer share some of these keys. Match the warning in the loaded
  // translation so their text and any unrecognized translations stay intact.
  static constexpr struct {
    std::u16string_view original;
    std::u16string_view replacement;
  } endings[] = {
      {u"TURN OFF YOUR CONSOLE.", u"TURN OFF YOUR PC."},
      {u"turn off your console.", u"turn off your PC."},
      {u"PAS VOTRE CONSOLE.", u"PAS VOTRE PC."},
      {u"pas votre console.", u"pas votre PC."},
      {u"IHRE KONSOLE NICHT AUS.", u"IHREN PC NICHT AUS."},
      {u"Ihre Konsole nicht aus.", u"Ihren PC nicht aus."},
      {u"spegnere la console.", u"spegnere il PC."},
      {u"APAGUES TU CONSOLA.", u"APAGUES TU PC."},
      {u"apagues tu consola.", u"apagues tu PC."},
      {u"apagues la consola.", u"apagues la PC."},
      {u"WYŁĄCZAJ KONSOLI.", u"WYŁĄCZAJ PC."},
      {u"wyłączaj konsoli.", u"wyłączaj PC."},
      {u"ВЫКЛЮЧАЙТЕ КОНСОЛЬ.", u"ВЫКЛЮЧАЙТЕ ПК."},
      {u"выключайте консоль.", u"выключайте ПК."},
      {u"отключайте консоль.", u"выключайте ПК."},
      {u"Xbox 360 本体の電源を切らないでください", u"PC の電源を切らないでください"},
      {u"本体の電源を切らないでください", u"PC の電源を切らないでください"},
      {u"본체를 끄지 마십시오.", u"PC를 끄지 마십시오."},
      {u"Xbox 360 전원을 끄지 마십시오.", u"PC의 전원을 끄지 마십시오."},
      {u"請勿關閉主機。", u"請勿關閉電腦。"},
      {u"DESLIGUE O CONSOLE.", u"DESLIGUE O PC."},
      {u"desligue o seu console.", u"desligue o seu PC."},
      {u"KONZOLU NEVYPÍNEJTE.", u"PC NEVYPÍNEJTE."},
      {u"Nevypínejte konzolu.", u"Nevypínejte PC."},
      {u"ki a konzolt.", u"ki a PC-t."},
      {u"DE CONSOLE NIET UIT.", u"DE PC NIET UIT."},
      {u"de console niet uit.", u"de PC niet uit."},
  };
  for (const auto& [original, replacement] : endings) {
    if (text.ends_with(original)) {
      text.replace(text.size() - original.size(), original.size(), replacement);
      return true;
    }
  }
  return false;
}

}  // namespace fm4_static_recomp
