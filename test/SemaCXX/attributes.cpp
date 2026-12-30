// RUN: %S/Inputs/verify.py %s -std=c++20
// Attributes: arguments, places, and those that exclude each other
#define A(x) __attribute__((x))
void f1() A(flatten(1)); // expected-error {{'flatten' attribute takes no arguments}}
int v1 A(flatten); // expected-error {{'flatten' attribute only applies to functions}}
int f2(int p A(flatten)); // expected-error {{'flatten' attribute only applies to functions}}
struct S1 {
  int f A(flatten); // expected-error {{'flatten' attribute only applies to functions}}
  void m() A(flatten);
  static void s() A(flatten);
  int bits [[no_unique_address]] : 3; // expected-error {{'no_unique_address' attribute only applies to non-bit-field non-static data members}}
  [[no_unique_address]] int part;
  [[clang::reinitializes]] void r1();
  [[clang::reinitializes]] void r2() const; // expected-error {{'clang::reinitializes' attribute only applies to non-static non-const member functions}}
  [[clang::reinitializes]] static void r3(); // expected-error {{'clang::reinitializes' attribute only applies to non-static non-const member functions}}
  [[nodiscard]] friend int fr1(); // expected-error {{an attribute list cannot appear here}}
  [[nodiscard]] friend int fr2() { return 1; }
};
[[gnu::flatten]] void f3();
[[gnu::flatten(1)]] void f4(); // expected-error {{'gnu::flatten' attribute takes no arguments}}
[[noreturn(1)]] void f5(); // expected-error {{attribute 'noreturn' cannot have an argument list}}
[[noreturn]] int v2; // expected-error {{'noreturn' attribute only applies to functions}}
[[maybe_unused]] int v3;
[[unknown::attribute(1, 2)]] int v4;
[[unknown]] int v5;
int [[gnu::cold]] v6; // expected-error {{'gnu::cold' attribute cannot be applied to types}}
int *[[nodiscard]] v7; // expected-error {{'nodiscard' attribute cannot be applied to types}}
int *A(unused) v8;
void f6() [[noreturn]]; // expected-error {{'noreturn' attribute cannot be applied to types}}
[[deprecated("a", "b")]] void f7(); // expected-error {{'deprecated' attribute takes no more than 1 argument}}
void f8() A(deprecated("a", "b"));
void f9() A(alloc_size); // expected-error {{'alloc_size' attribute takes at least 1 argument}}
void f10() A(format(printf, 1)); // expected-error {{'format' attribute requires exactly 3 arguments}}
void f11() A(nonnull) A(sentinel(1, 2, 3)); // expected-error {{'sentinel' attribute takes no more than 2 arguments}}
int f12(void) A(hot) A(__cold__); // expected-error {{'__cold__' and 'hot' attributes are not compatible}}
void f13() A(always_inline);
void f13() A(noinline); // expected-error {{'noinline' and 'always_inline' attributes are not compatible}}
static int f14() A(weak); // expected-error {{weak declaration cannot have internal linkage}}
template <class T> [[gnu::noinline]] T f15(T);
template <> [[gnu::always_inline]] inline int f15(int) { return 0; }
void f16() A(visibility("hidden"));
void f16() A(visibility("default")); // expected-error {{visibility does not match previous declaration}}
void f17() A(visibility("hidden"));
void f17() A(visibility("hidden"));
struct A(visibility("hidden")) S2;
struct A(visibility("default")) S2; // expected-error {{visibility does not match previous declaration}}
namespace A(visibility("hidden")) n1 {}
namespace n2 [[]] {} // expected-error {{an attribute list cannot appear here}}
namespace [[]] n3 = n1; // expected-error {{attributes cannot be specified on namespace alias}}
namespace [[]] n1::n4 {} // expected-error {{attributes cannot be specified on a nested namespace definition}}
typedef int T1 A(flatten); // expected-error {{'flatten' attribute only applies to functions}}
int v9 A(common); // expected-error {{'common' attribute is not supported in C++}}
void f18(int n) {
  A(unused); // expected-error {{'unused' attribute cannot be applied to a statement}}
  [[gnu::flatten]] f1(); // expected-error {{'gnu::flatten' attribute cannot be applied to a statement}}
  [[clang::nomerge]] f1();
  [[clang::nomerge(1)]] f1(); // expected-error {{'clang::nomerge' attribute takes no arguments}}
  [[clang::nomerge]] label: f1(); // expected-error {{'clang::nomerge' attribute only applies to functions, statements and variables}}
label2:
  A(unused);
  goto label2;
  A(section("x")) int m; // expected-error {{'section' attribute only applies to functions, global variables, Objective-C methods, and Objective-C properties}}
  A(section("x")) static int k;
  switch (n) {
  case 1:
    [[likely]] f1();
    [[fallthrough]] int q; // expected-error {{'fallthrough' attribute cannot be applied to a declaration}}
  }
}
[[fallthrough]] int v10; // expected-error {{'fallthrough' attribute cannot be applied to a declaration}}
enum [[fallthrough]] E1 {}; // expected-error {{'fallthrough' attribute cannot be applied to a declaration}}
enum E2 { e2 [[deprecated]], e3 [[noreturn]] }; // expected-error {{'noreturn' attribute only applies to functions}}
int v11 __asm__("one");
int v11 __asm__("two"); // expected-error {{conflicting asm label}} expected-error {{redefinition of 'v11}}
