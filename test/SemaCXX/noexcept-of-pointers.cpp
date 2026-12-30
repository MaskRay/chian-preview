// RUN: %S/Inputs/verify.py %s -std=c++14
// Before C++17 the exception specification is not a part of the type, but pointers have one
template <class A, class B> struct same {
  static const bool v = false;
};
template <class A> struct same<A, A> {
  static const bool v = true;
};
void f() noexcept;
void g();
int a[same<void (*)(), void (*)() noexcept>::v ? 1 : -1];
int b[same<decltype(&f), decltype(&g)>::v ? 1 : -1];
void (*p)() noexcept = g; // expected-error {{target exception specification is not superset of source}}
void h(void (*)());
void h(void (*)() noexcept) {}
void h(void (*)()) {} // expected-error {{redefinition of 'h}}
template <void (*)() noexcept> struct N {};
struct S {
  void m() noexcept;
  void k();
};
void (S::*mp)() noexcept = &S::k; // expected-error {{target exception specification is not superset of source}}
void (S::*mq)() = &S::m;
void ok() noexcept, ok(int) noexcept(sizeof(int) == 4);
void (*o1)() noexcept = ok;
void (*o2)(int) noexcept = &ok;
void (*o3)() noexcept = nullptr;
void (*o4)() noexcept = o1;
void (*o6)() = o1;
void t(void (*)() noexcept);
void u() {
  t(g); // expected-error {{target exception specification is not superset of source}}
  t(ok);
  t(o6); // expected-error {{target exception specification is not superset of source}}
  o1 = g; // expected-error {{target exception specification is not superset of source}}
}
