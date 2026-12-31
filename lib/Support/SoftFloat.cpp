//===- SoftFloat.cpp - Floating-point numbers of the target ---------------===//
#include "Support/SoftFloat.h"
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <utility>
#include <vector>

using namespace lamvil;
using Bits = SoftFloat::Bits;

namespace {
enum class Class : uint8_t { Zero, Finite, Infinite, NaN };

// mantissa * 2^(exponent - 127); the top bit of the mantissa of a finite number is 1.
struct Number {
  Class kind = Class::Zero;
  bool is_negative = false;
  int exponent = 0;
  Bits mantissa = 0;
};

unsigned countLeadingZeros(Bits v) {
  uint64_t high = v >> 64;
  return high ? std::countl_zero(high) : 64 + std::countl_zero(uint64_t(v));
}

void normalize(Number &n) {
  if (!n.mantissa) {
    n.kind = Class::Zero;
    return;
  }
  unsigned shift = countLeadingZeros(n.mantissa);
  n.mantissa <<= shift;
  n.exponent -= shift;
}

unsigned fractionBits(FloatFormat f) { return f.has_explicit_bit ? f.precision : f.precision - 1; }

Number unpack(FloatFormat f, Bits bits) {
  const unsigned fraction = fractionBits(f), exponent_bits = f.exponentBits();
  Number n;
  n.is_negative = bits >> (fraction + exponent_bits) & 1;
  unsigned e = unsigned(bits >> fraction) & ((1u << exponent_bits) - 1);
  Bits m = bits & (((Bits)1 << fraction) - 1);
  Bits below_top = f.has_explicit_bit ? m & (((Bits)1 << (fraction - 1)) - 1) : m;
  if (e == (1u << exponent_bits) - 1) {
    n.kind = below_top ? Class::NaN : Class::Infinite;
    n.mantissa = m;
    return n;
  }
  if (e && !f.has_explicit_bit)
    m |= (Bits)1 << fraction;
  n.kind = Class::Finite;
  n.exponent = int(std::max(e, 1u)) - f.max_exponent + (127 - (f.precision - 1));
  n.mantissa = m;
  normalize(n);
  return n;
}

Bits pack(FloatFormat f, const Number &n, unsigned biased, Bits mantissa) {
  const unsigned fraction = fractionBits(f);
  return (Bits)n.is_negative << (fraction + f.exponentBits()) | (Bits)biased << fraction |
         (mantissa & (((Bits)1 << fraction) - 1));
}

// `sticky`: something was cut off below the mantissa.
Bits round(FloatFormat f, Number n, bool sticky) {
  if (n.kind == Class::Zero)
    return pack(f, n, 0, 0);
  const unsigned max_biased = (1u << f.exponentBits()) - 1;
  const Bits top = (Bits)1 << (f.precision - 1);
  auto infinite = [&] { return pack(f, n, max_biased, f.has_explicit_bit ? top : 0); };
  if (n.kind == Class::Infinite)
    return infinite();
  int min_exponent = 1 - f.max_exponent;
  int drop = 128 - f.precision;
  if (n.exponent < min_exponent)
    drop += min_exponent - n.exponent;
  Bits m = 0;
  if (drop <= 128) {
    m = drop == 128 ? 0 : n.mantissa >> drop;
    Bits half = (Bits)1 << (drop - 1), rest = n.mantissa & (half | (half - 1));
    if (rest > half || (rest == half && (sticky || (m & 1))))
      ++m;
  }
  int e = std::max(n.exponent, min_exponent);
  if (m == top << 1)
    m >>= 1, ++e;
  if (!(m & top))
    return pack(f, n, 0, m);
  if (e > f.max_exponent)
    return infinite();
  return pack(f, n, e + f.max_exponent, m);
}

// A natural number of any size, in words of 32 bits from the lowest.
struct Natural {
  std::vector<uint32_t> words;

