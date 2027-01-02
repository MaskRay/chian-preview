// RUN: %S/Inputs/verify.py %s -std=c++20
// Ambiguous conversions of operands, conversion functions of bases.
struct I {
  operator int();
  operator long();
};
int a1(I i) { return i + 1; } // expected-error {{use of overloaded operator '+' is ambiguous}}
bool a2(I i) { return i == 1; } // expected-error {{use of overloaded operator '==' is ambiguous}}
int a3(I i) { return -i; } // expected-error {{use of overloaded operator '-' is ambiguous}}
bool a5(I i, I j) { return i < j; } // expected-error {{use of overloaded operator '<' is ambiguous}}
struct J {
  operator int();
  operator char();
};
int b1(J i) { return i + 1; } // expected-error {{use of overloaded operator '+' is ambiguous}}
int b2(J i) { return -i; } // expected-error {{use of overloaded operator '-' is ambiguous}}
int b4(J j) {
  default: // expected-error {{'default' statement not in switch statement}}
    return 1;
  }
struct K {
  operator int *();
  operator const int *();
};
int c1(K k) { return *k; } // expected-error {{use of overloaded operator '*' is ambiguous}}
int c2(K k) { return k[1]; } // expected-error {{use of overloaded operator '[}}
bool c3(K k) { return k == nullptr; } // expected-error {{use of overloaded operator '==' is ambiguous}}
bool c4(K k) { return k == 0; } // expected-error {{use of overloaded operator '==' is ambiguous}}
auto c5(K k) { return k + 1; } // expected-error {{use of overloaded operator '+' is ambiguous}}
auto c6(K k) { return k - k; } // expected-error {{use of overloaded operator '-' is ambiguous}}
bool c7(K k, int *p) { return k == p; }
bool c8(K k, const int *p) { return k < p; }
struct L {
  operator double();
};
double d1(L l) { return l + 1; }
double d2(L l) { return l * l; }
bool d3(L l) { return l < 2; }
struct M {
  template <class T> operator T();
};
bool e2(M m, int *p) { return m == p; }
struct N {
  operator bool() const;
};
bool f1(N n) { return n == true; }
int f2(N n) { return n + n; }
int f3(N n) { return n << 2; }
enum U { u };
struct O {
  operator U();
};
bool g1(O o) { return o == u; }
int g2(O o) { return o + 1; }
bool g3(O o) { return o == o; }
struct PR {
  operator int &();
  operator const int &() const;
};
void h1(PR p) {
  p += 1;
  ++p;
  p++;
  int x = p;
}
void h2(const PR p) { int x = p + 1; }
void f(int *);
void f(const int *);
void t1() { f(nullptr); } // expected-error {{call to 'f' is ambiguous}}
void t2() { f(0); } // expected-error {{call to 'f' is ambiguous}}
void t3(int *p) { f(p); }
struct A {
  int m;
};
void g(int A::*);
void g(const int A::*);
void t4() { g(nullptr); } // expected-error {{call to 'g' is ambiguous}}
void t5() { g(&A::m); }
void h(int *&&);
void h(const int *&&);
void t6(int *p) { h(nullptr); } // expected-error {{call to 'h' is ambiguous}}
void t7(int *p) { h((int *)p); }
struct B {
  operator int *();
  operator const int *();
};
void t8(B b) {
  const int *p = b;
  int *q = b;
}
void k(void *);
void k(const void *);
void t9(int *p) { k(p); }
void t10() { k(nullptr); } // expected-error {{call to 'k' is ambiguous}}
struct A {}; // expected-error {{redefinition of 'A}}
struct R {
  operator const A *();
};
struct B : R { // expected-error {{redefinition of 'B}}
  operator A *();
};
struct C : B {};
struct R2 {
  operator const A *();
  operator A *();
};
void f3(R2 c, int A::*pmf) { int i = c->*pmf; } // expected-error {{use of overloaded operator '->*' is ambiguous}}
void f4(C c) { bool b = c == nullptr; } // expected-error {{use of overloaded operator '==' is ambiguous}}
void f5(C c) { const A &b = *c; } // expected-error {{use of overloaded operator '*' is ambiguous}}
struct V1 {
  operator int() const;
};
struct V2 : V1 {
  operator int();
  operator long() const;
};
void g1(V2 v, const V2 w) {
  int a = v;
  int b = w;
  long c = w;
  long d = v;
}
struct W1 {
  operator int();
};
struct W2 : W1 {
  operator char();
};
void g2(W2 w) {
  int a = w;
  char b = w;
  long c = w; // expected-error {{conversion from 'W2' to 'long' is ambiguous}}
}
struct X1 {
  operator const int &() const;
};
struct X2 : X1 {
  operator int &();
};
void g3(X2 x, const X2 y) {
  int &a = x;
  const int &b = x;
  const int &c = y;
  int d = x;
  int e = y;
}
struct Z {
  operator int &();
  operator double &();
};
int &&number_of_lvalue = Z(); // expected-error {{no viable conversion from 'Z' to 'int'}}

