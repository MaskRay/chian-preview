// Where attributes can stand, with how many arguments, and with which others, also in other declarations.
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
[[clang::no_outline]] int a; // expected-error {{'clang::no_outline' attribute only applies to functions, Objective-C methods, and blocks}}
[[clang::no_outline]] void t1(void);
[[clang::likely]] int g;
__attribute__((hot)) void f1();
__attribute__((cold)) void f1(); // expected-error {{'cold' and 'hot' attributes are not compatible}}
__attribute__((cold, hot)) void f2(); // expected-error {{'hot' and 'cold' attributes are not compatible}}
__attribute__((hot)) void f3() __attribute__((cold)); // expected-error {{'cold' and 'hot' attributes are not compatible}}
__attribute__((visibility("hidden"))) void v();
__attribute__((visibility("default"))) void v(); // expected-error {{visibility does not match previous declaration}}
__attribute__((visibility("hidden"))) extern int w;
__attribute__((visibility("default"))) int w; // expected-error {{visibility does not match previous declaration}}
static int si __attribute__((weak)); // expected-error {{weak declaration cannot have internal linkage}}
static void sf() __attribute__((weak)); // expected-error {{weak declaration cannot have internal linkage}}
namespace { int ai __attribute__((weak)); } // expected-error {{weak declaration cannot have internal linkage}}
typedef void F();
typedef void (*P)();
P fp __attribute__((noreturn));
F ff __attribute__((noreturn));
int fi __attribute__((noreturn));
typedef int I;
I ti __attribute__((noreturn));
template <class T> struct S {
  T m __attribute__((noreturn));
  T f() __attribute__((noreturn));
  static T g() __attribute__((noreturn));
  __attribute__((flatten)) int n; // expected-error {{'flatten' attribute only applies to functions}}
  __attribute__((flatten)) static int sn; // expected-error {{'flatten' attribute only applies to functions}}
  [[clang::reinitializes]] void r();
  [[clang::reinitializes]] void rc() const; // expected-error {{'clang::reinitializes' attribute only applies to non-static non-const member functions}}
  [[clang::reinitializes]] static void rs(); // expected-error {{'clang::reinitializes' attribute only applies to non-static non-const member functions}}
};
template <class T> [[clang::reinitializes]] void S<T>::r() {}
void h() {
  [[clang::likely]] int x;
  [[noreturn]] int y; // expected-error {{'noreturn' attribute only applies to functions}}
  [[noreturn]]; // expected-error {{'noreturn' attribute cannot be applied to a statement}}
  [[clang::likely]] {}
  int [[noreturn]] z; // expected-error {{'noreturn' attribute cannot be applied to types}}
  int *[[noreturn]] p; // expected-error {{'noreturn' attribute cannot be applied to types}}
  int arr[3][[noreturn]]; // expected-error {{'noreturn' attribute cannot be applied to types}}
  [[maybe_unused]] lab: [[likely]] ;
  lab2: __attribute__((noreturn)) ;
  for ([[noreturn]] int q : arr) ; // expected-error {{'noreturn' attribute only applies to functions}}
  try {} catch ([[noreturn]] int) {} // expected-error {{'noreturn' attribute only applies to functions}}
  auto l = [] [[noreturn]] () { for (;;); };
  auto l2 = [] () [[noreturn]] { for (;;); }; // expected-error {{'noreturn' attribute cannot be applied to types}}
  auto l3 = [] () __attribute__((noreturn)) { for (;;); };
  auto l4 = [] () __attribute__((flatten, packed)) { for (;;); };
  new int[3][[noreturn]];
}
enum [[noreturn]] E { e [[noreturn]] }; // expected-error 2 {{'noreturn' attribute only applies to functions}}
struct [[noreturn]] D {} __attribute__((noreturn)); // expected-error {{'noreturn' attribute only applies to functions}}
void param([[noreturn]] int a, void (*b)() __attribute__((noreturn)), int c [[noreturn]]); // expected-error 2 {{'noreturn' attribute only applies to functions}}
using A1 [[noreturn]] = int; // expected-error {{'noreturn' attribute only applies to functions}}
typedef __attribute__((noreturn)) int A2;
typedef void A3() __attribute__((noreturn));
void ft() [[noreturn]]; // expected-error {{'noreturn' attribute cannot be applied to types}}
extern "C" [[noreturn]] int ec; // expected-error {{'noreturn' attribute only applies to functions}}
struct Bf { int b : 3 __attribute__((noreturn)); [[noreturn]] int : 3; }; // expected-error {{'noreturn' attribute only applies to functions}}
[[nodiscard("a", "b")]] int nd(); // expected-error {{'nodiscard' attribute takes no more than 1 argument}}
[[deprecated("a", "b")]] int de(); // expected-error {{'deprecated' attribute takes no more than 1 argument}}
[[nodiscard()]] int nd2(); // expected-error {{parentheses must be omitted if 'nodiscard' attribute's argument list is empty}}
[[noreturn()]] int nr(); // expected-error {{attribute 'noreturn' cannot have an argument list}}
__attribute__((cold("x"))) void co(); // expected-error {{'cold' attribute takes no arguments}}
[[gsl::suppress]] int gs; // expected-error {{'gsl::suppress' attribute takes at least 1 argument}}
[[using gnu: cold("x"), hot]] void ug(); // expected-error {{'gnu::cold' attribute takes no arguments}}
[[unknown::noreturn("x")]] int un;
struct Lb {
  int &get() [[clang::lifetimebound]];
  int &get() const [[clang::lifetimebound]];
  Lb(const int &x [[clang::lifetimebound]]);
  int &operator[](int) & [[clang::lifetimebound]] { static int i; return i; }
};
auto lam = [](int &x [[clang::lifetimebound]]) mutable [[clang::lifetimebound]] -> int & { return x; };
