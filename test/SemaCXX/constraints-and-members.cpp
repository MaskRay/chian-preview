// RUN: %S/Inputs/verify.py %s -std=c++20
// RUN: %S/Inputs/verify.py %s -std=c++20 -fnew-frontend
// Deduction needs the exact type of a value, constraints name concepts of types, members of templates are declared in them.
int a;
int &&&r1 = a; // expected-error {{'r1' declared as a reference to a reference}}
int &&&r2 = a; // expected-error {{'r2' declared as a reference to a reference}}
int &&r3 = a; // expected-error {{rvalue reference to type 'int' cannot bind to lvalue of type 'int}}
template <class T, class U>
concept C2 = true;
template <C2 T> void c1(); // expected-error {{'C2' requires more than 1 template argument; provide the remaining arguments explicitly to use it here}}
template <int N>
concept CI = true;
template <CI T> void c2(); // expected-error {{concept named in type constraint is not a type concept}}
template <template <class> class>
concept CT = true;
template <CT T> void c3(); // expected-error {{concept named in type constraint is not a type concept}}
struct B1 {
  void g();
  static int n;
  enum { k };
};
struct B2 {
  void g();
  static int n;
  int k;
};
struct D : B1, B2 {
  void f() {
    g(); // expected-error {{member 'g' found in multiple base classes of different types}}
    n = 1; // expected-error {{member 'n' found in multiple base classes of different types}}
    (void)k; // expected-error {{member 'k' found in multiple base classes of different types}}
    (void)&D::g; // expected-error {{member 'g' found in multiple base classes of different types}}
  }
};
void d1(D d) {
  d.g(); // expected-error {{member 'g' found in multiple base classes of different types}}
  d.n = 2; // expected-error {{member 'n' found in multiple base classes of different types}}
}
template <int I> struct AI {};
template <short I> struct AS {};
template <short I> void e1(AI<I>);
template <int I> void e2(AS<I>);
template <int I> void e3(int (&)[I]);
template <class T, T I> void e4(AI<I>);
void e() {
  e1(AI<3>()); // expected-error {{no matching function for call to 'e1}}
  e2(AS<3>()); // expected-error {{no matching function for call to 'e2}}
  int x[3];
  e3(x);
  e4<long>(AI<3>()); // expected-error {{no matching function for call to 'e4}}
  e4<int>(AI<3>());
}
template <class T> struct P1 {
  void f();
};
template <class T> struct P1<T *> {
  void g();
};
template <class T> void P1<T *>::f() {} // expected-error {{out-of-line definition of 'f' does not match any declaration in 'P1<T *>}}
template <class T> void P1<T &>::f() {} // expected-error {{nested name specifier 'P1<}}
template <class T> void P1<T>::g() {} // expected-error {{out-of-line definition of 'g' does not match any declaration in 'P1<T>}}
template <class T> void P1<T *>::g() {}
template <class T> struct S1 {
  int f() {
    switch (T()) {
    case 1:
    case 2:
    case 1:
      return 0;
    }
    return 1;
  }
};
template <class T> void s2(int i) {
  switch (i) {
  case 3:
  case sizeof(T):
  case 3:;
  }
}
template <class T> void s3(int i) {
  int z[-1]; // expected-error {{'z' declared as an array with a negative size}}
  T t[-2]; // expected-error {{'t' declared as an array with a negative size}}
  switch (undeclared) { default:; } // expected-error {{use of undeclared identifier 'undeclared}}
}
struct NC {
  NC(const NC &) = delete;
  NC();
  NC f() { return *this; } // expected-error {{call to deleted constructor of 'NC}}
  NC g() {
    NC n;
    return n; // expected-error {{call to deleted constructor of 'NC}}
  }
};
void v1() { return 3; } // expected-error {{void function 'v1' should not return a value}}
template <class T> void v2() { return 3; } // expected-error {{void function 'v2' should not return a value}}
template <class T> void v3() {
  T t;
  return t;
}
template <class T> int v4() { return; } // expected-error {{non-void function 'v4' should return a value}}
static __thread int th1 = 3;
int fn();
thread_local int th3 = fn();
struct Z {
  Z();
};
struct Outer {
  template <class V> struct Inner;
};
template <class V> struct O2 {
  class Inner;
};
struct Outer::Nope; // expected-error {{forward declaration of struct cannot have a nested name specifier}} expected-error {{no struct named 'Nope' in 'Outer}}
bool operator==(int *, int); // expected-error {{overloaded 'operator==' must have at least one parameter of class or enumeration type}}
template <class X> bool operator==(X *, int);
template <class X> bool operator!=(X, int);
struct F1 {
  friend int bar(int x = 3); // expected-error {{friend declaration specifying a default argument must be a definition}}
  friend int baz(int x = 3) { return x; }
};
struct F2 {
  template <int N> friend void ::droid(); // expected-error {{friend declaration of 'droid' does not match any declaration in the global namespace}}
  friend void ::droid2(); // expected-error {{friend declaration of 'droid2' does not match any declaration in the global namespace}}
};
