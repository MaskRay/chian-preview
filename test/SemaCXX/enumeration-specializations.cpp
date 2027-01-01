// Explicit specializations of member enumerations of class templates
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class T> struct V {
  enum E : int;
  static constexpr int c = sizeof(T);
  constexpr int get1() const;
  constexpr int get2() const;
  template <class U> constexpr int get3() const;
  E e;
};
template <> enum V<short>::E : int { d, b = c, f = b + 1 };
template <> enum V<char>::E : int { x };
template <class T> enum V<T>::E : int { b = 8 };
template <class T> constexpr int V<T>::get1() const { return b; } // expected-error {{enumerator 'b' does not exist in instantiation of 'V<char>'}}
template <class T> constexpr int V<T>::get2() const { return V::b * 10 + V<T>::b; }
template <class T> template <class U> constexpr int V<T>::get3() const { return b + sizeof(U); }
static_assert(V<short>::d == 0 && V<short>::b == 2 && V<short>::f == 3 && V<int>::b == 8 && V<char>::x == 0);
static_assert(V<short>().get1() == 2 && V<short>().get2() == 22 && V<short>().get3<int>() == 6);
static_assert(V<int>().get1() == 8 && V<int>().get2() == 88 && V<int>().get3<int>() == 12);
static_assert(__is_same(decltype(V<short>::b), V<short>::E) && !__is_same(V<short>::E, V<int>::E));
int missing1 = V<char>().get1();
int missing2 = V<short>::w; // expected-error {{no member named 'w' in 'V<short>'}}
template <class T> constexpr int g() { return V<T>::b; }
static_assert(g<short>() == 2 && g<int>() == 8);
constexpr int h(V<short> v) { return v.d + v.f + (v.e == V<short>::f); }
static_assert(h({V<short>::f}) == 4);
struct D : V<short> {
  static constexpr int k = b + f;
  int size[f];
};
static_assert(D::k == 5 && D::f == 3 && sizeof(D::size) == 12);
template <> enum V<short>::E : int { b2 }; // expected-error {{redefinition of 'E'}}
// Scoped ones.
template <class T> struct W {
  enum class F : int { v1 = 3 };
  enum class G : T;
};
template <> enum class W<char>::F : int { v1 = 4, v2 = int(v1) * 2 };
template <> enum class W<char>::G : char { w1 = 'a' };
template <class T> enum class W<T>::G : T { w1 = 'b' };
static_assert(int(W<char>::F::v1) == 4 && int(W<char>::F::v2) == 8 && int(W<int>::F::v1) == 3);
static_assert(int(W<char>::G::w1) == 'a' && int(W<int>::G::w1) == 'b' && sizeof(W<char>::G) == 1);
int missing3 = int(W<int>::F::v2); // expected-error {{no member named 'v2' in 'W<int>::F'}}
constexpr int u(W<char>::F f) {
  switch (f) {
  case W<char>::F::v1:
    return 1;
  case W<char>::F::v2:
    return 2;
  }
  return 0;
}
static_assert(u(W<char>::F::v2) == 2);
// Members of members, and of a namespace.
template <class T> struct U {
  template <class W> struct I {
    enum class E;
  };
  struct M {
    enum E : int;
  };
};
template <> template <> enum class U<int>::I<char>::E { u3 = 5 };
template <class T> template <class W> enum class U<T>::I<W>::E { u1 = 6 };
static_assert(int(U<int>::I<char>::E::u3) == 5 && int(U<char>::I<char>::E::u1) == 6);
template <> enum U<int>::M::E : int { n1 = 7 };
template <class T> enum U<T>::M::E : int { n1 = 9 };
static_assert(U<int>::M::n1 == 7 && U<char>::M::n1 == 9);
namespace s {
template <class T> struct P {
  enum E : int;
};
} // namespace s
template <> enum s::P<int>::E : int { p1 = 1 };
static_assert(s::P<int>::p1 + s::P<int>::E::p1 == 2);

template <class T> struct Inside {
  enum E { a };
  enum class F { a };
};
template <> enum Inside<int>::E { b }; // expected-error {{explicit specialization of 'E' after instantiation}}
template <> enum class Inside<int>::F { b };
static_assert(int(Inside<int>::F::b) + Inside<int>::a == 0);

// The value of an enumerator is known before the underlying type is.
namespace dependent_underlying_types {
template <int> struct Value {};
template <class T> struct Scoped {
  enum class E : T { e = 4 };
  int array[(int)E::e];
};
template <class T> struct Unscoped {
  enum E : T { e = 4, f = e + 1, g };
  int array[g];
  Value<e> value(Value<f>);
};
template <class T> Value<Unscoped<T>::e> Unscoped<T>::value(Value<f>) { return {}; }
static_assert(sizeof(Scoped<int>) == 16 && sizeof(Unscoped<char>) == 24);
Value<4> value = Unscoped<short>().value(Value<5>());
template <class T> struct Narrowed {
  enum E : T { e = 300 }; // expected-error {{enumerator value evaluates to 300, which cannot be narrowed to type 'unsigned char'}}
};
Narrowed<short> fits;
Narrowed<unsigned char> narrowed;
} // namespace dependent_underlying_types

// An error in one declaration hides none in the next one.
namespace after_an_error {
template <class T> struct D {
  enum class E { e1 };
};
template <> enum class D<int>::E { e2 };
D<int>::E a = D<int>::E::e1; // expected-error {{no member named 'e1' in}}
D<char>::E b = D<char>::E::e2; // expected-error {{no member named 'e2' in}}
} // namespace after_an_error
