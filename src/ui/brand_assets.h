// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <array>
#include <string>

#include "ui/hostui/ui_archive.h"

namespace fm4_static_recomp::brand {
namespace detail {
#include "ui/brand_copy_recipe.inc"
}

struct Member {
  std::string_view name;
  uint32_t stock_size, stock_crc, expanded_size, expanded_crc;
  size_t recipe_bytes;
  std::span<const uint8_t> compressed;
};

inline constexpr Member kMembers[] = {
    {"115_c_buy_mfrselect.bgf", 145774, 0x80ce0a41, 155980, 0xaf59083c, detail::kBrandBGFRecipeBytes, detail::kBrandBGFRecipe},
    {"115_c_buy_mfrselect.bsg", 37569, 0xaa527dac, 41235, 0x4949ee17, detail::kBrandBSGRecipeBytes, detail::kBrandBSGRecipe},
    {"115_c_buy_mfrselect.fbf", 183927, 0x3d5d07fa, 194991, 0xce28121d, detail::kBrandFBFRecipeBytes, detail::kBrandFBFRecipe},
    {"108_c_buy_carselect.bgf", 297693, 0x28f28766, 318183, 0x6fe2244d, detail::kCarBGFRecipeBytes, detail::kCarBGFRecipe},
    {"108_c_buy_carselect.bsg", 74819, 0x48b08fe0, 82817, 0x50bd55e4, detail::kCarBSGRecipeBytes, detail::kCarBSGRecipe},
    {"108_c_buy_carselect.fbf", 427612, 0xe22aa24e, 453844, 0x64f63519, detail::kCarFBFRecipeBytes, detail::kCarFBFRecipe},
};
using Assets = std::array<std::vector<uint8_t>, std::size(kMembers)>;

inline std::optional<Assets> Expand(const hostui::UiArchive& archive) {
  Assets out;
  for (size_t i = 0; i < out.size(); ++i) {
    const auto& m = kMembers[i];
    auto stock = archive.Read("scenes/ui4/" + std::string(m.name));
    if (!stock || stock->size() != m.stock_size || hostui::Crc32(*stock) != m.stock_crc) return {};
    auto ranges = hostui::DecompressXmem(m.compressed, m.recipe_bytes);
    if (!ranges || ranges->size() % 8) return {};
    const auto word = [](const uint8_t* p) {
      return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
    };
    out[i].reserve(m.expanded_size);
    for (size_t j = 0; j < ranges->size(); j += 8) {
      const auto pos = word(ranges->data() + j), len = word(ranges->data() + j + 4);
      if (pos > stock->size() || len > stock->size() - pos || len > m.expanded_size - out[i].size()) return {};
      out[i].insert(out[i].end(), stock->begin() + pos, stock->begin() + pos + len);
    }
    if (out[i].size() != m.expanded_size || hostui::Crc32(out[i]) != m.expanded_crc) return {};
  }
  return out;
}
}  // namespace fm4_static_recomp::brand
