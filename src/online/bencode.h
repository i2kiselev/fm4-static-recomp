// Copyright (c) 2026, i2kiselev
// BSD 3-Clause License: see LICENSE in the repository root.
#pragma once

// Bencode (BitTorrent's encoding): the DHT's messages and the public board's entries. Written in dht_client.cpp.

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace fm4_static_recomp::online {

struct BValue {
  enum class Type { kInt, kBytes, kList, kDict } type = Type::kBytes;
  int64_t i = 0;
  std::string s;
  std::vector<BValue> list;
  std::map<std::string, BValue> dict;  // keys sorted, as bencode needs

  static BValue Int(int64_t v);
  static BValue Str(std::string v);
  static BValue Dict(std::map<std::string, BValue> d);
  const BValue* Get(const std::string& key) const;  // dict member or null
};
std::string BEncode(const BValue& v);
std::optional<BValue> BDecode(const std::string& data);  // nothing for malformed input

}  // namespace fm4_static_recomp::online
