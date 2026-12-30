//===- ByteWriter.h - Little-endian numbers and LEB128 ----------*- C++ -*-===//
#pragma once

#include "Support/Vec.h"
#include <string_view>

namespace lamvil {
struct ByteWriter {
  OwnedVec<uint8_t> bytes;

  uint32_t size() const { return bytes.size(); }
  void append(const void *data, uint32_t n) {
    uint32_t at = bytes.extend(n);
    if (n)
      memcpy(bytes.begin() + at, data, n);
  }
  template <class T> void put(T v) { append(&v, sizeof(v)); }
  void u8(uint8_t v) { bytes.push(v); }
  void u16(uint16_t v) { put(v); }
  void u32(uint32_t v) { put(v); }
  void u64(uint64_t v) { put(v); }
  void uleb(uint64_t v) {
    for (; v >= 0x80; v >>= 7)
      u8(v | 0x80);
    u8(v);
  }
  void sleb(int64_t v) {
    for (; v != (v << 57 >> 57); v >>= 7)
      u8(v | 0x80);
    u8(v & 0x7f);
  }
  // With a zero at the end.
  void string(std::string_view s) {
    append(s.data(), s.size());
    u8(0);
  }
  void fill(uint32_t n, uint8_t v = 0) {
    uint32_t at = bytes.extend(n);
    if (n)
      memset(bytes.begin() + at, v, n);
  }
  void align(uint32_t n, uint8_t v = 0) { fill(-size() & (n - 1), v); }
  void set32(uint32_t offset, uint32_t v) { memcpy(&bytes[offset], &v, 4); }
};
} // namespace lamvil
