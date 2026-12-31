// The types that a structured binding can take apart.
// RUN: %S/Inputs/verify.py %s -std=c++20
namespace std {
using size_t = decltype(sizeof(0));
template <class T> struct tuple_size;
template <size_t I, class T> struct tuple_element;
}
struct B {
  int a, b;
};
struct U1 {
  int u;
};
union U {
  int a, b;
};
struct Both : B {
  int c;
};
struct Two : B, U1 {};
struct Private : private B {
  int own() {
    auto [x, y] = *this;
    return x + y;
  }
  friend int friendOf(Private);
};
struct F1 : B {};
struct F2 : B {};
struct Ambiguous : F1, F2 {};
struct V1 : virtual B {};
struct V2 : virtual B {};
struct Virtual : V1, V2 {};
struct Protected {
  int c;
protected:
  int a;
};
struct Derived : Protected {
  int own() {
    auto [x, y] = *this;
    return x + y;
  }
  int other(Protected p) {
    auto [x, y] = p; // expected-error {{cannot bind protected member 'a' of 'Protected'}}
    return x + y;
  }
};
struct Anonymous {
  int a;
  union {
    int b, c;
  };
};
int friendOf(Private p) {
  auto [x, y] = p;
  return x + y;
}
int classes(int n) {
  auto [a1, a2] = U(); // expected-error {{cannot bind union type 'U'}}
  auto [b1, b2, b3] = Both(); // expected-error {{cannot bind class type 'Both': both it and its base class 'B' have non-static data members}}
  auto [c1, c2, c3] = Two(); // expected-error {{cannot bind class type 'Two': its base classes 'B' and 'U1' have non-static data members}}
  auto [d1, d2] = Private(); // expected-error {{cannot bind members of inaccessible base class 'B' of 'Private'}}
  auto [e1, e2] = Ambiguous(); // expected-error {{cannot bind members of ambiguous base class 'B' of 'Ambiguous'}}
  auto [f1, f2] = Protected(); // expected-error {{cannot bind protected member 'a' of 'Protected'}}
  auto [g1, g2] = Anonymous(); // expected-error {{cannot bind class type 'Anonymous' because it has an anonymous union member}}
  auto closure = [n] { return n; };
  auto [h1] = closure; // expected-error {{cannot bind lambda closure type}}
  auto [i1, i2] = Virtual();
  return a1 + b1 + c1 + d1 + e1 + f1 + g1 + h1 + i1 + i2;
}
struct T0 {
  int a;
};
template <> struct std::tuple_size<T0> {
  static const int value = -1;
};
struct T1 : T0 {};
template <> struct std::tuple_size<T1> {
  static int value;
};
struct T2 : T0 {};
template <> struct std::tuple_size<T2> {
  static const int value = 1;
};
namespace own {
struct T3 {};
template <int> int get(T3);
}
template <> struct std::tuple_size<own::T3> {
  static const int value = 1;
};
template <> struct std::tuple_element<0, own::T3> {};
int tuples() {
  auto [a] = T0(); // expected-error {{cannot bind this type; 'std::tuple_size<T0>::value' is not a valid size: -1}}
  auto [b] = T1(); // expected-error {{cannot bind this type; 'std::tuple_size<T1>::value' is not a valid integral constant expression}}
  auto [c] = T2(); // expected-error {{use of undeclared identifier 'get'}}
  auto [d] = own::T3(); // expected-error {{::type' does not name a type}}
  return a + b + c + d;
}
