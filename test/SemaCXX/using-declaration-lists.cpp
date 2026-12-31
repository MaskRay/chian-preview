// An error in one name of a using-declaration, and names that conflict
// RUN: %S/Inputs/verify.py %s -std=c++20
struct X {
  int x1, x2, y, z;
  void f(int);
};
struct Y {
  int x1, x2, y, z;
  void f(long);
};
struct Z : X, Y {
  using X::x1, X::x2, X::x2, X::y, Y::y, // expected-error {{redeclaration of using declaration}} // expected-error {{target of using declaration conflicts with declaration already in scope}}
      X::z, Y::z, X::f, Y::f, X::f; // expected-error {{redeclaration of using declaration}} // expected-error {{target of using declaration conflicts with declaration already in scope}}
};
struct Z1 : X, Y {
  using blah::blah, X::x2; // expected-error {{use of undeclared identifier 'blah'}}
  using X::nothing, X::x1; // expected-error {{no member named 'nothing' in 'X'}}
  using X::y, Y::nothing, X::z; // expected-error {{no member named 'nothing' in 'Y'}}
  int g() {
    return x1 + x2 + y + z;
  }
};
int X::*px1 = &Z1::x1;
int X::*px2 = &Z1::x2;
namespace N {
int i;
void f();
struct S;
} // namespace N
namespace M {
int i;
void f(int);
struct S;
} // namespace M
using N::i, N::nothing, N::f, blah::k, // expected-error {{no member named 'nothing' in namespace 'N'}} // expected-error {{use of undeclared identifier 'blah'}}
    N::S;
int j = i;
void g() {
  f();
  using M::nothing, M::i, M::f; // expected-error {{no member named 'nothing' in namespace 'M'}}
  f(1);
  i = 2;
  using M::i, M::i;
  using N::i; // expected-error {{target of using declaration conflicts with declaration already in scope}}
}
template <class... T> struct Q : T... {
  using T::f...;
};
Q<X, Y> q;
template <class T> struct R : T {
  using T::a, blah::blah, T::b; // expected-error {{use of undeclared identifier 'blah'}}
  int f() {
    return a + b;
  }
};
S *s;
// The types of typedefs that nothing has named yet.
namespace packs {
template <class T> struct A { typedef T t; };
template <class... T> struct B : T... { using typename T::t...; }; // expected-error {{target of using declaration conflicts with declaration already in scope}}
B<A<int>, A<const int>> b;
B<A<int>> c;
B<> d;
template <class T, class U> struct C : T, U { using typename T::t; using typename U::t; }; // expected-error {{target of using declaration conflicts with declaration already in scope}}
C<A<char>, A<const char>> e;
} // namespace packs