// Only a function with the same parameters hides a built-in operator.
namespace builtin_operators {
struct Any { template <class T> Any(const T &); };
struct C { operator double() const; };
bool operator+(Any, int); // expected-note {{candidate function}}
enum E { a, b };
bool operator==(const E &, const E &); // expected-note {{candidate function}}
bool operator!=(E, E);
void f(C c, E e) {
  c + 1; // expected-error {{use of overloaded operator '+' is ambiguous}} expected-note 0+ {{built-in candidate}}
  e == b; // expected-error {{use of overloaded operator '==' is ambiguous}} expected-note 0+ {{built-in candidate}}
  e != b;
}
// The index is checked when the operator is chosen.
struct Index { operator int() const; operator double(); operator const int *() const; };
struct Pointer { operator int *(); operator long() const; };
struct Fraction { operator double(); operator int() const; };
void subscript(Index i, Pointer p, Fraction x, int *q) {
  p[i]; // expected-error {{is ambiguous}} expected-note 0+ {{built-in candidate}}
  q[x]; // expected-error {{array subscript is not an integer}}
  q += x; // expected-error {{invalid operands to binary expression}}
  q[static_cast<const Fraction &>(x)];
}
} // namespace builtin_operators

// [over.ics.ref]/4: a function with `int &` is viable for a bit-field, but cannot be called.
namespace bit_fields {
struct S { int i : 5, j; };
int f(int &);
int f(const int &) = delete;
int g(int &, int); // expected-note 0+ {{candidate}}
int g(const int &, long); // expected-note 0+ {{candidate}}
int h(int &);
int h(...) = delete;
int k(const volatile int &);
template <class T> int m(T &&);
struct R { R(int &); R(const int &) = delete; };
template <class T> concept Binds = requires(T t) { f(t.i); };
static_assert(!Binds<S>);
void call(S s, const S c) {
  f(s.i); // expected-error {{non-const reference cannot bind to bit-field}}
  g(s.i, 1L); // expected-error {{call to 'g' is ambiguous}}
  h(s.i); // expected-error {{non-const reference cannot bind to bit-field}}
  k(s.i); // expected-error {{non-const reference cannot bind to bit-field}}
  m(s.i); // expected-error {{non-const reference cannot bind to bit-field}}
  R r(s.i); // expected-error {{non-const reference cannot bind to bit-field}}
  f(false ? s.i : s.j); // expected-error {{non-const reference cannot bind to bit-field}}
  f(true ? s.j : s.j);
  m(+s.i), m(static_cast<S &&>(s).i), g(c.i, 1L);
}
// A related type with more qualifiers is refused, no temporary is made.
int copy(const int &) = delete;
int copy(long);
void call(volatile S v, bool b) {
  const int &r = v.i; // expected-error {{reference}}
  copy(v.i);
  const int &t = b ? v.i : 1;
  const long &l = v.i;
}
} // namespace bit_fields

// The left operand of a built-in assignment operator is a `VQ T &` ([over.built]/18, /21).
namespace assignments {
enum E { e };
struct A { operator E() const; };
struct B { operator int() const; };
template <class T> int operator-=(const T &, E); // expected-note 0+ {{candidate}}
template <class T> int operator+=(T &, E);
int operator*=(const double &, B); // expected-note 0+ {{candidate}}
struct S { int i : 5; };
void assign(double d, const double c, int *p, volatile int v, int *__restrict r, _Atomic int a, S s) {
  d -= A(); // expected-error {{use of overloaded operator '-=' is ambiguous}}
  p -= A(); // expected-error {{use of overloaded operator '-=' is ambiguous}}
  d *= B(); // expected-error {{use of overloaded operator '*=' is ambiguous}}
  c -= A(), 1.5 -= A(), d += A();
  c -= B(); // expected-error {{invalid operands to binary expression}}
  v -= B(), r += B(), a -= B(), s.i <<= B();
}
// There is no `E &operator/=(E &, int)` either if the class has a conversion template.
struct C { operator E &() const; template <class T> operator T() const; };
struct FromInt { FromInt(int); };
int operator/=(C, const FromInt &);
int divide(C c) { return c /= e; }
} // namespace assignments

// [over.ics.rank]/3.2: a reference to an array can be better by fewer qualifiers, or by a known bound.
namespace arrays {
int f(const int (&)[3]); // expected-note 0+ {{candidate}}
int f(int (&)[]); // expected-note 0+ {{candidate}}
int g(const int (&)[3]) = delete;
int g(int (&)[3]);
void call(int (&a)[3], const int (&c)[3], int (&u)[]) {
  f(a); // expected-error {{call to 'f' is ambiguous}}
  f(c), f(u), g(a);
}
} // namespace arrays

// [dcl.init.ref]/5.2: no temporary for a reference to a volatile type, also from a list.
const volatile int &volatile_list = {}; // expected-error {{volatile lvalue reference to type 'const volatile int' cannot bind to an initializer list temporary}}
volatile int &&volatile_rvalue = {1};

// [over.built]: T *operator+(T *, ptrdiff_t) exists only for object types.
namespace other_pointers {
struct Number {
  operator int() const;
};
struct Any {
  template <class T> Any(const T &);
};
int function();
char operator+(Any, Any);
static_assert(sizeof(Number() + function) == 1 && sizeof((void *)nullptr + Number()) == 1, "");
static_assert(sizeof(Number() + (int *)nullptr) == sizeof(int *), "");
} // namespace other_pointers
