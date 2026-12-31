// Declarations of members, default arguments, and declarations that declare nothing.
// RUN: %S/Inputs/verify.py %s -std=c++20
namespace members {
struct Y {
  void m() &;
  void m(); // expected-error {{cannot overload a member function with ref-qualifier '&' with a member function without a ref-qualifier}}
  void n();
  void n() &&; // expected-error {{cannot overload a member function without a ref-qualifier with a member function with ref-qualifier '&&}}
};
struct Q {
};
struct Q3 {
  friend void Q::gg(); // expected-error {{friend declaration of 'gg' does not match any declaration in 'members::Q}}
};
struct Q4 {
  friend int;
};
struct K2 {
  int f(int);
  static void f(int); // expected-error {{functions that differ only in their return type cannot be overloaded}}
};
struct K5 {
  void K5(); // expected-error {{constructor cannot have a return type}}
};
struct K6 {
  void K6(int); // expected-error {{constructor cannot have a return type}}
  int K6(); // expected-error {{constructor cannot have a return type}}
};
struct Y2 {
  static Y2(); // expected-error {{constructor cannot be declared 'static}}
};
struct Y3 {
  friend Y3(); // expected-error {{must use a qualified name when declaring a constructor as a friend}}
};
struct Y4 {
  int operator int(); // expected-error {{conversion function cannot have a return type}}
};
struct Y5 {
  friend operator int(); // expected-error {{must use a qualified name when declaring a conversion operator as a friend}}
};
struct W1 {
  constexpr int x = 1; // expected-error {{non-static data member cannot be constexpr; did you intend to make it static?}}
  auto q2 = 1; // expected-error {{'auto' not allowed in non-static struct member}}
  int k : 1.5; // expected-error {{integral constant expression must have integral or unscoped enumeration type, not 'double}}
};
struct A1 {
  struct {
    int a;
    void f(); // expected-error {{functions cannot be declared in an anonymous struct}}
  };
  static union { // expected-error {{anonymous union at class scope must not have a storage specifier}}
    int b;
  };
};
static struct { int anon_s; }; // expected-error {{anonymous structs and classes must be class members}}
namespace {
struct { int anon_ns; }; // expected-error {{anonymous structs and classes must be class members}}
} // namespace
struct V {
  int def(int x = y); // expected-error {{invalid use of non-static data member 'y}}
  int def2(int x, int = x); // expected-error {{default argument references parameter 'x}}
  int y;
};
struct Y6 {
  int ~Y6(); // expected-error {{destructor cannot have a return type}}
};
struct Y7 {
  void ~Y7(); // expected-error {{destructor cannot have a return type}}
};
struct Y8 {
  int operator int(); // expected-error {{conversion function cannot have a return type}}
  operator int(int); // expected-error {{conversion function cannot have any parameters}}
  static operator long(); // expected-error {{conversion function must be a non-static member function}}
};
struct Y9 {
  ~Y9(int); // expected-error {{destructor cannot have any parameters}}
};
struct Z1 {
  virtual Z1(); // expected-error {{constructor cannot be declared 'virtual}}
};
struct Z2 {
  Z2() const; // expected-error {{'const' qualifier is not allowed on a constructor}}
};
struct Z3 {
  ~Z3() const; // expected-error {{'const' qualifier is not allowed on a destructor}}
};
constexpr struct Z4 {}; // expected-error {{struct cannot be marked constexpr}}
void f1(int x, int y = x); // expected-error {{default argument references parameter 'x}}
void locals() {
  static int s;
  const int n = 1;
  void g(int = s); // expected-error {{default argument references local variable 's' of enclosing function}}
  void h(int = n, int = sizeof(s));
}
int g1(int a, int b = sizeof(a));

} // namespace members
long x = 5;
int f1(int x, int y = x) { return y; } // expected-error {{default argument references parameter 'x}}
namespace empty {
constexpr struct A1 {}; // expected-error {{struct cannot be marked constexpr}}
consteval struct A2 {}; // expected-error {{struct cannot be marked consteval}}
constinit struct A3 {}; // expected-error {{struct cannot be marked constinit}}
inline struct A4 {}; // expected-error {{'inline' can only appear on functions and non-local variables}}
virtual struct A5 {}; // expected-error {{'virtual' can only appear on non-static member functions}}
explicit struct A6 {}; // expected-error {{'explicit' can only appear on non-static member functions}}
friend struct A7; // expected-error {{'friend' used outside of class}}
mutable struct A8 {}; // expected-error {{'mutable' can only be applied to member variables}}
static struct A9 {};
struct B {
  constexpr struct A1 {}; // expected-error {{struct cannot be marked constexpr}}
  inline struct A4 {}; // expected-error {{'inline' can only appear on functions and non-local variables}}
  virtual struct A5 {}; // expected-error {{'virtual' can only appear on non-static member functions}}
  explicit struct A6 {}; // expected-error {{'explicit' can only appear on non-static member functions}}
  friend struct A7 {}; // expected-error {{cannot define a type in a friend declaration}}
  mutable struct A8 {}; // expected-error {{'mutable' can only be applied to member variables}}
  static struct A9 {};
  const struct A10 {};
};
constexpr enum E1 {}; // expected-error {{enum cannot be marked constexpr}}
constexpr class C1 {}; // expected-error {{class cannot be marked constexpr}}
constexpr union U1 {}; // expected-error {{union cannot be marked constexpr}}
constexpr int; // expected-error {{constexpr can only be used in variable and function declarations}}
struct; // expected-error {{declaration of anonymous struct must be a definition}}
class; // expected-error {{declaration of anonymous class must be a definition}}
enum; // expected-error {{expected identifier or '{}}
const;
static;
int;
friend int; // expected-error {{'friend' used outside of class}}
namespace N {
int f(int);
int v;
struct S;
} // namespace N
namespace N2 {
int f(int);
int v;
struct S;
} // namespace N2
using N::v;
int v; // expected-error {{declaration conflicts with target of using declaration already in scope}}
int w;
namespace N3 {
extern int w;
int u;
} // namespace N3
using N3::w; // expected-error {{target of using declaration conflicts with declaration already in scope}}
void b1() {
  using N::v;
  int v; // expected-error {{declaration conflicts with target of using declaration already in scope}}
}
void b2() {
  using N::f;
  {
    int f(int);
    using N2::f; // expected-error {{target of using declaration conflicts with declaration already in scope}}
  }
}
void b3() {
  int v;
  using N::v; // expected-error {{target of using declaration conflicts with declaration already in scope}}
}
void b4() {
  using N::S;
  struct S; // expected-error {{declaration conflicts with target of using declaration already in scope}}
}
void b5() {
  using N::S;
  int S;
}
void b6() {
  using N::f;
  int f(int); // expected-error {{declaration conflicts with target of using declaration already in scope}}
}
void b7() {
  using N::f;
  int f; // expected-error {{declaration conflicts with target of using declaration already in scope}}
}
void b8() {
  using N::f;
  void f(char);
  f(1);
}
void b9() {
  using N::v;
  using N2::v; // expected-error {{target of using declaration conflicts with declaration already in scope}}
}
void b10() {
  int f(int);
  using N2::f; // expected-error {{target of using declaration conflicts with declaration already in scope}}
}
void b11() {
  typedef int S;
  using N2::S;
}
struct S {};
using N::S; // expected-error {{target of using declaration conflicts with declaration already in scope}}

} // namespace empty
namespace more {
struct A {
  template <class T> void f(T);
  template <class T> void g(T t) {
    this->f<typename T>(t); // expected-error {{expected a qualified name after 'typename'}}
    this->f<typename T::type>(t);
  }
  template <class> void pure() = 0; // expected-error {{illegal initializer (only variables can be initialized)}}
  virtual void pure(int) = 0;
};
void pure() = 0; // expected-error {{illegal initializer (only variables can be initialized)}}
using ::~A; // expected-error {{using declaration cannot refer to a destructor}}
using I = signed int j; // expected-error {{type-id cannot have a name}}
int i;
int &const r1 = i; // expected-error {{'const' qualifier may not be applied to a reference}}
int &__restrict r2 = i;
typedef int &R;
const R r3 = i;

struct P { int i; };
struct Range { P *begin(), *end(); };
void h(Range r, double x) {
  for (auto [a] = P() : r); // expected-error 1+ {{expected}}
  for (auto [a] : r);
  union { int x; }; // expected-error {{member of anonymous union redeclares 'x'}}
  { union { int x; }; }
  (void)new (char *)[10]; // expected-error {{expression cannot be followed by a postfix '[' operator; add parentheses}}
  (void)new (char *[10]);
  P().~P; // expected-error {{reference to destructor must be called; did you mean to call it with no arguments?}}
  P().~P();
  i.~I; // expected-error {{reference to pseudo-destructor must be called; did you mean to call it with no arguments?}}
  (&i)->~I();
}

template <class T> struct Deduced { Deduced(T); };
Deduced ds[2] = {1, 2}; // expected-error {{cannot form array of deduced class template specialization type}}
Deduced (*dp)[2] = 0; // expected-error {{cannot form array of deduced class template specialization type}}
} // namespace more
namespace anon_union_recovery {
union { int gx; }; // expected-error {{anonymous unions at namespace or global scope must be declared 'static'}}
int gy = gx;
void f() {
  union { int a = nope; char b; }; // expected-error {{use of undeclared identifier 'nope'}}
  int c = a + b;
}
} // namespace anon_union_recovery
