// Places where an attribute list can be, and where it cannot
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
namespace __attribute__(()) A { struct f; }
namespace A __attribute__(()) [[]] {} // expected-error {{an attribute list cannot appear here}}
namespace A [[]] __attribute__(()) {} // expected-error {{an attribute list cannot appear here}}
namespace [[]] A __attribute__(()) {}
namespace A alignas(4) {} // expected-error {{an attribute list cannot appear here}}
namespace A::B __attribute__(()) {} // expected-error {{attributes cannot be specified on a nested namespace definition}}
namespace __attribute__(()) A::B {} // expected-error {{attributes cannot be specified on a nested namespace definition}}
namespace A::B [[]] {} // expected-error {{an attribute list cannot appear here}}
namespace [[]] A1 = A; // expected-error {{attributes cannot be specified on namespace alias}}
namespace A2 [[]] = A; // expected-error {{an attribute list cannot appear here}}
namespace A3 __attribute__(()) = A; // expected-error {{attributes cannot be specified on namespace alias}}
inline namespace A4 = A; // expected-error {{namespace alias cannot be inline}}
inline namespace A5::B {} // expected-error {{nested namespace definition cannot be 'inline'}}
namespace A::B = A; // expected-error {{namespace alias must be a single identifier}}
namespace A6::inline B {}
struct F0 { virtual int m6() const; };
struct G;
struct F : F0 {
  [[nodiscard]] friend int f1(); // expected-error {{an attribute list cannot appear here}}
  [[nodiscard]] friend int f2() { return 1; }
  [[nodiscard]] friend bool operator==(const F &, const F &) = default;
  [[nodiscard]] friend bool operator<(const F &, const F &); // expected-error {{an attribute list cannot appear here}}
  [[]] friend struct G; // expected-error {{an attribute list cannot appear here}}
  [[]] friend int; // expected-error {{an attribute list cannot appear here}}
  [[deprecated]] friend F f3(), f4(); // expected-error {{an attribute list cannot appear here}}
  template <class T> [[nodiscard]] friend T f7(T); // expected-error {{an attribute list cannot appear here}}
  template <class T> [[nodiscard]] friend T f8(T) { return 1; }
  friend [[]] int f9(); // expected-error {{an attribute list cannot appear here}}
  friend int f10 [[]] ();
  int a, [[]] b; // expected-error {{an attribute list cannot appear here}}
  int c, __attribute__((unused)) d, __attribute__((unused)) [[]] e, alignas(4) f; // expected-error 2 {{an attribute list cannot appear here}}
  int g : 3 [[]], h [[]] : 3, i : 3 __attribute__((packed)); // expected-error {{an attribute list cannot appear here}}
  int j __attribute__((unused)) [[]]; // expected-error {{an attribute list cannot appear here}}
  int k [[]] = 1, l [[]];
  int m1() const [[]];
  int m2() const [[]] __attribute__((unused));
  int m3() const __attribute__((unused)) [[]]; // expected-error {{an attribute list cannot appear here}}
  int m4() const __attribute__((unused)) [[]] { return 1; } // expected-error {{an attribute list cannot appear here}}
  int m6() const override [[]]; // expected-error {{an attribute list cannot appear here}}
  virtual int m7() const [[]] = 0;
  virtual int m8() const final [[]] { return 1; } // expected-error {{an attribute list cannot appear here}}
  using T1 [[]] = int;
  [[]] using T2 = int; // expected-error {{misplaced attributes; expected attributes here}}
  [[]] struct S;
  [[]] union { int u; };
  [[]];
};
extern "C" [[]] int e1;
[[]] extern "C" int e2; // expected-error {{an attribute list cannot appear here}}
[[]] extern "C" { int e3; } // expected-error {{an attribute list cannot appear here}}
extern "C" [[]] { int e4; } // expected-error {{an attribute list cannot appear here}}
[[]] static_assert(true); // expected-error {{an attribute list cannot appear here}}
__attribute__(()) static_assert(true); // expected-error {{an attribute list cannot appear here}}
[[]] using namespace A;
using namespace A __attribute__(());
[[]] using A::f;
[[]] using T1 = int; // expected-error {{misplaced attributes; expected attributes here}}
__attribute__(()) using T2 = int; // expected-error {{misplaced attributes; expected attributes here}}
[[]] namespace N1 {} // expected-error {{an attribute list cannot appear here}}
[[]] inline namespace N2 {} // expected-error {{an attribute list cannot appear here}}
[[]] inline int n3() { return 1; }
[[]] typedef int T3;
typedef [[]] int T4; // expected-error {{an attribute list cannot appear here}}
[[]];
[[]] asm(""); // expected-error {{an attribute list cannot appear here}}
[[]] template <class T> int t1(); // expected-error {{an attribute list cannot appear here}}
template <class T> [[]] int t2() { return 1; }
[[]] template <> int t2<int>(); // expected-error {{an attribute list cannot appear here}}
[[]] template int t2<char>(); // expected-error {{an attribute list cannot appear here}}
template [[]] int t2<long>(); // expected-error {{an attribute list cannot appear here}}
template <class T> struct S0 {};
template struct [[]] S0<int>; // expected-error {{an attribute list cannot appear here}}
extern template struct __attribute__((unused)) S0<char>;
struct [[]] S1;
struct S1 [[]] {}; // expected-error {{an attribute list cannot appear here}}
struct S2 [[]]; // expected-error {{an attribute list cannot appear here}}
struct S2 [[]] *s2;
extern struct S2 [[]] s3();
struct S4 [[]] final {}; // expected-error {{an attribute list cannot appear here}}
struct S5 final [[]] {}; // expected-error {{an attribute list cannot appear here}}
struct S6 {} [[]] s6;
struct S7 : public [[]] S1 {}; // expected-error {{an attribute list cannot appear here}}
struct S8 : [[]] public S1 {};
[[]] struct S9; // expected-error {{misplaced attributes; expected attributes here}}
[[]] struct S9 {}; // expected-error {{misplaced attributes; expected attributes here}}
[[]] enum E1 { e5 }; // expected-error {{misplaced attributes; expected attributes here}}
[[]] enum class E2 {}; // expected-error {{misplaced attributes; expected attributes here}}
enum class [[]] E3 {};
enum [[]] class E4 {}; // expected-error {{an attribute list cannot appear here}}
template <class T> [[]] struct S10; // expected-error {{an attribute list cannot appear here}}
extern struct S1 final;
extern struct S1 final [[]];
int g1, [[]] g2, __attribute__((unused)) [[]] g3; // expected-error 2 {{an attribute list cannot appear here}}
unsigned [[]] long [[]] int g4; // expected-error 2 {{an attribute list cannot appear here}}
int [[]] const g5 = 1; // expected-error {{an attribute list cannot appear here}}
int const [[]] g6 = 1;
static [[]] S1 *g7;
int g8[2] [[]] [2];
struct P { int a, b, c[3]; };
void f(int n, int *p) {
  p[[]]; // expected-error {{an attribute list cannot appear here}}
  f(1, p) [[]]; // expected-error {{reference to 'f' is ambiguous}}
  p[[] { return 1; }()] = 1; // expected-error {{C++11 only allows consecutive left square brackets when introducing an attribute}}
  do {} while ([[]] n); // expected-error {{an attribute list cannot appear here}}
  if ([[]] n) {} // expected-error {{an attribute list cannot appear here}}
  if ([[]] int q = n) {}
  if ([[]] n; true) {} // expected-error {{an attribute list cannot appear here}}
  while ([[]] n) {} // expected-error {{an attribute list cannot appear here}}
  switch ([[]] n) {} // expected-error {{an attribute list cannot appear here}}
  for (; [[]] n;) {} // expected-error {{an attribute list cannot appear here}}
  try {} [[]] catch (...) {} // expected-error {{an attribute list cannot appear here}}
  if (n) [[]] {} else [[]] {}
  [[]] case 1:; // expected-error {{'case' statement not in switch statement}}
  [[]] break; // expected-error {{'break' statement not in loop or switch statement}}
  switch (n) {
  [[]] case 1:;
  [[]] default:;
  }
  [[]] using T1 = int; // expected-error {{misplaced attributes; expected attributes here}}
  __attribute__(()) using T2 = T1; // expected-error {{misplaced attributes; expected attributes here}}
  [[]] using namespace A;
  [[]] static_assert(true); // expected-error {{an attribute list cannot appear here}}
  __attribute__(()) static_assert(true); // expected-error {{an attribute list cannot appear here}}
  [[]] struct S1; // expected-error {{an attribute list cannot appear here}}
  [[]] struct S2 {}; // expected-error {{an attribute list cannot appear here}}
  struct [[]] S3;
  extern [[]] int d1; // expected-error {{an attribute list cannot appear here}}
  const [[]] T1 d2 = 1;
  static [[gnu::aligned(16)]] struct {} d4; // expected-error {{'gnu::aligned' attribute cannot be applied to types}}
  const [[]] int d3 = 1; // expected-error {{an attribute list cannot appear here}}
  new [[]] int; // expected-error {{an attribute list cannot appear here}}
  new int[2] [[]];
  [] [[]] () {};
  []() [[]] mutable {}; // expected-error {{expected body of lambda expression}}
  []() mutable [[]] {};
  []() __attribute__((noinline)) mutable {};
  [[]] auto [b1, b2, b3] = P{};
  auto [b4 [[]], b5, b6] = P{};
}
alignas(8) using namespace A; // expected-error {{'alignas' attribute only applies to variables, data members and tag types}}
