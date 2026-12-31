//===- KeyTable.h - A set of keys that processes share ----------*- C++ -*-===//
#pragma once

#include "Support/DenseMap.h"
#include <string>
#include <string_view>

namespace lamvil {
// A step of a key, over `text`.
inline uint64_t hashText(uint64_t h, std::string_view text) {
  return denseMix(h ^ std::hash<std::string_view>()(text));
}

// A set of 64-bit keys in a mapped file of fixed size. There is no lock: a key can get lost.
class KeyTable {
  // Null if the file cannot be used. The set is then empty and takes no key.
  uint64_t *slots = nullptr;

public:
  // Creates the file if there is none.
  explicit KeyTable(const std::string &path);
  ~KeyTable();
  KeyTable(const KeyTable &) = delete;
  bool contains(uint64_t key) const;
  void add(uint64_t key);
};
} // namespace lamvil
