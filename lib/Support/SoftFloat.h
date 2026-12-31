//===- SoftFloat.h - Floating-point numbers of the target -------*- C++ -*-===//
#pragma once

#include <cstdint>
#include <string_view>

namespace lamvil {
// A binary format of IEEE 754, or that of the x87.
struct FloatFormat {
  // With the leading bit.
  uint8_t precision;
  int16_t max_exponent;
  // Of the x87: the leading bit is stored.
  bool has_explicit_bit;
  constexpr unsigned exponentBits() const {
    unsigned n = 1;
    for (int e = max_exponent; e; e >>= 1)
      ++n;
    return n;
  }
  bool operator==(const FloatFormat &) const = default;
};
inline constexpr FloatFormat half_format{11, 15, false}, single_format{24, 127, false}, double_format{53, 1023, false},
    x87_format{64, 16383, true}, quad_format{113, 16383, false};

// Arithmetic on numbers given as their bits, which rounds to nearest.
class SoftFloat {
  FloatFormat f;

public:
  using Bits = unsigned __int128;
  explicit SoftFloat(FloatFormat f) : f(f) {}

  // Decimal or hexadecimal, without a suffix. Returns false if it is not valid.
  bool parse(std::string_view text, Bits &out) const;
  Bits add(Bits a, Bits b) const;
  Bits subtract(Bits a, Bits b) const { return add(a, negate(b)); }
  Bits multiply(Bits a, Bits b) const;
  Bits divide(Bits a, Bits b) const;
  Bits negate(Bits a) const;
  Bits absolute(Bits a) const { return isNegative(a) ? negate(a) : a; }
  bool isNegative(Bits a) const;
  bool isZero(Bits a) const;
  bool isNaN(Bits a) const;
  bool isInfinite(Bits a) const;
  bool isNormal(Bits a) const;
  Bits infinity() const;
  Bits nan(uint64_t payload = 0, bool is_signaling = false) const;
  // -1, 0, 1, or 2 if one is not a number.
  int compare(Bits a, Bits b) const;
  Bits convertTo(FloatFormat to, Bits a) const;
  Bits fromInteger(unsigned __int128 v, bool is_signed) const;
  // Rounds to zero; false if the result does not fit; then `out` is the nearest number, or 0.
  bool toInteger(Bits a, unsigned width, bool is_signed, unsigned __int128 &out) const;
};
} // namespace lamvil
