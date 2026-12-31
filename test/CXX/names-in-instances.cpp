// The name of a member template has the arguments of the class that it is in, also if another class of the template
// was there before.
// RUN: %S/Inputs/compare.sh %s %t
#include <cstdio>
#include <type_traits>
template <class T> struct Holder {
  using value_type = T;
  static constexpr int size = sizeof(T);
  template <class U> int assign(U &, std::enable_if_t<std::is_assignable_v<U &, T &&>> * = nullptr) {
    static int count;
    return ++count;
  }
  template <class U> const char *alias(U &, std::enable_if_t<std::is_assignable_v<U &, value_type>> * = nullptr) {
    return __PRETTY_FUNCTION__;
  }
  template <int N> const char *constant(std::enable_if_t<(N > size)> * = nullptr) { return "constant"; }
};
template <class F> struct Reference;
template <class R, class... Params> struct Reference<R(Params...)> {
  template <class C>
  Reference(C &&, std::enable_if_t<std::is_convertible_v<decltype(std::declval<C>()(std::declval<Params>()...)), R>> * =
                      nullptr) {
    puts(sizeof...(Params) == 1 ? "one" : "other");
  }
};
// A pack of one element is expanded as any other one.
template <int... N> struct Caller {
  template <class C> static int call(C c, decltype(std::declval<C>()(int(N)...)) = {}) { return c(N...); }
};
int one(int a) { return a; }
int two(int a, int b) { return a - b; }
template <template <class> class X> struct Outer {
  template <class U> int get(U, std::enable_if_t<(sizeof(X<U>) > 0)> * = nullptr) { return sizeof(X<U>); }
};
template <class T> struct Two {
  T t[2];
};
template <class T> struct Three {
  T t[3];
};
// T::template U is a substitution without its arguments.
struct S {
  template <class T> struct U {};
  template <class T> struct W {
    template <class X> struct Y {};
  };
};
template <class T> int twice(typename T::template U<int>, typename T::template U<int>, typename T::template U<T> *) {
  return 1;
}
template <class T> using Y = typename T::template W<int>::template Y<T>;
template <class T> int nested(typename T::template W<int>::template Y<int>, Y<T>, typename T::template W<T> &&) {
  return 2;
}
// As an argument it is written like an expression.
template <template <class> class D> struct X {};
template <class T> int argument(X<T::template U>, X<T::template U>, typename T::template U<T>) { return 3; }
// Behind decltype, the parser reads such a name as an expression.
template <template <class> class D> constexpr int named = 4;
template <class T> int behind_decltype(T t) {
  X<decltype(t)::template U> x;
  return named<decltype(t)::template U> + sizeof(x);
}
auto in_lambda = [](auto t) -> decltype(named<decltype(t)::template U>) { return 5; };
int main() {
  printf("%d %d\n", behind_decltype(S()), in_lambda(S()));
  printf("%d %d\n", twice<S>({}, {}, nullptr), nested<S>({}, {}, {}));
  printf("%d\n", argument<S>({}, {}, {}));
  Reference<void(int)> r1([](int) {});
  Reference<void(char *, unsigned long)> r2([](char *, unsigned long) {});
  Reference<int()> r3([] { return 1; });
  printf("%d %d\n", Outer<Two>().get(1), Outer<Three>().get(1));
  printf("%d %d\n", Caller<4>::call(one), Caller<4, 5>::call(two));
  long l = 0;
  Holder<int> a;
  Holder<char> b;
  Holder<short> c;
  printf("%d %d %d %d\n", a.assign(l), b.assign(l), c.assign(l), a.assign(l));
  a.alias(l), b.alias(l), c.alias(l);
  puts(a.constant<8>()), puts(b.constant<8>()), puts(c.constant<8>());
}
