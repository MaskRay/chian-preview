// Members of class templates that are defined with an alias of the class, and scopes that name no class
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
namespace valid {
template <typename T> struct A {
  void f();
  static int s;
  struct C;
  template <class U> void m(U);
};
template <typename T> using B = A<T>;
template <typename T> void B<T>::f() {}
template <typename T> int B<T>::s = 3;
template <typename T> struct B<T>::C {
  int i;
};
template <typename T> template <class U> void B<T>::m(U) {}
template <> void B<int>::f() {}
namespace N {
template <typename T> struct D {
  void f();
};
template <typename T> using E = D<T>;
} // namespace N
template <typename T> void N::E<T>::f() {}
void t() {
  N::E<int>().f();
  B<char>().f();
  B<char>().m(B<char>::s);
  B<char>::C c{1};
}
} // namespace valid
namespace aliases {
template <class T, class U> struct P {
  void f();
};
template <class T, class U> using Swapped = P<U, T>;
template <class T, class U> void Swapped<T, U>::f() {} // expected-error {{nested name specifier 'Swapped<T, U>' for declaration does not refer into a class, class template or class template partial specialization}}
template <class T> struct A {
  void f();
  int g();
  T h(T);
};
template <class T> using B = A<T>;
template <class T> using C = B<T>;
template <class T> using Ptr = A<T *>;
template <class T> void C<T>::f() {}
template <class T> int B<T *>::g() { return 1; } // expected-error {{for declaration does not refer into a class, class template or class template partial specialization}}
template <class T> int Ptr<T>::g() { return 1; } // expected-error {{nested name specifier 'Ptr<T>' for declaration does not refer into a class, class template or class template partial specialization}}
template <class T> auto B<T>::h(T x) -> T { return x; }
template <class T> void B<T>::nothing() {} // expected-error {{out-of-line definition of 'nothing' does not match any declaration in 'aliases::A<T>'}}
template <class... T> struct V {
  void f();
};
template <class... T> using VA = V<T...>;
template <class... T> void VA<T...>::f() {}
template <class T> using id = T;
template <class T> void id<T>::f() {} // expected-error {{nested name specifier 'id<T>' for declaration does not refer into a class, class template or class template partial specialization}}
template <class T> using X = typename A<T>::Y;
template <class T> void X<T>::f() {} // expected-error {{nested name specifier 'X<T>' for declaration does not refer into a class, class template or class template partial specialization}}
void t() {
  VA<int>().f();
  C<int>().f();
  B<int>().h(1);
}
} // namespace aliases
namespace scopes {
template <class T> struct A {
  void f();
  int g();
  T h(T);
  static int s;
  struct C;
  enum E : int;
  template <class U> void m(U);
};
template <class T> int A<T *>::g() { return 1; } // expected-error {{for declaration does not refer into a class, class template or class template partial specialization}}
template <class T> int A<T *>::s = 1; // expected-error {{for declaration does not refer into a class, class template or class template partial specialization}}
template <class T> struct A<T *>::C {}; // expected-error {{nested name specifier for a declaration cannot depend on a template parameter}}
template <class T> enum A<T *>::E : int{}; // expected-error {{nested name specifier for a declaration cannot depend on a template parameter}}
template <class T> template <class U> void A<T *>::m(U) {} // expected-error {{for declaration does not refer into a class, class template or class template partial specialization}}
template <class T> using X = typename A<T>::Y;
template <class T> int X<T>::g() { return 1; } // expected-error {{nested name specifier 'X<T>' for declaration does not refer into a class, class template or class template partial specialization}}
template <class T> int X<T>::s = 1; // expected-error {{nested name specifier 'X<T>' for declaration does not refer into a class, class template or class template partial specialization}}
template <class T> struct X<T>::C {}; // expected-error {{nested name specifier for a declaration cannot depend on a template parameter}}
template <class T> enum X<T>::E : int {}; // expected-error {{nested name specifier for a declaration cannot depend on a template parameter}}
template <class T> template <class U> void X<T>::m(U) {} // expected-error {{nested name specifier 'X<T>' for declaration does not refer into a class, class template or class template partial specialization}}
template <class T> int A<T>::C::g() { return 1; } // expected-error {{out-of-line definition of 'g' from class 'scopes::A}}
template <class T> int T::g() { return 1; } // expected-error {{nested name specifier 'T' for declaration does not refer into a class, class template or class template partial specialization}}
template <class T> int T::s = 1; // expected-error {{nested name specifier 'T' for declaration does not refer into a class, class template or class template partial specialization}}
template <class T> struct T::C {}; // expected-error {{nested name specifier 'T' for declaration does not refer into a class, class template or class template partial specialization}}
} // namespace scopes