  void multiplyAdd(uint32_t factor, uint32_t summand) {
    uint64_t carry = summand;
    for (uint32_t &w : words) {
      carry += uint64_t(w) * factor;
      w = carry;
      carry >>= 32;
    }
    if (carry)
      words.push_back(carry);
  }
  void shiftLeft(unsigned n) {
    if (words.empty())
      return;
    unsigned bits = n % 32;
    if (bits) {
      uint32_t carry = 0;
      for (uint32_t &w : words) {
        uint32_t next = w >> (32 - bits);
        w = w << bits | carry;
        carry = next;
      }
      if (carry)
        words.push_back(carry);
    }
    words.insert(words.begin(), n / 32, 0);
  }
  unsigned bitLength() const { return words.empty() ? 0 : 32 * words.size() - std::countl_zero(words.back()); }
  bool isLess(const Natural &o) const {
    if (words.size() != o.words.size())
      return words.size() < o.words.size();
    for (size_t i = words.size(); i--;)
      if (words[i] != o.words[i])
        return words[i] < o.words[i];
    return false;
  }
  // `o` is not larger.
  void subtract(const Natural &o) {
    int64_t borrow = 0;
    for (size_t i = 0; i != words.size(); ++i) {
      int64_t d = int64_t(words[i]) - (i < o.words.size() ? o.words[i] : 0) + borrow;
      words[i] = uint32_t(d);
      borrow = d < 0 ? -1 : 0;
    }
    while (!words.empty() && !words.back())
      words.pop_back();
  }
  // The top 128 bits, with the top bit set; `sticky`: whether the others are not all 0.
  Bits top(bool &sticky) const {
    unsigned n = bitLength();
    Bits result = 0;
    for (unsigned i = 0; i != 128; ++i)
      if (i < n && (words[(n - 1 - i) / 32] >> ((n - 1 - i) % 32) & 1))
        result |= (Bits)1 << (127 - i);
    for (unsigned i = 0; i + 128 < n; ++i)
      if (words[i / 32] >> (i % 32) & 1) {
        sticky = true;
        break;
      }
    return result;
  }
};
} // namespace

