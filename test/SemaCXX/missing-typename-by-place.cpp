// Where a dependent name needs "typename" in C++20
// RUN: %S/Inputs/verify.py %s -std=c++20
template <class T> struct V {
  using type = T;
};
// Declarations in functions, at the start of a statement and behind other words.
template <class T> void statements(T t) {
  T::type a; // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
  const T::type b = 1; // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
  static T::type c; // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
  T::type const d = 1; // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
  V<T>::type e; // expected-error {{expected ';' after expression}} // expected-error {{use of undeclared identifier 'e'}}
  T::type *f = &a; // expected-error {{use of undeclared identifier 'f'}}
  T::f(1), T::type(1), (void)T::value;
  for (T::type i = 0;;) {} // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
  for (T::type i : t) {} // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
  if (T::type i = t) {} // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
  while (T::type i{t}) {} // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
  T::type *g, h; // expected-error {{use of undeclared identifier 'g'}} // expected-error {{use of undeclared identifier 'h'}}
}
// Parameters of functions that are no members.
template <class T> int free1(T::type x); // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
template <class T> int free2(int, const T::type &x, V<T>::type y); // expected-error {{missing 'typename' prior to dependent type name 'T::type'}} // expected-error {{missing 'typename' prior to dependent type name 'V<T>::type'}}
template <class T> int free3(void g(T::type)); // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
template <class T> int free4(int (*g)(T::type x)); // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
template <class T> int free5(T::type, T::type y); // expected-error 2 {{missing 'typename' prior to dependent type name 'T::type'}}
template <class T> int free6(T::type) { return 0; } // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
template <class T> int free7(T::type) noexcept; // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
template <class T> int free8(int, T::type &); // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
template <class T> int (*pointer)(T::type x); // expected-error {{missing 'typename' prior to dependent type name 'T::type'}}
// Variables.
template <class T> int variable1(T::value);
template <class T> int variable2(T::value, int());
template <class T> int variable3(T::value = 1);
template <class T> int variable4(T::type());
template <class T> int variable5(T::template X<int>);
// C++20 needs none here.
template <class T> T::type result(typename T::type x);
template <class T> auto trailing() -> T::type;
template <class T> using Alias = T::type;
template <class T, T::type N> struct Param {};
template <class T, class U = T::type> struct Default {};
template <class T> struct Members {
  T::type a;
  static T::type b;
  Members(T::type x);
  T::type f(T::type x, const V<T>::type &y);
  template <class U> void g(U::type x, T::type y);
  template <class U> static U::type h(U::type);
  friend int i(T::type x);
  operator T::type();
};
template <class T> T::type Members<T>::f(T::type x, const V<T>::type &y) {
  auto l = [](T::type z) -> T::type { return z; };
  struct Local {
    T::type a;
    void g(T::type b) {}
  };
  try {
  } catch (T::type z) {
  }
  (void)static_cast<T::type>(x), (void)new T::type;
  return l(x);
}
template <class T> void required() requires requires(T::type x) { x; } {}
template <class T> requires T::value T::type constrained();
template <class T> struct Guided {
  Guided(T, int);
};
template <class T> Guided(T::type x, T) -> Guided<T>;
// Without a template on the way to it, a name is a type or none.
template <class T> void known(T t) {
  V<int>::type a = 1;
  V<V<int>>::type::type b = 1;
}
// The parameters of a pointer to a function in a type.
template <class T> using Pointer = int (*)(int, T::type); // expected-error {{missing 'typename'}}
template <class T> int size = sizeof(int (*const)(typename T::type, T::type)); // expected-error {{missing 'typename'}}
#ifdef __lamvil__
// [temp.res.general]/4 allows it for a parameter in the declaration of a member.
template <class T> struct Pointers { using type = int (*)(T::type, T::type); };
#endif
