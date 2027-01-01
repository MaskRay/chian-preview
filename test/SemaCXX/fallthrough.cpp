// RUN: %S/Inputs/verify.py %s -std=c++17
// The places of [[fallthrough]]
int g(int);
void f(int n) {
  switch (n) {
    [[fallthrough]];
  case 0:
    g(1);
    [[fallthrough]];
  case 1:
    if (n)
      [[fallthrough]];
    else
      return;
  case 2:
    while (g(2))
      [[fallthrough]]; // expected-error {{fallthrough annotation does not directly precede switch label}}
  case 3: {
    g(3);
    [[fallthrough]];
  }
  case 4:
    [[fallthrough]]; // expected-error {{fallthrough annotation does not directly precede switch label}}
    g(4);
    [[vendor::fallthrough]];
    g(4);
    [[clang::fallthrough]]; // expected-error {{fallthrough annotation does not directly precede switch label}}
    static_assert(true);
    g(5);
  }
}
void f2(int n) {
  [[fallthrough]]; // expected-error {{fallthrough annotation is outside switch statement}}
  switch (n) {
  case 5:
    [[fallthrough]] g(5); // expected-error {{'fallthrough' attribute only applies to empty statements}}
  case 6:;
  }
}
template <bool B> int t(int n) {
  switch (n) {
  case 1:
    if (B)
      return 3;
    [[fallthrough]];
  case 2:
    if constexpr (B)
      n += sizeof(B);
    [[fallthrough]];
  default:
    return 5;
  }
}
int u = t<true>(1) + t<false>(1);
void f3(int n) {
  switch (n) {
  case 1:
    [[__fallthrough__]];
    static_assert(true);
    static_assert(sizeof(n) == 4, "");
  default:;
  }
}
// Empty statements may follow, as behind a macro that ends in ";".
void f6(int n) {
  switch (n) {
  case 1:
    __attribute__((fallthrough));;
    static_assert(true);;
  default:;
  }
}
# 1 "system.h" 1 3
inline void f4(int n) {
  switch (n) {
  case 1:
    [[__fallthrough__]];
    g(1);
  default:;
  }
}
