// RUN: %S/Inputs/verify.py %s -std=c++20
// expected-no-diagnostics
// Before the closing brace, an enumerator has the type of its initializer or of the enumerator before it.
template <class T, class U> constexpr bool is_same = false;
template <class T> constexpr bool is_same<T, T> = true;

enum Values {
  flag = true,
  flag_is_bool = is_same<decltype(flag), bool>,
  compared = flag == 1,
  compared_is_bool = is_same<decltype(compared), bool>,
  letter = 'x',
  next_letter,
  next_is_char = is_same<decltype(next_letter), char>,
};
static_assert(int(flag_is_bool) + compared_is_bool + next_is_char == 3);
static_assert(is_same<decltype(flag), Values>);

// The type changes if it does not hold the next value: 127 + 1.
enum Limits {
  last = '\x7f',
  behind,
  is_greater = behind > last,
  big = 5000000000u,
  next_big,
  next_big_is_unsigned = is_same<decltype(next_big), unsigned long>,
};
static_assert(behind == 128 && is_greater && next_big_is_unsigned);

template <class T> struct Dependent {
  enum E { first = T(1), second, third };
};
static_assert(Dependent<bool>::second == 2 && Dependent<bool>::third == 3);

// clang and g++ give the enumerator the type Short instead of its underlying type.
#ifdef __lamvil__
enum Short : short { s };
enum FromShort { copy = s, copy_is_short = is_same<decltype(copy), short> };
static_assert(copy_is_short);
#endif