bool SoftFloat::parse(std::string_view text, Bits &out) const {
  const bool is_hex = text.size() > 2 && text[0] == '0' && (text[1] | 32) == 'x';
  size_t i = is_hex ? 2 : 0;
  Natural digits;
  int64_t exponent = 0;
  bool seen_point = false, seen_digit = false;
  for (; i != text.size(); ++i) {
    char c = text[i];
    if (c == '\'')
      continue;
    if (c == '.') {
      if (std::exchange(seen_point, true))
        return false;
      continue;
    }
    int d = c >= '0' && c <= '9' ? c - '0' : is_hex && (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
    if (d < 0)
      break;
    seen_digit = true;
    digits.multiplyAdd(is_hex ? 16 : 10, d);
    if (digits.words.empty() && d)
      digits.words.push_back(d);
    if (seen_point)
      exponent -= is_hex ? 4 : 1;
  }
  if (!seen_digit)
    return false;
  if (i != text.size()) {
    if ((text[i] | 32) != (is_hex ? 'p' : 'e'))
      return false;
    ++i;
    bool is_negative = i != text.size() && text[i] == '-';
    i += i != text.size() && (text[i] == '-' || text[i] == '+');
    if (i == text.size())
      return false;
    int64_t e = 0;
    for (; i != text.size(); ++i) {
      if (text[i] == '\'')
        continue;
      if (text[i] < '0' || text[i] > '9')
        return false;
      e = std::min<int64_t>(e * 10 + (text[i] - '0'), 1000000);
    }
    exponent += is_negative ? -e : e;
  } else if (is_hex) {
    return false;
  }

  Number n;
  if (digits.words.empty()) {
    out = round(f, n, false);
    return true;
  }
  n.kind = Class::Finite;
  bool sticky = false;
  if (is_hex) {
    n.mantissa = digits.top(sticky);
    n.exponent = int(digits.bitLength()) - 1 + int(exponent);
  } else if (int64_t magnitude = exponent + digits.bitLength() * 3 / 10; magnitude > 5000) {
    n.kind = Class::Infinite;
  } else if (magnitude < -5100) {
    // Less than half of the smallest number.
    n.mantissa = (Bits)1 << 127;
    n.exponent = -20000;
    sticky = true;
  } else if (exponent >= 0) {
    for (int64_t e = 0; e != exponent; ++e)
      digits.multiplyAdd(10, 0);
    n.mantissa = digits.top(sticky);
    n.exponent = int(digits.bitLength()) - 1;
  } else if (exponent >= -19 && digits.words.size() <= 2) {
    // The divisor fits in 64 bits, too, as in most numbers of a program. The quotient of the scaled ones is in [1, 2).
    uint64_t divisor = 1;
    for (int64_t e = 0; e != -exponent; ++e)
      divisor *= 10;
    const uint64_t dividend = digits.words[0] | (digits.words.size() == 2 ? uint64_t(digits.words[1]) << 32 : 0);
    n.exponent = std::countl_zero(divisor) - std::countl_zero(dividend);
    divisor <<= std::countl_zero(divisor);
    Bits rest = dividend << std::countl_zero(dividend);
    if (rest < divisor)
      rest <<= 1, --n.exponent;
    rest = (rest - divisor) << 64;
    const Bits high = rest / divisor;
    rest = rest % divisor << 64;
    const Bits low = rest / divisor;
    n.mantissa = (Bits)1 << 127 | high << 63 | low >> 1;
    sticky = rest % divisor;
  } else {
    Natural divisor{{1}};
    for (int64_t e = 0; e != -exponent; ++e)
      divisor.multiplyAdd(10, 0);
    // Scale them so that the quotient is in [1, 2), then divide bit by bit.
    int shift = int(divisor.bitLength()) - int(digits.bitLength());
    (shift > 0 ? digits : divisor).shiftLeft(std::abs(shift));
    n.exponent = -shift;
    if (digits.isLess(divisor)) {
      digits.shiftLeft(1);
      --n.exponent;
    }
    for (int bit = 127; bit >= 0; --bit) {
      if (!digits.isLess(divisor)) {
        digits.subtract(divisor);
        n.mantissa |= (Bits)1 << bit;
      }
      digits.shiftLeft(1);
    }
    sticky = !digits.words.empty();
  }
  out = round(f, n, sticky);
  return true;
}

Bits SoftFloat::add(Bits a_bits, Bits b_bits) const {
  Number a = unpack(f, a_bits), b = unpack(f, b_bits);
  if (a.kind == Class::NaN)
    return a_bits;
  if (b.kind == Class::NaN)
    return b_bits;
  if (a.kind == Class::Infinite)
    return b.kind == Class::Infinite && a.is_negative != b.is_negative ? negate(nan()) : a_bits;
  if (b.kind == Class::Infinite)
    return b_bits;
  if (a.kind == Class::Zero || b.kind == Class::Zero) {
    if (a.kind != Class::Zero)
      return a_bits;
    if (b.kind != Class::Zero)
      return b_bits;
    a.is_negative &= b.is_negative;
    return round(f, a, false);
  }
  if (a.exponent < b.exponent || (a.exponent == b.exponent && a.mantissa < b.mantissa))
    std::swap(a, b);
  // One bit for the carry.
  unsigned shift = a.exponent - b.exponent;
  a.mantissa >>= 1, ++a.exponent;
  b.mantissa >>= 1;
  bool sticky = false;
  if (shift > 127) {
    b.mantissa = 0;
    sticky = true;
  } else if (shift) {
    sticky = b.mantissa << (128 - shift) != 0;
    b.mantissa >>= shift;
  }
  if (a.is_negative == b.is_negative) {
    a.mantissa += b.mantissa;
  } else {
    a.mantissa -= b.mantissa + sticky;
    if (!a.mantissa && !sticky)
      a.is_negative = false;
  }
  normalize(a);
  return round(f, a, sticky);
}

Bits SoftFloat::multiply(Bits a_bits, Bits b_bits) const {
  Number a = unpack(f, a_bits), b = unpack(f, b_bits);
  if (a.kind == Class::NaN)
    return a_bits;
  if (b.kind == Class::NaN)
    return b_bits;
  if ((a.kind == Class::Infinite && b.kind == Class::Zero) || (a.kind == Class::Zero && b.kind == Class::Infinite))
    return negate(nan());
  Number r;
  r.is_negative = a.is_negative != b.is_negative;
  if (a.kind == Class::Infinite || b.kind == Class::Infinite) {
    r.kind = Class::Infinite;
    return round(f, r, false);
  }
  if (a.kind == Class::Zero || b.kind == Class::Zero)
    return round(f, r, false);
  uint64_t a1 = a.mantissa >> 64, a0 = a.mantissa, b1 = b.mantissa >> 64, b0 = b.mantissa;
  Bits low = (Bits)a0 * b0, middle1 = (Bits)a1 * b0, middle2 = (Bits)a0 * b1, high = (Bits)a1 * b1;
  Bits middle = (low >> 64) + uint64_t(middle1) + uint64_t(middle2);
  r.kind = Class::Finite;
  r.mantissa = high + (middle1 >> 64) + (middle2 >> 64) + (middle >> 64);
  bool sticky = uint64_t(low) || uint64_t(middle);
  r.exponent = a.exponent + b.exponent + 1;
  // The bit that comes in at the bottom is below what is kept, or part of the sticky bits.
  normalize(r);
  return round(f, r, sticky);
}

Bits SoftFloat::divide(Bits a_bits, Bits b_bits) const {
  Number a = unpack(f, a_bits), b = unpack(f, b_bits);
  if (a.kind == Class::NaN)
    return a_bits;
  if (b.kind == Class::NaN)
    return b_bits;
  Number r;
  r.is_negative = a.is_negative != b.is_negative;
  if (a.kind == b.kind && a.kind != Class::Finite)
    return negate(nan());
  if (a.kind == Class::Infinite || b.kind == Class::Zero) {
    r.kind = Class::Infinite;
    return round(f, r, false);
  }
  if (a.kind == Class::Zero || b.kind == Class::Infinite)
    return round(f, r, false);
  r.kind = Class::Finite;
  r.exponent = a.exponent - b.exponent;
  Bits rest = a.mantissa, quotient = 0;
  bool carry = false;
  if (rest < b.mantissa) {
    carry = rest >> 127;
    rest <<= 1;
    --r.exponent;
  }
  for (int bit = 127; bit >= 0; --bit) {
    if (carry || rest >= b.mantissa) {
      rest -= b.mantissa;
      quotient |= (Bits)1 << bit;
    }
    carry = rest >> 127;
    rest <<= 1;
  }
  r.mantissa = quotient;
  return round(f, r, rest || carry);
}

Bits SoftFloat::negate(Bits a) const { return a ^ (Bits)1 << (fractionBits(f) + f.exponentBits()); }
bool SoftFloat::isNegative(Bits a) const { return unpack(f, a).is_negative; }
bool SoftFloat::isZero(Bits a) const { return unpack(f, a).kind == Class::Zero; }
bool SoftFloat::isNaN(Bits a) const { return unpack(f, a).kind == Class::NaN; }
bool SoftFloat::isInfinite(Bits a) const { return unpack(f, a).kind == Class::Infinite; }

bool SoftFloat::isNormal(Bits a) const {
  Number n = unpack(f, a);
  return n.kind == Class::Finite && n.exponent >= 1 - f.max_exponent;
}

Bits SoftFloat::infinity() const {
  Number n;
  n.kind = Class::Infinite;
  return round(f, n, false);
}

Bits SoftFloat::nan(uint64_t payload, bool is_signaling) const {
  const unsigned fraction = f.precision - 1;
  Bits m = payload & (((Bits)1 << (fraction - 1)) - 1);
  if (!is_signaling)
    m |= (Bits)1 << (fraction - 1);
  else if (!m)
    m = (Bits)1 << (fraction - 2);
  if (f.has_explicit_bit)
    m |= (Bits)1 << fraction;
  return pack(f, {}, (1u << f.exponentBits()) - 1, m);
}

int SoftFloat::compare(Bits a_bits, Bits b_bits) const {
  Number a = unpack(f, a_bits), b = unpack(f, b_bits);
  if (a.kind == Class::NaN || b.kind == Class::NaN)
    return 2;
  auto sign = [](const Number &n) { return n.kind == Class::Zero ? 0 : n.is_negative ? -1 : 1; };
  if (sign(a) != sign(b))
    return sign(a) < sign(b) ? -1 : 1;
  if (!sign(a))
    return 0;
  auto magnitude = [](const Number &n) { return n.kind == Class::Infinite ? 1 << 20 : n.exponent; };
  int order = magnitude(a) != magnitude(b) ? (magnitude(a) < magnitude(b) ? -1 : 1)
              : a.kind == Class::Infinite  ? 0
              : a.mantissa != b.mantissa   ? (a.mantissa < b.mantissa ? -1 : 1)
                                           : 0;
  return a.is_negative ? -order : order;
}

Bits SoftFloat::convertTo(FloatFormat to, Bits a) const {
  if (to == f)
    return a;
  Number n = unpack(f, a);
  if (n.kind != Class::NaN)
    return round(to, n, false);
  // The payload stays at the top, and the result is quiet.
  Bits below_top = n.mantissa & (((Bits)1 << (f.precision - 1)) - 1);
  int shift = int(to.precision) - f.precision;
  Bits m = shift > 0 ? below_top << shift : below_top >> -shift;
  m |= (Bits)1 << (to.precision - 2);
  if (to.has_explicit_bit)
    m |= (Bits)1 << (to.precision - 1);
  return pack(to, n, (1u << to.exponentBits()) - 1, m);
}

Bits SoftFloat::fromInteger(unsigned __int128 v, bool is_signed) const {
  Number n;
  n.kind = Class::Finite;
  n.is_negative = is_signed && (__int128)v < 0;
  n.mantissa = n.is_negative ? -v : v;
  n.exponent = 127;
  normalize(n);
  return round(f, n, false);
}

bool SoftFloat::toInteger(Bits a, unsigned width, bool is_signed, unsigned __int128 &out) const {
  Number n = unpack(f, a);
  out = 0;
  if (n.kind == Class::Zero || (n.kind == Class::Finite && n.exponent < 0))
    return true;
  if (n.kind == Class::NaN)
    return false;
  const Bits limit = is_signed       ? ((Bits)1 << (width - 1)) - !n.is_negative
                     : n.is_negative ? 0
                     : width == 128  ? ~(Bits)0
                                     : ((Bits)1 << width) - 1;
  const bool is_huge = n.kind == Class::Infinite || n.exponent > 127;
  const Bits v = is_huge ? ~(Bits)0 : n.mantissa >> (127 - n.exponent);
  out = n.is_negative ? -std::min(v, limit) : std::min(v, limit);
  return !is_huge && v <= limit;
}
