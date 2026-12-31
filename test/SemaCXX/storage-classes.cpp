// RUN: %S/Inputs/verify.py %s -std=c++20 -Werror=register
// Storage classes and words for functions in the wrong place
int array[3];
register int a1;       // expected-error {{does not allow 'register'}} expected-error {{illegal storage class on file-scoped variable}}
auto int a2;           // expected-error {{illegal storage class on file-scoped variable}}
auto int a4();         // expected-error {{illegal storage class on function}}
mutable int a5();      // expected-error {{illegal storage class on function}}
mutable int a6;        // expected-error {{'mutable' can only be applied to member variables}}
friend void a7();      // expected-error {{'friend' used outside of class}}
thread_local typedef int A8; // expected-error {{cannot combine with previous 'thread_local' declaration specifier}}
int b1(static int x);  // expected-error {{invalid storage class specifier in function declarator}}
int b2(typedef int x); // expected-error {{invalid storage class specifier in function declarator}}
int b3(register int x); // expected-error {{does not allow 'register'}}
int b4(thread_local int x); // expected-error {{'thread_local' is only allowed on variable declarations}}
int b5(inline int x);  // expected-error {{'inline' can only appear on functions and non-local variables}}
int b6(virtual int x); // expected-error {{'virtual' can only appear on non-static member functions}}
int b7(constexpr int x, constinit int y); // expected-error {{function parameter cannot be constexpr}} expected-error {{function parameter cannot be constinit}}
int b8(friend int x);  // expected-error {{'friend' used outside of class}}
template <class T> struct V {
  T t;
};
V<static int> c1;            // expected-error {{type name does not allow storage class to be specified}}
int c2 = (static int)1;      // expected-error {{type name does not allow storage class to be specified}}
int c3 = sizeof(extern int); // expected-error {{type name does not allow storage class to be specified}}
using C4 = inline int;       // expected-error {{type name does not allow function specifier to be specified}}
using C5 = constexpr int;    // expected-error {{type name does not allow constexpr specifier to be specified}}
C4 c4 = c1.t;
constinit int c5();           // expected-error {{constinit can only be used in variable declarations}}
consteval int c6 = 1;         // expected-error {{consteval can only be used in function declarations}}
constinit typedef int C7;     // expected-error {{typedef cannot be constinit}}
extern "C" static int c8 = 1; // expected-error {{cannot combine with previous 'extern' declaration specifier}}
extern "C" typedef int C9;
struct S {
  auto int d1;                 // expected-error {{storage class specified for a member declaration}}
  extern int d2();             // expected-error {{storage class specified for a member declaration}}
  mutable int d3();            // expected-error {{'mutable' cannot be applied to functions}}
  operator typedef int();      // expected-error {{type name does not allow storage class to be specified}}
  void d4(friend S x);         // expected-error {{'friend' used outside of class}}
  template <class T> friend void d5(T);
  friend static void d6(); // expected-error {{'static' is invalid in friend declarations}}
  friend virtual void d7(); // expected-error {{'virtual' is invalid in friend declarations}}
  friend const struct D8; // expected-error {{'const' is invalid in friend declarations}}
  friend const volatile struct D9; // expected-error {{'const' is invalid in friend declarations}} expected-error {{'volatile' is invalid in friend declarations}}
  struct D10 {} friend d10(); // expected-error {{cannot be defined in the result type of a function}}
  friend const int d11();
  consteval ~S();          // expected-error {{destructor cannot be declared consteval}}
};
void f() {
  static int e1(); // expected-error {{function declared in block scope cannot have 'static' storage class}}
  register int e2(); // expected-error {{illegal storage class on function}}
  if (static int x = 1) // expected-error {{type name does not allow storage class to be specified}}
    e1();
  if (static int x = 1; x)
    e1();
  while (static constexpr int x = 0) // expected-error {{type name does not allow storage class to be specified}}
    ;
  if (inline int x = 1) // expected-error {{type name does not allow function specifier to be specified}}
    ;
  if (constinit int x = 1) // expected-error {{local variable cannot be declared 'constinit'}}
    ;
  try {
  } catch (extern int x) { // expected-error {{type name does not allow storage class to be specified}}
  }
  for (static int i = 0; i < 2; ++i)
    ;
  for (static int i : array) // expected-error {{loop variable 'i' may not be declared 'static'}}
    ;
  for (thread_local auto i : array) // expected-error {{loop variable 'i' may not be declared 'thread_local'}}
    ;
  for (typedef int i : array) // expected-error {{for range declaration must declare a variable}}
    ;
  for (constinit int i : array) // expected-error {{local variable cannot be declared 'constinit'}}
    ;
}

// Valid: they can be in any order, also behind a class.
struct T1 {
} inline constexpr t1{};
struct T2 {
} static const t2{};
struct T3 {
  struct M {
  } mutable m;
  static thread_local int n;
  inline friend constexpr int g1(T3) { return 1; }
};
enum T4 { t4 } typedef const T5;
unsigned typedef int T6;
constexpr int one() { return 1; }
int conditions() {
  if (constexpr int n = one())
    static_assert(n == 1);
  while (constexpr auto n = one())
    return n;
  for (; int const constexpr n = one();)
    return n;
  switch (constexpr int n = one()) {
  case n:
    return n;
  }
  return 0;
}
int const static t7 = 1;
extern "C" thread_local int t8;
_Noreturn void nr1();
_Noreturn int nr2; // expected-error {{'_Noreturn' can only appear on functions}}
int nr3(_Noreturn int x); // expected-error {{'_Noreturn' can only appear on functions}}
int nr4 = sizeof(int _Noreturn); // expected-error {{type name does not allow function specifier to be specified}}
template <_Noreturn int N> struct nr5 {}; // expected-error {{invalid declaration specifier in template non-type parameter}}

struct OutOfLine {
  static void f();
  static void ef();
  static int x, y, z, cx;
  template <class T> static void tf();
};
static void OutOfLine::f() {} // expected-error {{'static' can only be specified inside the class definition}}
extern void OutOfLine::ef() {}
static int OutOfLine::x = 1; // expected-error {{'static' can only be specified inside the class definition}}
extern int OutOfLine::y = 1; // expected-error {{static data member definition cannot specify a storage class}}
register int OutOfLine::z = 1; // expected-error {{does not allow 'register'}} expected-error {{static data member definition cannot specify a storage class}}
extern "C" int OutOfLine::cx = 1;
template <class T> static void OutOfLine::tf() {} // expected-error {{'static' can only be specified inside the class definition}}
template <class T> struct OutOfLineTmpl {
  static int x;
  static void f();
};
template <class T> static int OutOfLineTmpl<T>::x = 0; // expected-error {{'static' can only be specified inside the class definition}}
template <> static void OutOfLineTmpl<int>::f() {} // expected-error {{'static' can only be specified inside the class definition}}
namespace OutOfLineNS {
static void f();
}
static void OutOfLineNS::f() {}
