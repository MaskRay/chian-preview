// RUN: %S/Inputs/verify.py %s -std=c++20
// auto for functions and for references to static objects in lambdas, class templates from their arguments.
template <class A, class B> constexpr bool is = false;
template <class A> constexpr bool is<A, A> = true;
template <class T> constexpr bool is_const = false;
template <class T> constexpr bool is_const<const T &> = true;

int f(int);
int global;
namespace std {
template <class T> struct initializer_list {
  const T *begin;
  decltype(sizeof 0) size;
};
} // namespace std

void functions() {
  const auto *a = f;    // expected-error {{'const auto *'}}
  volatile auto *b = f; // expected-error {{'volatile auto *'}}
  const auto &c = f;
  auto *const d = f;
  static_assert(is<decltype(c), int (&)(int)> && is<decltype(d), int (*const)(int)> && !is_const<decltype(c)>);
}

void lambdas(int &p) {
  static int s;
  auto &x = global, &y = s, &z = p;
  auto all = [=]() -> auto & { return x; };
  auto one = [y]() -> auto && { return (y); };
  auto captured = [=]() -> auto & { return z; };
  auto own = [=]() mutable -> auto & { return x; };
  auto reference = [&]() -> auto & { return x; };
  static_assert(is<decltype(all()), const int &> && is<decltype(one()), const int &>);
  static_assert(is<decltype(captured()), const int &> && is<decltype(own()), int &> && is<decltype(reference()), int &>);
}

template <class T, int N> struct Array {
  T v[N];
};
template <class T, class... U> Array(T, U...) -> Array<T, 1 + sizeof...(U)>;
template <class T, int N> struct Plain {
  T v[N];
};
template <class T> struct Pair {
  T a, b;
};
Pair(char) -> Pair<long>;
void classes(int i) {
  Array a{"abc"};
  Plain b{"abc"};
  static_assert(is<decltype(a), Array<const char *, 1>> && is<decltype(b), Plain<char, 4>>);
  Array c{{1, 2}}; // expected-error {{no viable constructor or deduction guide}}
  Pair d{1, 2};    // expected-error {{no viable constructor or deduction guide}}
  Pair e{'a'};
  std::initializer_list g{{i}, i};
  std::initializer_list h{2L, {i}};
  std::initializer_list j{{{1}}, 2};  // expected-error {{no viable constructor or deduction guide}}
  std::initializer_list k{{1, 2}, 2}; // expected-error {{no viable constructor or deduction guide}}
  std::initializer_list l{{1.5}, 2};  // expected-error {{type 'double' cannot be narrowed to 'int' in initializer list}}
  static_assert(is<decltype(e), Pair<long>> && is<decltype(g), std::initializer_list<int>> &&
                is<decltype(h), std::initializer_list<long>>);
}

namespace no_return {
auto ok1() {}
decltype(auto) ok2() {}
const auto ok3() {}
auto &bad1() {}       // expected-error {{cannot deduce return type 'auto &' for function with no return statements}}
auto *bad2() {}       // expected-error {{cannot deduce return type 'auto *' for function with no return statements}}
const auto &bad3() {} // expected-error {{cannot deduce return type 'const auto &' for function with no return statements}}
auto l_ok = []() -> auto {};
auto l_bad1 = []() -> auto & {}; // expected-error {{cannot deduce return type 'auto &' for function with no return statements}}
auto l_bad2 = []() -> auto * {}; // expected-error {{cannot deduce return type 'auto *' for function with no return statements}}
template <class T> struct S {
  auto *ok() { return (T *)0; }
};
} // namespace no_return

namespace redecl_auto {
template <class T> concept C1 = true;
template <class T> concept C2 = true;
auto f();
auto f() { return 0; }
auto f();
int f();            // expected-error {{functions that differ only in their return type cannot be overloaded}}
auto *f();          // expected-error {{functions that differ only in their return type cannot be overloaded}}
decltype(auto) f(); // expected-error {{functions that differ only in their return type cannot be overloaded}}
const auto f();     // expected-error {{functions that differ only in their return type cannot be overloaded}}
auto &g();
auto g() -> auto &;
C1 auto c();
auto c();    // expected-error {{functions that differ only in their return type cannot be overloaded}}
C2 auto c(); // expected-error {{functions that differ only in their return type cannot be overloaded}}
struct A {
  auto m();
  A &operator=(A &&);
};
int A::m() { return 0; }        // expected-error {{return type of out-of-line definition of 'redecl_auto::A::m' differs from that in the declaration}}
auto A::operator=(A &&) = default; // expected-error {{return type of out-of-line definition of 'redecl_auto::A::operator=' differs from that in the declaration}}
template <class T> auto tf(T t) { return t; }
template auto tf(int);
template char tf(char); // expected-error {{does not refer to a function template}}
template <> auto tf(double);
template <> void tf<float>(float) {} // expected-error {{no function template matches}}
int (*fp)(int) = tf;
template <class T> struct B {
  auto *q() { return (float *)0; }
};
template <> auto *B<char[1]>::q() { return (int *)0; }
template <> auto B<char[2]>::q() { return (int *)0; } // expected-error {{return type of out-of-line definition of 'redecl_auto::B<char[2]>::q' differs from that in the declaration}}
template <> int B<char[3]>::q() { return 0; }         // expected-error {{return type of out-of-line definition of 'redecl_auto::B<char[3]>::q' differs from that in the declaration}}
} // namespace redecl_auto

namespace decltype_auto_not_specifier {
namespace N {
decltype(auto) f() { return 1; }
struct A {
  using T = int;
};
struct X {
  friend decltype(auto) ::decltype_auto_not_specifier::N::f();
};
decltype(A())::T ok = 0;
} // namespace N
void dtor(N::A a, int i) {
  a.~decltype(auto)(); // expected-error {{'decltype(auto)' not allowed here}}
  i.~decltype(auto)(); // expected-error {{'decltype(auto)' not allowed here}}
}
struct B : decltype(auto) {}; // expected-error {{'decltype(auto)' not allowed here}}
struct C {
  C() : decltype(auto)() {} // expected-error {{'decltype(auto)' not allowed here}}
};
} // namespace decltype_auto_not_specifier

namespace generic_lambda_attrs {
template <class T> concept Any = true;
constexpr auto f1 = [] [[nodiscard]] (auto x) { return decltype(x)(x + 1); };
constexpr auto f2 = [] [[nodiscard]] (Any auto x) { return decltype(x)(x + 2); };
static_assert(f1(3) == 4 && f2(3) == 5);
} // namespace generic_lambda_attrs
