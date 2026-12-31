// Where attributes can stand, with how many arguments, and with which others, also in other declarations.
// RUN: %S/Inputs/verify.py %s -std=c++20
[[clang::no_outline]] int a; // expected-error {{'clang::no_outline' attribute only applies to functions, Objective-C methods, and blocks}}
[[clang::no_outline]] void t1(void);
[[clang::likely]] int g;
[[likely]] int g1; // expected-error {{'likely' attribute cannot be applied to a declaration}}
// Only C has these.
[[_Noreturn]] int g2;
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
int wr1() __attribute__((weakref("t"))); // expected-error {{weakref declaration must have internal linkage}}
static int wr2() __attribute__((weakref)); // expected-error {{weakref declaration of 'wr2' must also have an alias attribute}}
void in_block() {
  static int wr3 __attribute__((weakref("t"))); // expected-error {{weakref declaration of 'wr3' must be in a global context}}
}
struct WR {
  static int wr4() __attribute__((weakref("t"))); // expected-error {{weakref declaration of 'wr4' must be in a global context}}
};
static int wr5() __attribute__((weakref("t")));
static int wr5() { return 1; } // expected-error {{redefinition of 'wr5'}}
static int wr6 __attribute__((weakref("t"))) = 3; // expected-error {{definition 'wr6' cannot also be an alias}}
extern "C" int al0() { return 1; }
extern "C" int al1() __attribute__((alias("al0"))) { return 2; } // expected-error {{definition 'al1' cannot also be an alias}}
extern "C" int al2() { return 2; }
extern "C" int al2() __attribute__((alias("al0"))); // expected-error {{redefinition of 'al2'}}
// The tags are the same in all declarations.
#define TAG(...) __attribute__((abi_tag(__VA_ARGS__)))
TAG("B", "A") extern int tagged;
TAG("A", "B") extern int tagged;
TAG("A", "C") extern int tagged; // expected-error {{'abi_tag' C missing in original declaration}}
extern int untagged;
TAG("A") extern int untagged; // expected-error {{cannot add 'abi_tag' attribute in a redeclaration}}
struct TAG("A") Tagged;
struct Tagged {};
struct Untagged;
struct TAG("A") Untagged {}; // expected-error {{cannot add 'abi_tag' attribute in a redeclaration}}
template <class T> void untagged_too();
template <> TAG("A") void untagged_too<int>(); // expected-error {{cannot add 'abi_tag' attribute in a redeclaration}}
template <class T> struct AnyTag;
template <> struct TAG("A") AnyTag<int> {};
// Priorities are integers.
enum class Scoped { A = 200 };
enum Unscoped { B = 200 };
template <int N> struct Priority { __attribute__((constructor(N))) static void f() {} };
__attribute__((constructor(B), destructor(true + 200))) void c1();
__attribute__((constructor(Scoped::A))) void c2(); // expected-error {{'constructor' attribute requires an integer constant}}
__attribute__((destructor(Scoped::A))) void c3(); // expected-error {{'destructor' attribute requires an integer constant}}
// What has internal linkage cannot be instantiated in another file.
template <class T> struct Internal {
  [[clang::internal_linkage]] void f() {}
  void g() {}
};
extern template void Internal<int>::f(); // expected-error {{explicit instantiation declaration of 'f' with internal linkage}}
extern template void Internal<int>::g();
extern template struct Internal<long>;
template <class T> static void internal() {}
template void internal<int>();
extern template void internal<long>(); // expected-error {{explicit instantiation declaration of 'internal' with internal linkage}}
namespace {
struct Local {};
}
template <class T> void of_local(T) {}
extern template void of_local(Local);
template <class T> [[clang::internal_linkage]] void with_attribute(T) {}
extern template void with_attribute(int);
void external();
__attribute__((internal_linkage)) void external(); // expected-error {{'internal_linkage' attribute does not appear on the first declaration}}
// Functions of cleanup
void clean(int *), clean_any(void *);
void overloaded(int *);
void overloaded(float *);
template <class T> void clean_template(T *);
void cleanups(int a) {
#define CLEANUP(...) __attribute__((cleanup(__VA_ARGS__)))
  int b CLEANUP(clean), c CLEANUP(clean_template<int>), &d CLEANUP(clean_any) = a;
  int e CLEANUP(overloaded); // expected-error {{'cleanup' argument 'overloaded' is not a single function}}
  int f CLEANUP(clean_template); // expected-error {{'cleanup' argument 'clean_template' is not a single function}}
  int h CLEANUP([](int *) {}); // expected-error {{'cleanup' argument is not a function}}
  int &g CLEANUP(clean) = a; // expected-error {{'cleanup' function 'clean' parameter has type 'int *' which is incompatible with type 'int &*'}}
}

// Only alignas takes a type.
template <class T> struct AlignedAsType {
  int gnu __attribute__((aligned(T))); // expected-error {{'T'}}
  int standard [[gnu::aligned(int)]]; // expected-error {{expected '('}}
  alignas(T) int keyword;
};
