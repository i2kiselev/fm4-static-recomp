// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

#include <cstring>
#include <span>
#include <string>
#include <string_view>

namespace fm4_static_recomp {

inline void UseSeenCarKey(std::span<char> buffer) {
  constexpr std::string_view kLookup = "Id NOT IN  (SELECT rowid & 4294967295 FROM ";
  constexpr std::string_view kFilter = " WHERE (rowid >> 32)=1) ";
  const std::string_view sql(buffer.data());
  const auto pos = sql.find(kLookup);
  if (pos == sql.npos || !sql.ends_with(kFilter)) return;
  const auto begin = pos + kLookup.size();
  const auto table = sql.substr(begin, sql.size() - begin - kFilter.size());

  // A seen car's key is 1 in the high word and Id in the low word. Seek that row
  // instead of building the entire seen list for every make. Keep the type check
  // so an Id outside the unsigned 32-bit range cannot match another content type.
  const auto lookup = "NOT EXISTS (SELECT 1 FROM " + std::string(table) +
                      " WHERE rowid=4294967296+Data_Car.Id AND (rowid>>32)=1)";
  if (pos + lookup.size() < buffer.size()) {
    std::memcpy(buffer.data() + pos, lookup.c_str(), lookup.size() + 1);
  }
}

}  // namespace fm4_static_recomp
