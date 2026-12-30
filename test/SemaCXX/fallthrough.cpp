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
