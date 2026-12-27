// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#include "game_language.h"

#include <array>
#include <cctype>

#include <rex/cvar.h>
#include <rex/hash.h>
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

bool IsCarTokenKey(uint16_t key) {
  return key == 0xF915 || key == 0xA952 || key == 0x1B47;
}

bool RemoveCarTokenOffer(uint16_t key, std::u16string& text) {
  if (key == 0xF915) {
    text.clear();
    return true;
  }
  if (key == 0xA952) {
    const auto end = text.find_first_of(u".。");
    if (end == text.npos) return false;
    text.resize(end + 1);
    return true;
  }
  if (key != 0x1B47) return false;
  static constexpr std::u16string_view offers[] = {
      u" or {1} Car Tokens", u" ou {1} token(s)", u" 或 {1} 枚車輛代幣", u" nebo {1} auto kupon(y/ů)",
      u" oder {1} Auto-Gutscheine", u" o por {1} símbolos de coches", u" o por {1} símbolos ",
      u" ou {1} jeton(s) voiture", u" vagy {1} autózsetonért", u" o {1} gettoni vettura",
      u" またはカー トークン {1} 枚", u" 또는 {1}개의 차량 토큰", u" of {1} automunten",
      u" lub za cenę {1} żetonów samochodowych", u" или {1} жет.",
  };
  for (const auto offer : offers) {
    if (const auto at = text.find(offer); at != text.npos) {
      text.erase(at, offer.size());
      return true;
    }
  }
  return false;
}

bool RewriteHardWorldTourMessage(std::u16string& text) {
  // The key also names a car and a decal. Match only the original Calendar.str text
  // (XXH3 of its UTF-16 code units) so custom translations also stay intact.
  static constexpr struct {
    uint64_t original;
    std::u16string_view replacement;
  } messages[] = {
      {0xD13C00A8D1FF4D76ULL,
       u"Hard mode unlocks events by driver level. Race in EVENT LIST to level up, then try "
       u"World Tour again. You may also need a different car."},
      {0xB32F680550052B01ULL,
       u"No modo difícil, o nível do piloto libera eventos. Suba de nível na LISTA DE "
       u"EVENTOS e tente a Turnê Mundial de novo. Talvez precise de outro carro."},
      {0xC8FE55ECBE619A86ULL,
       u"困難模式會依車手等級解鎖賽事。請先在「賽事清單」中參賽提升等級，再試一次世界巡迴賽。您可能也需要換車。"},
      {0x4B9E2FB97DD860E4ULL,
       u"V těžkém režimu se závody odemykají podle úrovně jezdce. Vyberte SEZNAM ZÁVODŮ, "
       u"zvyšte svou úroveň a zkuste World Tour znovu. Možná budete potřebovat jiný vůz."},
      {0x6AB3866838E587D3ULL,
       u"Im schweren Modus schaltet die Fahrerstufe Rennen frei. Steigen Sie unter "
       u"VERANSTALTUNGEN auf und versuchen Sie die Welttournee erneut. Eventuell brauchen "
       u"Sie ein anderes Auto."},
      {0x30794ABBE5960639ULL,
       u"En el modo difícil, el nivel de piloto desbloquea eventos. Sube de nivel en LISTA "
       u"DE EVENTOS y vuelve al Circuito mundial. Puede que necesites otro coche."},
      {0xC7EA8CCCF6A9E91DULL,
       u"En mode difficile, les épreuves se débloquent selon le niveau du pilote. "
       u"Progressez dans LISTE ÉPREUVES puis réessayez le World Tour. Il vous faudra "
       u"peut-être une autre voiture."},
      {0xE1BB584D3C48109FULL,
       u"Nehéz módban a versenyzői szinted nyitja meg a versenyeket. Lépj szintet az "
       u"ESEMÉNYLISTA versenyein, majd próbáld újra a Világtúrát. Másik autóra is szükséged "
       u"lehet."},
      {0x2836CA243966E691ULL,
       u"In modalità difficile gli eventi si sbloccano in base al livello pilota. Sali di "
       u"livello in ELENCO EVENTI e riprova il World Tour. Potrebbe servirti un’altra auto."},
      {0xE67EA3B08D629385ULL,
       u"ハード モードではドライバー レベルに応じてイベントが解放されます。イベント リストでレベルを上げてから、もう一度ワールド "
       u"ツアーに挑戦してください。別のクルマが必要な場合もあります。"},
      {0x1F05D355F5EBB0DEULL,
       u"어려움 모드에서는 드라이버 레벨에 따라 이벤트가 열립니다. 이벤트 목록에서 레벨을 올린 후 월드 투어에 다시 도전하세요. 다른 자동차가 필요할 수도 "
       u"있습니다."},
      {0xC249A0DFC667D77FULL,
       u"In de moeilijke modus speel je events vrij met je coureursniveau. Verhoog je "
       u"niveau via EVENTOVERZICHT en probeer de wereldtour opnieuw. Mogelijk heb je ook "
       u"een andere auto nodig."},
      {0xA8452EAE6F39F79CULL,
       u"W trybie trudnym zawody odblokowujesz wraz z poziomem kierowcy. Wybierz LISTA "
       u"ZAWODÓW, awansuj i wróć do World Tour. Możesz też potrzebować innego auta."},
      {0xF7D43ED671A81D10ULL,
       u"На высокой сложности события открываются с ростом уровня водителя. Выберите СПИСОК "
       u"СОБЫТИЙ, повысьте уровень и вернитесь в мировой турнир. Может понадобиться другая "
       u"машина."},
  };
  const auto hash = XXH3_64bits(text.data(), text.size() * sizeof(char16_t));
  for (const auto& message : messages) {
    if (hash == message.original) {
      text = message.replacement;
      return true;
    }
  }
  return false;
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
