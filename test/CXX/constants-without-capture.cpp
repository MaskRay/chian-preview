// Lambdas without captures and local classes read constants of a function around them: the value, not the object, is
// used, so this is no odr-use ([basic.def.odr]/5).
// RUN: env CXXFLAGS=-std=c++20 %S/Inputs/compare.sh %s %t output
#include <cstdio>
template <int N> struct Integer {
  static constexpr int value = N;
};
struct S {
  int i = 3;
  int f() { return i; }
  virtual int g() { return i + 1; }
};
struct Other {
  int j = 7;
};
struct Derived : Other, S {
  int g() override { return i + 2; }
};
typedef int Vector __attribute__((vector_size(16)));
template <class T> void inTemplate() {
  constexpr int (T::*f)() = &T::f;
  auto plain = [] { return f ? 1 : 2; };
  auto generic = [](auto x) { return (x.*f)(); };
  printf("%d %d\n", plain(), generic(T()));
}
int main() {
  constexpr int (S::*f)() = &S::f, (S::*g)() = &S::g, (S::*null)() = nullptr;
  constexpr int (Derived::*derived)() = &S::f;
  auto call = [](S &s) { return (s.*f)() * 10 + (s.*g)(); };
  auto call_derived = [](Derived *d) { return (d->*derived)() * 10 + (d->*g)(); };
  auto test = [] { return !f * 100 + (g == nullptr) * 10 + !null; };
  auto choose = [](bool b) { return b ? f : null; };
  auto converted = [] {
    int (Derived::*p)() = f;
    return p;
  };
  struct Local {
    int (S::*function())() { return g; }
  };
  S s;
  Derived d;
  printf("%d %d %03d\n", call(s), call_derived(&d), test());
  printf("%d %d %d\n", choose(true) == &S::f, choose(false) == nullptr, (d.*converted())());
  printf("%d\n", (d.*Local().function())());

  constexpr _Complex double c = 1.5;
  auto complex = [] { return c + 2.0; };
  printf("%g %g\n", __real__ complex(), __imag__ complex());

  constexpr Vector v = {1, 2, 3, 4};
  auto vector = [] { return v; };
  printf("%d %d\n", vector()[0], vector()[3]);
  inTemplate<S>();

  // Casts in functional and in C notation.
  using Function = int (S::*)();
  auto casts = [](S &s, Derived &d) {
    return (s.*Function(f))() * 100 + (s.*(Function)f)() * 10 + (d.*(int (Derived::*)())f)() + bool(null);
  };
  printf("%d\n", casts(s, d));

  // A closure has no copy of what is only read.
  auto reads = [=] { return f ? c : c + 1.0; };
  auto takes_address = [=] { return &f; };
  printf("%zu %zu\n", sizeof(reads), sizeof(takes_address));

  // What the capture list of a nested lambda names is captured by the lambda around it, also a reference to an object with
  // static storage duration.
  static int number = 1;
  int &reference = number;
  int (&function)(const char *, ...) = printf;
  auto by_copy = [=] { return [reference] { return reference; }(); };
  auto by_reference = [&] { return [&reference] { return reference; }(); };
  auto of_function = [=] { return [function] { return function(""); }(); };
  auto generic = [=](auto x) { return [reference, function] { return reference; }() + x; };
  printf("%zu %zu %zu %zu %d\n", sizeof(by_copy), sizeof(by_reference), sizeof(of_function), sizeof(generic), generic(2));

  // In an unevaluated operand it is not. clang captures what the list names there, too.
  auto unevaluated = [=](auto x) { return sizeof(decltype([reference] { return reference; }())) + sizeof(x); };
  auto implicit = [&](auto x) { return sizeof([&] { return reference + x; }()); };
  printf("%zu %zu %zu\n", sizeof(implicit), unevaluated(1), implicit(1));

  // A lambda without a capture-default cannot capture what its body names, so the generic one around it does not either.
  constexpr int bound = 3;
  auto outer = [&](auto x) {
    auto inner = [&x](auto y) {
      int a[bound] = {bound};
      return a[0] + x + y;
    };
    return inner(1) + number;
  };
  printf("%zu %d\n", sizeof(outer), outer(2));

  // A template argument that depends on a parameter of the nested lambda counts as a use, one without does not.
  auto of_dependent = [&](auto) { return [&](auto y) { return Integer<bound + sizeof(y)>::value; }; };
  auto of_constant = [&](auto) { return [&](auto y) { return Integer<bound>::value + y; }; };
  printf("%zu %zu %d\n", sizeof(of_dependent), sizeof(of_constant), int(of_dependent(1)('a') + of_constant(1)(2)));
}
