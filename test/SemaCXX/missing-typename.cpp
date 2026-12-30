// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
// Names that are no types without typename.
template <class C> void a1(C &c) { C::iterator i = c.begin(); } // expected-error {{missing 'typename' prior to dependent type name 'C::iterator}}
template <class C> void a2(C &c) {
  for (C::iterator i = c.begin(); i != c.end(); ++i) { // expected-error {{missing 'typename' prior to dependent type name 'C::iterator}}
  }
}
template <class T> struct V {
  typedef T *iterator;
  typedef T type;
  static T value;
  iterator begin();
  struct N {
    typedef int in;
  };
  void m();
};
template <class T> void a3(V<T> c) { V<T>::iterator const i = c.begin(); } // expected-error {{a type specifier is required for all declarations}} expected-error {{expected ';' after expression}}
template <class T> void a4(V<T> c) {
  V<T>::value *c;
  V<T>::value(3);
  (void)V<T>::value;
}
template <class T> void V<T>::m() {
  V<T>::iterator i = begin();
  V::iterator j = i;
}
template <class T> void a5() {
  typename V<T>::iterator i;
  const V<T>::iterator j = i; // expected-error {{missing 'typename' prior to dependent type name 'V<T>::iterator}}
  static V<T>::type k; // expected-error {{missing 'typename' prior to dependent type name 'V<T>::type}}
  V<T>::N n; // expected-error {{expected ';' after expression}} expected-error {{use of undeclared identifier 'n}}
  T::X::Y y; // expected-error {{missing 'typename' prior to dependent type name 'T::X::Y}}
}
template <class T> void a6() {
  V<int>::iterator i = 0;
  T *p = new T;
  delete p;
  T::f(3);
  T::x = 4;
  T::g;
  T::a::b(5);
  T::y &z; // expected-error {{use of undeclared identifier 'z}}
  T::w &&v; // expected-error {{use of undeclared identifier 'v}}
}
template <class T> void a7() {
  if (T::iterator i = 0) { // expected-error {{missing 'typename' prior to dependent type name 'T::iterator}}
  }
  while (T::q r = 1) { // expected-error {{missing 'typename' prior to dependent type name 'T::q}}
  }
  try {
  } catch (T::e x) {
  }
}
template <class T> struct U {
  T::type a;
  typename T::type b;
  static T::type c;
  T::type f(T::type);
  T::type g() {
    T::type h; // expected-error {{missing 'typename' prior to dependent type name 'T::type}}
    return h;
  }
  using K = T::type;
  typedef T::type L;
};
template <class T> T::type b1(T::type x); // expected-error {{missing 'typename' prior to dependent type name 'T::type}}
template <class T> T::type b2(typename T::type x) { return x; }
template <class T> void b3() {
  sizeof(T::type);
  static_cast<T::type>(3);
  T::type(3);
  new T::type;
  new T::type(4);
  auto l = [](T::type x) {};
  auto m = []() -> T::type { return 3; };
}
template <class T, class U = T::type> struct W : T::base {};
template <class T> void b4() {
  using X = T::type;
  const T::type z = 3; // expected-error {{missing 'typename' prior to dependent type name 'T::type}}
  extern T::type e; // expected-error {{missing 'typename' prior to dependent type name 'T::type}}
  T::type *p; // expected-error {{use of undeclared identifier 'p}}
  T::type *q = 0; // expected-error {{use of undeclared identifier 'q}}
  T::type::in v; // expected-error {{missing 'typename' prior to dependent type name 'T::type::in}}
}
