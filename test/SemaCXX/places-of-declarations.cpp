// Declarations of members outside of their class or namespace are in a namespace around it.
// RUN: %S/Inputs/verify.py %s -std=c++20
struct Outer {
  Outer();
  operator int();
  void f(int);
  static int i;
  struct Inner;
  enum E : int;
  template <class T> struct Template { void f(); };
  template <class T> void t(T);
};
namespace other {
Outer::Outer() {} // expected-error {{cannot define or redeclare 'Outer' here because namespace 'other' does not enclose namespace 'Outer'}}
Outer::operator int() { return 1; } // expected-error {{here because namespace 'other' does not enclose namespace 'Outer'}}
void Outer::f(int) {} // expected-error {{cannot define or redeclare 'f' here because namespace 'other' does not enclose namespace 'Outer'}}
int Outer::i; // expected-error {{cannot define or redeclare 'i' here because namespace 'other' does not enclose namespace 'Outer'}}
struct Outer::Inner {}; // expected-error {{cannot define or redeclare 'Inner' here because namespace 'other' does not enclose namespace 'Outer'}}
enum Outer::E : int {}; // expected-error {{cannot define or redeclare 'E' here because namespace 'other' does not enclose namespace 'Outer'}}
template <class T> void Outer::Template<T>::f() {} // expected-error {{cannot define or redeclare 'f' here because namespace 'other' does not enclose namespace}}
template <class T> void Outer::t(T) {} // expected-error {{cannot define or redeclare 't' here because namespace 'other' does not enclose namespace 'Outer'}}
struct Friend { friend void Outer::f(int); };
struct Outer::Inner *pointer;
int Outer::*member;
} // namespace other
void global();
struct Later;
namespace N {
struct S { void f(); void g(); void h(); };
void f();
extern int x;
void ::global() {} // expected-error {{definition or redeclaration of 'global' cannot name the global scope}}
inline namespace I {
struct T { void f(); };
void S::f() {} // expected-error {{cannot define or redeclare 'f' here because namespace 'I' does not enclose namespace 'S'}}
}
void T::f() {}
void S::g() {}
namespace P { using ::Later; }
struct P::Later {};
} // namespace N
namespace Alias = N;
using N::S;
void S::h() {}
void Alias::f() {}
int N::x;
